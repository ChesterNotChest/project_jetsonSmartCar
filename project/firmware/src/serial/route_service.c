#include "serial/route_service.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "mission/mission_lock.h"
#include "mission/polyline_mission.h"
#include "mission/result_store.h"
#include "mission/route_store.h"
#include "serial/protocol_codec.h"
#include "serial/protocol_port.h"

#define ROUTE_CAR_DEBUG_WEAK_SYSTEM_GET 1
#include "platform/route_car_debug.h"
#undef ROUTE_CAR_DEBUG_WEAK_SYSTEM_GET

#if ROUTE_CAR_DEBUG
#include "serial/uart1_port.h"
#pragma weak uart1_rx_stats
#endif

#define ROUTE_MAX_TOKENS 20U
#define ROUTE_CACHE_ENTRIES 8U
#define ROUTE_DEFERRED_LINES 4U
#define ROUTE_PENDING_STOPS 2U

typedef struct {
    bool used;
    uint32_t request;
    char verb[16];
    uint32_t input_len;
    char input[ROUTE_PORT_LINE_MAX];
    uint32_t response_len;
    char response[PROTOCOL_FRAME_MAX_BYTES + 1U];
    bool execute_ok;
    uint32_t exec_route_id;
    uint32_t exec_run_id;
} route_cache_entry_t;

typedef struct {
    bool used;
    uint32_t request;
    uint64_t session;
    uint32_t token;
    uint32_t run_id;
    uint32_t input_len;
    char input[ROUTE_PORT_LINE_MAX];
} route_pending_stop_t;

typedef struct {
    bool used;
    uint32_t request;
    uint64_t session;
    uint32_t token;
    uint32_t input_len;
    char action[16];
    char input[ROUTE_PORT_LINE_MAX];
} route_pending_persist_t;

typedef struct {
    char line[ROUTE_PORT_LINE_MAX + 1U];
    uint32_t len;
    bool overflow;
    uint32_t last_byte_ms;
    bool have_byte;
} route_rx_parser_t;

typedef struct {
    char line[ROUTE_PORT_LINE_MAX];
    uint32_t len;
    bool is_control;
    uint32_t start_completed;
    uint32_t written;
    uint32_t start_ms;
    bool active;
} route_tx_state_t;

static route_rx_parser_t s_parser;
static route_tx_state_t s_tx;
static route_cache_entry_t s_cache[ROUTE_CACHE_ENTRIES];
static uint32_t s_cache_next;
static route_pending_stop_t s_pending_stops[ROUTE_PENDING_STOPS];
static route_pending_persist_t s_pending_persist;

static char s_deferred[ROUTE_DEFERRED_LINES][ROUTE_PORT_LINE_MAX + 1U];
static uint32_t s_deferred_len[ROUTE_DEFERRED_LINES];
static uint32_t s_deferred_count;

/* Dedicated single-slot STOP response priority path. Normal control frames
 * use tx_control_q + deferred; STOP responses bypass both and are selected
 * first by the TX thread whenever it becomes idle. State transitions use only
 * short mission_lock critical sections; line copies run outside the lock. */
enum {
    ROUTE_PRIORITY_FREE = 0,
    ROUTE_PRIORITY_WRITING,
    ROUTE_PRIORITY_READY,
    ROUTE_PRIORITY_READING,
};
static char s_priority_line[ROUTE_PORT_LINE_MAX + 1U];
static uint32_t s_priority_len;
static uint8_t s_priority_state;

static char s_input_body[ROUTE_PORT_LINE_MAX];
static char s_fields[640];
static char s_payload[300];
static char s_frame[PROTOCOL_FRAME_MAX_BYTES + 1U];

static uint64_t s_session;
static uint32_t s_high_water;
static bool s_telemetry_enabled = true;
static bool s_have_telemetry_time;
static uint32_t s_last_telemetry_ms;
static route_service_stats_t s_stats;
static uint32_t s_last_result_run_id;
static uint32_t s_last_result_version;
static bool s_result_replace_pending;
static uint32_t s_result_replace_run_id;

/* TX-thread private formatting buffers. */
static char s_tx_payload[240];
static char s_tx_frame[PROTOCOL_FRAME_MAX_BYTES + 1U];

typedef struct {
    bool enabled;
    bool health_have_time;
    bool tx_is_debug;
    uint8_t reserved;
    uint32_t last_health_ms;
    uint32_t rx_loops;
    uint32_t tx_loops;
    uint32_t tx_frames;
    uint32_t tx_done;
    uint32_t tx_timeouts;
    uint32_t health_sent;
    uint32_t health_dropped;
} route_protocol_debug_state_t;

static route_protocol_debug_state_t s_protocol_debug;

/* Fixed small protocol debug state budget: <= 48 bytes. */
typedef char route_protocol_debug_state_budget[
    (sizeof(route_protocol_debug_state_t) <= 48U) ? 1 : -1];

/* ------------------------------------------------------------------------- */
/* Small helpers                                                              */
/* ------------------------------------------------------------------------- */

static uint64_t get_active_session(void)
{
    uint32_t key = mission_lock();
    uint64_t session = s_session;
    mission_unlock(key);
    return session;
}

static void set_active_session(uint64_t session)
{
    uint32_t key = mission_lock();
    s_session = session;
    mission_unlock(key);
}

static bool parse_hex4(const char *text, uint16_t *value)
{
    uint32_t v = 0U;
    uint32_t i;

    for (i = 0U; i < 4U; ++i) {
        char c = text[i];
        uint32_t d;
        if (c >= '0' && c <= '9') {
            d = (uint32_t)(c - '0');
        } else if (c >= 'A' && c <= 'F') {
            d = (uint32_t)(c - 'A') + 10U;
        } else if (c >= 'a' && c <= 'f') {
            d = (uint32_t)(c - 'a') + 10U;
        } else {
            return false;
        }
        v = (v << 4) | d;
    }
    *value = (uint16_t)v;
    return true;
}

static bool field_at(const char *line, uint32_t len, uint32_t index,
                     const char **start, uint32_t *field_len)
{
    uint32_t i = 0U;
    uint32_t pos;
    uint32_t begin;

    if (len == 0U || line[0] != '@') {
        return false;
    }
    pos = 1U;
    while (pos < len) {
        if (i == index) {
            begin = pos;
            while (pos < len && line[pos] != '|' && line[pos] != '\n' &&
                   line[pos] != '\r') {
                ++pos;
            }
            *start = line + begin;
            *field_len = pos - begin;
            return true;
        }
        while (pos < len && line[pos] != '|') {
            ++pos;
        }
        if (pos >= len) {
            return false;
        }
        ++pos;
        ++i;
    }
    return false;
}

static bool parse_field_u32(const char *start, uint32_t len, uint32_t *out)
{
    char buf[12];
    if (len == 0U || len >= sizeof(buf)) {
        return false;
    }
    memcpy(buf, start, len);
    buf[len] = '\0';
    return protocol_parse_u32(buf, out);
}

static protocol_error_t parse_error_code(const char *code)
{
    static const struct {
        const char *name;
        protocol_error_t err;
    } table[] = {
        {"BAD_FRAME", PROTO_ERR_BAD_FRAME},
        {"BAD_CRC", PROTO_ERR_BAD_CRC},
        {"OVERFLOW", PROTO_ERR_OVERFLOW},
        {"RANGE", PROTO_ERR_RANGE},
        {"BAD_VERSION", PROTO_ERR_BAD_VERSION},
        {"SESSION_BUSY", PROTO_ERR_SESSION_BUSY},
        {"BAD_SESSION", PROTO_ERR_BAD_SESSION},
        {"REQUEST_CONFLICT", PROTO_ERR_REQUEST_CONFLICT},
        {"STALE_REQUEST", PROTO_ERR_STALE_REQUEST},
        {"STALE_ROUTE", PROTO_ERR_STALE_ROUTE},
        {"STALE_RUN", PROTO_ERR_STALE_RUN},
        {"BUSY", PROTO_ERR_BUSY},
        {"NO_ROUTE", PROTO_ERR_NO_ROUTE},
        {"INCOMPLETE", PROTO_ERR_INCOMPLETE},
        {"ROUTE_CRC", PROTO_ERR_ROUTE_CRC},
        {"NOT_CALIBRATED", PROTO_ERR_NOT_CALIBRATED},
        {"NO_RESULT", PROTO_ERR_NO_RESULT},
        {"BAD_RUN", PROTO_ERR_BAD_RUN},
        {"RESULT_CHANGED", PROTO_ERR_RESULT_CHANGED},
        {"INVALID_HEADING", PROTO_ERR_INVALID_HEADING},
        {"BAD_ACTION", PROTO_ERR_BAD_ACTION},
        {"FAULT", PROTO_ERR_FAULT},
        {"NO_SAVED", PROTO_ERR_NO_SAVED},
        {"FLASH_IO", PROTO_ERR_FLASH_IO},
        {"PERSIST_EMPTY", PROTO_ERR_NO_SAVED},
        {"PERSIST_IO", PROTO_ERR_FLASH_IO},
    };
    size_t i;

    if (code == NULL) {
        return PROTO_ERR_BAD_FRAME;
    }
    for (i = 0U; i < sizeof(table) / sizeof(table[0]); ++i) {
        if (strcmp(code, table[i].name) == 0) {
            return table[i].err;
        }
    }
    return PROTO_ERR_BAD_FRAME;
}

static void enqueue_control_line(const char *line, uint32_t len);
static bool priority_put_line(const char *line, uint32_t len);

static size_t format_reply(char *out, size_t cap, uint64_t session,
                           uint32_t request, bool ok, const char *verb,
                           const char *fields, protocol_error_t error)
{
    int written;

    if (ok) {
        if (fields != NULL && fields[0] != '\0') {
            (void)snprintf(s_payload, sizeof(s_payload), "OK|%s|%s", verb,
                           fields);
        } else {
            (void)snprintf(s_payload, sizeof(s_payload), "OK|%s", verb);
        }
    } else {
        (void)snprintf(s_payload, sizeof(s_payload), "ERR|%s|%s", verb,
                       protocol_error_name(error));
    }
    written = (int)protocol_encode_frame(out, cap, session, request, s_payload);
    if (written <= 0) {
        if (!ok) {
            return 0U;
        }
        (void)snprintf(s_payload, sizeof(s_payload), "ERR|%s|BAD_FRAME", verb);
        written = (int)protocol_encode_frame(out, cap, session, request,
                                             s_payload);
        if (written <= 0) {
            return 0U;
        }
    }
    return (size_t)written;
}

static uint64_t error_response_session(uint64_t parsed_session)
{
    /* Error responses echo the request's session token so clients can match
     * SESSION_BUSY/BAD_SESSION responses even when the request token differs
     * from the active session. */
    return parsed_session;
}

static void send_error(uint64_t session, uint32_t request, const char *verb,
                       protocol_error_t error)
{
    size_t len = format_reply(s_frame, sizeof(s_frame), session, request,
                              false, verb, NULL, error);
    if (len > 0U) {
        enqueue_control_line(s_frame, (uint32_t)len);
    }
}

#if !ROUTE_CAR_DEBUG
static void send_debug_disabled(uint64_t session, uint32_t request)
{
    int written;

    (void)snprintf(s_payload, sizeof(s_payload), "ERR|DEBUG|DEBUG_DISABLED");
    written = (int)protocol_encode_frame(s_frame, sizeof(s_frame), session,
                                         request, s_payload);
    if (written > 0) {
        enqueue_control_line(s_frame, (uint32_t)written);
    }
}
#endif

static void cache_insert(const char *verb, uint32_t request,
                         uint32_t input_len, const char *frame,
                         uint32_t frame_len, bool execute_ok,
                         uint32_t exec_route_id, uint32_t exec_run_id)
{
    route_cache_entry_t *entry = &s_cache[s_cache_next];

    memset(entry, 0, sizeof(*entry));
    entry->used = true;
    entry->request = request;
    (void)snprintf(entry->verb, sizeof(entry->verb), "%s", verb);
    entry->input_len = input_len;
    if (input_len > 0U && input_len < sizeof(entry->input)) {
        memcpy(entry->input, s_input_body, input_len);
        entry->input[input_len] = '\0';
    }
    entry->response_len = frame_len;
    memcpy(entry->response, frame, frame_len);
    entry->response[frame_len] = '\0';
    entry->execute_ok = execute_ok;
    entry->exec_route_id = exec_route_id;
    entry->exec_run_id = exec_run_id;
    s_cache_next = (s_cache_next + 1U) % ROUTE_CACHE_ENTRIES;
}

static void send_ok(uint64_t session, uint32_t request, const char *verb,
                    const char *fields, bool cache, uint32_t input_len,
                    bool execute_ok, uint32_t exec_route_id,
                    uint32_t exec_run_id)
{
    size_t len = format_reply(s_frame, sizeof(s_frame), session, request, true,
                              verb, fields, PROTO_OK);

    if (len == 0U) {
        send_error(session, request, verb, PROTO_ERR_BAD_FRAME);
        return;
    }
    if (cache) {
        cache_insert(verb, request, input_len, s_frame, (uint32_t)len,
                     execute_ok, exec_route_id, exec_run_id);
    }
    enqueue_control_line(s_frame, (uint32_t)len);
}

static void send_error_cached(uint64_t session, uint32_t request,
                              const char *verb, protocol_error_t error,
                              uint32_t input_len)
{
    size_t len = format_reply(s_frame, sizeof(s_frame), session, request, false,
                              verb, NULL, error);

    if (len == 0U) {
        return;
    }
    cache_insert(verb, request, input_len, s_frame, (uint32_t)len, false, 0U,
                 0U);
    enqueue_control_line(s_frame, (uint32_t)len);
}

/* Returns false when the single priority slot is busy; the caller keeps its
 * pending STOP slot and retries on a later poll. */
static bool send_stop_ok_priority(uint64_t session, uint32_t request,
                                  const char *fields, uint32_t input_len)
{
    size_t len = format_reply(s_frame, sizeof(s_frame), session, request, true,
                              "STOP", fields, PROTO_OK);

    if (len == 0U) {
        send_error(session, request, "STOP", PROTO_ERR_BAD_FRAME);
        return true;
    }
    if (!priority_put_line(s_frame, (uint32_t)len)) {
        return false;
    }
    cache_insert("STOP", request, input_len, s_frame, (uint32_t)len, false, 0U,
                 0U);
    return true;
}

/* ------------------------------------------------------------------------- */
/* Deferred control lines (bounded ring, RX thread owner)                     */
/* ------------------------------------------------------------------------- */

static void deferred_push(const char *line, uint32_t len)
{
    uint32_t i;

    if (len == 0U || len > ROUTE_PORT_LINE_MAX) {
        return;
    }
    if (s_deferred_count >= ROUTE_DEFERRED_LINES) {
        ++s_stats.tx_control_dropped;
        for (i = 1U; i < ROUTE_DEFERRED_LINES; ++i) {
            memcpy(s_deferred[i - 1U], s_deferred[i], sizeof(s_deferred[0]));
            s_deferred_len[i - 1U] = s_deferred_len[i];
        }
        s_deferred_count = ROUTE_DEFERRED_LINES - 1U;
    }
    memcpy(s_deferred[s_deferred_count], line, len);
    s_deferred[s_deferred_count][len] = '\0';
    s_deferred_len[s_deferred_count] = len;
    s_deferred_count++;
}

static void enqueue_control_line(const char *line, uint32_t len)
{
    if (line == NULL || len == 0U || len > ROUTE_PORT_LINE_MAX) {
        return;
    }
    if (s_deferred_count > 0U) {
        deferred_push(line, len);
        return;
    }
    if (!route_port_tx_control_put((const uint8_t *)line, len)) {
        ++s_stats.tx_control_dropped;
        deferred_push(line, len);
    }
}

static bool priority_put_line(const char *line, uint32_t len)
{
    uint32_t key;

    if (line == NULL || len == 0U || len > ROUTE_PORT_LINE_MAX) {
        return false;
    }
    key = mission_lock();
    if (s_priority_state != (uint8_t)ROUTE_PRIORITY_FREE) {
        mission_unlock(key);
        return false;
    }
    s_priority_state = (uint8_t)ROUTE_PRIORITY_WRITING;
    mission_unlock(key);
    memcpy(s_priority_line, line, len);
    s_priority_line[len] = '\0';
    s_priority_len = len;
    key = mission_lock();
    s_priority_state = (uint8_t)ROUTE_PRIORITY_READY;
    mission_unlock(key);
    return true;
}

static bool priority_take_line(uint8_t line[ROUTE_PORT_LINE_MAX],
                               uint32_t *len)
{
    uint32_t key;

    if (line == NULL || len == NULL) {
        return false;
    }
    key = mission_lock();
    if (s_priority_state != (uint8_t)ROUTE_PRIORITY_READY) {
        mission_unlock(key);
        return false;
    }
    s_priority_state = (uint8_t)ROUTE_PRIORITY_READING;
    *len = s_priority_len;
    mission_unlock(key);
    memcpy(line, s_priority_line, *len);
    key = mission_lock();
    s_priority_state = (uint8_t)ROUTE_PRIORITY_FREE;
    mission_unlock(key);
    return true;
}

static void flush_deferred_control(void)
{
    while (s_deferred_count > 0U) {
        if (!route_port_tx_control_put((const uint8_t *)s_deferred[0],
                                       s_deferred_len[0])) {
            break;
        }
        if (s_deferred_count > 1U) {
            memmove(s_deferred[0], s_deferred[1],
                    (size_t)(s_deferred_count - 1U) * sizeof(s_deferred[0]));
            memmove(s_deferred_len, s_deferred_len + 1,
                    (size_t)(s_deferred_count - 1U) * sizeof(s_deferred_len[0]));
        }
        s_deferred_count--;
    }
}

/* ------------------------------------------------------------------------- */
/* Cache helpers                                                              */
/* ------------------------------------------------------------------------- */

static route_cache_entry_t *cache_find(uint32_t request)
{
    uint32_t i;

    for (i = 0U; i < ROUTE_CACHE_ENTRIES; ++i) {
        if (s_cache[i].used && s_cache[i].request == request) {
            return &s_cache[i];
        }
    }
    return NULL;
}

static bool input_matches(const route_cache_entry_t *entry, uint32_t len)
{
    return entry->input_len == len &&
           (len == 0U || memcmp(entry->input, s_input_body, len) == 0);
}

/* ------------------------------------------------------------------------- */
/* Store / mission mapping                                                    */
/* ------------------------------------------------------------------------- */

static protocol_error_t map_route_result(route_store_result_t result)
{
    switch (result) {
    case ROUTE_STORE_OK:
        return PROTO_OK;
    case ROUTE_STORE_ERR_STALE_ROUTE:
        return PROTO_ERR_STALE_ROUTE;
    case ROUTE_STORE_ERR_RANGE:
    case ROUTE_STORE_ERR_CONFLICT:
        return PROTO_ERR_RANGE;
    case ROUTE_STORE_ERR_INCOMPLETE:
        return PROTO_ERR_INCOMPLETE;
    case ROUTE_STORE_ERR_ROUTE_CRC:
        return PROTO_ERR_ROUTE_CRC;
    default:
        return PROTO_ERR_BAD_FRAME;
    }
}

static protocol_error_t map_mission_execute(mission_execute_result_t result)
{
    switch (result) {
    case MISSION_EXEC_OK:
        return PROTO_OK;
    case MISSION_EXEC_BUSY:
        return PROTO_ERR_BUSY;
    case MISSION_EXEC_FAULT:
        return PROTO_ERR_FAULT;
    case MISSION_EXEC_NOT_CALIBRATED:
        return PROTO_ERR_NOT_CALIBRATED;
    case MISSION_EXEC_NO_ROUTE:
        return PROTO_ERR_NO_ROUTE;
    case MISSION_EXEC_STALE_ROUTE:
        return PROTO_ERR_STALE_ROUTE;
    case MISSION_EXEC_STALE_RUN:
        return PROTO_ERR_STALE_RUN;
    case MISSION_EXEC_BAD_RUN:
        return PROTO_ERR_BAD_RUN;
    default:
        return PROTO_ERR_BAD_FRAME;
    }
}

static bool route_transaction_busy(void)
{
    return mission_task_active() || mission_hal_calibration_test_active();
}

/* ------------------------------------------------------------------------- */
/* Command handlers                                                           */
/* ------------------------------------------------------------------------- */

static protocol_error_t handle_begin(char **args, uint32_t argc,
                                     uint32_t now_ms)
{
    uint32_t route_id;
    uint16_t count;
    uint16_t speed;
    uint32_t turn_rate;
    uint8_t policy;
    route_store_result_t rr;

    if (argc != 5U) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (!protocol_parse_u32(args[0], &route_id) ||
        !protocol_parse_u16(args[1], &count) ||
        !protocol_parse_u16(args[2], &speed) ||
        !protocol_parse_u32(args[3], &turn_rate)) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (strcmp(args[4], "CONTINUE") == 0) {
        policy = (uint8_t)ROUTE_POLICY_CONTINUE;
    } else if (strcmp(args[4], "STOP") == 0) {
        policy = (uint8_t)ROUTE_POLICY_STOP;
    } else {
        return PROTO_ERR_RANGE;
    }
    if (route_transaction_busy()) {
        return PROTO_ERR_BUSY;
    }
    route_store_tick(now_ms);
    rr = route_store_begin(route_id, count, speed, turn_rate, policy, now_ms);
    if (rr != ROUTE_STORE_OK) {
        return map_route_result(rr);
    }
    (void)snprintf(s_fields, sizeof(s_fields), "%lu|%u",
                   (unsigned long)route_id, (unsigned)count);
    return PROTO_OK;
}

static protocol_error_t handle_point(char **args, uint32_t argc,
                                     uint32_t now_ms)
{
    uint32_t route_id;
    uint32_t index;
    int32_t x_mm;
    int32_t y_mm;
    uint32_t sample;
    uint16_t dwell;
    route_store_result_t rr;

    if (argc != 6U) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (!protocol_parse_u32(args[0], &route_id) ||
        !protocol_parse_u32(args[1], &index) ||
        !protocol_parse_i32(args[2], &x_mm) ||
        !protocol_parse_i32(args[3], &y_mm) ||
        !protocol_parse_u32(args[4], &sample) ||
        !protocol_parse_u16(args[5], &dwell)) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (sample > 1U) {
        return PROTO_ERR_RANGE;
    }
    if (route_transaction_busy()) {
        return PROTO_ERR_BUSY;
    }
    route_store_tick(now_ms);
    rr = route_store_point(route_id, index, x_mm, y_mm, (uint8_t)sample, dwell,
                           now_ms);
    if (rr != ROUTE_STORE_OK) {
        return map_route_result(rr);
    }
    (void)snprintf(s_fields, sizeof(s_fields), "%lu|%lu",
                   (unsigned long)route_id, (unsigned long)index);
    return PROTO_OK;
}

static protocol_error_t handle_commit(char **args, uint32_t argc,
                                      uint32_t now_ms)
{
    uint32_t route_id;
    uint32_t route_crc;
    route_store_result_t rr;
    route_data_t active;

    if (argc != 2U) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (!protocol_parse_u32(args[0], &route_id) ||
        !protocol_parse_u32(args[1], &route_crc)) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (route_id == 0U || route_crc > 0xFFFFU) {
        return PROTO_ERR_RANGE;
    }
    if (route_transaction_busy()) {
        return PROTO_ERR_BUSY;
    }
    route_store_tick(now_ms);
    rr = route_store_validate_commit(route_id, route_crc, now_ms);
    if (rr != ROUTE_STORE_OK) {
        return map_route_result(rr);
    }
    if (!mission_command_space_available()) {
        return PROTO_ERR_BUSY;
    }
    rr = route_store_commit(route_id, route_crc, now_ms);
    if (rr != ROUTE_STORE_OK) {
        return map_route_result(rr);
    }
    (void)mission_on_route_committed(route_id, route_crc);
    if (result_store_has_result()) {
        s_result_replace_pending = true;
        s_result_replace_run_id = result_store_current_run_id();
    }
    if (!route_store_get_active(&active)) {
        return PROTO_ERR_NO_ROUTE;
    }
    (void)snprintf(s_fields, sizeof(s_fields), "%lu|%u|%lu",
                   (unsigned long)route_id, (unsigned)active.count,
                   (unsigned long)route_crc);
    return PROTO_OK;
}

static void build_execute_fields(const mission_execute_info_t *info)
{
    (void)snprintf(s_fields, sizeof(s_fields), "%lu|%lu|%s|%lu",
                   (unsigned long)info->route_id,
                   (unsigned long)info->run_id,
                   mission_state_name(info->state),
                   (unsigned long)info->countdown_ms);
}

static protocol_error_t handle_execute(char **args, uint32_t argc,
                                       uint32_t now_ms,
                                       mission_execute_info_t *info_out)
{
    uint32_t route_id;
    uint32_t run_id;
    mission_execute_result_t mr;

    if (argc != 2U) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (!protocol_parse_u32(args[0], &route_id) ||
        !protocol_parse_u32(args[1], &run_id)) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (route_id == 0U) {
        return PROTO_ERR_RANGE;
    }
    if (run_id == 0U) {
        return PROTO_ERR_BAD_RUN;
    }
    memset(info_out, 0, sizeof(*info_out));
    mr = mission_accept_execute(route_id, run_id, now_ms, info_out);
    if (mr != MISSION_EXEC_OK) {
        return map_mission_execute(mr);
    }
    build_execute_fields(info_out);
    return PROTO_OK;
}

static protocol_error_t handle_stop(char **args, uint32_t argc,
                                    uint32_t *token_out, uint32_t *run_out)
{
    uint32_t run_id;
    uint32_t token = 0U;
    mission_stop_result_t sr;

    if (argc != 1U) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (!protocol_parse_u32(args[0], &run_id)) {
        return PROTO_ERR_BAD_FRAME;
    }
    sr = mission_request_stop(run_id, &token);
    if (sr == MISSION_STOP_STALE_RUN) {
        return PROTO_ERR_STALE_RUN;
    }
    if (sr != MISSION_STOP_OK) {
        return PROTO_ERR_BAD_RUN;
    }
    *token_out = token;
    *run_out = run_id;
    return PROTO_OK;
}

static const char *normalize_cal_error(const char *action, const char *code,
                                       const mission_calibration_info_t *cal)
{
    if (code == NULL) {
        return "BAD_FRAME";
    }
    if (strcmp(action, "SAVE") == 0) {
        if (strcmp(code, "NOT_CALIBRATED") == 0) {
            return cal->fault != MISSION_FAULT_NONE ? "FAULT" : "INCOMPLETE";
        }
        if (strcmp(code, "PERSIST_IO") == 0) {
            return "FLASH_IO";
        }
    } else if (strcmp(action, "LOAD") == 0) {
        if (strcmp(code, "PERSIST_EMPTY") == 0) {
            return "NO_SAVED";
        }
        if (strcmp(code, "PERSIST_IO") == 0) {
            return "FLASH_IO";
        }
    }
    return code;
}

static protocol_error_t handle_calibrate(char **args, uint32_t argc,
                                         uint32_t now_ms, uint64_t session,
                                         uint32_t request, uint32_t input_len,
                                         bool *deferred)
{
    const char *action;
    const char *const *action_args;
    uint32_t action_argc;
    route_port_calibration_result_t cal_res;
    mission_calibration_info_t cal;
    mission_state_t task_state;
    bool allowed_while_active;
    int rc;

    (void)now_ms;
    if (deferred != NULL) {
        *deferred = false;
    }
    if (argc < 1U) {
        return PROTO_ERR_BAD_FRAME;
    }
    action = args[0];
    action_args = (argc > 1U) ? (const char *const *)(const void *)(args + 1U)
                              : NULL;
    action_argc = argc - 1U;

    if (strcmp(action, "DIAG") == 0 && argc != 1U) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (s_pending_persist.used &&
        !(strcmp(action, "GET") == 0 || strcmp(action, "DIAG") == 0 ||
          strcmp(action, "STOP") == 0)) {
        return PROTO_ERR_BUSY;
    }

    allowed_while_active = (strcmp(action, "GET") == 0 ||
                            strcmp(action, "DIAG") == 0 ||
                            strcmp(action, "STOP") == 0);
    if (!allowed_while_active && mission_task_active()) {
        return PROTO_ERR_BUSY;
    }
    task_state = mission_get_state();
    if (strcmp(action, "SAVE") == 0 || strcmp(action, "LOAD") == 0) {
        if (task_state == MISSION_STATE_FAULT) {
            return PROTO_ERR_FAULT;
        }
        if (task_state != MISSION_STATE_IDLE &&
            task_state != MISSION_STATE_READY) {
            return PROTO_ERR_BUSY;
        }
        if (mission_hal_calibration_test_active()) {
            return PROTO_ERR_BUSY;
        }
    }
    if (strcmp(action, "DEFAULTS") == 0 &&
        mission_hal_calibration_test_active()) {
        return PROTO_ERR_BUSY;
    }

    if (strcmp(action, "SAVE") == 0 || strcmp(action, "LOAD") == 0 ||
        strcmp(action, "DEFAULTS") == 0) {
        uint8_t persist_action;
        uint32_t token = 0U;

        if (argc != 1U) {
            return PROTO_ERR_BAD_FRAME;
        }
        if (strcmp(action, "SAVE") == 0) {
            persist_action = MISSION_PERSIST_ACTION_SAVE;
        } else if (strcmp(action, "LOAD") == 0) {
            persist_action = MISSION_PERSIST_ACTION_LOAD;
        } else {
            persist_action = MISSION_PERSIST_ACTION_DEFAULTS;
        }
        if (!mission_post_persist(persist_action, &token)) {
            return PROTO_ERR_BUSY;
        }
        memset(&s_pending_persist, 0, sizeof(s_pending_persist));
        s_pending_persist.used = true;
        s_pending_persist.request = request;
        s_pending_persist.session = session;
        s_pending_persist.token = token;
        s_pending_persist.input_len = input_len;
        (void)snprintf(s_pending_persist.action,
                       sizeof(s_pending_persist.action), "%s", action);
        if (input_len > 0U && input_len < sizeof(s_pending_persist.input)) {
            memcpy(s_pending_persist.input, s_input_body, input_len);
            s_pending_persist.input[input_len] = '\0';
        }
        if (deferred != NULL) {
            *deferred = true;
        }
        return PROTO_OK;
    }

    memset(&cal, 0, sizeof(cal));
    mission_hal_get_calibration(&cal);
    memset(&cal_res, 0, sizeof(cal_res));
    rc = route_port_calibration_dispatch(action, action_args, action_argc,
                                         &cal_res);
    if (rc == 0 && cal_res.ok) {
        const char *name = cal_res.action_name[0] != '\0'
                               ? cal_res.action_name
                               : action;
        if (cal_res.payload[0] != '\0') {
            (void)snprintf(s_fields, sizeof(s_fields), "%s|%s", name,
                           cal_res.payload);
        } else {
            (void)snprintf(s_fields, sizeof(s_fields), "%s", name);
        }
        if (strcmp(action, "CLEAR_FAULT") == 0) {
            mission_on_calibration_fault_cleared();
        } else if (strcmp(action, "CHECK") == 0) {
            mission_hal_get_calibration(&cal);
            mission_on_calibration_checked(cal.calibrated);
        }
        return PROTO_OK;
    }
    {
        const char *code = normalize_cal_error(action, cal_res.error_code,
                                               &cal);
        return parse_error_code(code);
    }
}

static bool emit_result_fields(uint64_t session, uint32_t request,
                               const char *fields)
{
    size_t len = format_reply(s_frame, sizeof(s_frame), session, request, true,
                              "RESULT", fields, PROTO_OK);
    if (len == 0U) {
        return false;
    }
    enqueue_control_line(s_frame, (uint32_t)len);
    return true;
}

static protocol_error_t handle_result(char **args, uint32_t argc,
                                      uint32_t now_ms, uint64_t session,
                                      uint32_t request)
{
    static trace_record_t trace_page[MISSION_RESULT_PAGE_MAX];
    static sample_record_t sample_page[MISSION_RESULT_PAGE_MAX];
    uint32_t run_id;
    uint32_t offset;
    uint32_t limit;
    const char *kind;
    uint32_t kind_enum;
    uint32_t current_run;
    uint32_t replaced_run;
    uint32_t version_before;
    bool has_result;
    mission_status_t status;
    uint32_t total = 0U;
    uint32_t count = 0U;
    uint32_t i;

    if (argc != 4U) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (!protocol_parse_u32(args[0], &run_id) ||
        !protocol_parse_u32(args[2], &offset) ||
        !protocol_parse_u32(args[3], &limit)) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (run_id == 0U) {
        return PROTO_ERR_BAD_RUN;
    }
    if (limit < 1U || limit > MISSION_RESULT_PAGE_MAX) {
        return PROTO_ERR_RANGE;
    }
    kind = args[1];
    if (strcmp(kind, "SUMMARY") == 0) {
        kind_enum = 0U;
    } else if (strcmp(kind, "SAMPLES") == 0) {
        kind_enum = 1U;
    } else if (strcmp(kind, "TRACE") == 0) {
        kind_enum = 2U;
    } else {
        return PROTO_ERR_RANGE;
    }
    if (mission_task_active()) {
        return PROTO_ERR_BUSY;
    }
    mission_get_status(now_ms, &status);
    has_result = result_store_has_result();
    current_run = result_store_current_run_id();
    replaced_run = result_store_replaced_run_id();
    if (s_result_replace_pending) {
        if (!has_result || current_run != s_result_replace_run_id) {
            s_result_replace_pending = false;
        } else if (run_id == s_result_replace_run_id) {
            return PROTO_ERR_RESULT_CHANGED;
        }
    }
    version_before = result_store_version();
    if (has_result && current_run != run_id) {
        if (run_id == replaced_run || run_id < current_run ||
            (s_last_result_run_id == run_id &&
             s_last_result_version != version_before)) {
            return PROTO_ERR_RESULT_CHANGED;
        }
        if (run_id > current_run) {
            return PROTO_ERR_BAD_RUN;
        }
        return PROTO_ERR_NO_RESULT;
    }
    if (!has_result) {
        if (run_id == replaced_run ||
            (s_last_result_run_id == run_id &&
             s_last_result_version != version_before)) {
            return PROTO_ERR_RESULT_CHANGED;
        }
        if (status.run_id != 0U && run_id > status.run_id) {
            return PROTO_ERR_BAD_RUN;
        }
        return PROTO_ERR_NO_RESULT;
    }
    if (s_last_result_run_id == run_id &&
        s_last_result_version != version_before) {
        return PROTO_ERR_RESULT_CHANGED;
    }

    if (kind_enum == 0U) {
        result_summary_t summary;

        total = 1U;
        if (offset > total) {
            return PROTO_ERR_RANGE;
        }
        if (offset == 0U) {
            if (!result_store_get_summary(&summary)) {
                return PROTO_ERR_NO_RESULT;
            }
            if (result_store_version() != version_before ||
                result_store_current_run_id() != run_id ||
                !result_store_has_result()) {
                return PROTO_ERR_RESULT_CHANGED;
            }
            (void)snprintf(
                s_fields, sizeof(s_fields),
                "%lu|SUMMARY|ITEM|0|%s|%s|%u|%u|%u|%u|%lu|%lu|%lu|%lu|%lu",
                (unsigned long)run_id, mission_state_name(summary.state),
                mission_fault_name(summary.fault),
                (unsigned)summary.reached_count,
                (unsigned)summary.sample_count,
                (unsigned)summary.trace_count,
                (unsigned)summary.records_truncated,
                (unsigned long)summary.trace_interval_ms,
                (unsigned long)summary.rx_overflow,
                (unsigned long)summary.tx_dropped,
                (unsigned long)summary.max_control_interval_us,
                (unsigned long)summary.calibration_version);
            if (!emit_result_fields(session, request, s_fields)) {
                return PROTO_ERR_BAD_FRAME;
            }
        }
        (void)snprintf(s_fields, sizeof(s_fields), "%lu|SUMMARY|END|1|1",
                       (unsigned long)run_id);
        if (!emit_result_fields(session, request, s_fields)) {
            return PROTO_ERR_BAD_FRAME;
        }
        s_last_result_run_id = run_id;
        s_last_result_version = version_before;
        return PROTO_OK;
    }

    if (kind_enum == 2U) {
        if (!result_store_read_trace_page(offset, limit, trace_page, &count,
                                          &total)) {
            return PROTO_ERR_RANGE;
        }
    } else {
        if (!result_store_read_sample_page(offset, limit, sample_page, &count,
                                           &total)) {
            return PROTO_ERR_RANGE;
        }
    }
    if (result_store_version() != version_before ||
        result_store_current_run_id() != run_id ||
        !result_store_has_result()) {
        return PROTO_ERR_RESULT_CHANGED;
    }
    if (kind_enum == 2U) {
        for (i = 0U; i < count; ++i) {
            const trace_record_t *r = &trace_page[i];
            (void)snprintf(s_fields, sizeof(s_fields),
                           "%lu|TRACE|ITEM|%lu|%lu|%ld|%ld|%ld",
                           (unsigned long)run_id,
                           (unsigned long)(offset + i),
                           (unsigned long)r->timestamp_ms, (long)r->x_mm,
                           (long)r->y_mm, (long)r->heading_mdeg);
            if (!emit_result_fields(session, request, s_fields)) {
                return PROTO_ERR_BAD_FRAME;
            }
        }
    } else {
        for (i = 0U; i < count; ++i) {
            const sample_record_t *r = &sample_page[i];
            (void)snprintf(
                s_fields, sizeof(s_fields),
                "%lu|SAMPLES|ITEM|%lu|%u|%lu|%ld|%ld|%ld|%d|%d|%s|%d|%ld|%s",
                (unsigned long)run_id, (unsigned long)(offset + i),
                (unsigned)r->point_index, (unsigned long)r->timestamp_ms,
                (long)r->x_mm, (long)r->y_mm, (long)r->heading_mdeg,
                (int)r->gas_adc, (int)r->gas_permille,
                sample_quality_name((sample_quality_t)r->gas_quality),
                (int)r->pm_adc, (long)r->pm_course_milli,
                sample_quality_name((sample_quality_t)r->pm_quality));
            if (!emit_result_fields(session, request, s_fields)) {
                return PROTO_ERR_BAD_FRAME;
            }
        }
    }
    (void)snprintf(s_fields, sizeof(s_fields), "%lu|%s|END|%lu|%lu",
                   (unsigned long)run_id, kind,
                   (unsigned long)(offset + count), (unsigned long)total);
    if (!emit_result_fields(session, request, s_fields)) {
        return PROTO_ERR_BAD_FRAME;
    }
    s_last_result_run_id = run_id;
    s_last_result_version = version_before;
    return PROTO_OK;
}

/* ------------------------------------------------------------------------- */
/* Bounded runtime debug queries and health helpers                           */
/* ------------------------------------------------------------------------- */

#if ROUTE_CAR_DEBUG
static bool debug_runtime_enabled(void)
{
    uint32_t key = mission_lock();
    bool enabled = s_protocol_debug.enabled;
    mission_unlock(key);
    return enabled;
}

static void debug_runtime_set_enabled(bool enabled)
{
    uint32_t key = mission_lock();
    s_protocol_debug.enabled = enabled;
    s_protocol_debug.health_have_time = false;
    s_protocol_debug.last_health_ms = 0U;
    mission_unlock(key);
}

static void debug_read_uart_stats(uart1_port_stats_t *out)
{
    memset(out, 0, sizeof(*out));
    if (uart1_rx_stats != NULL) {
        uart1_rx_stats(out);
    } else {
        uint32_t rx_overflow = 0U;
        uint32_t tx_dropped = 0U;

        route_port_get_uart_counters(&rx_overflow, &tx_dropped);
        out->rx_overflow = rx_overflow;
        out->tx_dropped = tx_dropped;
    }
}

static void debug_read_system(route_car_debug_system_t *out)
{
    memset(out, 0, sizeof(*out));
    out->debug_build = (uint32_t)(ROUTE_CAR_DEBUG != 0 ? 1U : 0U);
    (void)snprintf(out->reset_reason, sizeof(out->reset_reason), "%s",
                   "UNKNOWN");
    (void)snprintf(out->boot_stage, sizeof(out->boot_stage), "%s", "UNKNOWN");
    (void)snprintf(out->boot_error, sizeof(out->boot_error), "%s", "UNKNOWN");
    if (route_car_debug_get_system != NULL) {
        (void)route_car_debug_get_system(out);
    }
    out->debug_build = (uint32_t)(ROUTE_CAR_DEBUG != 0 ? 1U : 0U);
    if (out->reset_reason[0] == '\0') {
        (void)snprintf(out->reset_reason, sizeof(out->reset_reason), "%s",
                       "UNKNOWN");
    }
    if (out->boot_stage[0] == '\0') {
        (void)snprintf(out->boot_stage, sizeof(out->boot_stage), "%s",
                       "UNKNOWN");
    }
    if (out->boot_error[0] == '\0') {
        (void)snprintf(out->boot_error, sizeof(out->boot_error), "%s",
                       "NONE");
    }
}

static protocol_error_t debug_build_query(const char *section, uint32_t now_ms)
{
    if (section == NULL) {
        return PROTO_ERR_BAD_FRAME;
    }
    if (strcmp(section, "UART") == 0) {
        uart1_port_stats_t uart;

        debug_read_uart_stats(&uart);
        (void)snprintf(
            s_fields, sizeof(s_fields),
            "GET|UART|irx=%lu|iovf=%lu|iovr=%lu|ife=%lu|ine=%lu|ipe=%lu|"
            "txa=%lu|txc=%lu|txdrop=%lu|txerr=%lu",
            (unsigned long)uart.rx_accepted,
            (unsigned long)uart.rx_overflow,
            (unsigned long)uart.rx_overrun,
            (unsigned long)uart.rx_framing_error,
            (unsigned long)uart.rx_noise_error,
            (unsigned long)uart.rx_parity_error,
            (unsigned long)uart.tx_accepted,
            (unsigned long)uart.tx_completed,
            (unsigned long)uart.tx_dropped,
            (unsigned long)uart.tx_errors);
        return PROTO_OK;
    }
    if (strcmp(section, "THREADS") == 0) {
        route_car_debug_system_t sys;

        debug_read_system(&sys);
        (void)snprintf(
            s_fields, sizeof(s_fields),
            "GET|THREADS|threads=%lu|queues=%lu|mutexes=%lu|init=%u|"
            "started=%u|failed=%u|mask=0x%08lX|rx_ring=%lu|tx_ring=%lu",
            (unsigned long)sys.threads, (unsigned long)sys.queues,
            (unsigned long)sys.mutexes,
            (unsigned)sys.resources_initialized,
            (unsigned)sys.resources_started,
            (unsigned)sys.resources_failed,
            (unsigned long)sys.resources_failed_mask,
            (unsigned long)sys.rx_ring_bytes,
            (unsigned long)sys.tx_ring_bytes);
        return PROTO_OK;
    }
    if (strcmp(section, "PROTOCOL") == 0) {
        route_service_stats_t st;
        uint32_t rxl;
        uint32_t txl;
        uint32_t txf;
        uint32_t txd;
        uint32_t txt;
        uint32_t key;
        bool telemetry;
        bool debug_on;
        uint32_t rx_bad;

        key = mission_lock();
        st = s_stats;
        rxl = s_protocol_debug.rx_loops;
        txl = s_protocol_debug.tx_loops;
        txf = s_protocol_debug.tx_frames;
        txd = s_protocol_debug.tx_done;
        txt = s_protocol_debug.tx_timeouts;
        telemetry = s_telemetry_enabled;
        debug_on = s_protocol_debug.enabled;
        mission_unlock(key);
        rx_bad = st.rx_bad_frame + st.rx_bad_version +
                 st.rx_overflow_frames;
        (void)snprintf(
            s_fields, sizeof(s_fields),
            "GET|PROTOCOL|ms=%lu|tel=%u|dbg=%u|rxl=%lu|txl=%lu|rxb=%lu|"
            "rxo=%lu|rxc=%lu|rxbf=%lu|txf=%lu|txd=%lu|txt=%lu|txdr=%lu",
            (unsigned long)now_ms, telemetry ? 1U : 0U,
            debug_on ? 1U : 0U, (unsigned long)rxl, (unsigned long)txl,
            (unsigned long)st.rx_bytes, (unsigned long)st.rx_frames_ok,
            (unsigned long)st.rx_bad_crc, (unsigned long)rx_bad,
            (unsigned long)txf, (unsigned long)txd, (unsigned long)txt,
            (unsigned long)st.tx_control_dropped);
        return PROTO_OK;
    }
    if (strcmp(section, "MEMORY") == 0) {
        route_car_debug_system_t sys;

        debug_read_system(&sys);
        (void)snprintf(
            s_fields, sizeof(s_fields),
            "GET|MEMORY|heap_valid=%u|heap_total=%lu|heap_used=%lu|"
            "heap_free=%lu|heap_max=%lu|static_buf=%lu|ram_limit=%lu",
            sys.heap_valid ? 1U : 0U,
            (unsigned long)sys.heap_total_bytes,
            (unsigned long)sys.heap_used_bytes,
            (unsigned long)sys.heap_free_bytes,
            (unsigned long)sys.heap_max_free_node,
            (unsigned long)sys.static_buffer_bytes,
            (unsigned long)sys.ram_limit_bytes);
        return PROTO_OK;
    }
    if (strcmp(section, "BOOT") == 0) {
        route_car_debug_system_t sys;
        const char *boot;

        debug_read_system(&sys);
        boot = sys.boot_ok ? "ok" : (sys.boot_failed ? "fail" : "init");
        (void)snprintf(
            s_fields, sizeof(s_fields),
            "GET|BOOT|build=%lu|debug_on=%u|reset_flags=0x%08lX|"
            "reset_reason=%s|boot=%s|stage=%s|error=%s|rc=%ld|mask=0x%08lX",
            (unsigned long)sys.debug_build,
            debug_runtime_enabled() ? 1U : 0U,
            (unsigned long)sys.reset_flags, sys.reset_reason, boot,
            sys.boot_stage, sys.boot_error, (long)sys.boot_rc,
            (unsigned long)sys.boot_resource_mask);
        return PROTO_OK;
    }
    return PROTO_ERR_BAD_ACTION;
}

static void handle_debug(char **args, uint32_t argc, uint64_t active,
                         uint64_t session, uint32_t request, uint32_t body_len,
                         uint32_t now_ms)
{
    if (argc < 1U) {
        send_error(error_response_session(session), request, "DEBUG",
                   PROTO_ERR_BAD_FRAME);
        return;
    }
    if (strcmp(args[0], "ON") == 0) {
        if (argc != 1U) {
            send_error(active, request, "DEBUG", PROTO_ERR_BAD_FRAME);
            return;
        }
        debug_runtime_set_enabled(true);
        send_ok(active, request, "DEBUG", "ON|1", false, body_len, false, 0U,
                0U);
        ++s_stats.rx_frames_ok;
        return;
    }
    if (strcmp(args[0], "OFF") == 0) {
        if (argc != 1U) {
            send_error(active, request, "DEBUG", PROTO_ERR_BAD_FRAME);
            return;
        }
        debug_runtime_set_enabled(false);
        send_ok(active, request, "DEBUG", "OFF|0", false, body_len, false, 0U,
                0U);
        ++s_stats.rx_frames_ok;
        return;
    }
    if (strcmp(args[0], "GET") == 0) {
        protocol_error_t err;

        if (argc != 2U) {
            send_error(active, request, "DEBUG", PROTO_ERR_BAD_FRAME);
            return;
        }
        err = debug_build_query(args[1], now_ms);
        if (err != PROTO_OK) {
            send_error(active, request, "DEBUG", err);
            return;
        }
        send_ok(active, request, "DEBUG", s_fields, false, body_len, false, 0U,
                0U);
        ++s_stats.rx_frames_ok;
        return;
    }
    send_error(active, request, "DEBUG", PROTO_ERR_BAD_ACTION);
}
#endif /* ROUTE_CAR_DEBUG */

/* ------------------------------------------------------------------------- */
/* Frame dispatch                                                             */
/* ------------------------------------------------------------------------- */

static bool is_known_side_effect_verb(const char *verb)
{
    return strcmp(verb, "BEGIN") == 0 || strcmp(verb, "POINT") == 0 ||
           strcmp(verb, "COMMIT") == 0 || strcmp(verb, "EXECUTE") == 0 ||
           strcmp(verb, "STOP") == 0 || strcmp(verb, "CALIBRATE") == 0;
}

static void process_frame(char *line, uint32_t len, uint32_t now_ms)
{
    char *tok[ROUTE_MAX_TOKENS];
    uint32_t ntok = 0U;
    bool too_many = false;
    uint16_t recvd_crc;
    uint16_t calc_crc;
    bool crc_ok;
    uint64_t session = 0U;
    uint32_t request = 0U;
    const char *verb;
    const char *session_text;
    uint32_t body_len;
    char *scan;
    uint32_t argc;
    char **args;
    uint64_t active;
    uint64_t resp_session;

    if (len < 8U || len > 255U || line[0] != '@') {
        ++s_stats.rx_bad_frame;
        return;
    }
    if (line[len - 5U] != '|') {
        ++s_stats.rx_bad_frame;
        return;
    }
    if (!parse_hex4(line + len - 4U, &recvd_crc)) {
        ++s_stats.rx_bad_frame;
        return;
    }
    calc_crc = protocol_crc16((const uint8_t *)line + 1U, len - 6U);
    crc_ok = (recvd_crc == calc_crc);
    body_len = len - 6U;
    memcpy(s_input_body, line + 1U, body_len);
    s_input_body[body_len] = '\0';

    scan = line + 1U;
    for (;;) {
        if (ntok >= ROUTE_MAX_TOKENS) {
            too_many = true;
            break;
        }
        tok[ntok++] = scan;
        {
            char *bar = strchr(scan, '|');
            if (bar == NULL) {
                break;
            }
            *bar = '\0';
            scan = bar + 1U;
        }
    }
    if (ntok < 4U) {
        ++s_stats.rx_bad_frame;
        return;
    }
    session_text = tok[1];
    if (!protocol_parse_hex_session(session_text, &session) ||
        !protocol_parse_u32(tok[2], &request) || tok[3][0] == '\0') {
        ++s_stats.rx_bad_frame;
        return;
    }
    verb = tok[3];
    if (!crc_ok) {
        ++s_stats.rx_bad_crc;
        resp_session = error_response_session(session);
        send_error(resp_session, request, verb, PROTO_ERR_BAD_CRC);
        return;
    }
    if (strcmp(tok[0], "1") != 0) {
        ++s_stats.rx_bad_version;
        resp_session = error_response_session(session);
        send_error(resp_session, request, verb, PROTO_ERR_BAD_VERSION);
        return;
    }
    if (request == 0U || ntok < 5U || too_many) {
        ++s_stats.rx_bad_frame;
        resp_session = error_response_session(session);
        send_error(resp_session, request, verb, PROTO_ERR_BAD_FRAME);
        return;
    }
    args = &tok[4];
    argc = ntok - 5U;

    if (strcmp(verb, "STATUS") == 0) {
        route_cache_entry_t *ce = NULL;
        mission_status_t status;

        active = get_active_session();
        if (session != 0U && (active == 0U || session != active)) {
            send_error(error_response_session(session), request, verb,
                       PROTO_ERR_BAD_SESSION);
            return;
        }
        if (argc != 0U) {
            send_error(error_response_session(session), request, verb,
                       PROTO_ERR_BAD_FRAME);
            return;
        }
        /* Request ids are unique for the whole power cycle (including
         * zero-session STATUS discovery); STATUS itself remains a read-only
         * query that may be retried with the same request id for a current
         * snapshot.  A foreign OPEN is still rejected before touching this
         * high-water mark. */
        ce = cache_find(request);
        if (ce != NULL) {
            if (!input_matches(ce, body_len)) {
                ++s_stats.request_conflicts;
                send_error(error_response_session(session), request, verb,
                           PROTO_ERR_REQUEST_CONFLICT);
                return;
            }
            enqueue_control_line(ce->response, ce->response_len);
            return;
        }
        if (request > s_high_water) {
            s_high_water = request;
        }
        mission_get_status(now_ms, &status);
        (void)snprintf(
            s_fields, sizeof(s_fields), "%s|%lu|%lu|%ld|%lu|%s|%lu",
            mission_state_name(status.state), (unsigned long)status.route_id,
            (unsigned long)status.run_id, (long)status.point_index,
            (unsigned long)status.countdown_ms,
            mission_fault_name(status.fault),
            (unsigned long)status.calibrated);
        send_ok(active, request, "STATUS", s_fields, false, body_len, false, 0U,
                0U);
        ++s_stats.rx_frames_ok;
        return;
    }

    if (strcmp(verb, "OPEN") == 0) {
        route_cache_entry_t *ce;
        mission_status_t status;

        if (session == 0U) {
            send_error(session, request, verb, PROTO_ERR_BAD_SESSION);
            return;
        }
        if (argc != 0U) {
            send_error(error_response_session(session), request, verb,
                       PROTO_ERR_BAD_FRAME);
            return;
        }
        active = get_active_session();
        if (active != 0U && active != session) {
            /* Reject a foreign OPEN before touching high-water or cache. */
            send_error(error_response_session(session), request, verb,
                       PROTO_ERR_SESSION_BUSY);
            return;
        }
        ce = cache_find(request);
        if (ce != NULL) {
            if (!input_matches(ce, body_len)) {
                ++s_stats.request_conflicts;
                send_error(error_response_session(session), request, verb,
                           PROTO_ERR_REQUEST_CONFLICT);
                return;
            }
            enqueue_control_line(ce->response, ce->response_len);
            return;
        }
        if (request < s_high_water) {
            ++s_stats.stale_requests;
            send_error(error_response_session(session), request, verb,
                       PROTO_ERR_STALE_REQUEST);
            return;
        }
        if (request == s_high_water && s_high_water != 0U) {
            ++s_stats.request_conflicts;
            send_error(error_response_session(session), request, verb,
                       PROTO_ERR_REQUEST_CONFLICT);
            return;
        }
        s_high_water = request;
        if (active == 0U) {
            set_active_session(session);
            active = session;
        }
        mission_get_status(now_ms, &status);
        (void)snprintf(s_fields, sizeof(s_fields), "%s|%lu|%lu|%lu",
                       mission_state_name(status.state),
                       (unsigned long)status.route_id,
                       (unsigned long)status.run_id,
                       (unsigned long)status.calibrated);
        send_ok(active, request, "OPEN", s_fields, true, body_len, false, 0U,
                0U);
        ++s_stats.rx_frames_ok;
        return;
    }

    if (strcmp(verb, "DEBUG") == 0) {
#if !ROUTE_CAR_DEBUG
        send_debug_disabled(error_response_session(session), request);
        return;
#else
        uint64_t active_session = get_active_session();
        route_cache_entry_t *ce;

        if (session != 0U &&
            (active_session == 0U || session != active_session)) {
            send_error(error_response_session(session), request, verb,
                       PROTO_ERR_BAD_SESSION);
            return;
        }
        ce = cache_find(request);
        if (ce != NULL) {
            if (!input_matches(ce, body_len)) {
                ++s_stats.request_conflicts;
                send_error(error_response_session(session), request, verb,
                           PROTO_ERR_REQUEST_CONFLICT);
                return;
            }
            ++s_stats.request_conflicts;
            send_error(active_session, request, verb,
                       PROTO_ERR_REQUEST_CONFLICT);
            return;
        }
        if (request > s_high_water) {
            s_high_water = request;
        }
        handle_debug(args, argc, active_session, session, request, body_len,
                     now_ms);
        return;
#endif
    }

    active = get_active_session();
    if (active == 0U || session != active) {
        send_error(error_response_session(session), request, verb,
                   PROTO_ERR_BAD_SESSION);
        return;
    }

    if (strcmp(verb, "STOP") == 0) {
        uint32_t i;
        for (i = 0U; i < ROUTE_PENDING_STOPS; ++i) {
            if (s_pending_stops[i].used &&
                s_pending_stops[i].request == request) {
                if (s_pending_stops[i].input_len == body_len &&
                    memcmp(s_pending_stops[i].input, s_input_body,
                           body_len) == 0) {
                    return; /* original response will be sent on apply */
                }
                ++s_stats.request_conflicts;
                send_error(active, request, verb, PROTO_ERR_REQUEST_CONFLICT);
                return;
            }
        }
    }
    if (strcmp(verb, "CALIBRATE") == 0 && s_pending_persist.used &&
        s_pending_persist.request == request) {
        if (s_pending_persist.input_len == body_len &&
            memcmp(s_pending_persist.input, s_input_body, body_len) == 0) {
            return;
        }
        ++s_stats.request_conflicts;
        send_error(active, request, verb, PROTO_ERR_REQUEST_CONFLICT);
        return;
    }

    {
        route_cache_entry_t *ce = cache_find(request);
        if (ce != NULL) {
            if (!input_matches(ce, body_len)) {
                ++s_stats.request_conflicts;
                send_error(active, request, verb, PROTO_ERR_REQUEST_CONFLICT);
                return;
            }
            if (strcmp(ce->verb, "EXECUTE") == 0 && ce->execute_ok) {
                mission_execute_info_t info;
                mission_execute_result_t mr = mission_accept_execute(
                    ce->exec_route_id, ce->exec_run_id, now_ms, &info);
                if (mr == MISSION_EXEC_OK) {
                    size_t flen;
                    build_execute_fields(&info);
                    flen = format_reply(s_frame, sizeof(s_frame), active,
                                        request, true, "EXECUTE", s_fields,
                                        PROTO_OK);
                    if (flen > 0U) {
                        ce->response_len = (uint32_t)flen;
                        memcpy(ce->response, s_frame, flen);
                        ce->response[flen] = '\0';
                        enqueue_control_line(s_frame, (uint32_t)flen);
                        ++s_stats.rx_frames_ok;
                        return;
                    }
                }
            }
            if (strcmp(ce->verb, "STOP") == 0) {
                /* STOP retries use the same priority slot. If the slot still
                 * holds the original STOP response, that response will be
                 * delivered first (or the client retries once it frees). */
                (void)priority_put_line(ce->response, ce->response_len);
                return;
            }
            enqueue_control_line(ce->response, ce->response_len);
            return;
        }
    }

    if (strcmp(verb, "RESULT") == 0) {
        protocol_error_t err;
        route_cache_entry_t *ce = cache_find(request);
        if (ce != NULL) {
            ++s_stats.request_conflicts;
            send_error(active, request, verb, PROTO_ERR_REQUEST_CONFLICT);
            return;
        }
        if (request > s_high_water) {
            s_high_water = request;
        }
        err = handle_result(args, argc, now_ms, active, request);
        if (err != PROTO_OK) {
            send_error(active, request, verb, err);
        } else {
            ++s_stats.rx_frames_ok;
        }
        return;
    }

    if (!is_known_side_effect_verb(verb)) {
        ++s_stats.rx_bad_frame;
        send_error(active, request, verb, PROTO_ERR_BAD_FRAME);
        return;
    }

    if (request < s_high_water) {
        ++s_stats.stale_requests;
        send_error(active, request, verb, PROTO_ERR_STALE_REQUEST);
        return;
    }
    if (request == s_high_water && s_high_water != 0U) {
        ++s_stats.request_conflicts;
        send_error(active, request, verb, PROTO_ERR_REQUEST_CONFLICT);
        return;
    }
    s_high_water = request;

    /* During persistence the calibration state, route staging and mission
     * start must remain unchanged.  STATUS/OPEN/RESULT, STOP and
     * CALIBRATE GET/DIAG/STOP remain available (handled elsewhere or in
     * handle_calibrate). */
    if (s_pending_persist.used &&
        (strcmp(verb, "BEGIN") == 0 || strcmp(verb, "POINT") == 0 ||
         strcmp(verb, "COMMIT") == 0 || strcmp(verb, "EXECUTE") == 0)) {
        send_error_cached(active, request, verb, PROTO_ERR_BUSY, body_len);
        return;
    }

    if (strcmp(verb, "BEGIN") == 0) {
        protocol_error_t err = handle_begin(args, argc, now_ms);
        if (err == PROTO_OK) {
            send_ok(active, request, "BEGIN", s_fields, true, body_len, false,
                    0U, 0U);
            ++s_stats.rx_frames_ok;
        } else {
            send_error_cached(active, request, "BEGIN", err, body_len);
        }
        return;
    }
    if (strcmp(verb, "POINT") == 0) {
        protocol_error_t err = handle_point(args, argc, now_ms);
        if (err == PROTO_OK) {
            send_ok(active, request, "POINT", s_fields, true, body_len, false,
                    0U, 0U);
            ++s_stats.rx_frames_ok;
        } else {
            send_error_cached(active, request, "POINT", err, body_len);
        }
        return;
    }
    if (strcmp(verb, "COMMIT") == 0) {
        protocol_error_t err = handle_commit(args, argc, now_ms);
        if (err == PROTO_OK) {
            send_ok(active, request, "COMMIT", s_fields, true, body_len, false,
                    0U, 0U);
            ++s_stats.rx_frames_ok;
        } else {
            send_error_cached(active, request, "COMMIT", err, body_len);
        }
        return;
    }
    if (strcmp(verb, "EXECUTE") == 0) {
        mission_execute_info_t info;
        protocol_error_t err =
            handle_execute(args, argc, now_ms, &info);
        if (err == PROTO_OK) {
            send_ok(active, request, "EXECUTE", s_fields, true, body_len, true,
                    info.route_id, info.run_id);
            ++s_stats.rx_frames_ok;
        } else {
            send_error_cached(active, request, "EXECUTE", err, body_len);
        }
        return;
    }
    if (strcmp(verb, "STOP") == 0) {
        uint32_t token = 0U;
        uint32_t run_id = 0U;
        protocol_error_t err = handle_stop(args, argc, &token, &run_id);
        if (err == PROTO_OK) {
            uint32_t i;
            for (i = 0U; i < ROUTE_PENDING_STOPS; ++i) {
                if (!s_pending_stops[i].used) {
                    route_pending_stop_t *p = &s_pending_stops[i];
                    p->used = true;
                    p->request = request;
                    p->session = active;
                    p->token = token;
                    p->run_id = run_id;
                    p->input_len = body_len;
                    memcpy(p->input, s_input_body, body_len);
                    p->input[body_len] = '\0';
                    return;
                }
            }
            send_error_cached(active, request, "STOP", PROTO_ERR_BUSY,
                              body_len);
        } else {
            send_error_cached(active, request, "STOP", err, body_len);
        }
        return;
    }
    if (strcmp(verb, "CALIBRATE") == 0) {
        bool deferred = false;
        protocol_error_t err = handle_calibrate(args, argc, now_ms, active,
                                                request, body_len, &deferred);
        if (err == PROTO_OK) {
            if (!deferred) {
                send_ok(active, request, "CALIBRATE", s_fields, true, body_len,
                        false, 0U, 0U);
                ++s_stats.rx_frames_ok;
            }
        } else {
            send_error_cached(active, request, "CALIBRATE", err, body_len);
        }
        return;
    }
}

/* ------------------------------------------------------------------------- */
/* RX/TX threads and public polling                                           */
/* ------------------------------------------------------------------------- */

void route_service_feed_byte(uint8_t byte, uint32_t now_ms)
{
    if (byte == (uint8_t)'\r') {
        s_parser.last_byte_ms = now_ms;
        s_parser.have_byte = true;
        return;
    }
    if (byte == (uint8_t)'\n') {
        s_parser.last_byte_ms = now_ms;
        s_parser.have_byte = true;
        if (s_parser.overflow) {
            s_parser.overflow = false;
            s_parser.len = 0U;
            ++s_stats.rx_overflow_frames;
            return;
        }
        if (s_parser.len == 0U) {
            return;
        }
        s_parser.line[s_parser.len] = '\0';
        {
            uint32_t frame_len = s_parser.len;
            s_parser.len = 0U;
            process_frame(s_parser.line, frame_len, now_ms);
        }
        return;
    }
    s_parser.last_byte_ms = now_ms;
    s_parser.have_byte = true;
    ++s_stats.rx_bytes;
    if (s_parser.overflow) {
        return;
    }
    if (s_parser.len >= 255U) {
        s_parser.overflow = true;
        s_parser.len = 0U;
        return;
    }
    s_parser.line[s_parser.len++] = (char)byte;
}

void route_service_feed_bytes(const uint8_t *data, uint32_t len,
                              uint32_t now_ms)
{
    uint32_t i;

    if (data == NULL) {
        return;
    }
    for (i = 0U; i < len; ++i) {
        route_service_feed_byte(data[i], now_ms);
    }
}

static void process_pending_stops(uint32_t now_ms)
{
    uint32_t i;

    (void)now_ms;
    for (i = 0U; i < ROUTE_PENDING_STOPS; ++i) {
        route_pending_stop_t *p = &s_pending_stops[i];
        mission_state_t state;
        if (!p->used) {
            continue;
        }
        if (mission_stop_applied(p->token, &state)) {
            memcpy(s_input_body, p->input, p->input_len);
            s_input_body[p->input_len] = '\0';
            (void)snprintf(s_fields, sizeof(s_fields), "%lu|%s",
                           (unsigned long)p->run_id,
                           mission_state_name(state));
            if (!send_stop_ok_priority(p->session, p->request, s_fields,
                                       p->input_len)) {
                continue; /* priority slot busy; retry on a later RX poll */
            }
            p->used = false;
            ++s_stats.rx_frames_ok;
        }
    }
}

static void process_pending_persist(void)
{
    mission_persist_result_t res;
    route_pending_persist_t *p = &s_pending_persist;

    if (!p->used) {
        return;
    }
    memset(&res, 0, sizeof(res));
    if (!mission_persist_result(p->token, &res)) {
        return;
    }
    memcpy(s_input_body, p->input, p->input_len);
    s_input_body[p->input_len] = '\0';
    if (res.ok) {
        const char *name = res.action_name[0] != '\0' ? res.action_name
                                                       : p->action;
        if (res.payload[0] != '\0') {
            (void)snprintf(s_fields, sizeof(s_fields), "%s|%s", name,
                           res.payload);
        } else {
            (void)snprintf(s_fields, sizeof(s_fields), "%s", name);
        }
        send_ok(p->session, p->request, "CALIBRATE", s_fields, true,
                p->input_len, false, 0U, 0U);
        ++s_stats.rx_frames_ok;
    } else {
        mission_calibration_info_t cal;
        const char *code;
        memset(&cal, 0, sizeof(cal));
        mission_hal_get_calibration(&cal);
        code = normalize_cal_error(p->action, res.error_code, &cal);
        send_error_cached(p->session, p->request, "CALIBRATE",
                          parse_error_code(code), p->input_len);
    }
    p->used = false;
}

void route_service_poll(uint32_t now_ms)
{
    uint8_t byte;
    uint32_t drained = 0U;

    ++s_protocol_debug.rx_loops;
    while (drained < 128U && route_port_rx_read(&byte)) {
        route_service_feed_byte(byte, now_ms);
        ++drained;
    }
    if (s_parser.have_byte && (s_parser.len > 0U || s_parser.overflow) &&
        (uint32_t)(now_ms - s_parser.last_byte_ms) >=
            ROUTE_SERVICE_RX_PARTIAL_TIMEOUT_MS) {
        s_parser.len = 0U;
        s_parser.overflow = false;
        ++s_stats.rx_partial_timeouts;
    }
    process_pending_stops(now_ms);
    process_pending_persist();
    flush_deferred_control();
}

static bool parse_ok_execute_run_id(const char *line, uint32_t len,
                                    uint32_t *run_id)
{
    const char *start;
    uint32_t flen;

    if (!field_at(line, len, 3U, &start, &flen) || flen != 2U ||
        memcmp(start, "OK", 2U) != 0) {
        return false;
    }
    if (!field_at(line, len, 4U, &start, &flen) || flen != 7U ||
        memcmp(start, "EXECUTE", 7U) != 0) {
        return false;
    }
    if (!field_at(line, len, 6U, &start, &flen) ||
        !parse_field_u32(start, flen, run_id)) {
        return false;
    }
    return true;
}

static void handle_tx_done(const char *line, uint32_t len, bool control,
                           bool success, uint32_t now_ms)
{
    uint32_t run_id;

    if (!control) {
        return;
    }
    if (parse_ok_execute_run_id(line, len, &run_id)) {
        if (success) {
            mission_notify_ack_sent(run_id, now_ms);
        } else {
            ++s_stats.tx_ack_timeouts;
            mission_notify_ack_failed(run_id, now_ms);
        }
        return;
    }
    if (!success) {
        ++s_stats.tx_control_dropped;
    }
}

static void tx_begin_line(const uint8_t *line, uint32_t len, bool control,
                          bool debug_frame, uint32_t now_ms)
{
    memcpy(s_tx.line, line, len);
    if (len < sizeof(s_tx.line)) {
        s_tx.line[len] = '\0';
    }
    s_tx.len = len;
    s_tx.is_control = control;
    s_tx.start_completed = route_port_tx_completed();
    s_tx.written = 0U;
    s_tx.start_ms = now_ms;
    s_tx.active = true;
    s_protocol_debug.tx_is_debug = debug_frame;
    if (len > 0U) {
        uint32_t accepted =
            route_port_uart_write((const uint8_t *)s_tx.line, len);
        s_tx.written = accepted;
        ++s_protocol_debug.tx_frames;
    }
}

#if ROUTE_CAR_DEBUG
static bool debug_health_due(uint32_t now_ms)
{
    uint32_t key;
    bool due = false;

    key = mission_lock();
    if (s_protocol_debug.enabled &&
        (!s_protocol_debug.health_have_time ||
         (uint32_t)(now_ms - s_protocol_debug.last_health_ms) >=
             ROUTE_CAR_DEBUG_HEALTH_PERIOD_MS)) {
        s_protocol_debug.health_have_time = true;
        s_protocol_debug.last_health_ms = now_ms;
        due = true;
    }
    mission_unlock(key);
    return due;
}

static void debug_emit_health(uint32_t now_ms)
{
    uart1_port_stats_t uart;
    route_service_stats_t st;
    uint32_t rxl;
    uint32_t txl;
    uint32_t txf;
    uint32_t txd;
    uint32_t txt;
    uint64_t session;
    uint32_t key;
    uint32_t irq_err;
    uint32_t tx_drop;
    uint32_t rx_bad;
    int written;

    debug_read_uart_stats(&uart);
    key = mission_lock();
    st = s_stats;
    rxl = s_protocol_debug.rx_loops;
    txl = s_protocol_debug.tx_loops;
    txf = s_protocol_debug.tx_frames;
    txd = s_protocol_debug.tx_done;
    txt = s_protocol_debug.tx_timeouts;
    session = s_session;
    mission_unlock(key);

    irq_err = uart.rx_overflow + uart.rx_overrun + uart.rx_framing_error +
              uart.rx_noise_error + uart.rx_parity_error;
    tx_drop = uart.tx_dropped + st.tx_control_dropped;
    rx_bad = st.rx_bad_frame + st.rx_bad_version + st.rx_overflow_frames;
    (void)snprintf(
        s_tx_payload, sizeof(s_tx_payload),
        "EVENT|DEBUG|HEALTH|ms=%lu|irx=%lu|ierr=%lu|rxl=%lu|txl=%lu|"
        "rxb=%lu|rxo=%lu|rxc=%lu|rxbf=%lu|txf=%lu|txd=%lu|txt=%lu|txdr=%lu",
        (unsigned long)now_ms, (unsigned long)uart.rx_accepted,
        (unsigned long)irq_err, (unsigned long)rxl, (unsigned long)txl,
        (unsigned long)st.rx_bytes, (unsigned long)st.rx_frames_ok,
        (unsigned long)st.rx_bad_crc, (unsigned long)rx_bad,
        (unsigned long)txf, (unsigned long)txd, (unsigned long)txt,
        (unsigned long)tx_drop);
    written = (int)protocol_encode_frame(s_tx_frame, sizeof(s_tx_frame),
                                         session, 0U, s_tx_payload);
    if (written <= 0) {
        ++s_protocol_debug.health_dropped;
        return;
    }
    tx_begin_line((const uint8_t *)s_tx_frame, (uint32_t)written, false, true,
                  now_ms);
    ++s_protocol_debug.health_sent;
}
#endif /* ROUTE_CAR_DEBUG */

static void maybe_emit_telemetry(uint32_t now_ms)
{
    mission_status_t status;
    uint64_t session;
    int written;
    bool enabled;

    {
        uint32_t key = mission_lock();
        enabled = s_telemetry_enabled;
        mission_unlock(key);
    }
    if (!enabled) {
        return;
    }
    mission_get_status(now_ms, &status);
    if (status.state != MISSION_STATE_COUNTDOWN &&
        status.state != MISSION_STATE_RUNNING) {
        return;
    }
    if (s_have_telemetry_time &&
        (uint32_t)(now_ms - s_last_telemetry_ms) <
            ROUTE_SERVICE_TELEMETRY_PERIOD_MS) {
        return;
    }
    s_have_telemetry_time = true;
    s_last_telemetry_ms = now_ms;
    session = get_active_session();
    if (session == 0U) {
        return;
    }
    (void)snprintf(s_tx_payload, sizeof(s_tx_payload),
                   "EVENT|STATE|%s|%lu|%ld|%lu|%s",
                   mission_state_name(status.state),
                   (unsigned long)status.run_id, (long)status.point_index,
                   (unsigned long)status.countdown_ms,
                   mission_fault_name(status.fault));
    written = (int)protocol_encode_frame(s_tx_frame, sizeof(s_tx_frame),
                                         session, 0U, s_tx_payload);
    if (written <= 0) {
        return;
    }
    if (route_port_tx_telemetry_put((const uint8_t *)s_tx_frame,
                                    (uint32_t)written)) {
        ++s_stats.telemetry_sent;
    } else {
        ++s_stats.telemetry_dropped;
    }
}

void route_service_tx_poll(uint32_t now_ms)
{
    uint8_t line[ROUTE_PORT_LINE_MAX];
    uint32_t len = 0U;

    ++s_protocol_debug.tx_loops;
    if (s_tx.active) {
        uint32_t completed =
            route_port_tx_completed() - s_tx.start_completed;
        if (s_tx.written >= s_tx.len && completed >= s_tx.len) {
            handle_tx_done(s_tx.line, s_tx.len, s_tx.is_control, true, now_ms);
            s_tx.active = false;
            s_protocol_debug.tx_is_debug = false;
            ++s_protocol_debug.tx_done;
            return;
        }
        if ((int32_t)(now_ms - s_tx.start_ms) >=
            (int32_t)ROUTE_SERVICE_ACK_TIMEOUT_MS) {
            if (s_protocol_debug.tx_is_debug) {
                ++s_protocol_debug.health_dropped;
            } else if (!s_tx.is_control) {
                ++s_stats.telemetry_dropped;
            }
            handle_tx_done(s_tx.line, s_tx.len, s_tx.is_control, false, now_ms);
            s_tx.active = false;
            s_protocol_debug.tx_is_debug = false;
            ++s_protocol_debug.tx_timeouts;
            return;
        }
        if (s_tx.written < s_tx.len) {
            uint32_t accepted = route_port_uart_write(
                (const uint8_t *)s_tx.line + s_tx.written,
                s_tx.len - s_tx.written);
            s_tx.written += accepted;
        }
        return;
    }
    if (priority_take_line(line, &len)) {
        tx_begin_line(line, len, true, false, now_ms);
        return;
    }
    if (route_port_tx_control_get(line, &len)) {
        tx_begin_line(line, len, true, false, now_ms);
        return;
    }
    if (route_port_tx_telemetry_get(line, &len)) {
        tx_begin_line(line, len, false, false, now_ms);
        return;
    }
    maybe_emit_telemetry(now_ms);
    if (route_port_tx_telemetry_get(line, &len)) {
        tx_begin_line(line, len, false, false, now_ms);
        return;
    }
#if ROUTE_CAR_DEBUG
    if (debug_health_due(now_ms)) {
        debug_emit_health(now_ms);
    }
#endif
}

void route_service_init(void)
{
    uint32_t key;

    memset(&s_parser, 0, sizeof(s_parser));
    memset(&s_tx, 0, sizeof(s_tx));
    memset(s_cache, 0, sizeof(s_cache));
    memset(s_pending_stops, 0, sizeof(s_pending_stops));
    memset(&s_pending_persist, 0, sizeof(s_pending_persist));
    memset(s_deferred, 0, sizeof(s_deferred));
    memset(s_deferred_len, 0, sizeof(s_deferred_len));
    memset(s_priority_line, 0, sizeof(s_priority_line));
    s_priority_len = 0U;
    s_priority_state = (uint8_t)ROUTE_PRIORITY_FREE;
    memset(&s_stats, 0, sizeof(s_stats));
    memset(&s_protocol_debug, 0, sizeof(s_protocol_debug));
    s_cache_next = 0U;
    s_deferred_count = 0U;
    s_high_water = 0U;
    s_have_telemetry_time = false;
    s_last_telemetry_ms = 0U;
    s_last_result_run_id = 0U;
    s_last_result_version = 0U;
    s_result_replace_pending = false;
    s_result_replace_run_id = 0U;
    key = mission_lock();
    s_session = 0U;
    s_telemetry_enabled = true;
    s_protocol_debug.enabled = (ROUTE_CAR_DEBUG != 0);
    mission_unlock(key);
    route_store_init();
    mission_init();
}

void route_service_get_stats(route_service_stats_t *out)
{
    uint32_t key;

    if (out == NULL) {
        return;
    }
    key = mission_lock();
    *out = s_stats;
    mission_unlock(key);
}

#ifdef ROUTE_CAR_HOST_TEST
void route_service_test_set_debug_stats(const route_service_stats_t *stats,
                                        uint32_t rx_loops, uint32_t tx_loops,
                                        uint32_t tx_frames, uint32_t tx_done,
                                        uint32_t tx_timeouts)
{
    uint32_t key = mission_lock();

    if (stats != NULL) {
        s_stats = *stats;
    }
    s_protocol_debug.rx_loops = rx_loops;
    s_protocol_debug.tx_loops = tx_loops;
    s_protocol_debug.tx_frames = tx_frames;
    s_protocol_debug.tx_done = tx_done;
    s_protocol_debug.tx_timeouts = tx_timeouts;
    mission_unlock(key);
}
#endif

void route_service_set_telemetry_enabled(bool enabled)
{
    uint32_t key = mission_lock();
    s_telemetry_enabled = enabled;
    mission_unlock(key);
}

bool route_service_telemetry_enabled(void)
{
    uint32_t key = mission_lock();
    bool enabled = s_telemetry_enabled;
    mission_unlock(key);
    return enabled;
}

int route_car_serial_init(void)
{
    route_service_init();
    return 0;
}

void route_car_serial_rx_thread_body(void)
{
    for (;;) {
        uint32_t now = route_port_now_ms();
        route_service_poll(now);
        route_port_delay_ms(2U);
    }
}

void route_car_serial_tx_thread_body(void)
{
    for (;;) {
        uint32_t now = route_port_now_ms();
        route_service_tx_poll(now);
        route_port_delay_ms(1U);
    }
}
