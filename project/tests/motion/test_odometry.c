#include <math.h>
#include <stdio.h>

#include "motion_control.h"
#include "motion_stubs.h"
#include "test_common.h"

static double norm_mdeg(double h)
{
    h = fmod(h, 360000.0);
    if (h < 0.0) {
        h += 360000.0;
    }
    return h;
}

static double wrap_diff(double a, double b)
{
    double d = norm_mdeg(a) - norm_mdeg(b);
    if (d > 180000.0) {
        d -= 360000.0;
    } else if (d < -180000.0) {
        d += 360000.0;
    }
    return fabs(d);
}

static int setup_motion(void)
{
    stub_motion_reset_all();
    stub_os_set_tick_hz(1000U);
    stub_os_set_tick(0U);
    if (motion_control_init() != 0) {
        return 1;
    }
    if (test_load_calibration(1U) != 0) {
        return 1;
    }
    test_step_ms(0U);
    return 0;
}

typedef struct {
    double x;
    double y;
    double h;
} pose_ref_t;

static void ref_step(pose_ref_t *ref, const int32_t counts[4],
                     double counts_per_m)
{
    const double pi = 3.14159265358979323846;
    const double track = 200.0;
    const double scale = 1000.0;
    double d[4];
    double left;
    double right;
    double ds;
    double dh;
    double mid;
    uint32_t i;

    for (i = 0U; i < 4U; i++) {
        d[i] = (double)counts[i] * 1000.0 / counts_per_m;
    }
    left = (d[0] + d[2]) / 2.0;
    right = (d[1] + d[3]) / 2.0;
    ds = (left + right) / 2.0;
    dh = (right - left) * 180000.0 / (pi * track * scale / 1000.0);
    mid = (ref->h + dh / 2.0) * pi / 180000.0;
    ref->x += ds * cos(mid);
    ref->y += ds * sin(mid);
    ref->h = norm_mdeg(ref->h + dh);
}

static int check_pose(const pose_ref_t *ref, int32_t allow_mm,
                      int32_t allow_mdeg)
{
    int32_t x;
    int32_t y;
    int32_t h;
    double dx;
    double dy;
    double dh;

    motion_get_pose(&x, &y, &h);
    dx = fabs((double)x - ref->x);
    dy = fabs((double)y - ref->y);
    dh = wrap_diff((double)h, ref->h);
    if (dx > (double)allow_mm || dy > (double)allow_mm ||
        dh > (double)allow_mdeg) {
        fprintf(stderr,
                "pose mismatch got (%ld,%ld,%ld) ref (%.3f,%.3f,%.3f) "
                "err (%.3f,%.3f,%.3f)\n",
                (long)x, (long)y, (long)h, ref->x, ref->y, ref->h,
                dx, dy, dh);
        return 1;
    }
    return 0;
}

static int test_straight_one_meter(void)
{
    pose_ref_t ref = {0.0, 0.0, 90000.0};
    const int32_t counts[4] = {10, 10, 10, 10};
    int32_t x;
    int32_t y;
    int32_t h;

    CHECK(setup_motion() == 0);
    motion_pose_reset(0, 0, 90000);
    for (int cycle = 0; cycle < 500; cycle++) {
        test_inject_logical(counts);
        test_step_ms(10U);
        ref_step(&ref, counts, 5000.0);
    }
    CHECK(check_pose(&ref, 1, 1) == 0);
    motion_get_pose(&x, &y, &h);
    CHECK(y >= 999 && y <= 1001);
    CHECK(x >= -1 && x <= 1);
    CHECK(h == 90000);
    return 0;
}

static int test_turn_left_right_and_wrap(void)
{
    pose_ref_t ref;
    const int32_t ccw[4] = {-1, 1, -1, 1};
    const int32_t cw[4] = {1, -1, 1, -1};
    int32_t x;
    int32_t y;
    int32_t h;

    CHECK(setup_motion() == 0);

    /* 90 deg CCW from +Y. */
    motion_pose_reset(0, 0, 90000);
    ref.x = 0.0;
    ref.y = 0.0;
    ref.h = 90000.0;
    for (int cycle = 0; cycle < 786; cycle++) {
        test_inject_logical(ccw);
        test_step_ms(10U);
        ref_step(&ref, ccw, 5000.0);
    }
    CHECK(check_pose(&ref, 1, 1) == 0);
    motion_get_pose(&x, &y, &h);
    CHECK(h >= 180000 - 120 && h <= 180000 + 120);

    /* 90 deg CW from +Y. */
    motion_pose_reset(0, 0, 90000);
    ref.x = 0.0;
    ref.y = 0.0;
    ref.h = 90000.0;
    for (int cycle = 0; cycle < 786; cycle++) {
        test_inject_logical(cw);
        test_step_ms(10U);
        ref_step(&ref, cw, 5000.0);
    }
    CHECK(check_pose(&ref, 1, 1) == 0);
    motion_get_pose(&x, &y, &h);
    CHECK(h <= 120 || h >= 360000 - 120);

    /* Heading wrap across 360000 -> 0: 300 deg + 90 deg -> 30 deg. */
    motion_pose_reset(0, 0, 300000);
    ref.x = 0.0;
    ref.y = 0.0;
    ref.h = 300000.0;
    for (int cycle = 0; cycle < 786; cycle++) {
        test_inject_logical(ccw);
        test_step_ms(10U);
        ref_step(&ref, ccw, 5000.0);
    }
    CHECK(check_pose(&ref, 1, 1) == 0);
    motion_get_pose(&x, &y, &h);
    CHECK(h >= 30000 - 120 && h <= 30000 + 120);
    return 0;
}

static int test_180_and_negative_coordinates(void)
{
    pose_ref_t ref;
    const int32_t ccw[4] = {-1, 1, -1, 1};
    const int32_t forward[4] = {10, 10, 10, 10};
    int32_t x;
    int32_t y;
    int32_t h;

    CHECK(setup_motion() == 0);
    motion_pose_reset(0, 0, 90000);
    ref.x = 0.0;
    ref.y = 0.0;
    ref.h = 90000.0;
    for (int cycle = 0; cycle < 1571; cycle++) {
        test_inject_logical(ccw);
        test_step_ms(10U);
        ref_step(&ref, ccw, 5000.0);
    }
    CHECK(check_pose(&ref, 1, 1) == 0);
    motion_get_pose(&x, &y, &h);
    CHECK(h >= 270000 - 80 && h <= 270000 + 80);

    /* Facing 180 deg from (-500,-300): forward moves toward -Y. */
    motion_pose_reset(-500, -300, 180000);
    ref.x = -500.0;
    ref.y = -300.0;
    ref.h = 180000.0;
    for (int cycle = 0; cycle < 500; cycle++) {
        test_inject_logical(forward);
        test_step_ms(10U);
        ref_step(&ref, forward, 5000.0);
    }
    CHECK(check_pose(&ref, 1, 1) == 0);
    motion_get_pose(&x, &y, &h);
    CHECK(x >= -1501 && x <= -1499);
    CHECK(y >= -301 && y <= -299);
    CHECK(h == 180000);
    return 0;
}

static int test_long_integration_and_reset(void)
{
    pose_ref_t ref;
    const int32_t counts[4] = {3, 2, 3, 2};
    int32_t x;
    int32_t y;
    int32_t h;

    CHECK(setup_motion() == 0);
    motion_pose_reset(0, 0, 90000);
    ref.x = 0.0;
    ref.y = 0.0;
    ref.h = 90000.0;
    for (int cycle = 0; cycle < 5000; cycle++) {
        test_inject_logical(counts);
        test_step_ms(10U);
        ref_step(&ref, counts, 5000.0);
    }
    CHECK(check_pose(&ref, 1, 1) == 0);

    motion_pose_reset(-123, 456, -90000);
    motion_get_pose(&x, &y, &h);
    CHECK(x == -123);
    CHECK(y == 456);
    CHECK(h == 270000);
    return 0;
}

static int test_fractional_low_speed_counts(void)
{
    pose_ref_t ref = {0.0, 0.0, 90000.0};
    const int32_t one_count[4] = {1, 1, 1, 1};
    int32_t x;
    int32_t y;
    int32_t h;

    CHECK(setup_motion() == 0);
    for (uint32_t i = 0U; i < 4U; i++) {
        char w[8];
        const char *args[5];
        (void)snprintf(w, sizeof(w), "%lu", (unsigned long)i);
        args[0] = w;
        args[1] = "1232"; /* 1 count = 0.811688... mm */
        args[2] = "200";
        args[3] = "0";
        args[4] = "0";
        CHECK(test_cmd_ok("SET_WHEEL", args, 5U) == 0);
    }
    CHECK(test_cmd("CHECK", NULL, 0U, "1|1|0", NULL) == 0);
    motion_pose_reset(0, 0, 90000);
    for (int cycle = 0; cycle < 1232; cycle++) {
        test_inject_logical(one_count);
        test_step_ms(10U);
        ref_step(&ref, one_count, 1232.0);
    }
    CHECK(check_pose(&ref, 1, 1) == 0);
    motion_get_pose(&x, &y, &h);
    CHECK(y >= 999 && y <= 1001);
    CHECK(x >= -1 && x <= 1);
    CHECK(h == 90000);
    return 0;
}

int main(void)
{
    if (test_straight_one_meter() != 0 ||
        test_turn_left_right_and_wrap() != 0 ||
        test_180_and_negative_coordinates() != 0 ||
        test_long_integration_and_reset() != 0 ||
        test_fractional_low_speed_counts() != 0) {
        return 1;
    }
    printf("test_odometry PASS\n");
    return 0;
}
