/**
 * @file mini_app.h
 * @brief Mini App interface + framework entry points.
 */

#ifndef MA_MINI_APP_H
#define MA_MINI_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "ak_input_fsm.h"

typedef struct mini_app {
    const char *id;
    const char *name;  /* launcher label + title */
    const char *hint_l; /* footer hints (updated freely by the app) */
    const char *hint_r;

    void (*enter)(void);
    void (*leave)(void);
    void (*tick)(uint32_t now_ms);
    void (*draw)(void);
    void (*key)(int k, ak_input_event_t ev, uint32_t held_ms); /* k = 1..6 */
    void (*encoder)(int32_t detents);
    void (*encoder_click)(void);
    void (*voice_text)(const char *text);
    void (*voice_reply)(const char *text, bool done);
} mini_app_t;

extern const mini_app_t calendar_app;
extern const mini_app_t todo_app;
extern const mini_app_t game2048_app;
extern const mini_app_t cat_app;
extern const mini_app_t settings_app;
extern const mini_app_t weather_app;
extern const mini_app_t sounds_app;
extern const mini_app_t focus_app;
extern const mini_app_t snake_app;
extern const mini_app_t tetris_app;
extern const mini_app_t clock_app;
extern const mini_app_t habit_app;
extern const mini_app_t spinner_app;
extern const mini_app_t notes_app;

void framework_init(void);
void framework_tick(uint32_t now_ms);
void framework_key(const char *id, ak_input_event_t ev, uint32_t held_ms);
void framework_encoder(int32_t detents);

const mini_app_t *framework_current(void);
void framework_enter_app(int index);
void framework_close_to_launcher(void);
void framework_open_overlay(void);

/** Open an app from a non-UI thread (e.g. an MCP tool callback): posts a
 *  request the main loop consumes on its next tick. Out-of-range is ignored. */
void framework_request_app(int index);
/** Match "id", Chinese app name or English translation (case-insensitive);
 *  returns the app index or -1. */
int framework_find_app(const char *name);

/** Temporarily keep K6 long-press for the app (no push-to-talk), e.g. while
 *  the Settings hardware test wants the key for itself. */
void framework_ptt_suppress(bool on);

/* Clock app alarm service: checked globally so alarms ring in any screen. */
void clock_alarm_tick(uint32_t now_ms);
void clock_alarm_dismiss(void);

#endif /* MA_MINI_APP_H */
