#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host_sim.h"
#include "mission/polyline_mission.h"
#include "mission/result_store.h"
#include "mission/route_store.h"
#include "platform/route_car_debug.h"
#include "serial/protocol_codec.h"
#include "serial/route_service.h"

#define SESSION 0x1122334455667788ULL
#define SESSION2 0x8877665544332211ULL
#define SESSION_TEXT "1122334455667788"
#define SESSION2_TEXT "8877665544332211"

typedef struct {
    char lines[40][257];
    int count;
} batch_t;

static uint32_t g_req;

static void collect_lines_no_complete(uint32_t now, batch_t *batch);

static uint32_t next_req(void)
{
    return ++g_req;
}

static void init_all(void)
{
    host_sim_reset();
    route_service_init();
    route_service_set_telemetry_enabled(false);
    g_req = 0U;
}

static size_t make_frame(char *out, size_t cap, uint64_t session,
                         uint32_t request, const char *payload)
{
    size_t len = protocol_encode_frame(out, cap, session, request, payload);
    assert(len > 0U);
    return len;
}

static void feed_payload(const char *payload, uint64_t session,
                         uint32_t request, uint32_t now)
{
    char frame[260];
    make_frame(frame, sizeof(frame), session, request, payload);
    host_sim_push_rx(frame);
    route_service_poll(now);
}

static void collect_lines(uint32_t now, batch_t *batch)
{
    int i;
    char line[257];

    memset(batch, 0, sizeof(*batch));
    for (i = 0; i < 8; ++i) {
        route_service_poll(now);
    }
    for (i = 0; i < 80; ++i) {
        route_service_poll(now);
        route_service_tx_poll(now);
        while (host_sim_pop_tx_line(line, sizeof(line))) {
            if (batch->count < 40) {
                snprintf(batch->lines[batch->count],
                         sizeof(batch->lines[0]), "%s", line);
                batch->count++;
            }
        }
    }
}

static void request_one(const char *payload, uint64_t session,
                        uint32_t request, uint32_t now, char *out,
                        size_t cap)
{
    batch_t b;
    int i;

    feed_payload(payload, session, request, now);
    collect_lines(now, &b);
    if (b.count < 1) {
        fprintf(stderr, "DEBUG no response for [%s] req=%lu now=%lu\n",
                payload, (unsigned long)request, (unsigned long)now);
    }
    assert(b.count >= 1);
    for (i = 0; i < b.count; ++i) {
        if (strstr(b.lines[i], "|0|EVENT|") == NULL) {
            snprintf(out, cap, "%s", b.lines[i]);
            return;
        }
    }
    assert(0 && "no response line");
}

/* Persistence actions are executed by mission_step() on the motion thread, so
 * host tests feed the request, run one motion-thread step, then collect. */
static void request_persist(const char *payload, uint64_t session,
                            uint32_t request, uint32_t now, char *out,
                            size_t cap)
{
    batch_t b;
    int i;

    feed_payload(payload, session, request, now);
    collect_lines(now, &b);
    assert(b.count == 0); /* persistence runs on the motion thread */
    mission_step(now);
    collect_lines(now, &b);
    for (i = 0; i < b.count; ++i) {
        if (strstr(b.lines[i], "|0|EVENT|") == NULL) {
            snprintf(out, cap, "%s", b.lines[i]);
            return;
        }
    }
    assert(0 && "no persistence response line");
}

static void open_session(uint32_t now)
{
    char rsp[257];
    uint32_t req = next_req();
    char payload[32];
    snprintf(payload, sizeof(payload), "OPEN");
    request_one(payload, SESSION, req, now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|OPEN|idle|0|0|") != NULL);
}

static uint32_t commit_route(uint32_t route_id, uint16_t count,
                             const route_data_t *route, uint32_t now)
{
    char payload[128];
    char rsp[257];
    uint16_t i;

    snprintf(payload, sizeof(payload), "BEGIN|%lu|%u|%u|%lu|%s",
             (unsigned long)route_id, (unsigned)count,
             (unsigned)route->speed_mm_s,
             (unsigned long)route->turn_rate_mdeg_s,
             route->policy == 0U ? "CONTINUE" : "STOP");
    request_one(payload, SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|BEGIN|") != NULL);
    for (i = 0U; i < count; ++i) {
        snprintf(payload, sizeof(payload), "POINT|%lu|%u|%ld|%ld|%u|%u",
                 (unsigned long)route_id, (unsigned)i,
                 (long)route->points[i].x_mm, (long)route->points[i].y_mm,
                 (unsigned)route->points[i].sample,
                 (unsigned)route->points[i].dwell_ms);
        request_one(payload, SESSION, next_req(), now, rsp, sizeof(rsp));
        assert(strstr(rsp, "|OK|POINT|") != NULL);
    }
    {
        uint32_t crc = route_store_crc16(route);
        snprintf(payload, sizeof(payload), "COMMIT|%lu|%lu",
                 (unsigned long)route_id, (unsigned long)crc);
        request_one(payload, SESSION, next_req(), now, rsp, sizeof(rsp));
        assert(strstr(rsp, "|OK|COMMIT|") != NULL);
        return crc;
    }
}

static route_data_t make_line_route(uint32_t route_id, int sample_final,
                                    uint16_t speed)
{
    route_data_t r;
    memset(&r, 0, sizeof(r));
    r.route_id = route_id;
    r.count = 2U;
    r.speed_mm_s = speed;
    r.turn_rate_mdeg_s = 20000U;
    r.policy = (uint8_t)ROUTE_POLICY_CONTINUE;
    r.points[0].x_mm = 0;
    r.points[0].y_mm = 0;
    r.points[0].sample = 0U;
    r.points[0].dwell_ms = 0U;
    r.points[1].x_mm = 0;
    r.points[1].y_mm = 800;
    r.points[1].sample = (uint8_t)sample_final;
    r.points[1].dwell_ms = sample_final ? 1000U : 0U;
    return r;
}

static void test_crc_fixture(void)
{
    route_data_t r = make_line_route(1U, 1, 100U);
    assert(route_store_crc16(&r) == 0xF003U);
}

static void test_session_framing_and_resync(void)
{
    char rsp[257];
    char line[257];
    char frame[260];
    batch_t b;
    uint32_t req;
    uint32_t now = 100U;

    init_all();
    /* STATUS with zero session queries token (unbound -> zero). */
    req = next_req();
    request_one("STATUS", 0U, req, now, rsp, sizeof(rsp));
    assert(strncmp(rsp, "@1|0000000000000000|", 20) == 0);
    assert(strstr(rsp, "|OK|STATUS|idle|0|0|-1|0|NONE|1|") != NULL);

    /* OPEN binds the token; same token repeats; other token busy. */
    request_one("OPEN", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|OPEN|idle|0|0|1|") != NULL);
    assert(strstr(rsp, "|OK|OPEN|idle|0|0|1|") != NULL);
    request_one("OPEN", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|OPEN|") != NULL);
    request_one("OPEN", SESSION2, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|OPEN|SESSION_BUSY|") != NULL);
    request_one("STATUS", SESSION2, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|STATUS|BAD_SESSION|") != NULL);
    req = next_req();
    request_one("STATUS", 0U, req, now, rsp, sizeof(rsp));
    assert(strncmp(rsp, "@1|" SESSION_TEXT "|", 20) == 0);
    assert(strstr(rsp, "|OK|STATUS|idle|0|0|-1|0|NONE|1|") != NULL);

    /* Split delivery and coalesced delivery. */
    req = next_req();
    make_frame(frame, sizeof(frame), SESSION, req, "STATUS");
    {
        size_t i;
        for (i = 0U; i < strlen(frame); ++i) {
            host_sim_push_rx_bytes((const uint8_t *)&frame[i], 1U);
            route_service_poll(now);
        }
    }
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strstr(b.lines[0], "|OK|STATUS|") != NULL);

    {
        char f1[260];
        char f2[260];
        uint32_t r1 = next_req();
        uint32_t r2 = next_req();
        make_frame(f1, sizeof(f1), SESSION, r1, "STATUS");
        make_frame(f2, sizeof(f2), SESSION, r2, "STATUS");
        host_sim_push_rx(f1);
        host_sim_push_rx(f2);
        collect_lines(now, &b);
        assert(b.count == 2);
        assert(strstr(b.lines[0], "|OK|STATUS|") != NULL);
        assert(strstr(b.lines[1], "|OK|STATUS|") != NULL);
    }

    /* CRLF compatibility. */
    req = next_req();
    make_frame(frame, sizeof(frame), SESSION, req, "STATUS");
    {
        size_t len = strlen(frame);
        frame[len - 1U] = '\r';
        frame[len] = '\n';
        frame[len + 1U] = '\0';
    }
    host_sim_push_rx(frame);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strstr(b.lines[0], "|OK|STATUS|") != NULL);

    /* Bad CRC preserved request and next valid frame works. */
    req = next_req();
    make_frame(frame, sizeof(frame), SESSION, req, "STATUS");
    frame[strlen(frame) - 2U] = frame[strlen(frame) - 2U] == '0' ? '1' : '0';
    host_sim_push_rx(frame);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strstr(b.lines[0], "|ERR|STATUS|BAD_CRC|") != NULL);
    req = next_req();
    request_one("STATUS", SESSION, req, now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|STATUS|") != NULL);

    /* Bad version frame. */
    {
        char body[128];
        char bad[260];
        uint16_t crc;
        size_t blen;
        req = next_req();
        snprintf(body, sizeof(body), "2|%s|%lu|STATUS", SESSION_TEXT,
                 (unsigned long)req);
        crc = protocol_crc16((const uint8_t *)body, strlen(body));
        blen = strlen(body);
        snprintf(bad, sizeof(bad), "@%s|%04X\n", body, (unsigned)crc);
        assert(strlen(bad) < 256U);
        (void)blen;
        host_sim_push_rx(bad);
        collect_lines(now, &b);
        assert(b.count == 1);
        assert(strstr(b.lines[0], "|ERR|STATUS|BAD_VERSION|") != NULL);
    }

    /* Oversized frame is discarded to newline and next frame resynchronizes. */
    {
        char big[300];
        memset(big, 'A', sizeof(big));
        big[0] = '@';
        big[280] = '\n';
        big[281] = '\0';
        host_sim_push_rx(big);
        collect_lines(now, &b);
        assert(b.count == 0);
        {
            route_service_stats_t st;
            route_service_get_stats(&st);
            assert(st.rx_overflow_frames >= 1U);
        }
        req = next_req();
        request_one("STATUS", SESSION, req, now, rsp, sizeof(rsp));
        assert(strstr(rsp, "|OK|STATUS|") != NULL);
    }

    /* Partial frame 500 ms timeout. */
    req = next_req();
    make_frame(frame, sizeof(frame), SESSION, req, "STATUS");
    host_sim_push_rx_bytes((const uint8_t *)frame, 10U);
    route_service_poll(now);
    route_service_poll(now + 501U);
    {
        route_service_stats_t st;
        route_service_get_stats(&st);
        assert(st.rx_partial_timeouts >= 1U);
    }
    req = next_req();
    request_one("STATUS", SESSION, req, now + 600U, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|STATUS|") != NULL);

    /* Invalid field count / range errors keep the session and route state. */
    req = next_req();
    request_one("BEGIN|1|2", SESSION, req, now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|BEGIN|BAD_FRAME|") != NULL);
    req = next_req();
    request_one("STATUS|EXTRA", SESSION, req, now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|STATUS|BAD_FRAME|") != NULL);
    (void)line;
}

static void test_request_dedup_and_route_transaction(void)
{
    char rsp[257];
    char payload[128];
    char frame[260];
    char frame2[260];
    batch_t b;
    route_data_t r = make_line_route(1U, 1, 100U);
    route_data_t r_bad;
    uint32_t crc = route_store_crc16(&r);
    uint32_t req;
    uint32_t now = 100U;

    init_all();
    open_session(now);

    /* BEGIN validation and duplicate request handling. */
    req = next_req();
    snprintf(payload, sizeof(payload), "BEGIN|1|2|100|20000|CONTINUE");
    request_one(payload, SESSION, req, now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|BEGIN|1|2|") != NULL);
    make_frame(frame, sizeof(frame), SESSION, req, payload);
    host_sim_push_rx(frame);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strcmp(b.lines[0], rsp) == 0);

    /* Conflicting input with same request id. */
    {
        char conflicting[260];
        make_frame(conflicting, sizeof(conflicting), SESSION, req,
                   "BEGIN|1|2|101|20000|CONTINUE");
        host_sim_push_rx(conflicting);
        collect_lines(now, &b);
        assert(b.count == 1);
        assert(strstr(b.lines[0], "|ERR|BEGIN|REQUEST_CONFLICT|") != NULL);
    }
    /* Request id gap is accepted; old request id is stale once evicted. */
    request_one("POINT|1|1|0|800|1|1000", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|POINT|1|1|") != NULL);
    request_one("POINT|1|0|0|0|0|0", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|POINT|1|0|") != NULL);
    /* Retransmission of identical point accepted; conflicting point RANGE. */
    request_one("POINT|1|1|0|800|1|1000", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|POINT|1|1|") != NULL);
    request_one("POINT|1|1|0|900|1|1000", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|POINT|RANGE|") != NULL);

    /* Wrong CRC leaves staging and active untouched. */
    req = next_req();
    snprintf(payload, sizeof(payload), "COMMIT|1|%lu",
             (unsigned long)(crc ^ 1U));
    request_one(payload, SESSION, req, now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|COMMIT|ROUTE_CRC|") != NULL);
    req = next_req();
    snprintf(payload, sizeof(payload), "COMMIT|1|%lu", (unsigned long)crc);
    request_one(payload, SESSION, req, now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|COMMIT|1|2|61443|") != NULL);
    /* Response retry returns cached response. */
    make_frame(frame2, sizeof(frame2), SESSION, req, payload);
    host_sim_push_rx(frame2);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strcmp(b.lines[0], rsp) == 0);

    /* Missing point yields INCOMPLETE and keeps old active route. */
    request_one("BEGIN|2|2|100|20000|CONTINUE", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|BEGIN|2|2|") != NULL);
    request_one("POINT|2|0|0|0|0|0", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    r_bad = r;
    r_bad.route_id = 2U;
    crc = route_store_crc16(&r_bad);
    snprintf(payload, sizeof(payload), "COMMIT|2|%lu", (unsigned long)crc);
    request_one(payload, SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|COMMIT|INCOMPLETE|") != NULL);
    request_one("STATUS", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|STATUS|ready|1|0|") != NULL);

    /* Range checks. */
    request_one("BEGIN|3|2|249|20000|CONTINUE", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|BEGIN|RANGE|") != NULL);
    request_one("BEGIN|3|2|100|20000|BOGUS", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|BEGIN|RANGE|") != NULL);
    request_one("BEGIN|3|2|100|20000|CONTINUE", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|BEGIN|3|2|") != NULL);
    request_one("POINT|3|0|0|0|0|0", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|POINT|") != NULL);
    request_one("POINT|3|1|2001|0|0|0", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|POINT|RANGE|") != NULL);
    request_one("POINT|3|1|0|800|2|0", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|POINT|RANGE|") != NULL);
    request_one("POINT|3|1|0|800|0|10001", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|POINT|RANGE|") != NULL);
    request_one("POINT|3|1|0|40|0|0", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|POINT|3|1|") != NULL);
    r_bad = r;
    r_bad.route_id = 3U;
    r_bad.points[1].x_mm = 0;
    r_bad.points[1].y_mm = 40;
    crc = route_store_crc16(&r_bad);
    snprintf(payload, sizeof(payload), "COMMIT|3|%lu", (unsigned long)crc);
    request_one(payload, SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|COMMIT|RANGE|") != NULL);

    /* Staging 30 s timeout. */
    request_one("BEGIN|4|2|100|20000|CONTINUE", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|BEGIN|4|2|") != NULL);
    request_one("POINT|4|0|0|0|0|0", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    request_one("POINT|4|1|0|800|1|1000", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    r_bad = r;
    r_bad.route_id = 4U;
    crc = route_store_crc16(&r_bad);
    snprintf(payload, sizeof(payload), "COMMIT|4|%lu", (unsigned long)crc);
    request_one(payload, SESSION, next_req(), now + 30001U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|COMMIT|INCOMPLETE|") != NULL);

    /* Stale route id after higher BEGIN. */
    request_one("BEGIN|2|2|100|20000|CONTINUE", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|BEGIN|STALE_ROUTE|") != NULL);

    /* Evict >8 side-effect requests and verify STALE_REQUEST. */
    {
        uint32_t old_req = next_req();
        uint32_t k;
        request_one("CALIBRATE|GET|STATUS", SESSION, old_req, now, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|OK|CALIBRATE|GET|STATUS|") != NULL);
        for (k = 0U; k < 9U; ++k) {
            request_one("CALIBRATE|GET|MAP", SESSION, next_req(), now, rsp,
                        sizeof(rsp));
            assert(strstr(rsp, "|OK|CALIBRATE|GET|MAP|") != NULL);
        }
        request_one("CALIBRATE|GET|STATUS", SESSION, old_req, now, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|ERR|CALIBRATE|STALE_REQUEST|") != NULL);
    }
    (void)frame2;
}

static void test_execute_countdown_ack_stop(void)
{
    char rsp[257];
    char payload[128];
    char frame[260];
    batch_t b;
    route_data_t r = make_line_route(1U, 0, 200U);
    uint32_t crc;
    uint32_t req;
    uint32_t now = 1000U;
    mission_status_t st;

    init_all();
    open_session(now);
    crc = commit_route(1U, 2U, &r, now);
    (void)crc;

    /* Not running RESULT is NO_RESULT. */
    request_one("RESULT|1|SUMMARY|0|8", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|RESULT|NO_RESULT|") != NULL);

    /* Precise ACK timing: hold UART completion. */
    host_sim_set_uart_auto_complete(false);
    req = next_req();
    snprintf(payload, sizeof(payload), "EXECUTE|1|1");
    feed_payload(payload, SESSION, req, now);
    mission_step(now);
    collect_lines_no_complete(now, &b);
    assert(b.count == 0);
    /* Start TX, accept bytes, not complete. */
    route_service_tx_poll(now);
    route_service_tx_poll(now);
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_COUNTDOWN);
    assert(st.countdown_ms == 2000U);
    /* Complete ACK at 1100 -> deadline 3100. */
    host_sim_uart_complete_all();
    route_service_tx_poll(1100U);
    {
        char first[257];
        assert(host_sim_pop_tx_line(first, sizeof(first)));
        assert(strstr(first, "|OK|EXECUTE|1|1|countdown|2000|") != NULL);
    }
    mission_step(1100U);
    mission_get_status(1100U, &st);
    assert(st.state == MISSION_STATE_COUNTDOWN);
    assert(st.countdown_ms == 2000U);
    host_sim_set_uart_auto_complete(true);

    /* Duplicate EXECUTE returns current state/remaining without resetting. */
    request_one(payload, SESSION, req, 2000U, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|EXECUTE|1|1|countdown|1100|") != NULL);

    /* New run id during countdown is BUSY. */
    request_one("EXECUTE|1|2", SESSION, next_req(), 2000U, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|EXECUTE|BUSY|") != NULL);

    /* Route transaction during countdown is BUSY. */
    request_one("BEGIN|2|2|100|20000|CONTINUE", SESSION, next_req(), 2000U,
                rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|BEGIN|BUSY|") != NULL);
    request_one("COMMIT|1|61443", SESSION, next_req(), 2000U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|COMMIT|BUSY|") != NULL);
    request_one("CALIBRATE|SET_VERSION|2", SESSION, next_req(), 2000U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);

    /* RESULT during active task is BUSY. */
    request_one("RESULT|1|SUMMARY|0|8", SESSION, next_req(), 2000U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|RESULT|BUSY|") != NULL);

    /* STOP applies on motion cycle and converts countdown to cancelled. */
    req = next_req();
    snprintf(payload, sizeof(payload), "STOP|1");
    feed_payload(payload, SESSION, req, 2500U);
    collect_lines(2500U, &b);
    assert(b.count == 0);
    mission_step(2500U);
    mission_get_status(2500U, &st);
    assert(st.state == MISSION_STATE_CANCELLED);
    request_one(payload, SESSION, req, 2500U, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|STOP|1|cancelled|") != NULL);
    /* Deadline does not restart the cancelled task. */
    mission_step(3100U);
    mission_get_status(3100U, &st);
    assert(st.state == MISSION_STATE_CANCELLED);
    /* Repeat STOP with new request id keeps terminal state. */
    feed_payload("STOP|1", SESSION, next_req(), 3200U);
    mission_step(3200U);
    collect_lines(3200U, &b);
    assert(b.count >= 1);
    assert(strstr(b.lines[0], "|OK|STOP|1|cancelled|") != NULL);
    /* Old/unknown run ids. */
    request_one("STOP|99", SESSION, next_req(), 3200U, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|STOP|BAD_RUN|") != NULL);
    request_one("STOP|0", SESSION, next_req(), 3200U, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|STOP|BAD_RUN|") != NULL);

    /* Re-execute same route with new run_id after cancelled terminal. */
    request_one("EXECUTE|1|2", SESSION, next_req(), 3300U, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|EXECUTE|1|2|countdown|2000|") != NULL);
    /* ACK completed at now=3300 -> deadline 5300; check 1999/2000 boundary. */
    mission_step(3300U);
    mission_step(5299U);
    mission_get_status(5299U, &st);
    assert(st.state == MISSION_STATE_COUNTDOWN);
    assert(st.countdown_ms == 1U);
    mission_step(5300U);
    mission_get_status(5300U, &st);
    assert(st.state == MISSION_STATE_RUNNING);
    assert(st.countdown_ms == 0U);
    /* Old STOP for run 1 arrives after run 2 accepted -> STALE_RUN. */
    request_one("STOP|1", SESSION, next_req(), 5300U, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|STOP|STALE_RUN|") != NULL);
    /* Old run id EXECUTE after newer run accepted is BUSY (active task). */
    request_one("EXECUTE|1|1", SESSION, next_req(), 5300U, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|EXECUTE|BUSY|") != NULL);
    (void)frame;
}

/* Collect without pumping completion (used while UART is held). */
static void collect_lines_no_complete(uint32_t now, batch_t *batch)
{
    char line[257];
    memset(batch, 0, sizeof(*batch));
    while (host_sim_pop_tx_line(line, sizeof(line))) {
        if (batch->count < 40) {
            snprintf(batch->lines[batch->count], sizeof(batch->lines[0]), "%s",
                     line);
            batch->count++;
        }
    }
    (void)now;
}

static void test_ack_timeout_fault_and_recovery(void)
{
    char rsp[257];
    route_data_t r = make_line_route(1U, 0, 200U);
    mission_status_t st;
    uint32_t now = 500U;

    init_all();
    open_session(now);
    commit_route(1U, 2U, &r, now);
    host_sim_set_uart_auto_complete(false);
    feed_payload("EXECUTE|1|1", SESSION, next_req(), now);
    mission_step(now);
    route_service_tx_poll(now); /* start ACK */
    route_service_tx_poll(now); /* write accepted, not completed */
    route_service_tx_poll(now + 499U);
    mission_notify_ack_sent(1U, now + 499U);
    /* If ACK was not actually completed, the timeout must still fault at 500.
     * Re-test cleanly without notify. */
    init_all();
    open_session(now);
    commit_route(1U, 2U, &r, now);
    host_sim_set_uart_auto_complete(false);
    feed_payload("EXECUTE|1|1", SESSION, next_req(), now);
    mission_step(now);
    route_service_tx_poll(now);
    route_service_tx_poll(now);
    route_service_tx_poll(now + 499U);
    mission_get_status(now + 499U, &st);
    assert(st.state == MISSION_STATE_COUNTDOWN);
    route_service_tx_poll(now + 500U);
    host_sim_uart_discard_pending();
    mission_step(now + 500U);
    mission_get_status(now + 500U, &st);
    assert(st.state == MISSION_STATE_FAULT);
    assert(st.fault == MISSION_FAULT_TX_TIMEOUT);
    host_sim_set_uart_auto_complete(true);
    request_one("STATUS", SESSION, next_req(), now + 600U, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|STATUS|fault|1|1|-1|0|TX_TIMEOUT|") != NULL);
    request_one("RESULT|1|SUMMARY|0|8", SESSION, next_req(), now + 600U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|TX_TIMEOUT|") != NULL);
    /* Fault latch rejects new EXECUTE. */
    request_one("EXECUTE|1|2", SESSION, next_req(), now + 600U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|EXECUTE|FAULT|") != NULL);
    /* SAVE in fault state returns FAULT. */
    request_one("CALIBRATE|SAVE", SESSION, next_req(), now + 600U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|FAULT|") != NULL);
    /* CLEAR_FAULT + CHECK restores EXECUTE permission. */
    request_one("CALIBRATE|CLEAR_FAULT", SESSION, next_req(), now + 600U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|CLEAR_FAULT|") != NULL);
    request_one("EXECUTE|1|2", SESSION, next_req(), now + 600U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|EXECUTE|FAULT|") != NULL);
    request_one("CALIBRATE|CHECK", SESSION, next_req(), now + 600U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|CHECK|1|1|") != NULL);
    request_one("EXECUTE|1|2", SESSION, next_req(), now + 600U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|EXECUTE|1|2|countdown|2000|") != NULL);
}

static void test_busy_queue_and_stop_priority(void)
{
    char rsp[257];
    route_data_t r = make_line_route(1U, 0, 200U);
    mission_status_t st;
    uint32_t now = 1000U;
    uint8_t dummy[256];
    char line[257];
    batch_t b;
    int i;
    bool saw_stop = false;

    init_all();
    open_session(now);
    commit_route(1U, 2U, &r, now);

    /* Full serial_cmd_q makes COMMIT BUSY without replacing the active route. */
    host_sim_fill_cmd_queue();
    request_one("BEGIN|2|2|200|20000|CONTINUE", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|BEGIN|2|2|") != NULL);
    request_one("POINT|2|0|0|0|0|0", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    request_one("POINT|2|1|0|400|0|0", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    {
        route_data_t r2 = r;
        r2.route_id = 2U;
        r2.points[1].x_mm = 0;
        r2.points[1].y_mm = 400;
        r2.points[1].sample = 0U;
        r2.points[1].dwell_ms = 0U;
        uint32_t crc2 = route_store_crc16(&r2);
        char payload[64];
        snprintf(payload, sizeof(payload), "COMMIT|2|%lu",
                 (unsigned long)crc2);
        request_one(payload, SESSION, next_req(), now, rsp, sizeof(rsp));
        assert(strstr(rsp, "|ERR|COMMIT|BUSY|") != NULL);
    }
    host_sim_clear_cmd_queue();

    /* Execute route 1 and hold countdown. */
    request_one("EXECUTE|1|1", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|EXECUTE|1|1|countdown|2000|") != NULL);
    mission_step(now); /* process execute command, sets ack pending */
    /* Simulate ACK complete text not needed; call mission notify and enter countdown. */
    /* Actually send acked via tx? Simpler: status countdown pending ack, STOP works. */

    /* Fill tx_control queue completely. */
    memset(dummy, 0, sizeof(dummy));
    memcpy(dummy, "X\n", 2U);
    for (i = 0; i < 8; ++i) {
        assert(route_port_tx_control_put(dummy, 2U));
    }
    /* STOP still applied on next motion cycle despite full queue. */
    feed_payload("STOP|1", SESSION, next_req(), now + 100U);
    mission_step(now + 100U);
    mission_get_status(now + 100U, &st);
    assert(st.state == MISSION_STATE_CANCELLED);
    /* Response is deferred until control queue drains. */
    route_service_poll(now + 100U);
    for (i = 0; i < 40; ++i) {
        route_service_tx_poll(now + 100U);
        route_service_poll(now + 100U);
        while (host_sim_pop_tx_line(line, sizeof(line))) {
            if (strstr(line, "|OK|STOP|1|cancelled|") != NULL) {
                saw_stop = true;
            }
        }
    }
    assert(saw_stop);
    (void)b;
}

static void test_result_pagination_and_replacement(void)
{
    char rsp[257];
    route_data_t r = make_line_route(1U, 0, 200U);
    uint32_t now = 1000U;
    uint32_t t;
    int i;
    batch_t b;
    char line[257];

    init_all();
    open_session(now);
    commit_route(1U, 2U, &r, now);
    /* Execute and complete via virtual clock/motion. */
    request_one("EXECUTE|1|1", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|EXECUTE|1|1|") != NULL);
    mission_step(now);
    /* Now mission should be countdown with ack deadline now+2000. */
    {
        mission_status_t st;
        mission_get_status(now, &st);
        assert(st.state == MISSION_STATE_COUNTDOWN);
    }
    t = now;
    for (i = 0; i < 1400; ++i) {
        t += 10U;
        host_sim_step_motion(10U);
        mission_step(t);
        {
            mission_status_t st;
            mission_get_status(t, &st);
            if (st.state == MISSION_STATE_COMPLETED) {
                break;
            }
        }
    }
    {
        mission_status_t st;
        mission_get_status(t, &st);
        assert(st.state == MISSION_STATE_COMPLETED);
        assert(st.point_index == 1);
    }

    /* SUMMARY page. */
    request_one("RESULT|1|SUMMARY|0|8", SESSION, next_req(), t, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|RESULT|1|SUMMARY|ITEM|0|completed|NONE|2|0|") !=
           NULL);
    /* END frame is second response line. */
    feed_payload("RESULT|1|SUMMARY|0|8", SESSION, next_req(), t);
    collect_lines(t, &b);
    assert(b.count == 2);
    assert(strstr(b.lines[1], "|OK|RESULT|1|SUMMARY|END|1|1|") != NULL);
    /* SUMMARY offset==total returns END only. */
    request_one("RESULT|1|SUMMARY|1|8", SESSION, next_req(), t, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|RESULT|1|SUMMARY|END|1|1|") != NULL);
    request_one("RESULT|1|SUMMARY|2|8", SESSION, next_req(), t, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|RESULT|RANGE|") != NULL);

    /* TRACE page 0 limit 8 -> 8 items + END. */
    feed_payload("RESULT|1|TRACE|0|8", SESSION, next_req(), t);
    collect_lines(t, &b);
    assert(b.count >= 9);
    assert(strstr(b.lines[0], "|OK|RESULT|1|TRACE|ITEM|0|") != NULL);
    assert(strstr(b.lines[7], "|OK|RESULT|1|TRACE|ITEM|7|") != NULL);
    assert(strstr(b.lines[8], "|OK|RESULT|1|TRACE|END|8|") != NULL);
    {
        uint32_t total = 0U;
        char *p;
        for (p = strstr(b.lines[8], "|END|8|"); p != NULL;
             p = strstr(p + 1, "|END|8|")) {
            p = p + 7;
            total = (uint32_t)strtoul(p, NULL, 10);
            break;
        }
        assert(total > 0U);
    }
    /* Same page new request returns identical records. */
    {
        batch_t b2;
        feed_payload("RESULT|1|TRACE|0|8", SESSION, next_req(), t);
        collect_lines(t, &b2);
        assert(b2.count == b.count);
        for (i = 0; i < 9; ++i) {
            const char *p1 = strstr(b.lines[i], "|TRACE|ITEM|");
            const char *p2 = strstr(b2.lines[i], "|TRACE|ITEM|");
            if (i == 8) {
                p1 = strstr(b.lines[i], "|TRACE|END|");
                p2 = strstr(b2.lines[i], "|TRACE|END|");
            }
            assert(p1 != NULL && p2 != NULL);
            assert(strlen(p1) >= 5U && strlen(p2) >= 5U);
            assert(strlen(p1) == strlen(p2));
            assert(memcmp(p1, p2, strlen(p1) - 5U) == 0);
        }
        /* offset beyond total is RANGE. */
        request_one("RESULT|1|TRACE|999|8", SESSION, next_req(), t, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|ERR|RESULT|RANGE|") != NULL);
        request_one("RESULT|1|TRACE|0|9", SESSION, next_req(), t, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|ERR|RESULT|RANGE|") != NULL);
        request_one("RESULT|1|TRACE|0|0", SESSION, next_req(), t, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|ERR|RESULT|RANGE|") != NULL);
    }
    /* Invalid kind/run and empty samples. */
    request_one("RESULT|1|trace|0|8", SESSION, next_req(), t, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|RESULT|RANGE|") != NULL);
    request_one("RESULT|2|SUMMARY|0|8", SESSION, next_req(), t, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|RESULT|BAD_RUN|") != NULL);
    request_one("RESULT|1|SAMPLES|0|8", SESSION, next_req(), t, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|RESULT|1|SAMPLES|END|0|0|") != NULL);

    /* New COMMIT clears result; old run returns RESULT_CHANGED. */
    commit_route(2U, 2U, &(route_data_t){
        .route_id = 2U, .count = 2U, .speed_mm_s = 200U,
        .turn_rate_mdeg_s = 20000U, .policy = ROUTE_POLICY_CONTINUE,
        .points = {{0, 0, 0, 0}, {0, 800, 0, 0}}}, t + 10U);
    mission_step(t + 10U);
    request_one("RESULT|1|SUMMARY|0|8", SESSION, next_req(), t + 20U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|RESULT|RESULT_CHANGED|") != NULL);
    request_one("RESULT|1|TRACE|0|8", SESSION, next_req(), t + 20U, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|RESULT|RESULT_CHANGED|") != NULL);
    (void)line;
}

static void test_calibrate_dispatch_and_persistence_actions(void)
{
    char rsp[257];
    char rsp2[257];
    uint32_t now = 100U;

    init_all();
    open_session(now);
    request_one("CALIBRATE|GET|STATUS", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|GET|STATUS|") != NULL);
    request_one("CALIBRATE|BOGUS", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|BAD_ACTION|") != NULL);
    request_one("CALIBRATE|SET_VERSION|2", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|SET_VERSION|2|0|") != NULL);
    request_one("CALIBRATE|GET|STATUS", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|GET|STATUS|2|1|0|0|NONE|") != NULL);
    /* SAVE before CHECK -> INCOMPLETE. */
    request_persist("CALIBRATE|SAVE", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|INCOMPLETE|") != NULL);
    /* DIAG no saved page. */
    request_one("CALIBRATE|DIAG", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|DIAG|1|0|0|-1|00000000|0|0|") != NULL);
    /* CHECK restores calibrated=1; SAVE writes generation 1. */
    request_one("CALIBRATE|CHECK", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|CHECK|1|1|") != NULL);
    request_persist("CALIBRATE|SAVE", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|SAVE|1|1|") != NULL);
    /* Same content SAVE returns same generation/calibrated. */
    request_persist("CALIBRATE|SAVE", SESSION, next_req(), now, rsp2,
                    sizeof(rsp2));
    {
        const char *p1 = strstr(rsp, "|SAVE|");
        const char *p2 = strstr(rsp2, "|SAVE|");
        assert(p1 != NULL && p2 != NULL);
        p1 = strchr(p1 + 1, '|');
        p2 = strchr(p2 + 1, '|');
        {
            const char *e1 = strrchr(p1, '|');
            const char *e2 = strrchr(p2, '|');
            assert(e1 != NULL && e2 != NULL);
            assert((e1 - p1) == (e2 - p2));
            assert(memcmp(p1, p2, (size_t)(e1 - p1)) == 0);
        }
    }
    request_one("CALIBRATE|DIAG", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|DIAG|1|126|1|0|") != NULL);
    assert(strstr(rsp, "|1|0|2|1|1|0|NONE|") != NULL);
    /* DEFAULTS clears RAM only; LOAD restores saved state. */
    request_persist("CALIBRATE|DEFAULTS", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|DEFAULTS|0|") != NULL);
    request_persist("CALIBRATE|LOAD", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|LOAD|1|1|") != NULL);
    /* Fresh boot with no saved page -> LOAD NO_SAVED. */
    init_all();
    open_session(now);
    request_persist("CALIBRATE|LOAD", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|NO_SAVED|") != NULL);
    request_one("CALIBRATE|DIAG", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|DIAG|1|0|0|-1|00000000|0|0|") != NULL);

    /* Active task gating: GET/DIAG allowed, SET/SAVE/LOAD/DEFAULTS BUSY. */
    {
        route_data_t r = make_line_route(1U, 0, 200U);
        commit_route(1U, 2U, &r, now);
        request_one("EXECUTE|1|1", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|OK|EXECUTE|1|1|") != NULL);
        request_one("CALIBRATE|GET|STATUS", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|OK|CALIBRATE|GET|STATUS|") != NULL);
        request_one("CALIBRATE|DIAG", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|OK|CALIBRATE|DIAG|") != NULL);
        request_one("CALIBRATE|SAVE", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);
        request_one("CALIBRATE|LOAD", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);
        request_one("CALIBRATE|DEFAULTS", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);
        request_one("CALIBRATE|SET_MAP|1|2|3|4", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);
        request_one("CALIBRATE|STOP", SESSION, next_req(), now, rsp,
                    sizeof(rsp));
        assert(strstr(rsp, "|OK|CALIBRATE|STOP|1|") != NULL);
    }

    /* Calibration test active blocks route upload/execute. */
    init_all();
    open_session(now);
    host_sim_set_calibration_test_active(true);
    request_one("BEGIN|1|2|100|20000|CONTINUE", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|BEGIN|BUSY|") != NULL);
    request_one("CALIBRATE|SET_VERSION|3", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);
    request_one("CALIBRATE|GET|STATUS", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|GET|STATUS|") != NULL);
    request_one("CALIBRATE|SAVE", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);
}

static void test_status_query_retry_current_snapshot(void)
{
    route_data_t r = make_line_route(1U, 0, 200U);
    char rsp[257];
    char rsp2[257];
    uint32_t now = 1000U;
    uint32_t req;
    mission_status_t st;

    init_all();
    open_session(now);
    commit_route(1U, 2U, &r, now);
    request_one("EXECUTE|1|1", SESSION, next_req(), now, rsp, sizeof(rsp));
    mission_step(now);
    req = next_req();
    request_one("STATUS", SESSION, req, now + 100U, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|STATUS|countdown|1|1|-1|1900|NONE|1|") != NULL);
    mission_step(now + 1000U);
    mission_get_status(now + 1000U, &st);
    assert(st.state == MISSION_STATE_COUNTDOWN);
    request_one("STATUS", SESSION, req, now + 1000U, rsp2, sizeof(rsp2));
    assert(strstr(rsp2, "|OK|STATUS|countdown|1|1|-1|1000|NONE|1|") != NULL);
}

static void test_disconnect_reconnect_and_samples(void)
{
    route_data_t r = make_line_route(1U, 1, 200U);
    char rsp[257];
    uint32_t now = 1000U;
    uint32_t t;
    uint32_t i;
    mission_status_t st;
    batch_t b;

    init_all();
    open_session(now);
    commit_route(1U, 2U, &r, now);
    request_one("EXECUTE|1|1", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|EXECUTE|1|1|countdown|2000|") != NULL);
    mission_step(now);
    /* Simulate USB disconnect: no RX and no STATUS polling while running. */
    t = now;
    for (i = 0U; i < 500U; ++i) {
        t += 10U;
        host_sim_step_motion(10U);
        mission_step(t);
        mission_get_status(t, &st);
        if (st.state == MISSION_STATE_RUNNING) {
            break;
        }
    }
    assert(st.state == MISSION_STATE_RUNNING);
    /* Reconnect during running: zero session discovers current token/state. */
    request_one("STATUS", 0U, next_req(), t, rsp, sizeof(rsp));
    assert(strncmp(rsp, "@1|" SESSION_TEXT "|", 20) == 0);
    assert(strstr(rsp, "|OK|STATUS|running|1|1|") != NULL);
    /* RESULT during running is BUSY. */
    request_one("RESULT|1|SUMMARY|0|8", SESSION, next_req(), t, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|RESULT|BUSY|") != NULL);
    /* Continue autonomously with no serial traffic to completion. */
    for (i = 0U; i < 3000U; ++i) {
        t += 10U;
        host_sim_step_motion(10U);
        mission_step(t);
        mission_get_status(t, &st);
        if (st.state == MISSION_STATE_COMPLETED) {
            break;
        }
    }
    assert(st.state == MISSION_STATE_COMPLETED);
    /* Reconnect after completion on the same power cycle. */
    request_one("STATUS", 0U, next_req(), t, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|STATUS|completed|1|1|1|0|NONE|1|") != NULL);
    request_one("RESULT|1|SUMMARY|0|8", SESSION, next_req(), t, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|RESULT|1|SUMMARY|ITEM|0|completed|NONE|2|1|") !=
           NULL);
    feed_payload("RESULT|1|SAMPLES|0|8", SESSION, next_req(), t);
    collect_lines(t, &b);
    assert(b.count >= 2);
    assert(strstr(b.lines[0], "|OK|RESULT|1|SAMPLES|ITEM|0|1|") != NULL);
    {
        char copy[257];
        char *tok[24];
        int ntok = 0;
        char *p;
        char *bar;
        snprintf(copy, sizeof(copy), "%s", b.lines[0]);
        p = copy;
        while (ntok < 24) {
            tok[ntok++] = p;
            bar = strchr(p, '|');
            if (bar == NULL) {
                break;
            }
            *bar = '\0';
            p = bar + 1;
        }
        assert(ntok >= 21);
        assert(strcmp(tok[3], "OK") == 0);
        assert(strcmp(tok[4], "RESULT") == 0);
        assert(strcmp(tok[6], "SAMPLES") == 0);
        assert(strcmp(tok[7], "ITEM") == 0);
        assert(strcmp(tok[8], "0") == 0);
        assert(strcmp(tok[9], "1") == 0);
        assert((uint32_t)strtoul(tok[10], NULL, 10) > 2000U);
        assert(strcmp(tok[11], "0") == 0);
        assert((int32_t)strtol(tok[12], NULL, 10) >= 780 &&
               (int32_t)strtol(tok[12], NULL, 10) <= 800);
        assert(strcmp(tok[13], "90000") == 0);
        assert(strcmp(tok[14], "2048") == 0);
        assert(strcmp(tok[15], "500") == 0);
        assert(strcmp(tok[16], "OK") == 0);
        assert(strcmp(tok[17], "100") == 0);
        assert(strcmp(tok[18], "16900") == 0);
        assert(strcmp(tok[19], "OK") == 0);
    }
    assert(strstr(b.lines[1], "|OK|RESULT|1|SAMPLES|END|1|1|") != NULL);
    feed_payload("RESULT|1|TRACE|0|8", SESSION, next_req(), t);
    collect_lines(t, &b);
    assert(b.count >= 2);
    assert(strstr(b.lines[0], "|OK|RESULT|1|TRACE|ITEM|0|0|") != NULL);
}

static void test_telemetry_events(void)
{
    route_data_t r = make_line_route(1U, 0, 200U);
    char rsp[257];
    char line[257];
    uint32_t now = 1000U;
    int i;
    bool got_event = false;

    init_all();
    open_session(now);
    commit_route(1U, 2U, &r, now);
    request_one("EXECUTE|1|1", SESSION, next_req(), now, rsp, sizeof(rsp));
    mission_step(now);
    while (host_sim_pop_tx_line(line, sizeof(line))) {
        /* drain */
    }
    route_service_set_telemetry_enabled(true);
    for (i = 0; i < 4; ++i) {
        route_service_tx_poll(now);
        while (host_sim_pop_tx_line(line, sizeof(line))) {
            if (strstr(line, "|0|EVENT|STATE|") != NULL) {
                got_event = true;
            }
        }
    }
    assert(got_event);
    got_event = false;
    for (i = 0; i < 4; ++i) {
        route_service_tx_poll(now + 100U);
        while (host_sim_pop_tx_line(line, sizeof(line))) {
            if (strstr(line, "|0|EVENT|STATE|") != NULL) {
                got_event = true;
            }
        }
    }
    assert(!got_event);
    for (i = 0; i < 4; ++i) {
        route_service_tx_poll(now + 200U);
        while (host_sim_pop_tx_line(line, sizeof(line))) {
            if (strstr(line, "|0|EVENT|STATE|countdown|1|") != NULL) {
                got_event = true;
            }
        }
    }
    assert(got_event);
}

static void test_foreign_open_and_zero_status_session_rules(void)
{
    char rsp[257];
    char frame[260];
    batch_t b;
    uint64_t foreign = 0xAAAABBBBCCCCDDDDULL;
    uint32_t now = 100U;
    uint32_t same_status_req;

    init_all();
    /* Request ids are unique for the whole power cycle: zero-session STATUS
     * occupies request 1 and advances the global high-water mark. */
    feed_payload("STATUS", 0U, 1U, now);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strncmp(b.lines[0], "@1|0000000000000000|", 20) == 0);
    assert(strstr(b.lines[0], "|OK|STATUS|idle|") != NULL);
    request_one("OPEN", SESSION, 1U, now, rsp, sizeof(rsp));
    assert(strncmp(rsp, "@1|" SESSION_TEXT "|", 20) == 0);
    assert(strstr(rsp, "|ERR|OPEN|REQUEST_CONFLICT|") != NULL);
    /* Repeating the same read-only STATUS request id is still a snapshot
     * query and is not treated as a conflicting side-effect replay. */
    feed_payload("STATUS", 0U, 1U, now);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strstr(b.lines[0], "|OK|STATUS|idle|") != NULL);
    /* OPEN with the next request id succeeds. */
    request_one("OPEN", SESSION, 2U, now, rsp, sizeof(rsp));
    assert(strncmp(rsp, "@1|" SESSION_TEXT "|", 20) == 0);
    assert(strstr(rsp, "|OK|OPEN|idle|0|0|1|") != NULL);
    g_req = 2U;

    /* Foreign token high-id OPEN must not poison high-water/cache and its
     * SESSION_BUSY response must echo the requester token. */
    make_frame(frame, sizeof(frame), foreign, 1000U, "OPEN");
    host_sim_push_rx(frame);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strncmp(b.lines[0], "@1|AAAABBBBCCCCDDDD|", 20) == 0);
    assert(strstr(b.lines[0], "|ERR|OPEN|SESSION_BUSY|") != NULL);
    request_one("CALIBRATE|GET|STATUS", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|GET|STATUS|") != NULL);

    /* Wrong-session errors echo the request token so clients can match. */
    feed_payload("STATUS", foreign, next_req(), now);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strncmp(b.lines[0], "@1|AAAABBBBCCCCDDDD|", 20) == 0);
    assert(strstr(b.lines[0], "|ERR|STATUS|BAD_SESSION|") != NULL);
    feed_payload("BEGIN|2|2|100|20000|CONTINUE", foreign, next_req(), now);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strncmp(b.lines[0], "@1|AAAABBBBCCCCDDDD|", 20) == 0);
    assert(strstr(b.lines[0], "|ERR|BEGIN|BAD_SESSION|") != NULL);

    /* Same-id STATUS retry with the active session returns the current
     * snapshot instead of REQUEST_CONFLICT/STALE_REQUEST. */
    same_status_req = next_req();
    feed_payload("STATUS", SESSION, same_status_req, now);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strstr(b.lines[0], "|OK|STATUS|idle|0|0|") != NULL);
    feed_payload("STATUS", SESSION, same_status_req, now);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strstr(b.lines[0], "|OK|STATUS|idle|0|0|") != NULL);

    /* A zero-session STATUS with a high id also advances the global
     * high-water mark; smaller side-effect requests are stale and same-id
     * read-only STATUS retries remain available. */
    feed_payload("STATUS", 0U, 5000U, now);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strncmp(b.lines[0], "@1|" SESSION_TEXT "|", 20) == 0);
    assert(strstr(b.lines[0], "|OK|STATUS|idle|0|0|") != NULL);
    request_one("CALIBRATE|GET|STATUS", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|STALE_REQUEST|") != NULL);
    request_one("CALIBRATE|GET|STATUS", SESSION, 5000U, now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|REQUEST_CONFLICT|") != NULL);
    feed_payload("STATUS", 0U, 5000U, now);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strstr(b.lines[0], "|OK|STATUS|idle|0|0|") != NULL);
    g_req = 5000U;
    request_one("CALIBRATE|GET|STATUS", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|GET|STATUS|") != NULL);
    /* Zero-session STATUS colliding with a cached side-effect request id is
     * still a request-id conflict (uniqueness per power cycle). */
    feed_payload("STATUS", 0U, 2U, now);
    collect_lines(now, &b);
    assert(b.count == 1);
    assert(strstr(b.lines[0], "|ERR|STATUS|REQUEST_CONFLICT|") != NULL);
    /* Cached OPEN retry remains idempotent. */
    request_one("OPEN", SESSION, 2U, now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|OPEN|") != NULL);
}

static void test_diag_args_and_persistence_concurrency_guard(void)
{
    char rsp[257];
    char save_frame[260];
    char exec_frame[260];
    batch_t b;
    route_data_t r = make_line_route(1U, 0, 200U);
    uint32_t crc;
    uint32_t now = 1000U;
    uint32_t save_req;
    uint32_t exec_req;
    uint32_t dispatch_base;
    mission_status_t st;
    bool saw_exec_busy = false;
    bool saw_save_ok = false;
    int i;

    init_all();
    open_session(now);
    crc = commit_route(1U, 2U, &r, now);

    /* F4: DIAG takes zero arguments. */
    request_one("CALIBRATE|DIAG|extra", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|BAD_FRAME|") != NULL);
    request_one("CALIBRATE|DIAG", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|DIAG|") != NULL);

    /* F5 deterministic overlap: feed SAVE and EXECUTE together before the
     * motion thread gets a chance to execute SAVE. */
    dispatch_base = host_sim_cal_dispatch_count();
    save_req = next_req();
    make_frame(save_frame, sizeof(save_frame), SESSION, save_req,
               "CALIBRATE|SAVE");
    exec_req = next_req();
    make_frame(exec_frame, sizeof(exec_frame), SESSION, exec_req,
               "EXECUTE|1|1");
    host_sim_push_rx(save_frame);
    host_sim_push_rx(exec_frame);
    collect_lines(now, &b);
    for (i = 0; i < b.count; ++i) {
        if (strstr(b.lines[i], "|ERR|EXECUTE|BUSY|") != NULL) {
            saw_exec_busy = true;
        }
        if (strstr(b.lines[i], "|OK|CALIBRATE|SAVE|") != NULL) {
            saw_save_ok = true;
        }
    }
    assert(saw_exec_busy);
    assert(!saw_save_ok);
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_READY);
    assert(st.run_id == 0U);
    assert(host_sim_cal_dispatch_count() == dispatch_base);

    /* Entire persistence window blocks route/mission/calibration mutations. */
    request_one("BEGIN|2|2|100|20000|CONTINUE", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|BEGIN|BUSY|") != NULL);
    request_one("POINT|2|0|0|0|0|0", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|POINT|BUSY|") != NULL);
    {
        char payload[64];
        snprintf(payload, sizeof(payload), "COMMIT|1|%lu",
                 (unsigned long)crc);
        request_one(payload, SESSION, next_req(), now, rsp, sizeof(rsp));
        assert(strstr(rsp, "|ERR|COMMIT|BUSY|") != NULL);
    }
    request_one("EXECUTE|1|1", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|EXECUTE|BUSY|") != NULL);
    request_one("CALIBRATE|SET_VERSION|2", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);
    request_one("CALIBRATE|RESET", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);
    request_one("CALIBRATE|CHECK", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);
    request_one("CALIBRATE|DEFAULTS", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);
    request_one("CALIBRATE|LOAD", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);
    request_one("CALIBRATE|SAVE", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|ERR|CALIBRATE|BUSY|") != NULL);
    assert(host_sim_cal_dispatch_count() == dispatch_base);
    assert(!route_store_staging_present());
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_READY);
    assert(st.run_id == 0U);

    /* Read-only queries and STOP remain available during persistence. */
    request_one("STATUS", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|STATUS|ready|1|0|-1|0|NONE|1|") != NULL);
    request_one("CALIBRATE|GET|STATUS", SESSION, next_req(), now, rsp,
                sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|GET|STATUS|") != NULL);
    request_one("CALIBRATE|DIAG", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|DIAG|") != NULL);
    request_one("CALIBRATE|STOP", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|CALIBRATE|STOP|1|") != NULL);
    request_one("STOP|1", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|STOP|BAD_RUN|") != NULL);

    /* Motion thread executes SAVE; response arrives only after it finishes. */
    mission_step(now);
    assert(strcmp(host_sim_last_cal_action(), "SAVE") == 0);
    collect_lines(now, &b);
    saw_save_ok = false;
    for (i = 0; i < b.count; ++i) {
        if (strstr(b.lines[i], "|OK|CALIBRATE|SAVE|1|1|") != NULL) {
            saw_save_ok = true;
        }
    }
    assert(saw_save_ok);

    /* After persistence completes, a new request may start the mission. */
    request_one("EXECUTE|1|1", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|EXECUTE|1|1|countdown|2000|") != NULL);
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_COUNTDOWN);
    assert(st.run_id == 1U);
}

static void test_stop_response_priority_under_tx_saturation(void)
{
    route_data_t r = make_line_route(1U, 0, 200U);
    char rsp[257];
    char line[257];
    char first_stop[257];
    char second_stop[257];
    char frame[260];
    char save_stop_frame[260];
    uint8_t dummy[256];
    batch_t b;
    uint32_t now = 1000U;
    uint32_t stop_req_a;
    uint32_t stop_req_b;
    uint32_t stop_req_c;
    mission_status_t st;
    int i;

    init_all();
    open_session(now);
    commit_route(1U, 2U, &r, now);
    request_one("EXECUTE|1|1", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|EXECUTE|1|1|countdown|2000|") != NULL);
    mission_step(now);
    while (host_sim_pop_tx_line(line, sizeof(line))) {
        /* drain */
    }

    /* Saturate the 8-entry control queue and the 4-entry deferred ring using
     * real service responses while TX is not polled. */
    memset(dummy, 0, sizeof(dummy));
    memcpy(dummy, "D\n", 2U);
    for (i = 0; i < 8; ++i) {
        assert(route_port_tx_control_put(dummy, 2U));
    }
    for (i = 0; i < 6; ++i) {
        char payload[64];
        snprintf(payload, sizeof(payload), "CALIBRATE|GET|STATUS");
        make_frame(frame, sizeof(frame), SESSION, next_req(), payload);
        host_sim_push_rx(frame);
        route_service_poll(now);
    }
    {
        route_service_stats_t stats;
        route_service_get_stats(&stats);
        assert(stats.tx_control_dropped > 0U);
    }
    /* Ensure queued saturation produced no completed output yet. */
    assert(!host_sim_pop_tx_line(line, sizeof(line)));

    /* STOP action applies immediately on the motion cycle while the TX path
     * is saturated. */
    stop_req_a = next_req();
    make_frame(save_stop_frame, sizeof(save_stop_frame), SESSION, stop_req_a,
               "STOP|1");
    host_sim_push_rx(save_stop_frame);
    route_service_poll(now);
    mission_step(now + 10U);
    mission_get_status(now + 10U, &st);
    assert(st.state == MISSION_STATE_CANCELLED);
    route_service_poll(now + 10U);
    /* No STOP response in the shared queue path; it sits in the dedicated
     * priority slot and is not lost to saturation. */
    assert(!host_sim_pop_tx_line(line, sizeof(line)));

    /* A second STOP while the priority slot is occupied remains pending in
     * its pending-stop slot (single-slot backpressure, no drop). */
    stop_req_b = next_req();
    make_frame(frame, sizeof(frame), SESSION, stop_req_b, "STOP|1");
    host_sim_push_rx(frame);
    route_service_poll(now + 10U);
    mission_step(now + 20U);
    mission_get_status(now + 20U, &st);
    assert(st.state == MISSION_STATE_CANCELLED);
    route_service_poll(now + 20U);

    /* TX congestion release: STOP A is sent before any saturated queue item,
     * then STOP B is sent before the queue as well. */
    route_service_tx_poll(now + 20U);
    route_service_tx_poll(now + 20U);
    assert(host_sim_pop_tx_line(first_stop, sizeof(first_stop)));
    assert(strstr(first_stop, "|OK|STOP|1|cancelled|") != NULL);
    route_service_poll(now + 20U);
    route_service_tx_poll(now + 20U);
    route_service_tx_poll(now + 20U);
    assert(host_sim_pop_tx_line(second_stop, sizeof(second_stop)));
    assert(strstr(second_stop, "|OK|STOP|1|cancelled|") != NULL);
    assert(strcmp(first_stop, second_stop) != 0); /* different requests */

    /* Idempotent retry of STOP A returns the cached response and is also
     * prioritized over the still-saturated control queue. */
    host_sim_push_rx(save_stop_frame);
    route_service_poll(now + 30U);
    route_service_tx_poll(now + 30U);
    route_service_tx_poll(now + 30U);
    assert(host_sim_pop_tx_line(line, sizeof(line)));
    assert(strcmp(line, first_stop) == 0);
    /* No saturated queue item leaked out before the STOP responses. */
    assert(!host_sim_pop_tx_line(line, sizeof(line)));

    /* Priority frames still use the normal TX completion/timeout tracking:
     * no completion line appears until UART completion is accounted. */
    host_sim_set_uart_auto_complete(false);
    stop_req_c = next_req();
    make_frame(frame, sizeof(frame), SESSION, stop_req_c, "STOP|1");
    host_sim_push_rx(frame);
    route_service_poll(now + 40U);
    mission_step(now + 40U);
    route_service_poll(now + 40U);
    route_service_tx_poll(now + 40U);
    route_service_tx_poll(now + 40U);
    route_service_tx_poll(now + 400U);
    assert(!host_sim_pop_tx_line(line, sizeof(line)));
    host_sim_uart_complete_all();
    route_service_tx_poll(now + 410U);
    assert(host_sim_pop_tx_line(line, sizeof(line)));
    assert(strstr(line, "|OK|STOP|1|cancelled|") != NULL);
    host_sim_set_uart_auto_complete(true);
    host_sim_uart_discard_pending();
    (void)b;
    (void)second_stop;
}

static void test_debug_disabled_in_release_build(void)
{
    char rsp[257];
    char line[257];
    batch_t b;
    uint32_t now = 1000U;
    int i;

#if ROUTE_CAR_DEBUG
#error "release protocol test must not enable ROUTE_CAR_DEBUG"
#endif
    init_all();
    open_session(now);
    request_one("DEBUG|GET|UART", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|DEBUG|DEBUG_DISABLED|") != NULL);
    request_one("DEBUG|GET|BOOT", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|DEBUG|DEBUG_DISABLED|") != NULL);
    request_one("DEBUG|ON", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|DEBUG|DEBUG_DISABLED|") != NULL);
    request_one("DEBUG|OFF", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|DEBUG|DEBUG_DISABLED|") != NULL);
    request_one("DEBUG|BOGUS", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|ERR|DEBUG|DEBUG_DISABLED|") != NULL);

    /* Release build emits no periodic debug health frames. */
    route_service_set_telemetry_enabled(false);
    for (i = 0; i < 6; ++i) {
        uint32_t t = now + (uint32_t)i * 1000U;
        route_service_poll(t);
        route_service_tx_poll(t);
        while (host_sim_pop_tx_line(line, sizeof(line))) {
            assert(strstr(line, "|EVENT|DEBUG|HEALTH|") == NULL);
        }
    }
    /* Ordinary STATUS framing remains intact. */
    request_one("STATUS", SESSION, next_req(), now, rsp, sizeof(rsp));
    assert(strstr(rsp, "|OK|STATUS|idle|") != NULL);
    (void)b;
}

int main(void)
{
    test_crc_fixture();
    test_session_framing_and_resync();
    test_request_dedup_and_route_transaction();
    test_execute_countdown_ack_stop();
    test_ack_timeout_fault_and_recovery();
    test_busy_queue_and_stop_priority();
    test_result_pagination_and_replacement();
    test_calibrate_dispatch_and_persistence_actions();
    test_status_query_retry_current_snapshot();
    test_disconnect_reconnect_and_samples();
    test_telemetry_events();
    test_foreign_open_and_zero_status_session_rules();
    test_diag_args_and_persistence_concurrency_guard();
    test_stop_response_priority_under_tx_saturation();
    test_debug_disabled_in_release_build();
    puts("test_route_service PASS");
    return 0;
}
