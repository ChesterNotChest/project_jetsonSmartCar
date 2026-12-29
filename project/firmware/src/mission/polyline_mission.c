#include "mission/polyline_mission.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "mission/mission_lock.h"
#include "mission/result_store.h"
#include "mission/route_store.h"

#define MISSION_PI 3.14159265358979323846
#define MISSION_TURN_ACCEL_DIV_MS 150U
#define MISSION_DRIVE_ACCEL_MM_S2 500U
#define MISSION_DRIVE_DECEL_MM_S2 500.0

typedef struct {
    int32_t x0_mm;
    int32_t y0_mm;
    int32_t x1_mm;
    int32_t y1_mm;
    int32_t distance_mm;
    float ux;
    float uy;
    int32_t target_heading_mdeg;
    int32_t planned_turn_mdeg;
    uint32_t theory_ms;
    uint32_t timeout_ms;
} mission_segment_t;

typedef enum {
    SUB_NONE = 0,
    SUB_ARRIVE_STOP,
    SUB_DWELL,
    SUB_SAMPLE,
    SUB_TURN,
    SUB_TURN_SETTLE,
    SUB_DRIVE,
} mission_subphase_t;

typedef struct {
    mission_state_t state;
    mission_fault_t fault;
    bool fault_latched;
    bool waiting_check;
    uint32_t route_id;
    uint32_t route_crc;
    uint32_t route_generation;
    uint32_t run_id;
    uint32_t run_route_id;
    uint32_t run_route_crc;
    uint32_t run_highwater;
    uint32_t run_calibration_version;
    int32_t point_index;
    bool pending_ack;
    bool ack_sent;
    uint32_t ack_sent_ms;
    uint32_t deadline_ms;
    bool stop_pending;
    uint32_t stop_request_seq;
    uint32_t stop_target_run_id;
    uint32_t stop_applied_seq;
    mission_state_t stop_applied_state;

    uint32_t persist_request_seq;
    uint32_t persist_result_seq;
    bool persist_result_valid;
    bool persist_busy;
    mission_persist_result_t persist_result;
} mission_shared_t;

typedef struct {
    bool route_ready;
    uint32_t route_generation_seen;
    route_data_t route;
    mission_segment_t segments[MISSION_MAX_POINTS - 1U];

    bool result_initialized;
    uint32_t result_run_id;
    bool run_active;
    bool time_started;
    uint32_t time_base_ms;
    uint32_t deadline_ms;
    uint32_t next_trace_ms;

    mission_state_t active_state_seen;
    int32_t point_index;
    uint16_t reached_count;
    mission_subphase_t subphase;
    uint32_t subphase_start_ms;
    bool settle_tracking;
    uint32_t settle_start_ms;
    uint32_t dwell_start_ms;
    uint32_t segment_index;
    uint32_t segment_start_ms;
    int32_t turn_cmd_mdeg_s;

    bool sample_pending;
    uint32_t sample_job_seq;
    uint32_t sample_dispatch_ms;
    uint32_t sample_timestamp_ms;
    mission_pose_t sample_pose;

    uint16_t settle_threshold_mm_s;
    uint32_t run_max_interval_us;
    uint32_t last_step_ms;
    bool have_last_step;
} mission_worker_t;

typedef struct {
    mission_state_t state;
    mission_fault_t fault;
    bool fault_latched;
    bool waiting_check;
    uint32_t route_id;
    uint32_t route_crc;
    uint32_t route_generation;
    uint32_t run_id;
    uint32_t run_route_id;
    uint32_t run_route_crc;
    uint32_t run_highwater;
    uint32_t run_calibration_version;
    int32_t point_index;
    bool pending_ack;
    bool ack_sent;
    uint32_t ack_sent_ms;
    uint32_t deadline_ms;
    bool persist_busy;
} mission_shared_snapshot_t;

static mission_shared_t s_shared;
static mission_worker_t s_worker;
static bool s_initialized;

static int32_t heading_normalize(int32_t heading_mdeg)
{
    int32_t h = heading_mdeg % 360000;
    if (h < 0) {
        h += 360000;
    }
    return h;
}

static int32_t angle_wrap(int32_t angle_mdeg)
{
    int32_t a = angle_mdeg % 360000;
    if (a > 180000) {
        a -= 360000;
    } else if (a < -180000) {
        a += 360000;
    }
    return a;
}

static int32_t abs_i32(int32_t v)
{
    return v < 0 ? -v : v;
}

static int32_t round_i32(double value)
{
    return (int32_t)(value >= 0.0 ? value + 0.5 : value - 0.5);
}

static uint32_t ceil_u32(double value)
{
    uint64_t v;
    if (value <= 0.0) {
        return 0U;
    }
    v = (uint64_t)value;
    if ((double)v < value) {
        ++v;
    }
    if (v > 0xFFFFFFFFULL) {
        return 0xFFFFFFFFU;
    }
    return (uint32_t)v;
}

static uint32_t sat_mul_u32(uint32_t v, uint32_t mul)
{
    uint64_t r = (uint64_t)v * (uint64_t)mul;
    return r > 0xFFFFFFFFULL ? 0xFFFFFFFFU : (uint32_t)r;
}

static void read_shared_snapshot(mission_shared_snapshot_t *out)
{
    uint32_t key = mission_lock();
    out->state = s_shared.state;
    out->fault = s_shared.fault;
    out->fault_latched = s_shared.fault_latched;
    out->waiting_check = s_shared.waiting_check;
    out->route_id = s_shared.route_id;
    out->route_crc = s_shared.route_crc;
    out->route_generation = s_shared.route_generation;
    out->run_id = s_shared.run_id;
    out->run_route_id = s_shared.run_route_id;
    out->run_route_crc = s_shared.run_route_crc;
    out->run_highwater = s_shared.run_highwater;
    out->run_calibration_version = s_shared.run_calibration_version;
    out->point_index = s_shared.point_index;
    out->pending_ack = s_shared.pending_ack;
    out->ack_sent = s_shared.ack_sent;
    out->ack_sent_ms = s_shared.ack_sent_ms;
    out->deadline_ms = s_shared.deadline_ms;
    out->persist_busy = s_shared.persist_busy;
    mission_unlock(key);
}

static uint32_t compute_countdown_ms_from(const mission_shared_snapshot_t *shared,
                                          uint32_t now_ms)
{
    int32_t remaining;

    if (shared->state != MISSION_STATE_COUNTDOWN) {
        return 0U;
    }
    if (!shared->ack_sent) {
        return MISSION_COUNTDOWN_MS;
    }
    remaining = (int32_t)(shared->deadline_ms - now_ms);
    return remaining > 0 ? (uint32_t)remaining : 0U;
}

static bool state_is_active(mission_state_t state)
{
    return state == MISSION_STATE_COUNTDOWN || state == MISSION_STATE_RUNNING;
}

static void compute_segments(const route_data_t *route)
{
    uint16_t i;
    int32_t prev_heading = 90000;

    memset(s_worker.segments, 0, sizeof(s_worker.segments));
    if (route == NULL || route->count < 2U) {
        return;
    }
    for (i = 0U; i + 1U < route->count && i < (MISSION_MAX_POINTS - 1U); ++i) {
        const route_point_t *p0 = &route->points[i];
        const route_point_t *p1 = &route->points[i + 1U];
        mission_segment_t *seg = &s_worker.segments[i];
        double dx = (double)p1->x_mm - (double)p0->x_mm;
        double dy = (double)p1->y_mm - (double)p0->y_mm;
        double dist = sqrt(dx * dx + dy * dy);
        double heading_rad;
        int32_t heading_mdeg;
        uint16_t planned_turn;
        uint32_t turn_time;
        uint32_t drive_time;

        seg->x0_mm = p0->x_mm;
        seg->y0_mm = p0->y_mm;
        seg->x1_mm = p1->x_mm;
        seg->y1_mm = p1->y_mm;
        if (dist < 1e-6) {
            dist = 1.0;
        }
        seg->distance_mm = round_i32(dist);
        if (seg->distance_mm < 1) {
            seg->distance_mm = 1;
        }
        seg->ux = (float)(dx / dist);
        seg->uy = (float)(dy / dist);
        heading_rad = atan2(dy, dx);
        heading_mdeg = heading_normalize(
            round_i32(heading_rad * 180000.0 / MISSION_PI));
        seg->target_heading_mdeg = heading_mdeg;
        seg->planned_turn_mdeg = angle_wrap(heading_mdeg - prev_heading);
        prev_heading = heading_mdeg;
        turn_time = ceil_u32((double)abs_i32(seg->planned_turn_mdeg) * 1000.0 /
                             (double)route->turn_rate_mdeg_s);
        drive_time = ceil_u32((double)seg->distance_mm * 1000.0 /
                              (double)route->speed_mm_s);
        seg->theory_ms = turn_time > (0xFFFFFFFFU - drive_time)
                             ? 0xFFFFFFFFU
                             : turn_time + drive_time;
        seg->timeout_ms = sat_mul_u32(seg->theory_ms, 3U);
        if (seg->timeout_ms < 3000U) {
            seg->timeout_ms = 3000U;
        }
        (void)planned_turn;
    }
}

static void worker_cancel_active_sample(void)
{
    if (s_worker.sample_pending) {
        mission_hal_sample_cancel(s_worker.result_run_id,
                                  s_worker.sample_job_seq);
        s_worker.sample_pending = false;
    }
}

static void worker_sync_route_if_needed(void)
{
    uint32_t key = mission_lock();
    uint32_t generation = s_shared.route_generation;
    uint32_t route_id = s_shared.route_id;
    bool active_task = state_is_active(s_shared.state);
    mission_unlock(key);

    if (generation == s_worker.route_generation_seen) {
        return;
    }
    if (active_task) {
        /* Serial rejects uploads during an active task; keep the running
         * snapshot if a stale event somehow arrives. */
        s_worker.route_generation_seen = generation;
        return;
    }
    worker_cancel_active_sample();
    if (route_id != 0U) {
        route_data_t active;
        if (route_store_get_active(&active) && active.route_id == route_id) {
            s_worker.route = active;
            compute_segments(&active);
            s_worker.route_ready = true;
        } else {
            s_worker.route_ready = false;
        }
    } else {
        s_worker.route_ready = false;
    }
    s_worker.route_generation_seen = generation;
    result_store_clear();
    s_worker.result_initialized = false;
    s_worker.result_run_id = 0U;
    s_worker.run_active = false;
    s_worker.time_started = false;
    s_worker.subphase = SUB_NONE;
}

static void worker_reset_run_fields(void)
{
    s_worker.point_index = -1;
    s_worker.reached_count = 0U;
    s_worker.subphase = SUB_NONE;
    s_worker.subphase_start_ms = 0U;
    s_worker.settle_tracking = false;
    s_worker.settle_start_ms = 0U;
    s_worker.dwell_start_ms = 0U;
    s_worker.segment_index = 0U;
    s_worker.segment_start_ms = 0U;
    s_worker.turn_cmd_mdeg_s = 0;
    s_worker.sample_pending = false;
    s_worker.sample_job_seq = 0U;
    s_worker.sample_dispatch_ms = 0U;
    s_worker.sample_timestamp_ms = 0U;
    memset(&s_worker.sample_pose, 0, sizeof(s_worker.sample_pose));
    s_worker.time_started = false;
    s_worker.time_base_ms = 0U;
    s_worker.deadline_ms = 0U;
    s_worker.next_trace_ms = 0U;
    s_worker.run_max_interval_us = 0U;
    s_worker.active_state_seen = MISSION_STATE_COUNTDOWN;
}

static bool worker_ensure_result(const mission_shared_snapshot_t *shared,
                                 bool reset_pose)
{
    if (s_worker.result_initialized && s_worker.result_run_id == shared->run_id &&
        shared->run_id != 0U) {
        return true;
    }
    if (shared->run_id == 0U) {
        return false;
    }
    worker_cancel_active_sample();
    result_store_begin_run(shared->run_id, shared->run_route_id,
                           shared->run_route_crc,
                           shared->run_calibration_version);
    s_worker.result_initialized = true;
    s_worker.result_run_id = shared->run_id;
    s_worker.run_active = true;
    worker_reset_run_fields();
    if (reset_pose) {
        mission_hal_reset_pose();
        mission_hal_reset_run_stats();
    }
    mission_hal_motion_stop();
    return true;
}

/* ------------------------------------------------------------------------- */
/* Running sub-phase helpers                                                  */
/* ------------------------------------------------------------------------- */

static void worker_update_shared_point_index(int32_t index)
{
    uint32_t key = mission_lock();
    s_shared.point_index = index;
    mission_unlock(key);
}

static void worker_stop_all_motors(void)
{
    mission_hal_motion_stop();
}

static void worker_finish_run(mission_state_t terminal_state,
                              mission_fault_t fault, uint32_t now_ms)
{
    mission_shared_snapshot_t shared;
    mission_pose_t pose;
    uint32_t elapsed = 0U;
    uint32_t rx_overflow = 0U;
    uint32_t tx_dropped = 0U;
    uint16_t reached = s_worker.reached_count;

    worker_cancel_active_sample();
    read_shared_snapshot(&shared);
    if (shared.run_id == 0U) {
        s_worker.run_active = false;
        s_worker.time_started = false;
        s_worker.subphase = SUB_NONE;
        return;
    }
    if (!(s_worker.result_initialized &&
          s_worker.result_run_id == shared.run_id)) {
        mission_hal_reset_pose();
    }
    if (!worker_ensure_result(&shared, false)) {
        s_worker.run_active = false;
        s_worker.subphase = SUB_NONE;
        return;
    }
    if (terminal_state == MISSION_STATE_COMPLETED) {
        reached = s_worker.route.count;
        s_worker.reached_count = reached;
    }
    mission_hal_get_pose(&pose);
    if (s_worker.time_started) {
        elapsed = (uint32_t)(now_ms - s_worker.time_base_ms);
    } else {
        elapsed = 0U;
        /* A run cancelled/failed before ACK completion still keeps the
         * initial pose as its trajectory anchor. */
        pose.x_mm = 0;
        pose.y_mm = 0;
        pose.heading_mdeg = 90000;
    }
    if (result_store_trace_count() == 0U) {
        result_store_append_trace(0U, 0, 0, 90000);
    }
    result_store_terminal_trace(elapsed, pose.x_mm, pose.y_mm,
                                pose.heading_mdeg);
    mission_hal_get_uart_counters(&rx_overflow, &tx_dropped);
    result_store_finalize(terminal_state, fault, reached,
                          s_worker.run_max_interval_us, rx_overflow,
                          tx_dropped);
    s_worker.run_active = false;
    s_worker.subphase = SUB_NONE;
    s_worker.time_started = false;
}

static void worker_publish_terminal(mission_state_t terminal_state,
                                    mission_fault_t fault)
{
    uint32_t key = mission_lock();
    if (s_shared.state == MISSION_STATE_COUNTDOWN ||
        s_shared.state == MISSION_STATE_RUNNING ||
        s_shared.state == MISSION_STATE_FAULT) {
        s_shared.state = terminal_state;
        s_shared.fault = fault;
        if (terminal_state == MISSION_STATE_FAULT) {
            s_shared.fault_latched = true;
        }
        s_shared.pending_ack = false;
    }
    mission_unlock(key);
}

static void worker_raise_fault(mission_fault_t fault, uint32_t now_ms)
{
    uint32_t key = mission_lock();
    mission_fault_t chosen = fault;
    bool was_active = state_is_active(s_shared.state);

    if (s_shared.state == MISSION_STATE_FAULT) {
        chosen = s_shared.fault;
    } else if (was_active) {
        s_shared.state = MISSION_STATE_FAULT;
        s_shared.fault = fault;
        s_shared.fault_latched = true;
        s_shared.pending_ack = false;
    } else {
        mission_unlock(key);
        return;
    }
    mission_unlock(key);
    worker_stop_all_motors();
    worker_finish_run(MISSION_STATE_FAULT, chosen, now_ms);
}

static void worker_enter_arrive(uint32_t now_ms)
{
    s_worker.subphase = SUB_ARRIVE_STOP;
    s_worker.subphase_start_ms = now_ms;
    s_worker.settle_tracking = false;
    worker_stop_all_motors();
}

static void worker_dispatch_sample(uint32_t now_ms, const mission_pose_t *pose);

static void worker_waypoint_done(uint32_t now_ms);

static void worker_handle_sample_fault(mission_fault_t fault, uint32_t now_ms)
{
    if (s_worker.route.policy == (uint8_t)ROUTE_POLICY_STOP) {
        s_worker.reached_count++;
        result_store_set_reached_count(s_worker.reached_count);
        worker_raise_fault(fault, now_ms);
    } else {
        worker_waypoint_done(now_ms);
    }
}

static void worker_process_sample_result(const mission_sample_result_t *res,
                                         uint32_t now_ms)
{
    sample_record_t record;
    mission_fault_t token;
    uint8_t gas_q = res->gas_quality;
    uint8_t pm_q = res->pm_quality;

    memset(&record, 0, sizeof(record));
    record.run_id = res->run_id;
    record.point_index = (uint8_t)s_worker.point_index;
    record.timestamp_ms = s_worker.sample_timestamp_ms;
    record.x_mm = s_worker.sample_pose.x_mm;
    record.y_mm = s_worker.sample_pose.y_mm;
    record.heading_mdeg = s_worker.sample_pose.heading_mdeg;
    record.gas_adc = res->gas_adc;
    record.gas_permille = res->gas_permille;
    record.gas_quality = gas_q;
    record.pm_adc = res->pm_adc;
    record.pm_course_milli = res->pm_course_milli;
    record.pm_quality = pm_q;
    record.flags = SAMPLE_FLAG_COURSE_UNCONFIGURED;

    token = (mission_fault_t)res->fault_token;
    if (res->fault_token == (uint8_t)MISSION_FAULT_NONE) {
        if (gas_q == (uint8_t)SAMPLE_QUALITY_TIMEOUT ||
            pm_q == (uint8_t)SAMPLE_QUALITY_TIMEOUT) {
            token = MISSION_FAULT_SAMPLE_TIMEOUT;
        } else if (gas_q == (uint8_t)SAMPLE_QUALITY_INVALID ||
                   pm_q == (uint8_t)SAMPLE_QUALITY_INVALID) {
            token = MISSION_FAULT_SAMPLE_INVALID;
        } else {
            token = MISSION_FAULT_NONE;
        }
    }

    if (!result_store_append_sample(&record)) {
        result_store_mark_truncated();
        token = MISSION_FAULT_SAMPLE_CAPACITY;
    }
    s_worker.sample_pending = false;
    if (token != MISSION_FAULT_NONE &&
        s_worker.route.policy == (uint8_t)ROUTE_POLICY_STOP) {
        s_worker.reached_count++;
        result_store_set_reached_count(s_worker.reached_count);
        worker_raise_fault(token, now_ms);
    } else {
        worker_waypoint_done(now_ms);
    }
}

static void worker_make_timeout_result(mission_sample_result_t *res)
{
    mission_shared_snapshot_t shared;

    read_shared_snapshot(&shared);
    memset(res, 0, sizeof(*res));
    res->run_id = shared.run_id;
    res->point_index = (uint8_t)s_worker.point_index;
    res->job_seq = s_worker.sample_job_seq;
    res->gas_adc = -1;
    res->gas_permille = -1;
    res->gas_quality = (uint8_t)SAMPLE_QUALITY_TIMEOUT;
    res->pm_adc = -1;
    res->pm_course_milli = -1;
    res->pm_quality = (uint8_t)SAMPLE_QUALITY_TIMEOUT;
    res->fault_token = (uint8_t)MISSION_FAULT_SAMPLE_TIMEOUT;
}

static void worker_dispatch_sample(uint32_t now_ms, const mission_pose_t *pose)
{
    mission_shared_snapshot_t shared;
    mission_sample_job_t job;

    read_shared_snapshot(&shared);
    if (result_store_samples_full()) {
        result_store_mark_truncated();
        worker_handle_sample_fault(MISSION_FAULT_SAMPLE_CAPACITY, now_ms);
        return;
    }
    s_worker.sample_job_seq++;
    s_worker.sample_dispatch_ms = now_ms;
    s_worker.sample_timestamp_ms =
        s_worker.time_started
            ? (uint32_t)(now_ms - s_worker.time_base_ms)
            : 0U;
    s_worker.sample_pose = *pose;
    memset(&job, 0, sizeof(job));
    job.run_id = shared.run_id;
    job.point_index = (uint8_t)s_worker.point_index;
    job.job_seq = s_worker.sample_job_seq;
    job.timestamp_ms = s_worker.sample_timestamp_ms;
    job.x_mm = pose->x_mm;
    job.y_mm = pose->y_mm;
    job.heading_mdeg = pose->heading_mdeg;
    s_worker.sample_pending = true;
    s_worker.subphase = SUB_SAMPLE;
    if (!mission_hal_sample_submit(&job)) {
        mission_sample_result_t timeout_res;
        worker_make_timeout_result(&timeout_res);
        worker_process_sample_result(&timeout_res, now_ms);
    }
}

static void worker_enter_turn_from_waypoint(uint32_t now_ms, uint16_t seg_index)
{
    s_worker.segment_index = seg_index;
    s_worker.segment_start_ms = now_ms;
    s_worker.turn_cmd_mdeg_s = 0;
    s_worker.subphase = SUB_TURN;
}

static void worker_waypoint_done(uint32_t now_ms)
{
    uint16_t point_index = (uint16_t)s_worker.point_index;

    s_worker.reached_count++;
    result_store_set_reached_count(s_worker.reached_count);
    if (point_index + 1U >= s_worker.route.count) {
        worker_stop_all_motors();
        worker_publish_terminal(MISSION_STATE_COMPLETED, MISSION_FAULT_NONE);
        worker_finish_run(MISSION_STATE_COMPLETED, MISSION_FAULT_NONE, now_ms);
        return;
    }
    s_worker.point_index = (int32_t)point_index + 1;
    worker_update_shared_point_index(s_worker.point_index);
    worker_enter_turn_from_waypoint(now_ms, point_index);
}

static bool worker_settle_satisfied(uint32_t now_ms)
{
    int32_t speed = mission_hal_max_wheel_speed_mm_s();
    uint32_t elapsed;

    (void)now_ms;
    if (abs_i32(speed) <= (int32_t)s_worker.settle_threshold_mm_s) {
        if (!s_worker.settle_tracking) {
            s_worker.settle_tracking = true;
            s_worker.settle_start_ms = now_ms;
        }
    } else {
        s_worker.settle_tracking = false;
    }
    elapsed = (uint32_t)(now_ms - s_worker.settle_start_ms);
    if (s_worker.settle_tracking) {
        if (elapsed >= MISSION_STOP_SETTLE_MS) {
            return true;
        }
    }
    return false;
}

static bool worker_segment_timeout(uint32_t now_ms)
{
    mission_segment_t *seg;

    if (s_worker.segment_index >= s_worker.route.count - 1U) {
        return false;
    }
    seg = &s_worker.segments[s_worker.segment_index];
    return (uint32_t)(now_ms - s_worker.segment_start_ms) > seg->timeout_ms;
}

static void worker_step_drive(uint32_t now_ms, const mission_pose_t *pose,
                              bool *progressed)
{
    mission_segment_t *seg = &s_worker.segments[s_worker.segment_index];
    double rx = (double)pose->x_mm - (double)seg->x1_mm;
    double ry = (double)pose->y_mm - (double)seg->y1_mm;
    double px = (double)pose->x_mm - (double)seg->x0_mm;
    double py = (double)pose->y_mm - (double)seg->y0_mm;
    double dist_end = sqrt(rx * rx + ry * ry);
    double along = px * (double)seg->ux + py * (double)seg->uy;
    double lateral = fabs((double)seg->ux * py - (double)seg->uy * px);
    double remaining = (double)seg->distance_mm - along;
    int32_t speed_cmd = (int32_t)s_worker.route.speed_mm_s;
    uint32_t elapsed_ms = now_ms - s_worker.subphase_start_ms;
    uint32_t ramp = MISSION_SPEED_MIN_MM_S + elapsed_ms * MISSION_DRIVE_ACCEL_MM_S2 / 1000U;
    if (ramp < (uint32_t)speed_cmd) {
        speed_cmd = (int32_t)ramp;
    }

    *progressed = false;
    if (dist_end <= (double)MISSION_POSITION_TOLERANCE_MM) {
        worker_stop_all_motors();
        worker_enter_arrive(now_ms);
        return;
    }
    if (along >= (double)seg->distance_mm) {
        if (lateral <= (double)MISSION_POSITION_TOLERANCE_MM) {
            worker_stop_all_motors();
            worker_enter_arrive(now_ms);
            return;
        }
        worker_raise_fault(MISSION_FAULT_ENDPOINT_MISS, now_ms);
        return;
    }
    if (remaining > 0.0) {
        double v = sqrt(2.0 * MISSION_DRIVE_DECEL_MM_S2 * remaining);
        if (v < (double)speed_cmd) {
            speed_cmd = round_i32(v);
            if (speed_cmd < (int32_t)MISSION_SPEED_MIN_MM_S) {
                speed_cmd = (int32_t)MISSION_SPEED_MIN_MM_S;
            }
            if (speed_cmd > (int32_t)s_worker.route.speed_mm_s) {
                speed_cmd = (int32_t)s_worker.route.speed_mm_s;
            }
        }
    }
    if (speed_cmd < (int32_t)MISSION_SPEED_MIN_MM_S) {
        speed_cmd = (int32_t)MISSION_SPEED_MIN_MM_S;
    }
    mission_hal_motion_straight(speed_cmd, seg->target_heading_mdeg);
}

static void worker_step_turn(uint32_t now_ms, const mission_pose_t *pose,
                             uint32_t dt_ms)
{
    mission_segment_t *seg = &s_worker.segments[s_worker.segment_index];
    int32_t err = angle_wrap(seg->target_heading_mdeg - pose->heading_mdeg);
    int32_t max_rate = (int32_t)s_worker.route.turn_rate_mdeg_s;
    int32_t target_cmd;
    int32_t max_delta;
    int32_t raw;

    if (abs_i32(err) <= MISSION_HEADING_TOLERANCE_MDEG) {
        worker_stop_all_motors();
        s_worker.turn_cmd_mdeg_s = 0;
        s_worker.subphase = SUB_TURN_SETTLE;
        s_worker.subphase_start_ms = now_ms;
        s_worker.settle_tracking = false;
        return;
    }
    raw = abs_i32(err) * 4;
    if (raw > max_rate) {
        raw = max_rate;
    }
    if (raw < 1000) {
        raw = 1000;
    }
    if (raw > max_rate) {
        raw = max_rate;
    }
    target_cmd = err < 0 ? -raw : raw;
    max_delta = (int32_t)(((uint64_t)s_worker.route.turn_rate_mdeg_s *
                           (uint64_t)dt_ms) /
                          MISSION_TURN_ACCEL_DIV_MS);
    if (max_delta < 1) {
        max_delta = 1;
    }
    if (s_worker.turn_cmd_mdeg_s < target_cmd) {
        s_worker.turn_cmd_mdeg_s += max_delta;
        if (s_worker.turn_cmd_mdeg_s > target_cmd) {
            s_worker.turn_cmd_mdeg_s = target_cmd;
        }
    } else if (s_worker.turn_cmd_mdeg_s > target_cmd) {
        s_worker.turn_cmd_mdeg_s -= max_delta;
        if (s_worker.turn_cmd_mdeg_s < target_cmd) {
            s_worker.turn_cmd_mdeg_s = target_cmd;
        }
    }
    mission_hal_motion_turn(s_worker.turn_cmd_mdeg_s);
}

static void worker_step_running(uint32_t now_ms, uint32_t dt_ms)
{
    mission_pose_t pose;
    int guard;

    if (s_worker.route_generation_seen != 0U &&
        !s_worker.route_ready) {
        /* Defensive: no active route snapshot should not happen for a run. */
        worker_raise_fault(MISSION_FAULT_SEGMENT_TIMEOUT, now_ms);
        return;
    }
    mission_hal_get_pose(&pose);
    if (s_worker.time_started) {
        uint32_t elapsed = (uint32_t)(now_ms - s_worker.time_base_ms);
        if ((int32_t)(elapsed - s_worker.next_trace_ms) >= 0) {
            result_store_append_trace(elapsed, pose.x_mm, pose.y_mm,
                                      pose.heading_mdeg);
            s_worker.next_trace_ms =
                elapsed + result_store_trace_interval_ms();
        }
    }

    for (guard = 0; guard < 8; ++guard) {
        if (!s_worker.run_active) {
            return;
        }
        switch (s_worker.subphase) {
        case SUB_ARRIVE_STOP: {
            uint32_t phase_elapsed =
                (uint32_t)(now_ms - s_worker.subphase_start_ms);
            if (worker_settle_satisfied(now_ms)) {
                const route_point_t *wp =
                    &s_worker.route.points[s_worker.point_index];
                if (wp->dwell_ms > 0U) {
                    s_worker.dwell_start_ms = now_ms;
                    s_worker.subphase = SUB_DWELL;
                    worker_stop_all_motors();
                    continue;
                }
                s_worker.dwell_start_ms = now_ms;
                s_worker.subphase = SUB_DWELL;
                continue;
            }
            if (phase_elapsed >= MISSION_SETTLE_TIMEOUT_MS) {
                worker_raise_fault(MISSION_FAULT_SETTLE_TIMEOUT, now_ms);
                return;
            }
            return;
        }
        case SUB_DWELL: {
            const route_point_t *wp =
                &s_worker.route.points[s_worker.point_index];
            uint32_t elapsed = (uint32_t)(now_ms - s_worker.dwell_start_ms);
            if (wp->dwell_ms > 0U && elapsed < wp->dwell_ms) {
                return;
            }
            worker_stop_all_motors();
            if (wp->sample != 0U) {
                if (result_store_samples_full()) {
                    result_store_mark_truncated();
                    worker_handle_sample_fault(MISSION_FAULT_SAMPLE_CAPACITY,
                                               now_ms);
                    if (!s_worker.run_active) {
                        return;
                    }
                    continue;
                }
                worker_dispatch_sample(now_ms, &pose);
                if (!s_worker.run_active) {
                    return;
                }
                if (s_worker.subphase == SUB_SAMPLE) {
                    return;
                }
                continue;
            }
            worker_waypoint_done(now_ms);
            if (!s_worker.run_active) {
                return;
            }
            continue;
        }
        case SUB_SAMPLE: {
            mission_sample_result_t res;
            bool got = false;
            uint32_t elapsed;

            while (mission_hal_sample_poll(&res)) {
                if (res.run_id == s_worker.result_run_id &&
                    res.point_index == (uint8_t)s_worker.point_index &&
                    res.job_seq == s_worker.sample_job_seq) {
                    elapsed = (uint32_t)(now_ms - s_worker.sample_dispatch_ms);
                    if (elapsed <= MISSION_SAMPLE_BUDGET_MS) {
                        got = true;
                        break;
                    }
                }
            }
            if (got) {
                worker_process_sample_result(&res, now_ms);
                if (!s_worker.run_active) {
                    return;
                }
                continue;
            }
            elapsed = (uint32_t)(now_ms - s_worker.sample_dispatch_ms);
            if (elapsed >= MISSION_SAMPLE_BUDGET_MS) {
                worker_cancel_active_sample();
                worker_make_timeout_result(&res);
                worker_process_sample_result(&res, now_ms);
                if (!s_worker.run_active) {
                    return;
                }
                continue;
            }
            return;
        }
        case SUB_TURN: {
            if (worker_segment_timeout(now_ms)) {
                worker_raise_fault(MISSION_FAULT_SEGMENT_TIMEOUT, now_ms);
                return;
            }
            worker_step_turn(now_ms, &pose, dt_ms);
            if (s_worker.subphase != SUB_TURN) {
                continue;
            }
            return;
        }
        case SUB_TURN_SETTLE: {
            uint32_t phase_elapsed =
                (uint32_t)(now_ms - s_worker.subphase_start_ms);
            if (worker_segment_timeout(now_ms)) {
                worker_raise_fault(MISSION_FAULT_SEGMENT_TIMEOUT, now_ms);
                return;
            }
            if (worker_settle_satisfied(now_ms)) {
                s_worker.subphase = SUB_DRIVE;
                s_worker.subphase_start_ms = now_ms;
                s_worker.settle_tracking = false;
                continue;
            }
            if (phase_elapsed >= MISSION_SETTLE_TIMEOUT_MS) {
                worker_raise_fault(MISSION_FAULT_SETTLE_TIMEOUT, now_ms);
                return;
            }
            return;
        }
        case SUB_DRIVE: {
            bool progressed = false;
            if (worker_segment_timeout(now_ms)) {
                worker_raise_fault(MISSION_FAULT_SEGMENT_TIMEOUT, now_ms);
                return;
            }
            worker_step_drive(now_ms, &pose, &progressed);
            if (s_worker.subphase != SUB_DRIVE) {
                if (!s_worker.run_active) {
                    return;
                }
                continue;
            }
            (void)progressed;
            return;
        }
        default:
            return;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Countdown and command handling                                             */
/* ------------------------------------------------------------------------- */

static void worker_publish_running(uint32_t now_ms)
{
    uint32_t key = mission_lock();
    if (s_shared.state == MISSION_STATE_COUNTDOWN && s_shared.ack_sent) {
        s_shared.state = MISSION_STATE_RUNNING;
        s_shared.pending_ack = false;
        s_shared.point_index = 0;
    }
    mission_unlock(key);
    s_worker.point_index = 0;
    s_worker.reached_count = 0U;
    s_worker.subphase = SUB_ARRIVE_STOP;
    s_worker.subphase_start_ms = now_ms;
    s_worker.settle_tracking = false;
    s_worker.segment_index = 0U;
    s_worker.segment_start_ms = now_ms;
    s_worker.turn_cmd_mdeg_s = 0;
    s_worker.next_trace_ms = s_worker.time_started
                                 ? (uint32_t)(now_ms - s_worker.time_base_ms)
                                 : 0U;
    result_store_set_state(MISSION_STATE_RUNNING);
    result_store_set_reached_count(0U);
    worker_stop_all_motors();
}

static void worker_handle_execute_command(const mission_cmd_t *cmd)
{
    mission_shared_snapshot_t shared;
    mission_calibration_info_t cal;
    uint32_t key;

    read_shared_snapshot(&shared);
    if (shared.state != MISSION_STATE_COUNTDOWN ||
        shared.run_id != cmd->run_id ||
        shared.run_route_id != cmd->route_id) {
        return;
    }
    if (s_worker.result_initialized &&
        s_worker.result_run_id == cmd->run_id) {
        return;
    }
    if (!s_worker.route_ready ||
        s_worker.route.route_id != cmd->route_id) {
        route_data_t active;
        if (route_store_get_active(&active) &&
            active.route_id == cmd->route_id) {
            s_worker.route = active;
            compute_segments(&active);
            s_worker.route_ready = true;
        }
    }
    mission_hal_get_calibration(&cal);
    s_worker.settle_threshold_mm_s = cal.settle_speed_mm_s;
    key = mission_lock();
    if (s_shared.route_generation >= s_worker.route_generation_seen) {
        s_worker.route_generation_seen = s_shared.route_generation;
    }
    mission_unlock(key);
    worker_ensure_result(&shared, true);
    result_store_set_state(MISSION_STATE_COUNTDOWN);
}

static void worker_handle_commands(void)
{
    mission_cmd_t cmd;
    int guard;

    for (guard = 0; guard < 8; ++guard) {
        if (!mission_hal_command_poll(&cmd)) {
            break;
        }
        if (cmd.kind == (uint8_t)MISSION_CMD_ROUTE_COMMITTED) {
            worker_sync_route_if_needed();
        } else if (cmd.kind == (uint8_t)MISSION_CMD_EXECUTE) {
            worker_handle_execute_command(&cmd);
        } else if (cmd.kind == (uint8_t)MISSION_CMD_CAL_PERSIST) {
            mission_persist_result_t res;
            uint32_t key;
            memset(&res, 0, sizeof(res));
            (void)mission_hal_persist_execute(cmd.reserved0[0], &res);
            key = mission_lock();
            s_shared.persist_result = res;
            s_shared.persist_result_seq = cmd.seq;
            s_shared.persist_result_valid = true;
            s_shared.persist_busy = false;
            mission_unlock(key);
        }
    }
}

static void worker_apply_stop(uint32_t now_ms)
{
    uint32_t key = mission_lock();
    bool pending = s_shared.stop_pending;
    uint32_t seq = s_shared.stop_request_seq;
    uint32_t target_run = s_shared.stop_target_run_id;
    mission_state_t state = s_shared.state;
    uint32_t run_id = s_shared.run_id;
    bool cancel = false;
    mission_state_t final_state;

    if (!pending) {
        mission_unlock(key);
        return;
    }
    if (target_run == run_id && state_is_active(state)) {
        s_shared.state = MISSION_STATE_CANCELLED;
        s_shared.fault = MISSION_FAULT_NONE;
        s_shared.pending_ack = false;
        cancel = true;
    }
    final_state = s_shared.state;
    s_shared.stop_pending = false;
    s_shared.stop_applied_seq = seq;
    s_shared.stop_applied_state = final_state;
    mission_unlock(key);

    worker_stop_all_motors();
    if (cancel) {
        mission_shared_snapshot_t shared;
        read_shared_snapshot(&shared);
        if (!s_worker.result_initialized ||
            s_worker.result_run_id != shared.run_id) {
            mission_hal_reset_pose();
            mission_hal_motion_stop();
        }
        worker_finish_run(MISSION_STATE_CANCELLED, MISSION_FAULT_NONE, now_ms);
    }
}

static void worker_sync_external_fault(uint32_t now_ms)
{
    mission_shared_snapshot_t shared;

    read_shared_snapshot(&shared);
    if (shared.state != MISSION_STATE_FAULT) {
        return;
    }
    if (shared.run_id == 0U) {
        return;
    }
    if (s_worker.result_initialized &&
        s_worker.result_run_id == shared.run_id &&
        !s_worker.run_active) {
        return;
    }
    if (!s_worker.result_initialized ||
        s_worker.result_run_id != shared.run_id) {
        s_worker.settle_threshold_mm_s = 0U;
        mission_hal_reset_pose();
    }
    worker_stop_all_motors();
    worker_finish_run(MISSION_STATE_FAULT, shared.fault, now_ms);
}

static void worker_update_stats(void)
{
    uint32_t max_us = 0U;
    bool overrun = false;

    mission_hal_get_dt_stats(&max_us, &overrun);
    if (max_us > s_worker.run_max_interval_us) {
        s_worker.run_max_interval_us = max_us;
    }
    (void)overrun;
}

static void worker_check_motion_fault(uint32_t now_ms)
{
    mission_shared_snapshot_t shared;
    mission_fault_t fault;
    uint32_t max_us = 0U;
    bool overrun = false;

    read_shared_snapshot(&shared);
    if (!state_is_active(shared.state)) {
        return;
    }
    fault = mission_hal_motion_fault();
    mission_hal_get_dt_stats(&max_us, &overrun);
    if (fault == MISSION_FAULT_NONE && overrun) {
        fault = MISSION_FAULT_CONTROL_OVERRUN;
    }
    if (fault != MISSION_FAULT_NONE) {
        worker_raise_fault(fault, now_ms);
    }
}

static void worker_step_countdown(uint32_t now_ms)
{
    mission_shared_snapshot_t shared;
    mission_calibration_info_t cal;
    uint32_t key;

    read_shared_snapshot(&shared);
    if (shared.run_id == 0U) {
        return;
    }
    if (!s_worker.result_initialized ||
        s_worker.result_run_id != shared.run_id) {
        if (!s_worker.route_ready ||
            s_worker.route.route_id != shared.run_route_id) {
            route_data_t active;
            if (route_store_get_active(&active) &&
                active.route_id == shared.run_route_id) {
                s_worker.route = active;
                compute_segments(&active);
                s_worker.route_ready = true;
            }
        }
        mission_hal_get_calibration(&cal);
        s_worker.settle_threshold_mm_s = cal.settle_speed_mm_s;
        worker_ensure_result(&shared, true);
        result_store_set_state(MISSION_STATE_COUNTDOWN);
    }
    worker_stop_all_motors();
    if (!shared.ack_sent) {
        return;
    }
    if (!s_worker.time_started) {
        s_worker.time_started = true;
        s_worker.time_base_ms = shared.ack_sent_ms;
        s_worker.deadline_ms = shared.deadline_ms;
        if (result_store_trace_count() == 0U) {
            result_store_append_trace(0U, 0, 0, 90000);
        }
        s_worker.next_trace_ms = 0U;
    }
    if ((int32_t)(now_ms - s_worker.deadline_ms) >= 0) {
        key = mission_lock();
        if (s_shared.state == MISSION_STATE_COUNTDOWN &&
            s_shared.ack_sent && s_shared.run_id == shared.run_id) {
            s_shared.state = MISSION_STATE_RUNNING;
            s_shared.pending_ack = false;
            s_shared.point_index = 0;
        } else {
            mission_unlock(key);
            return;
        }
        mission_unlock(key);
        worker_publish_running(now_ms);
        worker_step_running(now_ms, 10U);
    }
}

void mission_init(void)
{
    uint32_t key = mission_lock();
    memset(&s_shared, 0, sizeof(s_shared));
    s_shared.state = MISSION_STATE_IDLE;
    s_shared.fault = MISSION_FAULT_NONE;
    s_shared.point_index = -1;
    mission_unlock(key);
    memset(&s_worker, 0, sizeof(s_worker));
    s_worker.point_index = -1;
    s_worker.settle_threshold_mm_s = 0U;
    result_store_init();
    s_initialized = true;
}

bool mission_init_done(void)
{
    return s_initialized;
}

bool mission_command_space_available(void)
{
    return mission_hal_command_space() > 0U;
}

void mission_step(uint32_t now_ms)
{
    mission_shared_snapshot_t shared;
    uint32_t dt_ms = 10U;

    if (!s_initialized) {
        mission_init();
    }
    if (s_worker.have_last_step) {
        dt_ms = (uint32_t)(now_ms - s_worker.last_step_ms);
        if (dt_ms == 0U) {
            dt_ms = 1U;
        }
        if (dt_ms > 100U) {
            dt_ms = 100U;
        }
    }
    s_worker.last_step_ms = now_ms;
    s_worker.have_last_step = true;

    worker_sync_route_if_needed();
    worker_apply_stop(now_ms);
    worker_handle_commands();
    worker_sync_external_fault(now_ms);

    read_shared_snapshot(&shared);
    if (state_is_active(shared.state)) {
        worker_update_stats();
        worker_check_motion_fault(now_ms);
        read_shared_snapshot(&shared);
    }
    if (shared.state == MISSION_STATE_COUNTDOWN) {
        worker_step_countdown(now_ms);
    } else if (shared.state == MISSION_STATE_RUNNING) {
        if (s_worker.run_active) {
            worker_step_running(now_ms, dt_ms);
        }
    }
}

void mission_get_status(uint32_t now_ms, mission_status_t *out)
{
    mission_shared_snapshot_t shared;
    mission_calibration_info_t cal;
    uint32_t countdown;
    mission_fault_t fault;

    if (out == NULL) {
        return;
    }
    memset(&cal, 0, sizeof(cal));
    mission_hal_get_calibration(&cal);
    read_shared_snapshot(&shared);
    countdown = compute_countdown_ms_from(&shared, now_ms);
    if (shared.state == MISSION_STATE_FAULT) {
        fault = shared.fault;
    } else if (state_is_active(shared.state)) {
        fault = shared.fault;
    } else if (cal.fault != MISSION_FAULT_NONE) {
        fault = cal.fault;
    } else {
        fault = MISSION_FAULT_NONE;
    }
    out->state = shared.state;
    out->route_id = shared.route_id;
    out->run_id = shared.run_id;
    out->point_index = shared.point_index;
    out->countdown_ms = countdown;
    out->fault = fault;
    out->calibrated = cal.calibrated ? 1U : 0U;
    out->calibration_version = cal.calibration_version;
}

bool mission_task_active(void)
{
    uint32_t key = mission_lock();
    bool active = state_is_active(s_shared.state);
    mission_unlock(key);
    return active;
}

mission_state_t mission_get_state(void)
{
    uint32_t key = mission_lock();
    mission_state_t state = s_shared.state;
    mission_unlock(key);
    return state;
}

bool mission_on_route_committed(uint32_t route_id, uint32_t route_crc)
{
    uint32_t key = mission_lock();
    mission_cmd_t cmd;

    s_shared.route_id = route_id;
    s_shared.route_crc = route_crc;
    s_shared.route_generation++;
    if (s_shared.route_generation == 0U) {
        s_shared.route_generation = 1U;
    }
    s_shared.run_id = 0U;
    s_shared.run_route_id = 0U;
    s_shared.run_route_crc = 0U;
    s_shared.pending_ack = false;
    s_shared.ack_sent = false;
    s_shared.ack_sent_ms = 0U;
    s_shared.deadline_ms = 0U;
    s_shared.point_index = -1;
    if (s_shared.fault_latched) {
        s_shared.state = MISSION_STATE_FAULT;
    } else {
        s_shared.state = MISSION_STATE_READY;
        s_shared.fault = MISSION_FAULT_NONE;
    }
    mission_unlock(key);

    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = (uint8_t)MISSION_CMD_ROUTE_COMMITTED;
    cmd.route_id = route_id;
    cmd.route_crc = route_crc;
    cmd.seq = s_shared.route_generation;
    return mission_hal_command_post(&cmd);
}

mission_execute_result_t mission_accept_execute(uint32_t route_id,
                                                uint32_t run_id,
                                                uint32_t now_ms,
                                                mission_execute_info_t *out)
{
    mission_shared_snapshot_t shared;
    mission_calibration_info_t cal;
    route_data_t active;
    uint32_t active_crc;
    mission_cmd_t cmd;
    uint32_t key;
    mission_state_t previous_state = MISSION_STATE_READY;
    uint32_t previous_highwater = 0U;
    bool duplicate = false;

    if (run_id == 0U) {
        return MISSION_EXEC_BAD_RUN;
    }
    read_shared_snapshot(&shared);
    if (shared.persist_busy) {
        return MISSION_EXEC_BUSY;
    }
    if (shared.run_id != 0U && shared.run_id == run_id &&
        shared.run_route_id == route_id) {
        duplicate = true;
    }
    if (duplicate) {
        if (out != NULL) {
            out->route_id = shared.run_route_id;
            out->run_id = shared.run_id;
            out->state = shared.state;
            out->countdown_ms = compute_countdown_ms_from(&shared, now_ms);
        }
        return MISSION_EXEC_OK;
    }
    if (shared.state == MISSION_STATE_COUNTDOWN ||
        shared.state == MISSION_STATE_RUNNING) {
        return MISSION_EXEC_BUSY;
    }
    if (mission_hal_calibration_test_active()) {
        return MISSION_EXEC_BUSY;
    }
    if (!route_store_get_active(&active)) {
        return MISSION_EXEC_NO_ROUTE;
    }
    if (active.route_id != route_id) {
        return route_id < active.route_id ? MISSION_EXEC_STALE_ROUTE
                                          : MISSION_EXEC_NO_ROUTE;
    }
    active_crc = route_store_crc16(&active);
    mission_hal_get_calibration(&cal);
    if (shared.fault_latched || shared.waiting_check) {
        return MISSION_EXEC_FAULT;
    }
    if (cal.fault != MISSION_FAULT_NONE) {
        return MISSION_EXEC_FAULT;
    }
    if (!cal.calibrated) {
        return MISSION_EXEC_NOT_CALIBRATED;
    }
    if (shared.state != MISSION_STATE_READY &&
        shared.state != MISSION_STATE_COMPLETED &&
        shared.state != MISSION_STATE_CANCELLED) {
        return MISSION_EXEC_NO_ROUTE;
    }
    if (run_id <= shared.run_highwater) {
        return MISSION_EXEC_STALE_RUN;
    }
    if (mission_hal_command_space() == 0U) {
        return MISSION_EXEC_BUSY;
    }
    key = mission_lock();
    previous_state = s_shared.state;
    previous_highwater = s_shared.run_highwater;
    if (s_shared.state == MISSION_STATE_COUNTDOWN ||
        s_shared.state == MISSION_STATE_RUNNING) {
        mission_unlock(key);
        return MISSION_EXEC_BUSY;
    }
    if (s_shared.run_id != 0U && s_shared.run_id == run_id &&
        s_shared.run_route_id == route_id) {
        mission_execute_info_t info;
        info.route_id = s_shared.run_route_id;
        info.run_id = s_shared.run_id;
        info.state = s_shared.state;
        info.countdown_ms = 0U;
        if (s_shared.state == MISSION_STATE_COUNTDOWN) {
            if (!s_shared.ack_sent) {
                info.countdown_ms = MISSION_COUNTDOWN_MS;
            } else {
                int32_t remaining =
                    (int32_t)(s_shared.deadline_ms - now_ms);
                info.countdown_ms =
                    remaining > 0 ? (uint32_t)remaining : 0U;
            }
        }
        mission_unlock(key);
        if (out != NULL) {
            *out = info;
        }
        return MISSION_EXEC_OK;
    }
    if (run_id <= s_shared.run_highwater) {
        mission_unlock(key);
        return MISSION_EXEC_STALE_RUN;
    }
    if (s_shared.fault_latched || s_shared.waiting_check) {
        mission_unlock(key);
        return MISSION_EXEC_FAULT;
    }
    s_shared.run_id = run_id;
    s_shared.run_route_id = route_id;
    s_shared.run_route_crc = active_crc;
    s_shared.run_highwater = run_id;
    s_shared.run_calibration_version = cal.calibration_version;
    s_shared.state = MISSION_STATE_COUNTDOWN;
    s_shared.pending_ack = true;
    s_shared.ack_sent = false;
    s_shared.ack_sent_ms = 0U;
    s_shared.deadline_ms = 0U;
    s_shared.fault = MISSION_FAULT_NONE;
    s_shared.point_index = -1;
    mission_unlock(key);

    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = (uint8_t)MISSION_CMD_EXECUTE;
    cmd.route_id = route_id;
    cmd.run_id = run_id;
    cmd.route_crc = active_crc;
    if (!mission_hal_command_post(&cmd)) {
        key = mission_lock();
        if (s_shared.run_id == run_id) {
            s_shared.state = previous_state;
            s_shared.run_id = 0U;
            s_shared.run_route_id = 0U;
            s_shared.run_route_crc = 0U;
            s_shared.run_highwater = previous_highwater;
            s_shared.pending_ack = false;
        }
        mission_unlock(key);
        return MISSION_EXEC_BUSY;
    }
    if (out != NULL) {
        out->route_id = route_id;
        out->run_id = run_id;
        out->state = MISSION_STATE_COUNTDOWN;
        out->countdown_ms = MISSION_COUNTDOWN_MS;
    }
    return MISSION_EXEC_OK;
}

void mission_notify_ack_sent(uint32_t run_id, uint32_t now_ms)
{
    uint32_t key = mission_lock();
    if (s_shared.state == MISSION_STATE_COUNTDOWN &&
        s_shared.pending_ack && s_shared.run_id == run_id &&
        !s_shared.ack_sent) {
        s_shared.ack_sent = true;
        s_shared.ack_sent_ms = now_ms;
        s_shared.deadline_ms = now_ms + MISSION_COUNTDOWN_MS;
    }
    mission_unlock(key);
}

void mission_notify_ack_failed(uint32_t run_id, uint32_t now_ms)
{
    uint32_t key = mission_lock();
    bool failed = false;

    (void)now_ms;
    if (s_shared.state == MISSION_STATE_COUNTDOWN &&
        s_shared.pending_ack && s_shared.run_id == run_id &&
        !s_shared.ack_sent) {
        s_shared.state = MISSION_STATE_FAULT;
        s_shared.fault = MISSION_FAULT_TX_TIMEOUT;
        s_shared.fault_latched = true;
        s_shared.pending_ack = false;
        failed = true;
    }
    mission_unlock(key);
    if (failed) {
        /* The motion thread finalizes the result slot and stops motors at
         * its next step; keep this callback free of motor writes. */
    }
}

mission_stop_result_t mission_request_stop(uint32_t run_id, uint32_t *token)
{
    uint32_t key = mission_lock();
    uint32_t seq;

    if (run_id == 0U) {
        mission_unlock(key);
        return MISSION_STOP_BAD_RUN;
    }
    if (s_shared.run_id == 0U) {
        bool stale = run_id < s_shared.run_highwater;
        mission_unlock(key);
        return stale ? MISSION_STOP_STALE_RUN : MISSION_STOP_BAD_RUN;
    }
    if (run_id != s_shared.run_id) {
        bool stale = run_id < s_shared.run_id;
        mission_unlock(key);
        return stale ? MISSION_STOP_STALE_RUN : MISSION_STOP_BAD_RUN;
    }
    s_shared.stop_request_seq++;
    if (s_shared.stop_request_seq == 0U) {
        s_shared.stop_request_seq = 1U;
    }
    seq = s_shared.stop_request_seq;
    s_shared.stop_pending = true;
    s_shared.stop_target_run_id = run_id;
    mission_unlock(key);
    if (token != NULL) {
        *token = seq;
    }
    return MISSION_STOP_OK;
}

bool mission_stop_applied(uint32_t token, mission_state_t *state_out)
{
    uint32_t key = mission_lock();
    bool applied;

    if (token == 0U) {
        mission_unlock(key);
        return false;
    }
    applied = (int32_t)(s_shared.stop_applied_seq - token) >= 0;
    if (applied && state_out != NULL) {
        *state_out = s_shared.stop_applied_state;
    }
    mission_unlock(key);
    return applied;
}

void mission_on_calibration_fault_cleared(void)
{
    uint32_t key = mission_lock();

    if (s_shared.state == MISSION_STATE_FAULT || s_shared.fault_latched) {
        s_shared.fault = MISSION_FAULT_NONE;
        s_shared.fault_latched = false;
        s_shared.waiting_check = true;
        s_shared.pending_ack = false;
        if (s_shared.state == MISSION_STATE_FAULT) {
            s_shared.state = s_shared.route_id != 0U ? MISSION_STATE_READY
                                                     : MISSION_STATE_IDLE;
        }
    }
    mission_unlock(key);
}

void mission_on_calibration_checked(bool calibrated)
{
    uint32_t key = mission_lock();

    if (calibrated && s_shared.waiting_check) {
        s_shared.waiting_check = false;
        if (s_shared.state == MISSION_STATE_IDLE && s_shared.route_id != 0U) {
            s_shared.state = MISSION_STATE_READY;
        }
    }
    mission_unlock(key);
}

bool mission_post_persist(uint8_t action, uint32_t *token)
{
    mission_cmd_t cmd;
    uint32_t key = mission_lock();
    uint32_t seq;

    if (action < MISSION_PERSIST_ACTION_SAVE ||
        action > MISSION_PERSIST_ACTION_DEFAULTS) {
        mission_unlock(key);
        return false;
    }
    seq = s_shared.persist_request_seq + 1U;
    if (seq == 0U) {
        seq = 1U;
    }
    s_shared.persist_request_seq = seq;
    s_shared.persist_busy = true;
    if (token != NULL) {
        *token = seq;
    }
    mission_unlock(key);
    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = (uint8_t)MISSION_CMD_CAL_PERSIST;
    cmd.seq = seq;
    cmd.reserved0[0] = action;
    if (!mission_hal_command_post(&cmd)) {
        key = mission_lock();
        if (s_shared.persist_request_seq == seq) {
            s_shared.persist_busy = false;
        }
        mission_unlock(key);
        return false;
    }
    return true;
}

bool mission_persist_result(uint32_t token, mission_persist_result_t *out)
{
    uint32_t key = mission_lock();
    bool ok = false;

    if (s_shared.persist_result_valid &&
        s_shared.persist_result_seq == token) {
        if (out != NULL) {
            *out = s_shared.persist_result;
        }
        ok = true;
    }
    mission_unlock(key);
    return ok;
}
