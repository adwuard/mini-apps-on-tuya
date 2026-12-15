/**
 * @file mcp_tools.c
 * @brief On-device MCP tools for the Mini Apps (calendar, to-do, habits,
 * notes and opening apps).
 *
 * The cloud agent maps user speech to these tools; each callback mutates the
 * local store, so the board owns the data and the UI refreshes on store_gen().
 */

#include "voice.h"

#if defined(AK_VOICE_CLOUD) && (AK_VOICE_CLOUD == 1)

#include <stdio.h>
#include <string.h>

#include "ai_mcp_server.h"
#include "clockutil.h"
#include "event_store.h"
#include "habit_store.h"
#include "mini_app.h"
#include "note_store.h"
#include "tal_api.h"

static const char *prop_str(const MCP_PROPERTY_LIST_T *p, const char *name)
{
    if (p == NULL) {
        return NULL;
    }
    for (int i = 0; i < p->count; i++) {
        MCP_PROPERTY_T *prop = p->properties[i];
        if (prop != NULL && strcmp(prop->name, name) == 0 && prop->type == MCP_PROPERTY_TYPE_STRING) {
            return prop->default_val.str_val;
        }
    }
    return NULL;
}

static int prop_int(const MCP_PROPERTY_LIST_T *p, const char *name, int def)
{
    if (p == NULL) {
        return def;
    }
    for (int i = 0; i < p->count; i++) {
        MCP_PROPERTY_T *prop = p->properties[i];
        if (prop != NULL && strcmp(prop->name, name) == 0 && prop->type == MCP_PROPERTY_TYPE_INTEGER) {
            return prop->default_val.int_val;
        }
    }
    return def;
}

/** Strict "YYYY-MM-DD". */
static bool parse_date(const char *s, int *y, int *m, int *d)
{
    if (s == NULL || strlen(s) < 10) {
        return false;
    }
    if (sscanf(s, "%4d-%2d-%2d", y, m, d) != 3) {
        return false;
    }
    return clock_date_valid(*y, *m, *d);
}

/** "HH:MM" -> minutes; empty/NULL -> -1 (no time). */
static int parse_time(const char *s)
{
    int h = 0, m = 0;
    if (s == NULL || s[0] == '\0') {
        return -1;
    }
    if (sscanf(s, "%2d:%2d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) {
        return -1;
    }
    return h * 60 + m;
}

static void json_escape(char *out, size_t cap, const char *in)
{
    size_t o = 0;
    if (cap == 0) {
        return;
    }
    for (size_t i = 0; in != NULL && in[i] != '\0' && o + 7 < cap; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '"' || c == '\\') {
            out[o++] = '\\';
            out[o++] = (char)c;
        } else if (c < 0x20) {
            o += (size_t)snprintf(out + o, cap - o, "\\u%04x", c);
        } else {
            out[o++] = (char)c;
        }
    }
    out[o < cap ? o : cap - 1] = '\0';
}

static OPERATE_RET reply_str(MCP_RETURN_VALUE_T *ret, const char *s)
{
    return ai_mcp_return_value_set_str(ret, s);
}

static OPERATE_RET reply_error(MCP_RETURN_VALUE_T *ret, const char *msg)
{
    char buf[128];
    snprintf(buf, sizeof(buf), "{\"ok\":false,\"error\":\"%s\"}", msg);
    return ai_mcp_return_value_set_str(ret, buf);
}

/* ---- calendar ---------------------------------------------------------- */

static OPERATE_RET tool_cal_add(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    int         y, m, d;
    const char *date  = prop_str(p, "date");
    const char *time  = prop_str(p, "time");
    const char *title = prop_str(p, "title");
    if (!parse_date(date, &y, &m, &d)) {
        return reply_error(ret, "date must be YYYY-MM-DD");
    }
    if (title == NULL || title[0] == '\0') {
        return reply_error(ret, "title is required");
    }
    int id = store_cal_add(y, m, d, parse_time(time), title);
    if (id < 0) {
        return reply_error(ret, "calendar is full");
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"ok\":true,\"id\":%d}", id);
    return reply_str(ret, buf);
}

static OPERATE_RET tool_cal_query(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    store_rec_t recs[20];
    int         y0 = 0, m0 = 0, d0 = 0, y1 = 0, m1 = 0, d1 = 0;
    const char *from = prop_str(p, "from");
    const char *to   = prop_str(p, "to");
    if (from != NULL && from[0] != '\0' && !parse_date(from, &y0, &m0, &d0)) {
        return reply_error(ret, "from must be YYYY-MM-DD");
    }
    if (to != NULL && to[0] != '\0' && !parse_date(to, &y1, &m1, &d1)) {
        return reply_error(ret, "to must be YYYY-MM-DD");
    }
    int n = store_cal_list_range(y0, m0, d0, y1, m1, d1, recs, 20);
    static char buf[900];
    size_t      o = 0;
    o += (size_t)snprintf(buf + o, sizeof(buf) - o, "{\"ok\":true,\"count\":%d,\"events\":[", n);
    for (int i = 0; i < n && o + 96 < sizeof(buf); i++) {
        char title[STORE_TITLE_MAX * 2];
        json_escape(title, sizeof(title), recs[i].title);
        char tm[8] = "";
        if (recs[i].flags & STORE_F_HAS_TIME) {
            snprintf(tm, sizeof(tm), "%02u:%02u", recs[i].start / 60U, recs[i].start % 60U);
        }
        o += (size_t)snprintf(buf + o, sizeof(buf) - o,
                              "%s{\"id\":%u,\"date\":\"%04d-%02d-%02d\",\"time\":\"%s\",\"title\":\"%s\"}",
                              i ? "," : "", recs[i].id, recs[i].y, recs[i].m, recs[i].d, tm, title);
    }
    snprintf(buf + o, sizeof(buf) - o, "]}");
    return reply_str(ret, buf);
}

static OPERATE_RET tool_cal_update(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    int         y = 0, m = 0, d = 0;
    const char *date  = prop_str(p, "date");
    const char *time  = prop_str(p, "time");
    const char *title = prop_str(p, "title");
    int         id    = prop_int(p, "id", -1);
    if (date != NULL && date[0] != '\0' && !parse_date(date, &y, &m, &d)) {
        return reply_error(ret, "date must be YYYY-MM-DD");
    }
    bool ok = store_cal_update(id, y, m, d, parse_time(time),
                               (title != NULL && title[0] != '\0') ? title : NULL);
    return reply_str(ret, ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"not found\"}");
}

static OPERATE_RET tool_cal_delete(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    bool ok = store_cal_delete(prop_int(p, "id", -1));
    return reply_str(ret, ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"not found\"}");
}

/* ---- to-do ------------------------------------------------------------- */

static OPERATE_RET tool_todo_add(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    int         y = -1, m = 0, d = 0;
    const char *title = prop_str(p, "title");
    const char *due   = prop_str(p, "due");
    if (title == NULL || title[0] == '\0') {
        return reply_error(ret, "title is required");
    }
    if (due != NULL && due[0] != '\0' && !parse_date(due, &y, &m, &d)) {
        return reply_error(ret, "due must be YYYY-MM-DD");
    }
    int id = store_todo_add(title, y, m, d);
    if (id < 0) {
        return reply_error(ret, "to-do list is full");
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"ok\":true,\"id\":%d}", id);
    return reply_str(ret, buf);
}

static OPERATE_RET tool_todo_query(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    store_rec_t recs[20];
    const char *status = prop_str(p, "status");
    int         filter = STORE_TODO_ALL;
    if (status != NULL && strcmp(status, "open") == 0) {
        filter = STORE_TODO_OPEN;
    } else if (status != NULL && strcmp(status, "done") == 0) {
        filter = STORE_TODO_DONE;
    }
    int n = store_todo_list(filter, recs, 20);
    static char buf[900];
    size_t      o = 0;
    o += (size_t)snprintf(buf + o, sizeof(buf) - o, "{\"ok\":true,\"count\":%d,\"items\":[", n);
    for (int i = 0; i < n && o + 96 < sizeof(buf); i++) {
        char title[STORE_TITLE_MAX * 2];
        json_escape(title, sizeof(title), recs[i].title);
        char due[12] = "";
        if (recs[i].flags & STORE_F_HAS_DAY) {
            snprintf(due, sizeof(due), "%04d-%02d-%02d", recs[i].y, recs[i].m, recs[i].d);
        }
        o += (size_t)snprintf(buf + o, sizeof(buf) - o,
                              "%s{\"id\":%u,\"title\":\"%s\",\"done\":%s,\"due\":\"%s\"}",
                              i ? "," : "", recs[i].id, title,
                              (recs[i].flags & STORE_F_DONE) ? "true" : "false", due);
    }
    snprintf(buf + o, sizeof(buf) - o, "]}");
    return reply_str(ret, buf);
}

static OPERATE_RET tool_todo_complete(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    bool ok = store_todo_set_done(prop_int(p, "id", -1), prop_int(p, "done", 1) != 0);
    return reply_str(ret, ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"not found\"}");
}

static OPERATE_RET tool_todo_delete(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    bool ok = store_todo_delete(prop_int(p, "id", -1));
    return reply_str(ret, ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"not found\"}");
}

/* ---- apps -------------------------------------------------------------- */

static OPERATE_RET tool_app_open(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    const char *name = prop_str(p, "name");
    int         idx  = framework_find_app(name);
    if (idx < 0) {
        return reply_error(ret, "unknown app, use one of the launcher ids");
    }
    framework_request_app(idx);
    char esc[64];
    json_escape(esc, sizeof(esc), name);
    char buf[96];
    snprintf(buf, sizeof(buf), "{\"ok\":true,\"app\":\"%s\"}", esc);
    return reply_str(ret, buf);
}

/* ---- habits ------------------------------------------------------------ */

static int habit_find_param(const MCP_PROPERTY_LIST_T *p)
{
    int         id   = prop_int(p, "id", 0);
    const char *name = prop_str(p, "name");
    if (id > 0) {
        return id;
    }
    if (name == NULL || name[0] == '\0') {
        return -1;
    }
    int n = habit_count();
    for (int i = 0; i < n; i++) {
        habit_rec_t r;
        if (habit_get(i, &r) && strcmp(r.name, name) == 0) {
            return (int)r.id;
        }
    }
    for (int i = 0; i < n; i++) {
        habit_rec_t r;
        if (habit_get(i, &r) && r.name[0] != '\0' && strstr(r.name, name) != NULL) {
            return (int)r.id;
        }
    }
    return -1;
}

static OPERATE_RET tool_habit_add(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    const char *name = prop_str(p, "name");
    if (name == NULL || name[0] == '\0') {
        return reply_error(ret, "name is required");
    }
    int id = habit_add(name);
    if (id < 0) {
        return reply_error(ret, "habit list is full");
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"ok\":true,\"id\":%d}", id);
    return reply_str(ret, buf);
}

static OPERATE_RET tool_habit_list(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)p;
    (void)ud;
    static char buf[900];
    size_t      o = 0;
    int         n = habit_count();
    o += (size_t)snprintf(buf + o, sizeof(buf) - o, "{\"ok\":true,\"count\":%d,\"habits\":[", n);
    for (int i = 0; i < n && o + 160 < sizeof(buf); i++) {
        habit_rec_t r;
        if (!habit_get(i, &r)) {
            continue;
        }
        char name[HABIT_NAME_MAX * 2];
        json_escape(name, sizeof(name), r.name);
        char week[8];
        for (int d = 6; d >= 0; d--) {
            week[6 - d] = (r.mask & (1U << d)) ? '1' : '0';
        }
        week[7] = '\0';
        o += (size_t)snprintf(buf + o, sizeof(buf) - o,
                              "%s{\"id\":%u,\"name\":\"%s\",\"streak\":%d,\"done_today\":%s,"
                              "\"week\":\"%s\"}",
                              i ? "," : "", r.id, name, habit_streak((int)r.id),
                              (r.mask & 0x01U) ? "true" : "false", week);
    }
    snprintf(buf + o, sizeof(buf) - o, "]}");
    return reply_str(ret, buf);
}

static OPERATE_RET tool_habit_mark(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    int  id   = habit_find_param(p);
    bool done = prop_int(p, "done", 1) != 0;
    if (id < 0) {
        return reply_error(ret, "habit not found, call habit_list first");
    }
    bool ok = habit_set_today(id, done);
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"ok\":true,\"done\":%s,\"streak\":%d}", ok ? "true" : "false",
             habit_streak(id));
    return reply_str(ret, buf);
}

static OPERATE_RET tool_habit_delete(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    int id = habit_find_param(p);
    if (id < 0) {
        return reply_error(ret, "habit not found, call habit_list first");
    }
    bool ok = habit_delete(id);
    return reply_str(ret, ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"not found\"}");
}

/* ---- notes ------------------------------------------------------------- */

static OPERATE_RET tool_note_add(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    const char *text = prop_str(p, "text");
    if (text == NULL || text[0] == '\0') {
        return reply_error(ret, "text is required");
    }
    int id = note_add(text);
    if (id < 0) {
        return reply_error(ret, "notes are full");
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"ok\":true,\"id\":%d}", id);
    return reply_str(ret, buf);
}

static OPERATE_RET tool_note_list(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    static note_rec_t recs[NOTE_MAX];
    static char       buf[1400];
    int               limit = prop_int(p, "limit", 10);
    if (limit < 1) {
        limit = 1;
    }
    if (limit > NOTE_MAX) {
        limit = NOTE_MAX;
    }
    int    n = note_list(recs, limit);
    size_t o = 0;
    o += (size_t)snprintf(buf + o, sizeof(buf) - o, "{\"ok\":true,\"count\":%d,\"notes\":[", n);
    for (int i = 0; i < n; i++) {
        char text[NOTE_TEXT_MAX * 2];
        json_escape(text, sizeof(text), recs[i].text);
        size_t need = strlen(text) + 80;
        if (o + need >= sizeof(buf)) {
            break;
        }
        o += (size_t)snprintf(buf + o, sizeof(buf) - o,
                              "%s{\"id\":%u,\"date\":\"%04u-%02u-%02u\",\"time\":\"%02u:%02u\","
                              "\"text\":\"%s\"}",
                              i ? "," : "", recs[i].id, recs[i].y, recs[i].m, recs[i].d, recs[i].hh,
                              recs[i].mi, text);
    }
    snprintf(buf + o, sizeof(buf) - o, "]}");
    return reply_str(ret, buf);
}

static OPERATE_RET tool_note_delete(const MCP_PROPERTY_LIST_T *p, MCP_RETURN_VALUE_T *ret, void *ud)
{
    (void)ud;
    bool ok = note_delete(prop_int(p, "id", -1));
    return reply_str(ret, ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"not found\"}");
}

OPERATE_RET voice_mcp_register(void)
{
    OPERATE_RET rt = OPRT_OK;

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "calendar_add",
        "Add one calendar event to the board. Use when the user asks to add, "
        "schedule or remember an appointment.\n"
        "Parameters: date (YYYY-MM-DD), time (HH:MM, optional empty), title (text).\n"
        "Response JSON: {ok, id}.",
        tool_cal_add, NULL,
        MCP_PROP_STR("date", "Event date, YYYY-MM-DD."),
        MCP_PROP_STR_DEF("time", "Event start time HH:MM, or empty if all-day.", ""),
        MCP_PROP_STR("title", "Short event title.")), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "calendar_query",
        "List calendar events between two dates (inclusive). Use when the user "
        "asks what is scheduled.\n"
        "Parameters: from / to (YYYY-MM-DD, empty = unbounded).\n"
        "Response JSON: {ok, count, events:[{id,date,time,title}]}.",
        tool_cal_query, NULL,
        MCP_PROP_STR_DEF("from", "Range start date YYYY-MM-DD, empty = no lower bound.", ""),
        MCP_PROP_STR_DEF("to", "Range end date YYYY-MM-DD, empty = no upper bound.", "")), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "calendar_update",
        "Modify an existing calendar event by id. Empty fields keep the old value.\n"
        "Parameters: id (int), date, time, title.\n"
        "Response JSON: {ok}.",
        tool_cal_update, NULL,
        MCP_PROP_INT_RANGE("id", "Event id from calendar_query.", 1, 65535),
        MCP_PROP_STR_DEF("date", "New date YYYY-MM-DD, empty = keep.", ""),
        MCP_PROP_STR_DEF("time", "New time HH:MM, empty = keep.", ""),
        MCP_PROP_STR_DEF("title", "New title, empty = keep.", "")), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "calendar_delete",
        "Delete one calendar event by id.\nParameters: id (int).\nResponse JSON: {ok}.",
        tool_cal_delete, NULL,
        MCP_PROP_INT_RANGE("id", "Event id from calendar_query.", 1, 65535)), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "todo_add",
        "Add one to-do item. Use when the user asks to remember a task.\n"
        "Parameters: title (text), due (YYYY-MM-DD, optional empty).\n"
        "Response JSON: {ok, id}.",
        tool_todo_add, NULL,
        MCP_PROP_STR("title", "Task text."),
        MCP_PROP_STR_DEF("due", "Due date YYYY-MM-DD, or empty.", "")), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "todo_query",
        "List to-do items. Use when the user asks what is on the list.\n"
        "Parameters: status = all | open | done.\n"
        "Response JSON: {ok, count, items:[{id,title,done,due}]}.",
        tool_todo_query, NULL,
        MCP_PROP_STR_DEF("status", "all, open or done.", "all")), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "todo_complete",
        "Mark a to-do item done or not done by id.\n"
        "Parameters: id (int), done (1 = done, 0 = not done).\nResponse JSON: {ok}.",
        tool_todo_complete, NULL,
        MCP_PROP_INT_RANGE("id", "To-do id from todo_query.", 1, 65535),
        MCP_PROP_INT_DEF_RANGE("done", "1 = done, 0 = open.", 1, 0, 1)), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "todo_delete",
        "Delete one to-do item by id.\nParameters: id (int).\nResponse JSON: {ok}.",
        tool_todo_delete, NULL,
        MCP_PROP_INT_RANGE("id", "To-do id from todo_query.", 1, 65535)), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "app_open",
        "Open one Mini App on the board's screen. Use when the user asks to "
        "open/show/switch to an app.\n"
        "Parameters: name = launcher id: calendar, todo, 2048, cat, settings, "
        "weather, sounds, focus, snake, tetris, clock, habit, spinner, notes. "
        "Chinese app names also work.\n"
        "Response JSON: {ok, app}.",
        tool_app_open, NULL,
        MCP_PROP_STR("name", "Launcher id or app name, e.g. clock / 时钟.")), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "habit_add",
        "Create one daily habit to check in every day.\n"
        "Parameters: name (short text).\nResponse JSON: {ok, id}.",
        tool_habit_add, NULL,
        MCP_PROP_STR("name", "Habit name, e.g. 喝水.")), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "habit_list",
        "List all daily habits with streak, today's state and the last 7 days "
        "(week = oldest..today, '1' = checked).\n"
        "Response JSON: {ok, count, habits:[{id,name,streak,done_today,week}]}.",
        tool_habit_list, NULL), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "habit_mark",
        "Check a habit in (or undo) for today. Use when the user says they did "
        "it, e.g. 今天喝水了.\n"
        "Parameters: name or id, done (1 = checked, 0 = undo).\n"
        "Response JSON: {ok, done, streak}.",
        tool_habit_mark, NULL,
        MCP_PROP_STR_DEF("name", "Habit name from habit_list, or empty when id is given.", ""),
        MCP_PROP_INT_DEF_RANGE("id", "Habit id from habit_list, 0 = use name.", 0, 0, 65535),
        MCP_PROP_INT_DEF_RANGE("done", "1 = checked today, 0 = undo.", 1, 0, 1)), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "habit_delete",
        "Delete one habit by name or id.\nParameters: name or id.\nResponse JSON: {ok}.",
        tool_habit_delete, NULL,
        MCP_PROP_STR_DEF("name", "Habit name from habit_list, or empty when id is given.", ""),
        MCP_PROP_INT_DEF_RANGE("id", "Habit id from habit_list, 0 = use name.", 0, 0, 65535)), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "note_add",
        "Save one short text note on the board (voice memo). Use when the user "
        "asks to note something down.\n"
        "Parameters: text (the note body).\nResponse JSON: {ok, id}.",
        tool_note_add, NULL,
        MCP_PROP_STR("text", "Note body, keep it short.")), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "note_list",
        "List notes, newest first.\n"
        "Parameters: limit (1..30, default 10).\n"
        "Response JSON: {ok, count, notes:[{id,date,time,text}]}.",
        tool_note_list, NULL,
        MCP_PROP_INT_DEF_RANGE("limit", "How many notes to return.", 10, 1, 30)), err);

    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD(
        "note_delete",
        "Delete one note by id.\nParameters: id (int).\nResponse JSON: {ok}.",
        tool_note_delete, NULL,
        MCP_PROP_INT_RANGE("id", "Note id from note_list.", 1, 65535)), err);

    return OPRT_OK;
err:
    PR_ERR("voice: MCP tool register failed: %d", rt);
    return rt;
}

#endif /* AK_VOICE_CLOUD */
