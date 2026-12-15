# Mini Apps on Tuya

A standalone TuyaOpen firmware for the ki-board hardware (T5AI-Core): one
encoder-driven launcher hosting fourteen Mini Apps, with cloud voice and
on-device MCP tools.

## Mini Apps

| App | What it does | Controls |
| --- | --- | --- |
| 日历 (Calendar) | Month / week / day views, AI voice add/query/update/delete | rotate = day/list, click = cycle view, K1 day, K2 week, K3 month, K4 today, K5 delete, K6 hold = talk |
| 待办 (To-Do) | Voice + MCP managed checklist | K1 filter, K2 delete, K3 clear done, K4 toggle, K6 hold = talk |
| 2048 | Tile-pushing game with sound effects | K1← K2↑ K3→ K5↓, K4 undo, K6 new game, rotate also works |
| 布偶猫 (Ragdoll cat) | Photoreal sprite frames with a micro-action engine, voice interaction | K1/K2 walk, K3 meow, K4 pet, K5 sleep, K6 hold = talk |
| 设置 (Settings) | Device info (PID, masked UID/Key, cloud state), hardware test, volume, brightness, UI language | rotate = select/adjust, click = enter/back, K1-K5 direct, K6 back |
| 天气 (Weather) | Cloud conditions, 3-day forecast, AQI/wind/pressure details; fetched off-thread | K1 refresh, rotate/click = page, K6 hold = talk |
| 声音 (Sounds) | Vector retro-radio face (dial, needle, presets, VU, knobs): network MP3 + synthesized soundscapes; 7 LEDs as level meter | K1 play/stop, K2/K3 station, K4 mode, K5 stop, rotate select, click play |
| 专注 (Focus) | Pomodoro dial with world clocks, 25/5 defaults | K1 start/pause, K2 reset, K3 mode, rotate = minutes |
| 贪吃蛇 (Snake) | 16x12 snake with LED bite flash and saved high score | K1/K2/K3/K5 steer, K4 pause, rotate steer, K6 hold = talk |
| 方块 (Tetris) | 10x16 Tetris with next preview, levels, saved high score | K1/K3 move, K2 soft drop, K4 hard drop, K5 pause, rotate = turn |
| 时钟 (Clock) | Big seven-segment time with a split-flip minute roll, plus three alarms that ring on any screen | click = alarm page, K1/K4 alarms, K2 hour+1, K3 min+5, K4 toggle, rotate = slot |
| 习惯 (Habits) | Daily check-ins with a 7-day rolling grid, streaks and preset quick-add; AI can add/mark/delete via MCP | rotate = select, click/K4 = check in, K1 add, K5 delete, K6 hold = talk |
| 转盘 (Wheel) | "What's for dinner?" — 8 food sectors, eased needle spin, LED + chime result | K1 or click = spin, K6 hold = say 吃什么 |
| 便签 (Notes) | Voice notes as a stack of cards with a sliding reveal, CJK/ASCII wrap; MCP managed | rotate = page, click = next, K1 newest, K4 delete, K6 hold = 记一下… |

The launcher is a 5x3 grid of 15 cards (14 apps + an About card that opens the
about page): rotate to select, click or K1-K5 to enter. The selected icon hops
briefly every couple of seconds; the ring glides with corner brackets and the
7 LEDs follow the selection across a 320-degree hue span. Cards carry live
badges (today's events, open to-dos, habits left, note count, firmware
version). Icons are 16x16 ASCII pixel grids drawn at 2x from one small palette
(plum, deep plum, white) plus a single functional spot colour per app — no
image or SVG assets, everything is code.

Look and motion: dark "midnight plum" surfaces (violet-tinted page, lifted
cards, glowing-underline headers), with the brand purple kept for the selection
ring and emphasis. The ring glides between cards with corner brackets and a
short breathing glow; app switches wipe in with scanlines; the popup menu drops
in over a CRT-dimmed page; toasts slide up; the listening bubble pulses; the
7 WS2812s run a violet chase when an app opens and blink one LED on launcher
moves. Animation runs in short timed bursts (~35-60 ms redraws) and stops when
the motion ends.

Boot shows a splash with the official TuyaOpen mark (from the project's docs
artwork, cropped to a 1-bit mask and RLE-packed to ~0.9 KiB — see
`src/framework/splash.c`) while the 7 LEDs run a short chase.

Global: long-press the encoder anywhere for the popup menu (返回 / 返回桌面 /
设置 / 关于); releasing the button keeps it open, only 返回 closes it. Long-press K6 anywhere starts push-to-talk; a quick K6 tap still
reaches the app (the Settings hardware test claims K6 and turns PTT off while
it is open). Clock alarms ring on any screen — toast, chime and amber LED pulse
— and any key dismisses them. Settings has volume and brightness sliders.

The UI language defaults to **English** and can be switched to 中文 in
Settings → Language (K1 = English, K2 = 中文). The choice is stored in KV and
applies immediately — launcher, menus, every app and the voice status repaint
without a reboot. Strings are looked up at draw time via `L()` (`i18n.c`);
voice commands themselves are still parsed from Chinese ASR text either way.

Weather needs the device activated and online (the page says so when it is
not). Radio streams are plain HTTP MP3; soundscapes are generated on-device,
so they work offline. Both stop when you leave the app.

The Settings hardware test mirrors the board: K1..K6 are drawn in the same two
rows as the physical keys and each press lights its own WS2812 (LED1..LED6);
rotating the encoder drives a signed +/- counter and sweeps LED7 through the
24-step colour wheel. UID and AuthKey are always shown asterisk-masked.

## Hardware

- T5AI-Core (BK7258, Cortex-M33F)
- 2.8" 320x240 ST7789 LCD (SPI, PSRAM framebuffer)
- 6 keys (K1..K6) in two rows + EC11 encoder
- Microphone + speaker (TDL audio codec)

The driver layer (display, graphics/text, input FSM, KV, board bring-up) is
shared with the ki-board firmware and copied under `app/core`.

## Build

Requires a TuyaOpen checkout with the T5AI platform and toolchain exported:

```sh
export OPEN_SDK_ROOT=/path/to/TuyaOpen
source "$OPEN_SDK_ROOT/export.sh"

cd app
tos.py config choice -c TUYA_T5AI_MINIAPPS.config
tos.py build
```

Build output lands in `app/.build/bin/` (flashing images are **not** committed).

## Cloud voice

`voice.c` brings up `tuya_iot` + `ai_chat` (push-to-talk on the K6 long-press)
+ `ai_mcp` and registers on-device tools (`mcp_tools.c`), so the cloud agent
can mutate the local stores by voice and drive the UI:

- `calendar_add/query/update/delete`, `todo_add/query/complete/delete`
- `habit_add/list/mark/delete` — habits live in a 7-day rolling mask
- `note_add/list/delete` — the same notes the Notes app browses
- `app_open` — open any Mini App by id or name (「打开时钟」)

Credentials are **never committed**:

1. Copy `app/include/tuya_config_secrets.h.example` to
   `app/include/tuya_config_secrets.h`.
2. Fill in your product ID (`TUYA_PRODUCT_ID`). Device UUID / AuthKey come from
   the Tuya license flashed to the board, or the OpenSDK defaults.
3. `tuya_config_secrets.h` is gitignored. Never force-add it.

For bring-up the PID of TuyaOpen's official chatbot demo instance can be used
as a temporary default; keep it **only** in `tuya_config_secrets.h` (a PID is
never committed). The device license still comes from the board flash or
`tos.py auth`. Without credentials the firmware still boots; voice shows
"语音离线".

## Cat sprite pipeline

`app/assets/cat/*.png` are 1024x1024 generations shot from a ~45-degree high
three-quarter angle on a white seamless backdrop; `tools/catgen/convert.py`
turns them into `app/src/apps/cat_frames.c/.h`:

1. white-stamp the generator watermark, then flood-fill the near-white
   backdrop to pure white (an opening step stops the fill from eating white
   fur; the soft contact shadow is kept to ground the cat);
2. crop to the cat (saturation bounding box, padded below for the shadow) and
   box-resample every pose with **one global scale** so the cat keeps its size
   across frames;
3. pack into a cell sized for the panel: 208x184 px out of the 320x240 screen
   (leaves ~96 px of walking room between the 22 px title bar and the 18 px
   hint bar, paws on the y=202 floor line);
4. quantise to a 128-colour global palette (index 0 = white, skipped at draw
   time) and byte-RLE it. The six frames total ~150 KiB of flash.

Regenerate after editing the art (writes a host `cat_preview.png` grid):

```sh
python3 tools/catgen/convert.py app/assets/cat \
    app/src/apps/cat_frames.c app/src/apps/cat_frames.h
```

## Layout

```
app/
  src/main.c            boot + splash + UI/input main loop
  src/framework/        launcher, overlay menu, UI helpers, SFX, i18n (zh/en)
  src/apps/             the fourteen mini apps (calendar, clock, games, ...)
  src/storage/          KV-backed stores (events, habits, notes) + clock helpers
  src/voice/            Tuya cloud voice thread + MCP tools
  core/                 ki-board driver layer (LCD, gfx, text, input, KV)
  config/               T5AI_MINIAPPS.config build profile
assets/cat/             source frames for the cat sprite pipeline
tools/catgen/           cat PNG -> RLE sprite sheet converter
```
