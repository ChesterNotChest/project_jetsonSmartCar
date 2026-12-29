#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "host_sim.h"
#include "mission/polyline_mission.h"
#include "mission/result_store.h"
#include "mission/route_store.h"

static int32_t wrap180(int32_t a)
{
    a %= 360000;
    if (a > 180000) {
        a -= 360000;
    } else if (a < -180000) {
        a += 360000;
    }
    return a;
}

static int32_t abs_i(int32_t v)
{
    return v < 0 ? -v : v;
}

static void reset_all(void)
{
    host_sim_reset();
    route_store_init();
    mission_init();
}

static route_data_t make_route(uint32_t route_id, uint16_t count,
                               uint16_t speed, uint8_t policy,
                               const route_point_t *points)
{
    route_data_t r;
    memset(&r, 0, sizeof(r));
    r.route_id = route_id;
    r.count = count;
    r.speed_mm_s = speed;
    r.turn_rate_mdeg_s = 20000U;
    r.policy = policy;
    memcpy(r.points, points, sizeof(route_point_t) * count);
    return r;
}

static route_point_t wp(int32_t x, int32_t y, uint8_t sample, uint16_t dwell)
{
    route_point_t p;
    p.x_mm = x;
    p.y_mm = y;
    p.sample = sample;
    p.dwell_ms = dwell;
    p.reserved = 0U;
    return p;
}

static void commit_route(const route_data_t *route, uint32_t now_ms)
{
    uint16_t i;
    uint32_t crc;
    route_store_result_t rr;

    rr = route_store_begin(route->route_id, route->count, route->speed_mm_s,
                           route->turn_rate_mdeg_s, route->policy, now_ms);
    assert(rr == ROUTE_STORE_OK);
    for (i = 0U; i < route->count; ++i) {
        rr = route_store_point(route->route_id, i, route->points[i].x_mm,
                               route->points[i].y_mm, route->points[i].sample,
                               route->points[i].dwell_ms, now_ms);
        assert(rr == ROUTE_STORE_OK);
    }
    crc = route_store_crc16(route);
    assert(route_store_commit(route->route_id, crc, now_ms) == ROUTE_STORE_OK);
    assert(mission_on_route_committed(route->route_id, crc));
    mission_step(now_ms);
}

static mission_execute_result_t start_run(uint32_t route_id, uint32_t run_id,
                                          uint32_t now_ms, bool ack)
{
    mission_execute_info_t info;
    mission_execute_result_t mr =
        mission_accept_execute(route_id, run_id, now_ms, &info);
    if (mr != MISSION_EXEC_OK) {
        return mr;
    }
    assert(info.route_id == route_id && info.run_id == run_id);
    if (ack) {
        assert(info.state == MISSION_STATE_COUNTDOWN);
        assert(info.countdown_ms == 2000U);
        mission_notify_ack_sent(run_id, now_ms);
    }
    mission_step(now_ms);
    return MISSION_EXEC_OK;
}

static mission_state_t advance_auto(uint32_t *now_ms, uint32_t max_steps,
                                    uint32_t *steps_out)
{
    uint32_t i;
    mission_state_t state = mission_get_state();
    for (i = 0U; i < max_steps; ++i) {
        if (state != MISSION_STATE_COUNTDOWN &&
            state != MISSION_STATE_RUNNING) {
            break;
        }
        host_sim_step_motion(10U);
        *now_ms += 10U;
        mission_step(*now_ms);
        state = mission_get_state();
    }
    if (steps_out != NULL) {
        *steps_out = i;
    }
    return state;
}



static void test_line_and_l_routes(void)
{
    route_point_t pts[3];
    route_data_t r;
    uint32_t now = 1000U;
    mission_status_t st;
    result_summary_t summary;
    trace_record_t first;
    trace_record_t last;
    uint32_t count = 0U;
    uint32_t total = 0U;
    int32_t x;
    int32_t y;
    int32_t h;
    uint32_t i;

    reset_all();
    pts[0] = wp(0, 0, 0, 0);
    pts[1] = wp(0, 800, 0, 0);
    r = make_route(1U, 2U, 200U, (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    commit_route(&r, now);
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_READY);
    assert(st.route_id == 1U && st.run_id == 0U && st.point_index == -1);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_COUNTDOWN);
    assert(st.countdown_ms == 2000U);
    assert(result_store_trace_count() == 1U);
    assert(result_store_read_trace_page(0U, 1U, &first, &count, &total));
    assert(first.timestamp_ms == 0U && first.x_mm == 0 && first.y_mm == 0 &&
           first.heading_mdeg == 90000);
    /* Inject a run max control interval and verify summary capture. */
    host_sim_set_dt_stats(12345U, false);
    assert(advance_auto(&now, 2000U, NULL) == MISSION_STATE_COMPLETED);
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_COMPLETED);
    assert(st.point_index == 1);
    host_sim_get_pose(&x, &y, &h);
    assert(abs_i(y - 800) <= 20);
    assert(abs_i(x) <= 20);
    assert(abs_i(wrap180(90000 - h)) <= 3000);
    assert(result_store_get_summary(&summary));
    assert(summary.state == MISSION_STATE_COMPLETED);
    assert(summary.fault == MISSION_FAULT_NONE);
    assert(summary.reached_count == 2U);
    assert(summary.sample_count == 0U);
    assert(summary.trace_count >= 2U);
    assert(summary.max_control_interval_us == 12345U);
    assert(summary.calibration_version == 1U);
    assert(result_store_read_trace_page(summary.trace_count - 1U, 1U, &last,
                                        &count, &total));
    assert(last.x_mm == x && last.y_mm == y && last.heading_mdeg == h);
    /* Trace timestamps are monotonic. */
    {
        trace_record_t page[8];
        uint32_t off = 0U;
        uint32_t prev = 0U;
        bool have_prev = false;
        while (off < total) {
            uint32_t n = 0U;
            assert(result_store_read_trace_page(off, 8U, page, &n, &total));
            assert(n > 0U);
            for (i = 0U; i < n; ++i) {
                if (have_prev) {
                    assert(page[i].timestamp_ms >= prev);
                }
                prev = page[i].timestamp_ms;
                have_prev = true;
            }
            off += n;
        }
    }

    /* L route: segment 1 heading 90000, segment 2 target heading 0. */
    reset_all();
    now = 1000U;
    pts[0] = wp(0, 0, 0, 0);
    pts[1] = wp(0, 800, 0, 0);
    pts[2] = wp(800, 800, 0, 0);
    r = make_route(1U, 3U, 200U, (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    {
        bool moved_x = false;
        int32_t hx;
        uint32_t step;
        for (step = 0U; step < 3000U; ++step) {
            host_sim_step_motion(10U);
            now += 10U;
            mission_step(now);
            host_sim_get_pose(&x, &y, &hx);
            if (!moved_x && x > 2) {
                moved_x = true;
                assert(y > 760);
                assert(abs_i(wrap180(0 - hx)) <= 3000);
            }
            if (mission_get_state() == MISSION_STATE_COMPLETED) {
                break;
            }
        }
        assert(moved_x);
    }
    assert(mission_get_state() == MISSION_STATE_COMPLETED);
    host_sim_get_pose(&x, &y, &h);
    assert(abs_i(x - 800) <= 20);
    assert(abs_i(y - 800) <= 20);
    assert(abs_i(wrap180(0 - h)) <= 3000);
    assert(result_store_get_summary(&summary));
    assert(summary.reached_count == 3U);

    /* Four-point loop with a diagonal final segment (negative coordinates). */
    reset_all();
    now = 500U;
    {
        route_point_t pts4[4];
        pts4[0] = wp(0, 0, 0, 0);
        pts4[1] = wp(0, 600, 0, 0);
        pts4[2] = wp(600, 600, 0, 0);
        pts4[3] = wp(0, 0, 0, 0);
        r = make_route(1U, 4U, 200U, (uint8_t)ROUTE_POLICY_CONTINUE, pts4);
        commit_route(&r, now);
        assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
        assert(advance_auto(&now, 5000U, NULL) == MISSION_STATE_COMPLETED);
        host_sim_get_pose(&x, &y, &h);
        assert(abs_i(x) <= 20 && abs_i(y) <= 20);
        assert(abs_i(wrap180(225000 - h)) <= 3000);
        assert(result_store_get_summary(&summary));
        assert(summary.reached_count == 4U);
    }
}

static void test_countdown_wrap_and_duplicate_execute(void)
{
    route_point_t pts[2];
    route_data_t r;
    uint32_t t0 = 0xFFFFFF00U;
    uint32_t t;
    mission_status_t st;
    mission_execute_info_t info;
    trace_record_t rec;
    uint32_t count = 0U;
    uint32_t total = 0U;

    reset_all();
    pts[0] = wp(0, 0, 0, 0);
    pts[1] = wp(0, 400, 0, 0);
    r = make_route(1U, 2U, 200U, (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    commit_route(&r, t0 - 100U);
    assert(mission_accept_execute(1U, 1U, t0, &info) == MISSION_EXEC_OK);
    assert(info.countdown_ms == 2000U);
    mission_notify_ack_sent(1U, t0);
    mission_step(t0);
    mission_get_status(t0, &st);
    assert(st.state == MISSION_STATE_COUNTDOWN);
    assert(st.countdown_ms == 2000U);
    t = t0 + 1999U;
    mission_step(t);
    mission_get_status(t, &st);
    assert(st.state == MISSION_STATE_COUNTDOWN);
    assert(st.countdown_ms == 1U);
    /* Duplicate execute does not reset the first deadline. */
    assert(mission_accept_execute(1U, 1U, t, &info) == MISSION_EXEC_OK);
    assert(info.state == MISSION_STATE_COUNTDOWN);
    assert(info.countdown_ms == 1U);
    t = t0 + 2000U; /* wraps uint32 */
    assert(t < t0);
    mission_step(t);
    mission_get_status(t, &st);
    assert(st.state == MISSION_STATE_RUNNING);
    assert(st.countdown_ms == 0U);
    /* Start point timestamp 0 and first running trace timestamp 2000. */
    assert(result_store_trace_count() >= 2U);
    assert(result_store_read_trace_page(0U, 1U, &rec, &count, &total));
    assert(rec.timestamp_ms == 0U && rec.x_mm == 0 && rec.y_mm == 0 &&
           rec.heading_mdeg == 90000);
    assert(result_store_read_trace_page(1U, 1U, &rec, &count, &total));
    assert(rec.timestamp_ms == 2000U);
    /* Advance a little and ensure duplicate still returns current state. */
    t += 500U;
    host_sim_step_motion(10U);
    mission_step(t);
    assert(mission_accept_execute(1U, 1U, t, &info) == MISSION_EXEC_OK);
    assert(info.state == MISSION_STATE_RUNNING);
    assert(info.countdown_ms == 0U);
}

static void test_pending_ack_stop_and_tx_fault(void)
{
    route_point_t pts[2];
    route_data_t r;
    uint32_t now = 1000U;
    uint32_t token = 0U;
    mission_status_t st;
    result_summary_t summary;
    trace_record_t rec;
    uint32_t count = 0U;
    uint32_t total = 0U;

    /* STOP while pending ACK clears the pending start. */
    reset_all();
    pts[0] = wp(0, 0, 0, 0);
    pts[1] = wp(0, 400, 0, 0);
    r = make_route(1U, 2U, 200U, (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    commit_route(&r, now);
    {
        mission_execute_info_t info;
        assert(mission_accept_execute(1U, 1U, now, &info) == MISSION_EXEC_OK);
        mission_step(now); /* processes execute, keeps parking */
        mission_get_status(now, &st);
        assert(st.state == MISSION_STATE_COUNTDOWN);
        assert(st.countdown_ms == 2000U);
        assert(mission_request_stop(1U, &token) == MISSION_STOP_OK);
        mission_step(now + 100U);
        {
            mission_state_t applied = MISSION_STATE_IDLE;
            assert(mission_stop_applied(token, &applied));
            assert(applied == MISSION_STATE_CANCELLED);
        }
        mission_get_status(now + 100U, &st);
        assert(st.state == MISSION_STATE_CANCELLED);
        mission_notify_ack_sent(1U, now + 200U);
        mission_step(now + 2000U);
        assert(mission_get_state() == MISSION_STATE_CANCELLED);
        assert(result_store_get_summary(&summary));
        assert(summary.state == MISSION_STATE_CANCELLED);
        assert(summary.fault == MISSION_FAULT_NONE);
        assert(summary.reached_count == 0U);
        assert(result_store_read_trace_page(0U, 1U, &rec, &count, &total));
        assert(rec.timestamp_ms == 0U && rec.x_mm == 0 && rec.y_mm == 0 &&
               rec.heading_mdeg == 90000);
        assert(mission_request_stop(1U, &token) == MISSION_STOP_OK);
    }

    /* ACK failure enters TX_TIMEOUT fault and latches it. */
    reset_all();
    now = 2000U;
    commit_route(&r, now);
    {
        mission_execute_info_t info;
        mission_execute_info_t info2;
        uint32_t stop_before;
        assert(mission_accept_execute(1U, 1U, now, &info) == MISSION_EXEC_OK);
        mission_step(now);
        stop_before = host_sim_stop_command_count();
        assert(stop_before > 0U);
        mission_notify_ack_failed(1U, now + 500U);
        mission_step(now + 500U);
        mission_get_status(now + 500U, &st);
        assert(st.state == MISSION_STATE_FAULT);
        assert(st.fault == MISSION_FAULT_TX_TIMEOUT);
        assert(result_store_get_summary(&summary));
        assert(summary.state == MISSION_STATE_FAULT);
        assert(summary.fault == MISSION_FAULT_TX_TIMEOUT);
        assert(mission_accept_execute(1U, 2U, now + 600U, &info2) ==
               MISSION_EXEC_FAULT);
        /* COMMIT keeps the fault latch and still updates the active route. */
        {
            route_point_t p2[2];
            route_data_t r2;
            p2[0] = wp(0, 0, 0, 0);
            p2[1] = wp(0, 600, 0, 0);
            r2 = make_route(2U, 2U, 200U, (uint8_t)ROUTE_POLICY_CONTINUE, p2);
            commit_route(&r2, now + 700U);
            assert(mission_get_state() == MISSION_STATE_FAULT);
            assert(mission_accept_execute(2U, 2U, now + 700U, &info2) ==
                   MISSION_EXEC_FAULT);
        }
        /* CLEAR_FAULT alone is not enough until CHECK reports calibrated. */
        mission_on_calibration_fault_cleared();
        assert(mission_get_state() == MISSION_STATE_READY);
        assert(mission_accept_execute(2U, 2U, now + 800U, &info2) ==
               MISSION_EXEC_FAULT);
        mission_on_calibration_checked(true);
        assert(mission_accept_execute(2U, 2U, now + 900U, &info2) ==
               MISSION_EXEC_OK);
        /* Not calibrated blocks new runs. */
        reset_all();
        now = 3000U;
        commit_route(&r, now);
        host_sim_set_calibration(false, 2U, MISSION_FAULT_NONE);
        assert(mission_accept_execute(1U, 1U, now, &info2) ==
               MISSION_EXEC_NOT_CALIBRATED);
        host_sim_set_calibration(true, 2U, MISSION_FAULT_WHEEL_NO_COUNT);
        assert(mission_accept_execute(1U, 1U, now, &info2) == MISSION_EXEC_FAULT);
    }
}

static void test_stop_while_running(void)
{
    route_point_t pts[3];
    route_data_t r;
    uint32_t now = 1000U;
    uint32_t token = 0U;
    uint32_t i;
    mission_state_t applied = MISSION_STATE_IDLE;
    result_summary_t summary;
    trace_record_t rec;
    uint32_t count = 0U;
    uint32_t total = 0U;
    int32_t x;
    int32_t y;
    int32_t h;

    reset_all();
    pts[0] = wp(0, 0, 0, 0);
    pts[1] = wp(0, 800, 0, 0);
    pts[2] = wp(800, 800, 0, 0);
    r = make_route(1U, 3U, 200U, (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 300U; ++i) {
        host_sim_step_motion(10U);
        now += 10U;
        mission_step(now);
        if (mission_get_state() == MISSION_STATE_RUNNING) {
            break;
        }
    }
    /* Advance into the first drive, then cancel. */
    for (i = 0U; i < 100U; ++i) {
        host_sim_step_motion(10U);
        now += 10U;
        mission_step(now);
    }
    {
        uint32_t stop_before = host_sim_stop_command_count();
        assert(mission_request_stop(1U, &token) == MISSION_STOP_OK);
        mission_step(now + 10U);
        assert(host_sim_stop_command_count() > stop_before);
        assert(mission_stop_applied(token, &applied));
        assert(applied == MISSION_STATE_CANCELLED);
        assert(mission_get_state() == MISSION_STATE_CANCELLED);
        assert(result_store_get_summary(&summary));
        assert(summary.state == MISSION_STATE_CANCELLED);
        assert(summary.fault == MISSION_FAULT_NONE);
        assert(summary.reached_count == 1U);
        assert(result_store_read_trace_page(summary.trace_count - 1U, 1U,
                                            &rec, &count, &total));
        host_sim_get_pose(&x, &y, &h);
        assert(rec.x_mm == x && rec.y_mm == y && rec.heading_mdeg == h);
    }
}

static void test_sampling_order_timeout_and_policy(void)
{
    route_point_t pts[2];
    route_data_t r;
    uint32_t now;
    uint32_t i;
    mission_status_t st;
    result_summary_t summary;
    sample_record_t sample;
    uint32_t count = 0U;
    uint32_t total = 0U;
    mission_sample_job_t job;
    uint32_t arrival_time;
    uint32_t drive_time;
    int32_t x;
    int32_t y;
    int32_t h;

    /* Dwell and sampling start after 200 ms settle + 500 ms dwell. */
    reset_all();
    host_sim_set_auto_motion(false);
    now = 1000U;
    pts[0] = wp(0, 0, 0, 0);
    pts[1] = wp(0, 800, 1, 500);
    r = make_route(1U, 2U, 200U, (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 1000U; ++i) {
        now += 10U;
        mission_step(now);
        if (host_sim_last_straight_speed() > 0) {
            break;
        }
    }
    drive_time = now;
    assert(drive_time != 0U && host_sim_last_straight_speed() == 50);
    for (i = 1U; i <= 30U; ++i) {
        now += 10U;
        mission_step(now);
        assert(host_sim_last_straight_speed() == 50 + (int32_t)i * 5);
    }
    assert(host_sim_last_straight_speed() == 200);
    host_sim_set_pose(0, 800, 90000);
    now += 10U;
    mission_step(now);
    arrival_time = now;
    assert(mission_get_state() == MISSION_STATE_RUNNING);
    for (i = 0U; i < 69U; ++i) {
        now += 10U;
        mission_step(now);
    }
    /* 690 ms after arrival: still in DWELL (200 settle + 500 dwell). */
    assert(now - arrival_time == 690U);
    assert(host_sim_sample_submit_count() == 0U);
    now += 10U;
    mission_step(now);
    assert(host_sim_sample_submit_count() == 1U);
    assert(host_sim_last_sample_job(&job));
    assert(job.run_id == 1U && job.point_index == 1U);
    assert(job.timestamp_ms == now - 1000U);
    assert(job.x_mm == 0 && job.y_mm == 800 && job.heading_mdeg == 90000);
    now += 10U;
    mission_step(now);
    assert(mission_get_state() == MISSION_STATE_COMPLETED);
    assert(result_store_get_summary(&summary));
    assert(summary.state == MISSION_STATE_COMPLETED);
    assert(summary.fault == MISSION_FAULT_NONE);
    assert(summary.reached_count == 2U);
    assert(summary.sample_count == 1U);
    assert(result_store_read_sample_page(0U, 8U, &sample, &count, &total));
    assert(count == 1U && total == 1U);
    assert(sample.run_id == 1U);
    assert(sample.point_index == 1U);
    assert(sample.timestamp_ms == job.timestamp_ms);
    assert(sample.x_mm == 0 && sample.y_mm == 800 &&
           sample.heading_mdeg == 90000);
    assert(sample.gas_adc == 2048 && sample.gas_permille == 500);
    assert(sample.gas_quality == (uint8_t)SAMPLE_QUALITY_OK);
    assert(sample.pm_adc == 100 && sample.pm_course_milli == 16900);
    assert(sample.pm_quality == (uint8_t)SAMPLE_QUALITY_OK);
    assert(sample.flags == SAMPLE_FLAG_COURSE_UNCONFIGURED);
    assert(host_sim_sample_cancel_calls() == 0U);
    assert(host_sim_sample_pending_count() == 0U);

    /* Budget timeout records TIMEOUT and CONTINUE completes; late result is
     * discarded. */
    reset_all();
    host_sim_set_auto_motion(false);
    host_sim_set_sample_auto(false);
    now = 1000U;
    pts[0] = wp(0, 0, 0, 0);
    pts[1] = wp(0, 800, 1, 0);
    r = make_route(1U, 2U, 200U, (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 1000U; ++i) {
        now += 10U;
        mission_step(now);
        if (host_sim_last_straight_speed() > 0) {
            break;
        }
    }
    host_sim_set_pose(0, 800, 90000);
    now += 10U;
    mission_step(now);
    /* Advance settle 200 ms; sample dispatch occurs at +200 ms. */
    for (i = 0U; i < 20U; ++i) {
        now += 10U;
        mission_step(now);
    }
    assert(host_sim_sample_submit_count() == 1U);
    assert(host_sim_last_sample_job(&job));
    /* Inject a stale result while waiting: it must be ignored. */
    {
        mission_sample_result_t stale;
        memset(&stale, 0, sizeof(stale));
        stale.run_id = 999U;
        stale.point_index = 1U;
        stale.job_seq = job.job_seq;
        stale.gas_quality = (uint8_t)SAMPLE_QUALITY_OK;
        stale.pm_quality = (uint8_t)SAMPLE_QUALITY_OK;
        assert(host_sim_push_sample_result(&stale));
        now += 10U;
        mission_step(now);
        assert(mission_get_state() == MISSION_STATE_RUNNING);
        assert(result_store_sample_count() == 0U);
    }
    /* Advance to 990 ms after dispatch: still within the 1000 ms budget. */
    for (i = 0U; i < 98U; ++i) {
        now += 10U;
        mission_step(now);
    }
    assert(result_store_sample_count() == 0U);
    now += 10U;
    mission_step(now);
    assert(result_store_sample_count() == 1U);
    assert(mission_get_state() == MISSION_STATE_COMPLETED);
    assert(result_store_get_summary(&summary));
    assert(summary.state == MISSION_STATE_COMPLETED);
    assert(summary.fault == MISSION_FAULT_NONE);
    assert(summary.sample_count == 1U);
    assert(host_sim_sample_cancel_calls() == 1U);
    {
        uint32_t cr = 0U;
        uint32_t cj = 0U;
        assert(host_sim_last_sample_cancel(&cr, &cj));
        assert(cr == 1U && cj == job.job_seq);
    }
    assert(host_sim_sample_pending_count() == 0U);
    assert(result_store_read_sample_page(0U, 8U, &sample, &count, &total));
    assert(sample.gas_adc == -1 && sample.gas_permille == -1);
    assert(sample.gas_quality == (uint8_t)SAMPLE_QUALITY_TIMEOUT);
    assert(sample.pm_adc == -1 && sample.pm_course_milli == -1);
    assert(sample.pm_quality == (uint8_t)SAMPLE_QUALITY_TIMEOUT);
    /* Late matching result after timeout is discarded. */
    {
        mission_sample_result_t late;
        memset(&late, 0, sizeof(late));
        late.run_id = 1U;
        late.point_index = 1U;
        late.job_seq = job.job_seq;
        late.gas_adc = 123;
        late.gas_permille = 30;
        late.gas_quality = (uint8_t)SAMPLE_QUALITY_OK;
        late.pm_adc = 100;
        late.pm_course_milli = 16900;
        late.pm_quality = (uint8_t)SAMPLE_QUALITY_OK;
        assert(host_sim_push_sample_result(&late));
        mission_step(now + 10U);
        assert(result_store_sample_count() == 1U);
    }

    /* STOP policy turns a timeout into SAMPLE_TIMEOUT fault. */
    reset_all();
    host_sim_set_auto_motion(false);
    host_sim_set_sample_auto(false);
    now = 1000U;
    r = make_route(1U, 2U, 200U, (uint8_t)ROUTE_POLICY_STOP, pts);
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 1000U; ++i) {
        now += 10U;
        mission_step(now);
        if (host_sim_last_straight_speed() > 0) {
            break;
        }
    }
    host_sim_set_pose(0, 800, 90000);
    now += 10U;
    mission_step(now);
    {
        uint32_t stop_before = host_sim_stop_command_count();
        for (i = 0U; i < 1000U; ++i) {
            now += 10U;
            mission_step(now);
            if (mission_get_state() == MISSION_STATE_FAULT) {
                break;
            }
        }
        assert(host_sim_stop_command_count() > stop_before);
    }
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_FAULT);
    assert(st.fault == MISSION_FAULT_SAMPLE_TIMEOUT);
    assert(result_store_get_summary(&summary));
    assert(summary.state == MISSION_STATE_FAULT);
    assert(summary.fault == MISSION_FAULT_SAMPLE_TIMEOUT);
    assert(summary.reached_count == 2U);
    assert(summary.sample_count == 1U);
    assert(result_store_read_sample_page(0U, 8U, &sample, &count, &total));
    assert(sample.gas_quality == (uint8_t)SAMPLE_QUALITY_TIMEOUT);

    /* STOP policy with INVALID reading. */
    reset_all();
    host_sim_set_auto_motion(false);
    now = 1000U;
    host_sim_set_sample_default(-1, -1, (uint8_t)SAMPLE_QUALITY_INVALID, 100,
                                16900, (uint8_t)SAMPLE_QUALITY_OK,
                                MISSION_FAULT_NONE);
    r = make_route(1U, 2U, 200U, (uint8_t)ROUTE_POLICY_STOP, pts);
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 1000U; ++i) {
        now += 10U;
        mission_step(now);
        if (host_sim_last_straight_speed() > 0) {
            break;
        }
    }
    host_sim_set_pose(0, 800, 90000);
    now += 10U;
    mission_step(now);
    for (i = 0U; i < 300U; ++i) {
        now += 10U;
        mission_step(now);
        if (mission_get_state() == MISSION_STATE_FAULT) {
            break;
        }
    }
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_FAULT);
    assert(st.fault == MISSION_FAULT_SAMPLE_INVALID);
    assert(result_store_get_summary(&summary));
    assert(summary.fault == MISSION_FAULT_SAMPLE_INVALID);

    /* Capacity: 128 prefilled records produce SAMPLE_CAPACITY under STOP. */
    reset_all();
    host_sim_set_auto_motion(false);
    now = 1000U;
    r = make_route(1U, 2U, 200U, (uint8_t)ROUTE_POLICY_STOP, pts);
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 128U; ++i) {
        sample_record_t fill;
        memset(&fill, 0, sizeof(fill));
        fill.run_id = 1U;
        fill.timestamp_ms = i;
        fill.gas_adc = 100;
        fill.pm_adc = 100;
        assert(result_store_append_sample(&fill));
    }
    assert(result_store_sample_count() == 128U);
    for (i = 0U; i < 1000U; ++i) {
        now += 10U;
        mission_step(now);
        if (host_sim_last_straight_speed() > 0) {
            break;
        }
    }
    host_sim_set_pose(0, 800, 90000);
    now += 10U;
    mission_step(now);
    for (i = 0U; i < 100U; ++i) {
        now += 10U;
        mission_step(now);
        if (mission_get_state() == MISSION_STATE_FAULT) {
            break;
        }
    }
    assert(mission_get_state() == MISSION_STATE_FAULT);
    mission_get_status(now, &st);
    assert(st.fault == MISSION_FAULT_SAMPLE_CAPACITY);
    assert(result_store_get_summary(&summary));
    assert(summary.records_truncated == 1U);
    assert(summary.sample_count == 128U);
    assert(host_sim_sample_submit_count() == 0U);
    (void)x;
    (void)y;
    (void)h;
}

static void test_sample_cancel_and_next_job(void)
{
    route_point_t pts[2];
    route_data_t r;
    uint32_t now;
    uint32_t i;
    uint32_t token = 0U;
    uint32_t cancel_run = 0U;
    uint32_t cancel_job = 0U;
    uint32_t pending_run = 0U;
    uint32_t pending_job = 0U;
    mission_sample_job_t job;
    mission_sample_result_t res;
    result_summary_t summary;

    /* STOP while a sample job is in flight cancels it and clears the
     * sampler occupancy so the next run's job is not blocked. */
    reset_all();
    host_sim_set_auto_motion(false);
    host_sim_set_sample_auto(false);
    now = 1000U;
    pts[0] = wp(0, 0, 0, 0);
    pts[1] = wp(0, 800, 1, 0);
    r = make_route(1U, 2U, 200U, (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 1000U; ++i) {
        now += 10U;
        mission_step(now);
        if (host_sim_last_straight_speed() > 0) {
            break;
        }
    }
    assert(host_sim_last_straight_speed() > 0);
    host_sim_set_pose(0, 800, 90000);
    now += 10U;
    mission_step(now);
    for (i = 0U; i < 20U; ++i) {
        now += 10U;
        mission_step(now);
    }
    assert(host_sim_sample_submit_count() == 1U);
    assert(host_sim_sample_pending_count() == 1U);
    assert(host_sim_last_sample_job(&job));
    assert(job.run_id == 1U);
    assert(host_sim_sample_cancel_calls() == 0U);

    assert(mission_request_stop(1U, &token) == MISSION_STOP_OK);
    now += 10U;
    mission_step(now);
    assert(mission_get_state() == MISSION_STATE_CANCELLED);
    assert(host_sim_sample_cancel_calls() == 1U);
    assert(host_sim_last_sample_cancel(&cancel_run, &cancel_job));
    assert(cancel_run == 1U && cancel_job == job.job_seq);
    assert(host_sim_sample_pending_count() == 0U);
    assert(result_store_get_summary(&summary));
    assert(summary.state == MISSION_STATE_CANCELLED);
    assert(summary.sample_count == 0U);

    /* The canceled job is removed from the virtual sampling queue; a new run
     * dispatches and completes its own job without being blocked or credited
     * with the old job's sequence. */
    assert(start_run(1U, 2U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 1000U; ++i) {
        now += 10U;
        mission_step(now);
        if (host_sim_last_straight_speed() > 0) {
            break;
        }
    }
    assert(host_sim_last_straight_speed() > 0);
    host_sim_set_pose(0, 800, 90000);
    now += 10U;
    mission_step(now);
    for (i = 0U; i < 20U; ++i) {
        now += 10U;
        mission_step(now);
    }
    assert(host_sim_sample_submit_count() == 2U);
    assert(host_sim_sample_pending_count() == 1U);
    assert(host_sim_sample_pending_job(&pending_run, &pending_job));
    assert(pending_run == 2U);
    assert(host_sim_sample_cancel_calls() == 1U);
    memset(&res, 0, sizeof(res));
    res.run_id = 2U;
    res.point_index = 1U;
    res.job_seq = pending_job;
    res.gas_adc = 2048;
    res.gas_permille = 500;
    res.gas_quality = (uint8_t)SAMPLE_QUALITY_OK;
    res.pm_adc = 100;
    res.pm_course_milli = 16900;
    res.pm_quality = (uint8_t)SAMPLE_QUALITY_OK;
    res.fault_token = (uint8_t)MISSION_FAULT_NONE;
    assert(host_sim_push_sample_result(&res));
    now += 10U;
    mission_step(now);
    assert(host_sim_sample_pending_count() == 0U);
    assert(mission_get_state() == MISSION_STATE_COMPLETED);
    assert(result_store_get_summary(&summary));
    assert(summary.state == MISSION_STATE_COMPLETED);
    assert(summary.sample_count == 1U);

    /* Fault termination while a sample job is pending cancels the job. */
    reset_all();
    host_sim_set_auto_motion(false);
    host_sim_set_sample_auto(false);
    now = 1000U;
    r = make_route(1U, 2U, 200U, (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 1000U; ++i) {
        now += 10U;
        mission_step(now);
        if (host_sim_last_straight_speed() > 0) {
            break;
        }
    }
    host_sim_set_pose(0, 800, 90000);
    now += 10U;
    mission_step(now);
    for (i = 0U; i < 20U; ++i) {
        now += 10U;
        mission_step(now);
    }
    assert(host_sim_sample_pending_count() == 1U);
    assert(host_sim_sample_cancel_calls() == 0U);
    host_sim_set_motion_fault(MISSION_FAULT_WHEEL_NO_COUNT);
    now += 10U;
    mission_step(now);
    assert(mission_get_state() == MISSION_STATE_FAULT);
    assert(host_sim_sample_cancel_calls() == 1U);
    assert(host_sim_last_sample_cancel(&cancel_run, &cancel_job));
    assert(cancel_run == 1U && cancel_job == job.job_seq);
    assert(host_sim_sample_pending_count() == 0U);
}

static void test_task_faults_and_priority(void)
{
    route_point_t pts[2];
    route_data_t r;
    uint32_t now;
    uint32_t i;
    mission_status_t st;
    result_summary_t summary;
    int32_t x;
    int32_t y;
    int32_t h;

    pts[0] = wp(0, 0, 0, 0);
    pts[1] = wp(0, 800, 0, 0);

    /* Segment timeout with no motion (manual). */
    reset_all();
    host_sim_set_auto_motion(false);
    now = 1000U;
    r = make_route(1U, 2U, 200U, (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 2000U; ++i) {
        now += 10U;
        mission_step(now);
        if (mission_get_state() == MISSION_STATE_FAULT) {
            break;
        }
    }
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_FAULT);
    assert(st.fault == MISSION_FAULT_SEGMENT_TIMEOUT);
    assert(result_store_get_summary(&summary));
    assert(summary.state == MISSION_STATE_FAULT);
    assert(summary.fault == MISSION_FAULT_SEGMENT_TIMEOUT);
    assert(summary.reached_count == 1U);

    /* Endpoint miss: past target line with lateral error > 20 mm. */
    reset_all();
    host_sim_set_auto_motion(false);
    now = 1000U;
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 500U; ++i) {
        now += 10U;
        mission_step(now);
        if (host_sim_last_straight_speed() > 0) {
            break;
        }
    }
    assert(host_sim_last_straight_speed() > 0);
    host_sim_set_pose(100, 800, 90000);
    now += 10U;
    mission_step(now);
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_FAULT);
    assert(st.fault == MISSION_FAULT_ENDPOINT_MISS);
    assert(result_store_get_summary(&summary));
    assert(summary.fault == MISSION_FAULT_ENDPOINT_MISS);
    assert(summary.reached_count == 1U);

    /* Target-line arrival with lateral <= 20 mm triggers arrival. */
    reset_all();
    host_sim_set_auto_motion(false);
    now = 1000U;
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 500U; ++i) {
        now += 10U;
        mission_step(now);
        if (host_sim_last_straight_speed() > 0) {
            break;
        }
    }
    host_sim_set_pose(15, 850, 90000);
    now += 10U;
    mission_step(now);
    assert(mission_get_state() == MISSION_STATE_RUNNING);
    for (i = 0U; i < 30U; ++i) {
        now += 10U;
        mission_step(now);
        if (mission_get_state() == MISSION_STATE_COMPLETED) {
            break;
        }
    }
    assert(mission_get_state() == MISSION_STATE_COMPLETED);
    assert(result_store_get_summary(&summary));
    assert(summary.reached_count == 2U);

    /* Settle timeout: wheels never drop below the settle threshold. */
    reset_all();
    host_sim_set_auto_motion(false);
    host_sim_set_stuck_wheel_speed(50);
    now = 1000U;
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 500U; ++i) {
        now += 10U;
        mission_step(now);
        if (mission_get_state() == MISSION_STATE_FAULT) {
            break;
        }
    }
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_FAULT);
    assert(st.fault == MISSION_FAULT_SETTLE_TIMEOUT);
    assert(result_store_get_summary(&summary));
    assert(summary.fault == MISSION_FAULT_SETTLE_TIMEOUT);
    assert(summary.reached_count == 0U);

    /* Control overrun always faults and records max interval. */
    reset_all();
    host_sim_set_auto_motion(false);
    now = 1000U;
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 500U; ++i) {
        now += 10U;
        mission_step(now);
        if (host_sim_last_straight_speed() > 0) {
            break;
        }
    }
    host_sim_set_dt_stats(21500U, true);
    now += 10U;
    mission_step(now);
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_FAULT);
    assert(st.fault == MISSION_FAULT_CONTROL_OVERRUN);
    assert(result_store_get_summary(&summary));
    assert(summary.fault == MISSION_FAULT_CONTROL_OVERRUN);
    assert(summary.max_control_interval_us == 21500U);

    /* Wheel-no-count takes priority over an expired segment timeout. */
    reset_all();
    host_sim_set_auto_motion(false);
    now = 1000U;
    commit_route(&r, now);
    assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
    for (i = 0U; i < 500U; ++i) {
        now += 10U;
        mission_step(now);
        if (host_sim_last_straight_speed() > 0) {
            break;
        }
    }
    /* Jump past segment timeout and inject a wheel fault in the same cycle. */
    now += 20000U;
    host_sim_set_motion_fault(MISSION_FAULT_WHEEL_NO_COUNT);
    mission_step(now);
    mission_get_status(now, &st);
    assert(st.state == MISSION_STATE_FAULT);
    assert(st.fault == MISSION_FAULT_WHEEL_NO_COUNT);
    assert(result_store_get_summary(&summary));
    assert(summary.fault == MISSION_FAULT_WHEEL_NO_COUNT);

    (void)x;
    (void)y;
    (void)h;
}

static void test_five_waypoints(void)
{
    route_point_t pts[] = {
        wp(0, 0, 0, 0), wp(309, 318, 0, 0), wp(-5, 475, 0, 0),
        wp(-377, 338, 0, 0), wp(-24, 34, 0, 0)
    };
    for (unsigned fast = 0; fast < 2; ++fast) {
        uint32_t now = 1000U;
        result_summary_t summary;
        route_data_t route = make_route(1U, 5U, fast ? 150U : 100U, ROUTE_POLICY_CONTINUE, pts);
        route.turn_rate_mdeg_s = fast ? 30000U : 20000U;
        reset_all();
        commit_route(&route, now);
        assert(start_run(1U, 1U, now, true) == MISSION_EXEC_OK);
        assert(advance_auto(&now, 6000U, NULL) == MISSION_STATE_COMPLETED);
        assert(result_store_get_summary(&summary));
        assert(summary.reached_count == 5 && summary.fault == MISSION_FAULT_NONE);
        printf("five points %u mm/s %u mdeg/s completed at %u ms\n",
               route.speed_mm_s, route.turn_rate_mdeg_s, now - 1000U);
    }
}

int main(void)
{
    test_five_waypoints();
    test_line_and_l_routes();
    test_countdown_wrap_and_duplicate_execute();
    test_pending_ack_stop_and_tx_fault();
    test_stop_while_running();
    test_sampling_order_timeout_and_policy();
    test_sample_cancel_and_next_job();
    test_task_faults_and_priority();
    puts("test_mission PASS");
    return 0;
}
