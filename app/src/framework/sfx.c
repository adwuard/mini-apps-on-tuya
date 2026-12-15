/**
 * @file sfx.c
 * @brief Square-wave PCM tones played through the board audio codec.
 *
 * Best-effort: silently does nothing when the codec is absent or the cloud
 * voice session owns the speaker.
 */

#include "sfx.h"

#include <string.h>

#include "tal_api.h"
#include "tdl_audio_manage.h"
#include "voice.h"

/* Stability build: opening the T5AI codec (even for a beep) starts the AEC/VAD
 * input path, which currently faults CPU1 in the DMA finish ISR. Mute all
 * playback until the audio driver issue is fixed; the UI stays fully alive. */
#ifndef AK_AUDIO_MUTE
#define AK_AUDIO_MUTE 1
#endif

static TDL_AUDIO_HANDLE_T s_handle;
static uint16_t           s_rate = 16000;
static int16_t            s_buf[2400];

static bool ensure(void)
{
#if AK_AUDIO_MUTE
    return false;
#endif
    if (s_handle != NULL) {
        return true;
    }
    if (tdl_audio_find("audio_codec", &s_handle) != OPRT_OK) {
        s_handle = NULL;
        return false;
    }
    TDL_AUDIO_INFO_T info;
    if (tdl_audio_get_info(s_handle, &info) == OPRT_OK && info.sample_rate >= 8000) {
        s_rate = info.sample_rate;
    }
    if (tdl_audio_open(s_handle, NULL) != OPRT_OK) {
        s_handle = NULL;
        return false;
    }
    return true;
}

static void tone(uint16_t freq, uint16_t ms, uint8_t volume)
{
    if (freq == 0 || ms == 0) {
        return;
    }
    if (voice_ptt_active() || !ensure()) {
        return;
    }
    int n = (int)((uint32_t)s_rate * ms / 1000U);
    if (n > (int)(sizeof(s_buf) / sizeof(s_buf[0]))) {
        n = (int)(sizeof(s_buf) / sizeof(s_buf[0]));
    }
    int period = s_rate / freq;
    if (period < 2) {
        period = 2;
    }
    for (int i = 0; i < n; i++) {
        int amp = (int)(6000 * volume / 100);
        amp     = amp * (n - i) / n; /* linear decay */
        s_buf[i] = (int16_t)((i % period) < period / 2 ? amp : -amp);
    }
    uint32_t t0 = tal_system_get_millisecond();
    (void)tdl_audio_play(s_handle, (uint8_t *)s_buf, (uint32_t)n * 2U);
    uint32_t dt = (uint32_t)(tal_system_get_millisecond() - t0);
    if (dt > 100U) {
        PR_WARN("sfx: play blocked %ums (freq %u ms %u)", (unsigned)dt, (unsigned)freq,
                (unsigned)ms);
    }
}

void sfx_move(void)
{
    tone(420, 18, 30);
}

void sfx_merge(void)
{
    tone(760, 30, 50);
}

void sfx_click(void)
{
    tone(1200, 10, 25);
}

void sfx_win(void)
{
    static const uint16_t notes[] = {523, 659, 784, 1046};
    for (int i = 0; i < 4; i++) {
        tone(notes[i], 90, 60);
        tal_system_sleep(20);
    }
}

void sfx_over(void)
{
    static const uint16_t notes[] = {392, 330, 262};
    for (int i = 0; i < 3; i++) {
        tone(notes[i], 140, 55);
        tal_system_sleep(20);
    }
}

void sfx_alarm(void)
{
    tone(988, 70, 70);
    tal_system_sleep(30);
    tone(784, 90, 70);
}

void sfx_tick(uint8_t level)
{
    tone(1400, 12, (uint8_t)(12U + (uint32_t)level * 55U / 100U));
}
