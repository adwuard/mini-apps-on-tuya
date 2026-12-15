/**
 * @file main.c
 * @brief Mini Apps firmware entry: board bring-up + UI/input main loop.
 *
 * The display, store and input come up first so the launcher paints even
 * without Wi-Fi; the cloud voice stack runs in its own thread (voice.c).
 */

#include "tal_api.h"
#include "tkl_output.h"
#include "cJSON.h"

#include "ak_input.h"
#include "ak_kv.h"
#include "ak_leds.h"
#include "ak_statuslcd.h"
#include "board_com_api.h"
#include "event_store.h"
#include "habit_store.h"
#include "i18n.h"
#include "mini_app.h"
#include "note_store.h"
#include "splash.h"
#include "ui.h"
#include "voice.h"

#define APP_TASK_STACK_SIZE (10U * 1024U)

static volatile uint32_t s_key_events;
static volatile uint32_t s_enc_detents;

static void on_key(ak_input_kind_t kind, const char *id, ak_input_event_t event, uint32_t held_ms)
{
    (void)kind;
    s_key_events++;
    framework_key(id, event, held_ms);
}

static void on_encoder(int32_t detents)
{
    s_enc_detents += (uint32_t)(detents < 0 ? -detents : detents);
    framework_encoder(detents);
}

static void user_main(void)
{
    tal_log_init(TAL_LOG_LEVEL_DEBUG, 2048, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    PR_NOTICE("======== Mini Apps on Tuya: fw %s ========", PROJECT_VERSION);

    /* Same hook as the reference chat-bot app: cloud JSON goes to PSRAM so the
     * AI session cannot fragment the internal heap. */
#if defined(ENABLE_EXT_RAM) && (ENABLE_EXT_RAM == 1)
    cJSON_InitHooks(&(cJSON_Hooks){.malloc_fn = tal_psram_malloc, .free_fn = tal_psram_free});
#else
    cJSON_InitHooks(&(cJSON_Hooks){.malloc_fn = tal_malloc, .free_fn = tal_free});
#endif

    (void)ak_kv_init();
    ma_i18n_init();
    tal_sw_timer_init();
    tal_workq_init();
    tal_time_service_init();

    OPERATE_RET rt = ak_statuslcd_init();
    if (rt != OPRT_OK) {
        PR_WARN("display init failed: %d (continuing headless)", rt);
    }
    ui_init();
    PR_NOTICE("boot: lcd+ui done");

    rt = store_init();
    if (rt != OPRT_OK) {
        PR_WARN("store init failed: %d", rt);
    }
    rt = habit_init();
    if (rt != OPRT_OK) {
        PR_WARN("habit init failed: %d", rt);
    }
    rt = note_init();
    if (rt != OPRT_OK) {
        PR_WARN("note init failed: %d", rt);
    }
    rt = ak_input_init();
    if (rt != OPRT_OK) {
        PR_WARN("input init failed: %d", rt);
    }
    PR_NOTICE("boot: input done");
    rt = ak_leds_init();
    if (rt != OPRT_OK) {
        PR_WARN("leds init failed: %d", rt);
    }
    PR_NOTICE("boot: leds done");

    /* The audio codec/button TDDs are needed for SFX and hardware tests even
     * with the cloud stack disabled, so the board registers itself here (the
     * voice thread no longer does this). */
    PR_NOTICE("boot: board register begin");
    rt = board_register_hardware();
    if (rt != OPRT_OK) {
        PR_ERR("board_register_hardware failed: %d", rt);
    }
    PR_NOTICE("boot: board register done (%d)", rt);

    PR_NOTICE("boot: splash begin");
    splash_show();
    PR_NOTICE("boot: splash done");

    framework_init();
    voice_init();
    ui_invalidate();
    PR_NOTICE("boot: entering loop");

    bool     alive_logged = false;
    uint32_t beat         = 0;
    uint32_t last_beat    = tal_system_get_millisecond();
    for (;;) {
        uint32_t t0 = tal_system_get_millisecond();
        ak_input_poll(t0, on_key, on_encoder);
        uint32_t t1 = tal_system_get_millisecond();
        framework_tick(t1);
        uint32_t t2 = tal_system_get_millisecond();
        ak_statuslcd_flush_poll();
        uint32_t t3 = tal_system_get_millisecond();
        if (!alive_logged) {
            alive_logged = true;
            PR_NOTICE("boot: loop alive (input %ums tick %ums poll %ums)", (unsigned)(t1 - t0),
                      (unsigned)(t2 - t1), (unsigned)(t3 - t2));
        }
        if ((uint32_t)(t3 - last_beat) >= 2000U) {
            last_beat = t3;
            PR_NOTICE("beat %u: in %u tick %u poll %u | keys %u enc %u", (unsigned)++beat,
                      (unsigned)(t1 - t0), (unsigned)(t2 - t1), (unsigned)(t3 - t2),
                      (unsigned)s_key_events, (unsigned)s_enc_detents);
        }
        if ((uint32_t)(t3 - t0) > 300U) {
            PR_WARN("loop stall %ums (input %u tick %u poll %u)", (unsigned)(t3 - t0),
                    (unsigned)(t1 - t0), (unsigned)(t2 - t1), (unsigned)(t3 - t2));
        }
        tal_system_sleep(2);
    }
}

static void app_thread(void *arg)
{
    (void)arg;
    user_main();
}

void tuya_app_main(void)
{
    THREAD_CFG_T cfg = {
        .stackDepth = APP_TASK_STACK_SIZE,
        .priority   = THREAD_PRIO_1,
        .thrdname   = "ma_app",
    };
    THREAD_HANDLE th = NULL;
    OPERATE_RET   rt = tal_thread_create_and_start(&th, NULL, NULL, app_thread, NULL, &cfg);
    if (rt != OPRT_OK) {
        PR_ERR("app thread create failed: %d", rt);
    }
}
