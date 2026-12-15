/**
 * @file voice.c
 * @brief Cloud voice bring-up (Tuya ai_chat HOLD) + MCP registration.
 *
 * The cloud stack (tuya_iot + netmgr + ai_chat + ai_mcp) runs in its own
 * thread so a slow/unprovisioned network never blocks the Mini Apps UI.
 * The UI thread reads ASR/reply updates through voice_poll().
 */

#include "voice.h"

#include <stdio.h>
#include <string.h>

#if defined(AK_VOICE_CLOUD) && (AK_VOICE_CLOUD == 1)
#include "ai_audio_player.h"
#include "ai_chat_main.h"
#include "ai_manage_mode.h"
#include "ai_mcp.h"
#include "ai_user_event.h"
#endif
#include "netcfg.h"
#include "netmgr.h"
#include "tal_api.h"
#include "tal_mutex.h"
#include "tdl_button_manage.h"
#include "tkl_ota.h"
#include "tkl_wifi.h"
#include "tuya_authorize.h"
#include "tuya_config.h"
#include "tuya_iot.h"
#include "ak_kv.h"
#include "ak_text.h"
#include "i18n.h"
#include "ui.h"

#if defined(AK_VOICE_CLOUD) && (AK_VOICE_CLOUD == 1)

#define VOL_KEY "ma.cfg.vol"

static tuya_iot_client_t s_client;
static volatile bool     s_ready;
static volatile bool     s_listening;
static char              s_state[24] = "初始化";
static uint8_t           s_volume   = 70;
static TIMER_ID          s_vol_tm;
static volatile bool     s_audio_want; /* set on first MQTT connect */
static volatile bool     s_ai_inited;  /* ai_chat/mcp initialized after first MQTT connect */

static MUTEX_HANDLE   s_mtx;
static voice_events_t s_ev;
static uint32_t       s_seq;
static uint32_t       s_bubble_until;

static char s_ident_pid[48];
static char s_ident_uid[48];
static char s_ident_key[48];
static bool s_ident_filled;

static bool lock(void)
{
    return s_mtx != NULL && tal_mutex_lock(s_mtx) == OPRT_OK;
}

static void unlock(void)
{
    (void)tal_mutex_unlock(s_mtx);
}

static void state_set(const char *s)
{
    strncpy(s_state, s, sizeof(s_state) - 1);
    s_state[sizeof(s_state) - 1] = '\0';
    ui_invalidate();
}

const char *voice_state_str(void)
{
    return s_state;
}

bool voice_ready(void)
{
    netmgr_status_e st = NETMGR_LINK_DOWN;
    if (!s_ready) {
        return false;
    }
    netmgr_conn_get(NETCONN_AUTO, NETCONN_CMD_STATUS, &st);
    return st == NETMGR_LINK_UP;
}

bool voice_ptt_active(void)
{
    return s_listening;
}

static void mask_secret(char *dst, size_t cap, const char *src)
{
    size_t n = (src != NULL) ? strlen(src) : 0;
    if (n == 0 || cap == 0) {
        if (cap > 0) {
            dst[0] = '\0';
        }
        return;
    }
    if (n <= 6) {
        size_t stars = (n < cap - 1) ? n : cap - 1;
        memset(dst, '*', stars);
        dst[stars] = '\0';
        return;
    }
    snprintf(dst, cap, "%.4s********%s", src, src + n - 2);
}

void voice_ident_get(voice_ident_t *out)
{
    if (out == NULL) {
        return;
    }
    out->pid      = s_ident_filled ? s_ident_pid : TUYA_PRODUCT_ID;
    out->uid      = s_ident_filled ? s_ident_uid : "";
    out->key      = s_ident_filled ? s_ident_key : "";
    out->licensed = s_ident_uid[0] != '\0' && s_ident_key[0] != '\0';
}

static void event_copy_text(AI_USER_EVT_TYPE_E type, const AI_NOTIFY_TEXT_T *t)
{
    if (!lock()) {
        return;
    }
    const char *data = (t != NULL && t->data != NULL) ? (const char *)t->data : NULL;
    size_t      len  = (data != NULL) ? t->datalen : 0;
    char       *dst  = NULL;
    size_t      cap  = 0;
    switch (type) {
    case AI_USER_EVT_ASR_OK:
        dst = s_ev.asr;
        cap = sizeof(s_ev.asr);
        s_ev.reply[0]   = '\0';
        s_ev.reply_done = false;
        s_ev.error      = false;
        s_bubble_until  = tal_system_get_millisecond() + 12000U;
        break;
    case AI_USER_EVT_TEXT_STREAM_START:
        dst             = s_ev.reply;
        cap             = sizeof(s_ev.reply);
        s_ev.reply[0]   = '\0';
        s_ev.reply_done = false;
        break;
    default: /* stream data / stop */
        dst = s_ev.reply;
        cap = sizeof(s_ev.reply);
        break;
    }
    if (dst != NULL && data != NULL) {
        size_t have = strlen(dst);
        size_t n    = len < cap - 1 - have ? len : cap - 1 - have;
        memcpy(dst + have, data, n);
        dst[have + n] = '\0';
    }
    if (type == AI_USER_EVT_TEXT_STREAM_STOP) {
        s_ev.reply_done = true;
        s_bubble_until  = tal_system_get_millisecond() + 8000U;
    }
    s_seq++;
    unlock();
}

static void __ai_event_cb(AI_NOTIFY_EVENT_T *event)
{
    if (event == NULL) {
        return;
    }
    switch (event->type) {
    case AI_USER_EVT_ASR_OK:
        event_copy_text(AI_USER_EVT_ASR_OK, (const AI_NOTIFY_TEXT_T *)event->data);
        s_listening = false;
        break;
    case AI_USER_EVT_TEXT_STREAM_START:
    case AI_USER_EVT_TEXT_STREAM_DATA:
        event_copy_text((AI_USER_EVT_TYPE_E)event->type, (const AI_NOTIFY_TEXT_T *)event->data);
        break;
    case AI_USER_EVT_TEXT_STREAM_STOP:
        event_copy_text(AI_USER_EVT_TEXT_STREAM_STOP, (const AI_NOTIFY_TEXT_T *)event->data);
        break;
    case AI_USER_EVT_TEXT_STREAM_ABORT:
    case AI_USER_EVT_CHAT_BREAK:
        if (lock()) {
            s_ev.reply_done = true;
            s_bubble_until  = tal_system_get_millisecond() + 6000U;
            s_seq++;
            unlock();
        }
        break;
    case AI_USER_EVT_ASR_EMPTY:
        voice_bubble_show_text(L("没有听清，请再说一次"), true);
        s_listening = false;
        break;
    case AI_USER_EVT_ASR_ERROR:
        voice_bubble_show_text(L("语音识别失败"), true);
        s_listening = false;
        break;
    default:
        break;
    }
}

static bool net_check(void)
{
    netmgr_status_e status = NETMGR_LINK_DOWN;
    netmgr_conn_get(NETCONN_AUTO, NETCONN_CMD_STATUS, &status);
    return status != NETMGR_LINK_DOWN;
}

static void iot_event(tuya_iot_client_t *client, tuya_event_msg_t *event)
{
    (void)client;
    if (event == NULL) {
        return;
    }
    switch (event->id) {
    case TUYA_EVENT_MQTT_CONNECTED:
        s_audio_want = true;
        state_set("云端在线");
        break;
    case TUYA_EVENT_MQTT_DISCONNECT:
        state_set("联网中");
        break;
    case TUYA_EVENT_BIND_START:
        state_set("待配网");
        break;
    default:
        break;
    }
}

/* Platform OTA callbacks injected into core; without them cloud upgrade
 * commands report OPRT_NOT_SUPPORTED. Same registration as the reference
 * chat-bot app. */
static const TAL_OTA_CBS_T s_ota_cbs = {
    .start_notify = tkl_ota_start_notify,
    .data_process = tkl_ota_data_process,
    .end_notify   = tkl_ota_end_notify,
};

static void voice_thread(void *arg)
{
    (void)arg;

    tal_ota_register_cbs(&s_ota_cbs);

    tuya_iot_license_t license;
    tuya_authorize_init();
    bool have_license = (tuya_authorize_read(&license) == OPRT_OK)
                        && license.uuid != NULL && license.authkey != NULL
                        && license.uuid[0] != '\0' && license.authkey[0] != '\0';
    if (!have_license) {
        license.uuid    = TUYA_OPENSDK_UUID;
        license.authkey = TUYA_OPENSDK_AUTHKEY;
        have_license    = (license.uuid[0] != '\0' && license.authkey[0] != '\0');
    }
    strncpy(s_ident_pid, TUYA_PRODUCT_ID, sizeof(s_ident_pid) - 1);
    s_ident_pid[sizeof(s_ident_pid) - 1] = '\0';
    mask_secret(s_ident_uid, sizeof(s_ident_uid), license.uuid);
    mask_secret(s_ident_key, sizeof(s_ident_key), license.authkey);
    s_ident_filled = true;
    if (TUYA_PRODUCT_ID[0] == '\0' || !have_license ||
        strncmp(TUYA_PRODUCT_ID, "xxxxxxxx", 8) == 0) {
        PR_WARN("voice: no PID/license configured; cloud voice disabled");
        state_set("未配置云授权");
        return;
    }

    tuya_iot_config_t cfg = {
        .software_ver  = PROJECT_VERSION,
        .productkey    = TUYA_PRODUCT_ID,
        .uuid          = license.uuid,
        .authkey       = license.authkey,
        .event_handler = iot_event,
        .network_check = net_check,
    };
    if (tuya_iot_init(&s_client, &cfg) != OPRT_OK) {
        PR_ERR("voice: tuya_iot_init failed");
        state_set("云初始化失败");
        return;
    }

    netmgr_init(NETCONN_WIFI);
    /* AP-only provisioning: the BLE netcfg path faults CPU1 right after
     * ble_hs_timer_exp on this board (verified on hardware), so the SmartLife
     * app must pair through the device hotspot instead. */
    netmgr_conn_set(NETCONN_WIFI, NETCONN_CMD_NETCFG,
                    &(netcfg_args_t){.type = NETCFG_TUYA_WIFI_AP});

    AI_CHAT_MODE_CFG_T chat_cfg = {
        .default_mode = AI_CHAT_MODE_HOLD,
        .default_vol  = s_volume,
        .evt_cb       = __ai_event_cb,
    };

    /* ai_chat_init opens the codec and starts the mic recorder unconditionally.
     * Running that on an unprovisioned/offline board keeps the I2S DMA and the
     * AFE VAD churning, which periodically faults CPU1 inside rtos_set_semaphore
     * from the DMA finish ISR (rr:0x11/0x14, captured on hardware). The whole AI
     * stack therefore starts on the first MQTT connect instead (see the loop),
     * and the agent-init event is replayed so ai_agent still comes up. */

    state_set("联网中");
    tuya_iot_start(&s_client);
#if defined(ENABLE_WIFI) && (ENABLE_WIFI == 1)
    /* Reference app parity: no app-level low-power mode here, so keep the
     * WiFi driver out of power save to avoid netcfg/MQTT latency spikes. */
    (void)tkl_wifi_set_lp_mode(0, 0);
#endif
    s_ready = true;
    PR_NOTICE("voice: cloud stack up (PID %s...)", TUYA_PRODUCT_ID);

    for (;;) {
        if (s_audio_want && !s_ai_inited) {
            if (ai_chat_init(&chat_cfg) == OPRT_OK) {
                if (ai_mcp_init() == OPRT_OK) {
                    (void)voice_mcp_register();
                }
                s_ai_inited = true;
                /* Init ran after the real connect, so its ai_agent subscriber
                 * never saw the event; replay it to complete agent startup. */
                (void)tal_event_publish(EVENT_MQTT_CONNECTED, NULL);
                PR_NOTICE("voice: AI stack started (online)");
            } else {
                PR_ERR("voice: ai_chat_init failed, voice stays off");
                s_audio_want = false;
            }
        }
        tuya_iot_yield(&s_client);
        tal_system_sleep(10);
    }
}

static void vol_save_cb(TIMER_ID id, void *arg)
{
    (void)id;
    (void)arg;
    (void)ak_kv_set(VOL_KEY, &s_volume, 1);
}

void voice_init(void)
{
    if (s_mtx == NULL && tal_mutex_create_init(&s_mtx) != OPRT_OK) {
        PR_ERR("voice: mutex create failed");
        return;
    }
    uint8_t *buf = NULL;
    size_t   len = 0;
    if (ak_kv_get(VOL_KEY, &buf, &len) == OPRT_OK && buf != NULL) {
        if (len == 1 && buf[0] <= 100) {
            s_volume = buf[0];
        }
        ak_kv_free(buf);
    }
    (void)tal_sw_timer_create(vol_save_cb, NULL, &s_vol_tm);
    THREAD_CFG_T cfg = {
        .stackDepth = 10240,
        /* Reference app runs its iot loop at priority 4. */
        .priority   = THREAD_PRIO_4,
        .thrdname   = "ma_voice",
    };
    THREAD_HANDLE th = NULL;
    OPERATE_RET rt = tal_thread_create_and_start(&th, NULL, NULL, voice_thread, NULL, &cfg);
    if (rt != OPRT_OK) {
        PR_ERR("voice: thread create failed: %d", rt);
        state_set("语音线程失败");
    }
}

void voice_ptt_start(void)
{
    if (!voice_ready()) {
        voice_bubble_show_text(L("语音未就绪（检查 Wi-Fi / 云授权）"), true);
        return;
    }
    if (!s_ai_inited) {
        voice_bubble_show_text(L("语音未就绪（等待云端连接）"), true);
        return;
    }
    if (s_listening) {
        return;
    }
    if (lock()) {
        s_ev.asr[0]     = '\0';
        s_ev.reply[0]   = '\0';
        s_ev.reply_done = false;
        s_ev.error      = false;
        s_seq++;
        unlock();
    }
    s_listening = true;
#if defined(ENABLE_BUTTON) && (ENABLE_BUTTON == 1)
    OPERATE_RET rt = ai_mode_handle_key(TDL_BUTTON_LONG_PRESS_START, NULL);
    if (rt != OPRT_OK) {
        PR_ERR("voice: HOLD long-press failed: %d", rt);
        s_listening = false;
        voice_bubble_show_text(L("语音启动失败"), true);
        return;
    }
#else
    s_listening = false;
    voice_bubble_show_text(L("固件缺少 ENABLE_BUTTON"), true);
    return;
#endif
    ui_invalidate();
}

void voice_ptt_stop(void)
{
    if (!s_listening) {
        return;
    }
    s_listening = false;
#if defined(ENABLE_BUTTON) && (ENABLE_BUTTON == 1)
    OPERATE_RET rt = ai_mode_handle_key(TDL_BUTTON_PRESS_UP, NULL);
    if (rt != OPRT_OK) {
        PR_WARN("voice: HOLD release failed: %d", rt);
    }
#endif
    if (lock()) {
        if (s_ev.asr[0] == '\0') {
            s_bubble_until = tal_system_get_millisecond() + 8000U;
        }
        unlock();
    }
    ui_invalidate();
}

void voice_set_volume(uint8_t v)
{
    s_volume = v > 100U ? 100U : v;
    if (s_ai_inited) {
        (void)ai_chat_set_volume(s_volume);
    }
    if (s_vol_tm != NULL) {
        (void)tal_sw_timer_start(s_vol_tm, 800, TAL_TIMER_ONCE);
    }
}

uint8_t voice_get_volume(void)
{
    if (s_ai_inited) {
        int v = ai_chat_get_volume();
        if (v >= 0 && v <= 100) {
            s_volume = (uint8_t)v;
        }
    }
    return s_volume;
}

bool voice_poll(voice_events_t *out, uint32_t *seen_seq)
{
    bool changed = false;
    if (out == NULL || seen_seq == NULL || !lock()) {
        return false;
    }
    if (*seen_seq != s_seq) {
        *out      = s_ev;
        *seen_seq = s_seq;
        changed   = true;
    }
    unlock();
    return changed;
}

void voice_bubble_show_text(const char *text, bool is_error)
{
    if (!lock()) {
        return;
    }
    if (text != NULL) {
        strncpy(s_ev.reply, text, sizeof(s_ev.reply) - 1);
        s_ev.reply[sizeof(s_ev.reply) - 1] = '\0';
    }
    s_ev.reply_done = true;
    s_ev.error      = is_error;
    s_seq++;
    s_bubble_until = tal_system_get_millisecond() + 6000U;
    unlock();
    ui_invalidate();
}

static void clipped(int x, int y, int maxw, const char *s, uint16_t fg, uint16_t bg)
{
    size_t n = ak_text_clip(s, (uint16_t)maxw);
    char   buf[200];
    if (n >= sizeof(buf)) {
        n = sizeof(buf) - 1;
    }
    memcpy(buf, s, n);
    buf[n] = '\0';
    ui_text(x, y, buf, fg, bg);
}

bool voice_bubble_active(uint32_t now_ms)
{
    if (s_mtx == NULL) {
        return false;
    }
    if (s_listening) {
        return true;
    }
    if (!lock()) {
        return false;
    }
    bool active = (s_ev.asr[0] != '\0' || s_ev.reply[0] != '\0') &&
                  (int32_t)(now_ms - s_bubble_until) < 0;
    unlock();
    return active;
}

void voice_bubble_draw(uint32_t now_ms)
{
    if (!voice_bubble_active(now_ms)) {
        return;
    }
    voice_events_t ev;
    bool           listening = s_listening;
    if (!lock()) {
        return;
    }
    ev = s_ev;
    unlock();

    const int x = 8, w = UI_W - 16, h = 66;
    const int y = UI_H - UI_BOT_H - h - 4;
    uint16_t  frame = UI_RULE;
    uint16_t  tag   = UI_BG;
    if (listening) {
        frame = ((now_ms / 300U) & 1U) ? UI_ACCENT : UI_ACCENT_DEEP;
        tag   = UI_ACCENT_DEEP;
    }
    ui_panel(x, y, w, h, frame);
    ui_fill(x + 1, y + 1, 46, 18, tag);
    ui_text_box(x + 4, y + 1, 40, 18, listening ? L("聆听") : L("语音"),
                listening ? UI_WHITE : UI_ACCENT, tag);

    char line[220];
    snprintf(line, sizeof(line), L("你：%s"), ev.asr[0] ? ev.asr : (listening ? "…" : L("（未识别）")));
    clipped(x + 8, y + 22, w - 16, line, UI_TEXT, UI_PANEL);
    snprintf(line, sizeof(line), "AI: %s", ev.reply[0] ? ev.reply : "…");
    clipped(x + 8, y + 40, w - 16, line, ev.error ? UI_ERR : UI_ACCENT, UI_PANEL);
}

#else /* !AK_VOICE_CLOUD — stubs so the UI builds without the cloud stack */

#include "tuya_config.h"

const char *voice_state_str(void)
{
    return "无语音";
}
bool voice_ready(void)
{
    return false;
}
bool voice_ptt_active(void)
{
    return false;
}
void voice_ident_get(voice_ident_t *out)
{
    if (out == NULL) {
        return;
    }
    out->pid      = TUYA_PRODUCT_ID;
    out->uid      = "";
    out->key      = "";
    out->licensed = false;
}
void voice_init(void)
{
}
void voice_ptt_start(void)
{
    voice_bubble_show_text(L("本固件未启用云端语音"), true);
}
void voice_ptt_stop(void)
{
}
void voice_set_volume(uint8_t v)
{
    (void)v;
}
uint8_t voice_get_volume(void)
{
    return 0;
}
bool voice_poll(voice_events_t *out, uint32_t *seen_seq)
{
    (void)out;
    (void)seen_seq;
    return false;
}
void voice_bubble_show_text(const char *text, bool is_error)
{
    (void)text;
    (void)is_error;
}
bool voice_bubble_active(uint32_t now_ms)
{
    (void)now_ms;
    return false;
}
void voice_bubble_draw(uint32_t now_ms)
{
    (void)now_ms;
}
OPERATE_RET voice_mcp_register(void)
{
    return OPRT_OK;
}

#endif /* AK_VOICE_CLOUD */
