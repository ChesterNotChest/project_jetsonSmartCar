/*
 * Geometry and 31-segment tests for firmware/src/mission/polyline_mission.c.
 *
 * The production implementation is compiled unchanged.  It is included into
 * this test translation unit ONLY so the white-box assertions can inspect the
 * static segment precomputation helpers/table (angle_wrap, heading_normalize,
 * compute_segments and s_worker.segments); all behaviour/execution checks use
 * the public mission/route/result APIs with tests/missions/host_sim.
 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "host_sim.h"
#include "mission/polyline_mission.h"
#include "mission/result_store.h"
#include "mission/route_store.h"

#include "../../firmware/src/mission/polyline_mission.c"

#define TEST_PI 3.14159265358979323846

static int32_t ref_round_i32(double value)
{
    return (int32_t)(value >= 0.0 ? value + 0.5 : value - 0.5);
}

static int32_t ref_wrap(int32_t angle_mdeg)
{
    int32_t a = angle_mdeg % 360000;
    if (a > 180000) {
        a -= 360000;
    } else if (a < -180000) {
        a += 360000;
    }
    return a;
}

static int32_t wrap_diff_abs(int32_t a, int32_t b)
{
    int32_t d = ref_wrap(a - b);
    return d < 0 ? -d : d;
}

static int32_t abs_i32_test(int32_t v)
{
    return v < 0 ? -v : v;
}

static int32_t ref_heading_mdeg(int32_t dx, int32_t dy)
{
    double rad = atan2((double)dy, (double)dx);
    int32_t h = ref_round_i32(rad * 180000.0 / TEST_PI);
    h %= 360000;
    if (h < 0) {
        h += 360000;
    }
    return h;
}

static uint32_t ref_ceil_u32(double value)
{
    uint64_t v;
    if (value <= 0.0) {
        return 0U;
    }
    v = (uint64_t)value;
    if ((double)v < value) {
        ++v;
    }
    return v > 0xFFFFFFFFULL ? 0xFFFFFFFFU : (uint32_t)v;
}

static route_point_t make_point(int32_t x, int32_t y, uint8_t sample,
                                uint16_t dwell_ms)
{
    route_point_t p;
    p.x_mm = x;
    p.y_mm = y;
    p.sample = sample;
    p.dwell_ms = dwell_ms;
    p.reserved = 0U;
    return p;
}

static route_data_t make_route(uint32_t route_id, uint16_t count,
                               uint16_t speed, uint32_t turn_rate,
                               uint8_t policy, const route_point_t *points)
{
    route_data_t r;
    memset(&r, 0, sizeof(r));
    r.route_id = route_id;
    r.count = count;
    r.speed_mm_s = speed;
    r.turn_rate_mdeg_s = turn_rate;
    r.policy = policy;
    memcpy(r.points, points, sizeof(route_point_t) * count);
    return r;
}

static void reset_all(void)
{
    host_sim_reset();
    route_store_init();
    mission_init();
}

/* Compare one precomputed segment with an independent double reference. */
static void check_segment_reference(const route_data_t *route, uint16_t i,
                                    int32_t prev_heading)
{
    const route_point_t *p0 = &route->points[i];
    const route_point_t *p1 = &route->points[i + 1U];
    const mission_segment_t *seg = &s_worker.segments[i];
    double dx = (double)p1->x_mm - (double)p0->x_mm;
    double dy = (double)p1->y_mm - (double)p0->y_mm;
    double dist = sqrt(dx * dx + dy * dy);
    int32_t ref_dist;
    int32_t ref_head;
    int32_t ref_turn;
    double ref_ux;
    double ref_uy;
    uint32_t ref_turn_time;
    uint32_t ref_drive_time;
    uint64_t ref_timeout;
    uint32_t ref_theory;

    if (dist < 1e-6) {
        dist = 1.0;
    }
    ref_dist = ref_round_i32(dist);
    if (ref_dist < 1) {
        ref_dist = 1;
    }
    ref_head = ref_heading_mdeg(p1->x_mm - p0->x_mm, p1->y_mm - p0->y_mm);
    ref_turn = ref_wrap(ref_head - prev_heading);
    ref_ux = dx / dist;
    ref_uy = dy / dist;
    ref_turn_time = ref_ceil_u32((double)abs_i32_test(ref_turn) * 1000.0 /
                                 (double)route->turn_rate_mdeg_s);
    ref_drive_time = ref_ceil_u32((double)ref_dist * 1000.0 /
                                  (double)route->speed_mm_s);
    ref_theory = ref_turn_time > (0xFFFFFFFFU - ref_drive_time)
                     ? 0xFFFFFFFFU
                     : ref_turn_time + ref_drive_time;
    ref_timeout = (uint64_t)seg->theory_ms * 3ULL;
    if (ref_timeout < 3000ULL) {
        ref_timeout = 3000ULL;
    }
    if (ref_timeout > 0xFFFFFFFFULL) {
        ref_timeout = 0xFFFFFFFFULL;
    }

    assert(seg->x0_mm == p0->x_mm && seg->y0_mm == p0->y_mm);
    assert(seg->x1_mm == p1->x_mm && seg->y1_mm == p1->y_mm);
    /* Distance error <=1 mm; heading/turn error <=1 mdeg. */
    assert(abs_i32_test(seg->distance_mm - ref_dist) <= 1);
    assert(wrap_diff_abs(seg->target_heading_mdeg, ref_head) <= 1);
    assert(wrap_diff_abs(seg->planned_turn_mdeg, ref_turn) <= 1);
    assert(fabs((double)seg->ux - ref_ux) <= 1e-5);
    assert(fabs((double)seg->uy - ref_uy) <= 1e-5);
    assert(abs_i32_test((int32_t)seg->theory_ms - (int32_t)ref_theory) <= 1);
    assert((uint64_t)seg->timeout_ms == ref_timeout);
}

static void check_route_reference(const route_data_t *route)
{
    uint16_t i;
    int32_t prev_heading = 90000;

    mission_init();
    compute_segments(route);
    for (i = 0U; i + 1U < route->count; ++i) {
        check_segment_reference(route, i, prev_heading);
        prev_heading = s_worker.segments[i].target_heading_mdeg;
    }
}

static bool saw_heading(const int32_t *saw, uint32_t count, int32_t heading)
{
    uint32_t i;
    for (i = 0U; i < count; ++i) {
        if (saw[i] == heading) {
            return true;
        }
    }
    return false;
}

static double pose_distance_mm(int32_t x, int32_t y, int32_t tx, int32_t ty)
{
    double dx = (double)x - (double)tx;
    double dy = (double)y - (double)ty;
    return sqrt(dx * dx + dy * dy);
}

/* Commit and execute a route through the real route_store/mission/host_sim
 * APIs.  saw_headings records straight-target changes for output checks. */
static mission_state_t execute_route(route_data_t *route, uint32_t *now_ms,
                                     uint32_t max_steps, int32_t *saw_headings,
                                     uint32_t *saw_count)
{
    uint16_t i;
    uint32_t crc;
    mission_execute_info_t info;
    mission_state_t state;
    uint32_t step;

    reset_all();
    *now_ms = 1000U;
    assert(route_store_begin(route->route_id, route->count, route->speed_mm_s,
                             route->turn_rate_mdeg_s, route->policy,
                             *now_ms) == ROUTE_STORE_OK);
    for (i = 0U; i < route->count; ++i) {
        assert(route_store_point(route->route_id, i, route->points[i].x_mm,
                                 route->points[i].y_mm,
                                 route->points[i].sample,
                                 route->points[i].dwell_ms,
                                 *now_ms) == ROUTE_STORE_OK);
    }
    crc = route_store_crc16(route);
    assert(route_store_commit(route->route_id, crc, *now_ms) == ROUTE_STORE_OK);
    assert(mission_on_route_committed(route->route_id, crc));
    mission_step(*now_ms);
    assert(mission_accept_execute(route->route_id, 1U, *now_ms, &info) ==
           MISSION_EXEC_OK);
    mission_notify_ack_sent(1U, *now_ms);
    mission_step(*now_ms);
    *saw_count = 0U;
    state = mission_get_state();
    for (step = 0U; step < max_steps; ++step) {
        int32_t heading;
        host_sim_step_motion(10U);
        *now_ms += 10U;
        mission_step(*now_ms);
        heading = host_sim_last_straight_heading();
        if (*saw_count == 0U ||
            saw_headings[*saw_count - 1U] != heading) {
            if (*saw_count < 16U) {
                saw_headings[(*saw_count)++] = heading;
            }
        }
        state = mission_get_state();
        if (state != MISSION_STATE_COUNTDOWN &&
            state != MISSION_STATE_RUNNING) {
            break;
        }
    }
    return state;
}

static void test_heading_and_angle_wrap(void)
{
    assert(heading_normalize(0) == 0);
    assert(heading_normalize(350000) == 350000);
    assert(heading_normalize(360000) == 0);
    assert(heading_normalize(-10000) == 350000);
    assert(heading_normalize(710000) == 350000);
    assert(heading_normalize(359999) == 359999);

    /* 350000 mdeg -> 10000 mdeg is +20000 mdeg (shortest CCW). */
    assert(angle_wrap(10000 - 350000) == 20000);
    assert(angle_wrap(350000 - 10000) == -20000);
    /* 90000 mdeg -> 0 mdeg is -90000 mdeg (clockwise). */
    assert(angle_wrap(0 - 90000) == -90000);
    assert(angle_wrap(90000 - 0) == 90000);
    assert(angle_wrap(180000) == 180000);
    assert(angle_wrap(-180000) == -180000);
    assert(angle_wrap(190000) == -170000);
    assert(angle_wrap(-190000) == 170000);
    assert(angle_wrap(539999) == 179999);
}

static void test_axes_quadrants_negative_and_45deg(void)
{
    static const struct {
        int32_t x;
        int32_t y;
        int32_t heading;
    } single_cases[] = {
        {600, 0, 0},
        {0, 600, 90000},
        {-600, 0, 180000},
        {0, -600, 270000},
        {400, 400, 45000},
        {-400, 400, 135000},
        {-400, -400, 225000},
        {400, -400, 315000},
    };
    size_t k;
    route_point_t pts[6];
    route_data_t r;
    uint32_t i;

    for (k = 0U; k < sizeof(single_cases) / sizeof(single_cases[0]); ++k) {
        route_point_t pair[2];
        pair[0] = make_point(0, 0, 0U, 0U);
        pair[1] = make_point(single_cases[k].x, single_cases[k].y, 0U, 0U);
        r = make_route(1U, 2U, 100U, 20000U,
                       (uint8_t)ROUTE_POLICY_CONTINUE, pair);
        mission_init();
        compute_segments(&r);
        assert(s_worker.segments[0].target_heading_mdeg ==
               single_cases[k].heading);
        assert(s_worker.segments[0].planned_turn_mdeg ==
               angle_wrap(single_cases[k].heading - 90000));
        check_segment_reference(&r, 0U, 90000);
    }

    /* 45-degree axis distance: 400,400 -> 565.685 mm rounds to 566. */
    {
        route_point_t pair[2];
        pair[0] = make_point(0, 0, 0U, 0U);
        pair[1] = make_point(400, 400, 0U, 0U);
        r = make_route(1U, 2U, 100U, 20000U,
                       (uint8_t)ROUTE_POLICY_CONTINUE, pair);
        mission_init();
        compute_segments(&r);
        assert(s_worker.segments[0].distance_mm == 566);
        assert(s_worker.segments[0].target_heading_mdeg == 45000);
        assert(s_worker.segments[0].planned_turn_mdeg == -45000);
        assert(fabs((double)s_worker.segments[0].ux - 0.7071067811865476) <
               1e-5);
        assert(fabs((double)s_worker.segments[0].uy - 0.7071067811865476) <
               1e-5);
    }

    /* Multi-segment route through all four quadrants with negative
     * coordinates, axes and a negative-coordinate 45-degree diagonal. */
    pts[0] = make_point(0, 0, 0U, 0U);
    pts[1] = make_point(400, 400, 0U, 0U);
    pts[2] = make_point(-400, 400, 0U, 0U);
    pts[3] = make_point(-400, -400, 0U, 0U);
    pts[4] = make_point(-800, -800, 0U, 0U);
    pts[5] = make_point(400, -800, 0U, 0U);
    r = make_route(1U, 6U, 200U, 20000U,
                   (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    check_route_reference(&r);
    assert(s_worker.segments[0].target_heading_mdeg == 45000);
    assert(s_worker.segments[0].planned_turn_mdeg == -45000);
    assert(s_worker.segments[1].target_heading_mdeg == 180000);
    assert(s_worker.segments[1].planned_turn_mdeg == 135000);
    assert(s_worker.segments[2].target_heading_mdeg == 270000);
    assert(s_worker.segments[2].planned_turn_mdeg == 90000);
    assert(s_worker.segments[3].target_heading_mdeg == 225000);
    assert(s_worker.segments[3].planned_turn_mdeg == -45000);
    assert(s_worker.segments[4].target_heading_mdeg == 0);
    assert(s_worker.segments[4].planned_turn_mdeg == 135000);
    for (i = 0U; i < 5U; ++i) {
        assert(s_worker.segments[i].distance_mm >= 50);
    }

    /* Negative-coordinate execution output error check. */
    {
        route_point_t pair[2];
        int32_t saw[16];
        uint32_t saw_count = 0U;
        uint32_t now = 0U;
        int32_t x;
        int32_t y;
        int32_t h;
        mission_state_t state;

        pair[0] = make_point(0, 0, 0U, 0U);
        pair[1] = make_point(-400, -400, 0U, 0U);
        r = make_route(1U, 2U, 200U, 20000U,
                       (uint8_t)ROUTE_POLICY_CONTINUE, pair);
        state = execute_route(&r, &now, 4000U, saw, &saw_count);
        assert(state == MISSION_STATE_COMPLETED);
        host_sim_get_pose(&x, &y, &h);
        assert(pose_distance_mm(x, y, -400, -400) <= 20.0);
        assert(wrap_diff_abs(h, 225000) <= MISSION_HEADING_TOLERANCE_MDEG);
        assert(saw_heading(saw, saw_count, 225000));
    }
}

static void test_wrap_350_to_10_and_90_to_0(void)
{
    route_point_t pts[3];
    route_data_t r;
    int32_t saw[16];
    uint32_t saw_count = 0U;
    uint32_t now = 0U;
    int32_t x;
    int32_t y;
    int32_t h;
    mission_state_t state;
    result_summary_t summary;

    /* Rational slopes (397,-70) and (397,70) round to exactly 350000 and
     * 10000 mdeg, so the second planned turn wraps to +20000 mdeg. */
    pts[0] = make_point(0, 0, 0U, 0U);
    pts[1] = make_point(397, -70, 0U, 0U);
    pts[2] = make_point(794, 0, 0U, 0U);
    r = make_route(1U, 3U, 200U, 20000U,
                   (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    check_route_reference(&r);
    assert(s_worker.segments[0].target_heading_mdeg == 350000);
    assert(s_worker.segments[0].planned_turn_mdeg == -100000);
    assert(s_worker.segments[1].target_heading_mdeg == 10000);
    assert(s_worker.segments[1].planned_turn_mdeg == 20000);

    state = execute_route(&r, &now, 4000U, saw, &saw_count);
    assert(state == MISSION_STATE_COMPLETED);
    host_sim_get_pose(&x, &y, &h);
    assert(pose_distance_mm(x, y, 794, 0) <= 20.0);
    assert(wrap_diff_abs(h, 10000) <= MISSION_HEADING_TOLERANCE_MDEG);
    assert(saw_heading(saw, saw_count, 350000));
    assert(saw_heading(saw, saw_count, 10000));
    assert(result_store_get_summary(&summary));
    assert(summary.reached_count == 3U);

    /* 90000 -> 0 clockwise L-route. */
    pts[0] = make_point(0, 0, 0U, 0U);
    pts[1] = make_point(0, 400, 0U, 0U);
    pts[2] = make_point(400, 400, 0U, 0U);
    r = make_route(1U, 3U, 200U, 20000U,
                   (uint8_t)ROUTE_POLICY_CONTINUE, pts);
    check_route_reference(&r);
    assert(s_worker.segments[0].target_heading_mdeg == 90000);
    assert(s_worker.segments[0].planned_turn_mdeg == 0);
    assert(s_worker.segments[1].target_heading_mdeg == 0);
    assert(s_worker.segments[1].planned_turn_mdeg == -90000);

    state = execute_route(&r, &now, 4000U, saw, &saw_count);
    assert(state == MISSION_STATE_COMPLETED);
    host_sim_get_pose(&x, &y, &h);
    assert(pose_distance_mm(x, y, 400, 400) <= 20.0);
    assert(wrap_diff_abs(h, 0) <= MISSION_HEADING_TOLERANCE_MDEG);
    assert(saw_heading(saw, saw_count, 90000));
    assert(saw_heading(saw, saw_count, 0));
    assert(result_store_get_summary(&summary));
    assert(summary.reached_count == 3U);
}

static void test_four_quadrant_execution_output(void)
{
    route_point_t pts[6];
    route_data_t r;
    int32_t saw[16];
    uint32_t saw_count = 0U;
    uint32_t now = 0U;
    int32_t x;
    int32_t y;
    int32_t h;
    mission_state_t state;
    result_summary_t summary;

    pts[0] = make_point(0, 0, 0U, 0U);
    pts[1] = make_point(400, 400, 0U, 0U);
    pts[2] = make_point(-400, 400, 0U, 0U);
    pts[3] = make_point(-400, -400, 0U, 0U);
    pts[4] = make_point(400, -400, 0U, 0U);
    pts[5] = make_point(0, 0, 0U, 0U);
    r = make_route(1U, 6U, 200U, 20000U,
                   (uint8_t)ROUTE_POLICY_CONTINUE, pts);

    state = execute_route(&r, &now, 12000U, saw, &saw_count);
    assert(state == MISSION_STATE_COMPLETED);
    host_sim_get_pose(&x, &y, &h);
    assert(pose_distance_mm(x, y, 0, 0) <= 20.0);
    assert(wrap_diff_abs(h, 135000) <= MISSION_HEADING_TOLERANCE_MDEG);
    assert(saw_heading(saw, saw_count, 45000));
    assert(saw_heading(saw, saw_count, 180000));
    assert(saw_heading(saw, saw_count, 270000));
    assert(saw_heading(saw, saw_count, 0));
    assert(saw_heading(saw, saw_count, 135000));
    assert(result_store_get_summary(&summary));
    assert(summary.reached_count == 6U);
}

static void test_31_segment_limit_and_execution(void)
{
    route_point_t pts[MISSION_MAX_POINTS];
    route_data_t r;
    route_data_t active;
    uint32_t crc;
    uint32_t now = 1000U;
    uint32_t i;
    int32_t saw[16];
    uint32_t saw_count = 0U;
    int32_t x;
    int32_t y;
    int32_t h;
    mission_state_t state;
    result_summary_t summary;

    assert(MISSION_MAX_POINTS == 32U);
    assert(MISSION_MAX_POINTS - 1U == 31U);

    for (i = 0U; i < MISSION_MAX_POINTS; ++i) {
        pts[i] = make_point((int32_t)(i * 50U), 0, 0U, 0U);
    }
    r = make_route(1U, MISSION_MAX_POINTS, 200U, 20000U,
                   (uint8_t)ROUTE_POLICY_CONTINUE, pts);

    reset_all();
    /* 31 segments are allowed; a 33rd point/count is rejected. */
    assert(route_store_begin(1U, 33U, 200U, 20000U,
                             (uint8_t)ROUTE_POLICY_CONTINUE,
                             now) == ROUTE_STORE_ERR_RANGE);
    assert(route_store_begin(1U, 1U, 200U, 20000U,
                             (uint8_t)ROUTE_POLICY_CONTINUE,
                             now) == ROUTE_STORE_ERR_RANGE);
    assert(route_store_begin(1U, MISSION_MAX_POINTS, 200U, 20000U,
                             (uint8_t)ROUTE_POLICY_CONTINUE,
                             now) == ROUTE_STORE_OK);
    assert(route_store_point(1U, MISSION_MAX_POINTS, 0, 0, 0U, 0U, now) ==
           ROUTE_STORE_ERR_RANGE);
    assert(route_store_point(1U, 0U, 1, 0, 0U, 0U, now) ==
           ROUTE_STORE_ERR_RANGE);
    for (i = 0U; i < MISSION_MAX_POINTS; ++i) {
        assert(route_store_point(1U, i, pts[i].x_mm, pts[i].y_mm,
                                 pts[i].sample, pts[i].dwell_ms,
                                 now) == ROUTE_STORE_OK);
    }
    crc = route_store_crc16(&r);
    assert(route_store_commit(1U, crc ^ 1U, now) == ROUTE_STORE_ERR_ROUTE_CRC);
    assert(!route_store_has_active());
    assert(route_store_commit(1U, crc, now) == ROUTE_STORE_OK);
    assert(route_store_get_active(&active));
    assert(active.count == MISSION_MAX_POINTS && active.route_id == 1U);

    /* Exactly 31 precomputed segments; the 32nd point is the end of seg 31. */
    mission_init();
    compute_segments(&active);
    assert(sizeof(s_worker.segments) / sizeof(s_worker.segments[0]) == 31U);
    for (i = 0U; i < 31U; ++i) {
        check_segment_reference(&active, (uint16_t)i,
                                i == 0U ? 90000
                                        : s_worker.segments[i - 1U]
                                              .target_heading_mdeg);
        assert(s_worker.segments[i].distance_mm == 50);
        assert(s_worker.segments[i].target_heading_mdeg == 0);
    }
    assert(s_worker.segments[0].planned_turn_mdeg == -90000);
    assert(s_worker.segments[30].x1_mm == 1550);
    assert(s_worker.segments[30].y1_mm == 0);

    state = execute_route(&r, &now, 6000U, saw, &saw_count);
    assert(state == MISSION_STATE_COMPLETED);
    host_sim_get_pose(&x, &y, &h);
    assert(pose_distance_mm(x, y, 1550, 0) <= 20.0);
    assert(wrap_diff_abs(h, 0) <= MISSION_HEADING_TOLERANCE_MDEG);
    assert(result_store_get_summary(&summary));
    assert(summary.reached_count == 32U);
    assert(summary.state == MISSION_STATE_COMPLETED);
}

int main(void)
{
    test_heading_and_angle_wrap();
    test_axes_quadrants_negative_and_45deg();
    test_wrap_350_to_10_and_90_to_0();
    test_four_quadrant_execution_output();
    test_31_segment_limit_and_execution();
    puts("test_geometry PASS");
    return 0;
}
