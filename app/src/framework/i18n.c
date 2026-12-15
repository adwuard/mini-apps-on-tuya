/**
 * @file i18n.c
 * @brief zh -> en table for the whole UI. See i18n.h.
 */

#include "i18n.h"

#include <string.h>

#include "ak_kv.h"

#define LANG_KEY "ma.cfg.lang"

static ma_lang_t s_lang = MA_LANG_EN;

typedef struct {
    const char *zh;
    const char *en;
} tr_t;

static const tr_t S[] = {
    /* app names / titles */
    {"日历", "Calendar"},
    {"待办", "To-do"},
    {"布偶猫", "Ragdoll"},
    {"设置", "Settings"},
    {"天气", "Weather"},
    {"声音", "Sounds"},
    {"专注", "Focus"},
    {"贪吃蛇", "Snake"},
    {"方块", "Tetris"},
    {"俄罗斯方块", "Tetris"},
    /* launcher */
    {"今日%d", "Today %d"},
    {"待办%d", "Todo %d"},
    {"语音可用 K6 长按", "Voice on · K6 hold"},
    {"语音离线", "Voice offline"},
    {"旋转选择 按下进入", "Rotate + click"},
    {"K1-K5上排 长按=菜单", "K1-K5 open · hold=menu"},
    /* overlay menu */
    {"继续", "Resume"},
    {"返回桌面", "Home"},
    {"关于", "About"},
    {"返回", "Back"},
    {"菜单 · %s", "Menu · %s"},
    {"桌面", "Home"},
    {"旋转调节 · 按下返回", "Rotate · click to back"},
    {"日历 / 待办 / 2048 / 布偶猫", "Calendar To-do 2048 Ragdoll"},
    {"云端语音 + 板端 MCP", "Cloud voice + on-board MCP"},
    {"按下或 K6 返回", "Click or K6 to back"},
    /* voice status + bubbles */
    {"初始化", "Starting"},
    {"云端在线", "Cloud online"},
    {"联网中", "Connecting"},
    {"待配网", "Pairing"},
    {"未配置云授权", "No cloud license"},
    {"云初始化失败", "Cloud init failed"},
    {"语音初始化失败", "Voice init failed"},
    {"语音线程失败", "Voice thread failed"},
    {"无语音", "No voice"},
    {"聆听", "Listening"},
    {"语音", "Voice"},
    {"你：%s", "You: %s"},
    {"（未识别）", "(no speech)"},
    {"没有听清，请再说一次", "Didn't catch that, try again"},
    {"语音识别失败", "Recognition failed"},
    {"语音未就绪（检查 Wi-Fi / 云授权）", "Voice off (Wi-Fi / license)"},
    {"语音启动失败", "Voice start failed"},
    {"固件缺少 ENABLE_BUTTON", "Firmware lacks ENABLE_BUTTON"},
    {"本固件未启用云端语音", "Cloud voice disabled in this build"},
    /* settings */
    {"设备信息", "Device info"},
    {"硬件测试", "Hardware test"},
    {"音量", "Volume"},
    {"亮度", "Brightness"},
    {"语言", "Language"},
    {"旋转选择 · 按下进入", "Rotate · click"},
    {"旋转选择 · 按下确认", "Rotate · click OK"},
    {"K1-K5直达 K6返回", "K1-K5 direct K6 back"},
    {"型号", "Model"},
    {"固件", "Firmware"},
    {"未配置", "Not set"},
    {"未授权", "Unlicensed"},
    {"授权", "License"},
    {"已配置", "Configured"},
    {"云端", "Cloud"},
    {"网络", "Network"},
    {"在线", "Online"},
    {"离线", "Offline"},
    {"WS2812 x7 就绪", "WS2812 x7 OK"},
    {"不可用", "N/A"},
    {"UID / KEY 已打码", "UID / KEY masked"},
    {"K6返回", "K6 back"},
    {"LED 离线", "LED offline"},
    {"编码器", "Encoder"},
    {"按下按键点亮对应 LED · 旋转编码器试色", "Keys light LEDs · rotate to test hue"},
    {"像素驱动不可用 · 仅屏幕按键反馈", "No LED driver · keys shown on screen"},
    {"长按编码器 = 全局菜单", "Hold encoder = menu"},
    {"按键亮LED 旋转调色相", "Keys=LED Rotate=hue"},
    {"按下编码器返回", "Click = back"},
    {"旋转调节 按下返回", "Rotate · click back"},
    {"语言已切换", "Language switched"},
    {"静音", "Muted"},
    /* weather */
    {"晴", "Sunny"},
    {"多云", "Cloudy"},
    {"阴", "Overcast"},
    {"雾", "Fog"},
    {"沙尘", "Dust"},
    {"雪", "Snow"},
    {"雷雨", "Storm"},
    {"大雨", "Heavy rain"},
    {"小雨", "Light rain"},
    {"未知", "Unknown"},
    {"未来三天", "Next 3 days"},
    {"今天", "Today"},
    {"明天", "Tmrw"},
    {"后天", "Day3"},
    {"体感 %d°", "Feels %d°"},
    {"湿度 %d%%", "Hum %d%%"},
    {"环境详情", "Details"},
    {"空气质量 %d %s", "AQI %d %s"},
    {"优", "Good"},
    {"良", "Fair"},
    {"轻度污染", "Light"},
    {"中度污染", "Moderate"},
    {"重度污染", "Heavy"},
    {"严重污染", "Severe"},
    {"风向 %s", "Wind %s"},
    {"风速 %s", "Speed %s"},
    {"气压 %d hPa   紫外线 %d", "Baro %d hPa   UV %d"},
    {"湿度 %d%%   体感 %d°", "Hum %d%%  Feels %d°"},
    {"更新 %s", "Upd %s"},
    {"更新中…", "Updating…"},
    {"本地", "Local"},
    {"云端未激活或未联网", "Cloud inactive / offline"},
    {"正在获取天气…", "Fetching weather…"},
    {"获取失败，按 K1 重试", "Failed · K1 to retry"},
    {"需要设备已激活并联网", "Activate device & go online"},
    {"正在获取…", "Fetching…"},
    {"K1刷新 旋转翻页", "K1 Refresh Rotate Pg"},
    {"K6长按说话", "Hold K6 Talk"},
    /* sounds */
    {"网络台", "Radio"},
    {"本地声景", "Scapes"},
    {"雨声", "Rain"},
    {"海浪", "Waves"},
    {"炉火", "Fire"},
    {"白噪", "Noise"},
    {"播放中", "Playing"},
    {"连接中…", "Connecting…"},
    {"连接失败", "Failed"},
    {"已停止", "Stopped"},
    {"音频不可用", "No audio"},
    {"联网电台", "Web radio"},
    {"本地合成", "On-device"},
    {"连接失败 需联网", "Offline?"},
    {"K1播放 旋转选 K4模式", "K1 Play Rotate K4 Mode"},
    {"K5停止", "K5 Stop"},
    /* focus timer */
    {"休息中", "On break"},
    {"专注中", "Focusing"},
    {"休息", "Break"},
    {"番茄钟", "Pomodoro"},
    {"%s %d分", "%s %d min"},
    {"已完成 %d 轮", "%d rounds done"},
    {"世界时钟", "World clock"},
    {"东京", "Tokyo"},
    {"悉尼", "Sydney"},
    {"伦敦", "London"},
    {"纽约", "New York"},
    {"K1开始 K2重置 K3切换", "K1 Start K2 Reset K3 Mode"},
    {"旋转调时长", "Rotate time"},
    /* snake */
    {"分数 %d  最高 %d", "Score %d  Best %d"},
    {"按方向键开始", "Arrows to start"},
    {"K1左 K2上 K3右 K5下", "K1L K2U K3R K5D"},
    {"暂停", "Paused"},
    {"K4 继续", "K4 resume"},
    {"撞到了", "Crashed"},
    {"游戏结束  得分 %d", "Game over  Score %d"},
    {"按方向键重来", "Arrows to restart"},
    {"K1左 K2上 K3右 K5下 K4暂停", "K1L K2U K3R K5D K4Pause"},
    {"K6说方向", "K6 say dir"},
    /* tetris */
    {"分数 %d", "Score %d"},
    {"下一块", "Next"},
    {"等级 %d", "Level %d"},
    {"消行 %d", "Lines %d"},
    {"最高 %d", "Best %d"},
    {"旋转=编码器", "ROT to rotate"},
    {"旋转", "ROT"},
    {"K1左 K3右 K2下 K4落", "K1L K3R K2Dn K4Drop"},
    {"K5 继续", "K5 resume"},
    {"叠满了", "Stacked out"},
    {"K1左 K3右 K2降 K4落 K5暂停", "K1L K3R K2Dn K4Drop K5Pause"},
    /* 2048 */
    {"分数 %lu", "Score %lu"},
    {"最高 %lu", "Best %lu"},
    {"游戏结束", "Game over"},
    {"K6 重新开始", "K6 restart"},
    {"达成 2048！继续挑战", "2048! Keep going"},
    {"K4撤 K6新 (长按=菜单)", "K4 undo K6 new (hold)"},
    /* cat */
    {"发呆中", "Spacing out"},
    {"睡着了", "Asleep"},
    {"聊天中", "Chatting"},
    {"好舒服", "Cozy"},
    {"散步中", "Strolling"},
    {"喵~", "Meow~"},
    {"K1左 K2右 K4摸 K5睡", "K1L K2R K4Pet K5Sleep"},
    {"K3喵 K6说 长按=菜单", "K3Meow K6Say Hold"},
    /* calendar */
    {"这一天还没有日程", "No events on this day"},
    {"长按 K6 说：明天下午3点开会", "Hold K6: meeting tomorrow 3pm"},
    {"全天", "All day"},
    {"%d 项日程", "%d events"},
    {"删除日程？", "Delete event?"},
    {"K5 确认   K4 取消", "K5 Yes   K4 No"},
    {"K1日 K2周 K3月 K4今天", "K1 D K2 W K3 M K4 Today"},
    {"K1日 K2周 K3月 K4今天 K5删除", "K1 D K2 W K3 M K4 T K5 Del"},
    {"K6说 长按=菜单", "K6 say"},
    {"日历 · 周", "Calendar · Week"},
    /* to-do */
    {"%d 项未完成", "%d open"},
    {"还没有完成的事项", "Nothing done yet"},
    {"清单是空的", "List is empty"},
    {"长按 K6 说：提醒我明天买牛奶", "Hold K6: remind me to buy milk"},
    {"删除这一项？", "Delete this item?"},
    {"清除全部已完成？", "Clear all done?"},
    {"K3 确认   K4 取消", "K3 Yes   K4 No"},
    {"K1筛选 K2删 K3清完成 K4勾", "K1Filter K2Del K3Clear K4Tick"},
    /* launcher (5x3 grid) */
    {"习惯%d", "Habits %d"},
    {"便签%d", "Notes %d"},
    {"长按编码器=菜单 K6=语音", "Hold knob=menu K6=voice"},
    {"14 个小应用 · 旋钮驱动", "14 mini apps · knob-driven"},
    /* clock */
    {"时钟", "Clock"},
    {"闹钟", "Alarms"},
    {"闹钟 %02d:%02d", "Alarm %02d:%02d"},
    {"无闹钟", "No alarms"},
    {"长按K6说 现在几点", "Hold K6: what time is it"},
    {"按下编码器=闹钟", "Click = alarms"},
    {"K1闹钟 K4闹钟", "K1/K4 alarms"},
    {"K2时 K3分", "K2 hr K3 min"},
    {"开", "On"},
    {"关", "Off"},
    {"编辑时间会自动开启", "Editing enables the alarm"},
    {"旋转选择 按下返回", "Rotate · click back"},
    {"K4开关", "K4 on/off"},
    /* habits */
    {"习惯", "Habits"},
    {"还没有习惯", "No habits yet"},
    {"K1 快速添加 或 长按K6说 添加习惯冥想", "K1 add or hold K6: add habit meditate"},
    {"K1添加", "K1 add"},
    {"长按K6语音", "Hold K6 voice"},
    {"连%d天", "%d-day streak"},
    {"旋转选择 按下=打卡", "Rotate · click = check"},
    {"K1加 K5删 K6说", "K1 add K5 del K6 say"},
    {"今日全部完成", "All done today"},
    {"习惯已满", "Habits full"},
    {"已添加", "Added"},
    {"预设已用完", "No presets left"},
    {"已删除", "Deleted"},
    {"已打卡", "Checked in"},
    {"喝水", "Water"},
    {"运动", "Exercise"},
    {"阅读", "Reading"},
    {"冥想", "Meditate"},
    {"早睡", "Sleep early"},
    {"记账", "Budget"},
    {"拉伸", "Stretch"},
    {"背单词", "Vocab"},
    {"吃水果", "Fruit"},
    /* spinner */
    {"转盘", "Wheel"},
    {"吃什么？", "Eat what?"},
    {"披萨", "Pizza"},
    {"寿司", "Sushi"},
    {"火锅", "Hotpot"},
    {"汉堡", "Burger"},
    {"拉面", "Ramen"},
    {"烧烤", "BBQ"},
    {"沙拉", "Salad"},
    {"家常菜", "Home food"},
    {"转动中…", "Spinning…"},
    {"今晚吃 %s", "Tonight: %s"},
    {"按 K1 或编码器开转", "K1 or click to spin"},
    {"K1/按下 转一下", "K1/click spin"},
    {"K6说 吃什么", "K6 say what to eat"},
    /* notes */
    {"便签", "Notes"},
    {"还没有便签", "No notes yet"},
    {"长按K6说 记一下买牛奶", "Hold K6: note buy milk"},
    {"长按K6语音记便签", "Hold K6 to note"},
    {"长按编码器=菜单", "Hold knob=menu"},
    {"%d 张", "%d"},
    {"旋转翻页 按下下一张", "Rotate page · click next"},
    {"K1最新 K4删除", "K1 newest K4 del"},
    {"已记下", "Noted"},
    {"便签已满", "Notes full"},
};

static const tr_t *find(const char *zh)
{
    for (size_t i = 0; i < sizeof(S) / sizeof(S[0]); i++) {
        if (strcmp(S[i].zh, zh) == 0) {
            return &S[i];
        }
    }
    return NULL;
}

void ma_i18n_init(void)
{
    uint8_t *buf = NULL;
    size_t   len = 0;
    if (ak_kv_get(LANG_KEY, &buf, &len) == OPRT_OK && buf != NULL) {
        if (len == 1 && buf[0] <= (uint8_t)MA_LANG_ZH) {
            s_lang = (ma_lang_t)buf[0];
        }
        ak_kv_free(buf);
    }
}

ma_lang_t ma_lang_get(void)
{
    return s_lang;
}

void ma_lang_set(ma_lang_t lang)
{
    s_lang = lang == MA_LANG_ZH ? MA_LANG_ZH : MA_LANG_EN;
    uint8_t v = (uint8_t)s_lang;
    (void)ak_kv_set(LANG_KEY, &v, 1);
}

const char *ma_tr(const char *zh)
{
    if (zh == NULL || s_lang == MA_LANG_ZH) {
        return zh;
    }
    const tr_t *e = find(zh);
    return e != NULL ? e->en : zh;
}
