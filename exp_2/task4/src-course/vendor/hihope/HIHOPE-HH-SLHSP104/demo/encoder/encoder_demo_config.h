/*
 * Bench configuration for the course task 17 encoder demo.
 *
 * The delivered course_encoder.bin is built with the safe defaults below:
 *   - motors are not driven; rotate the wheels by hand to verify counting;
 *   - the sampler prints raw counts and the elapsed tick period once per
 *     second.
 *
 * For a powered bench test with the wheels lifted and the supply current
 * limited, change COURSE_ENCODER_DRIVE_PULSE to a small raw pulse (for
 * example 400 = 10 % high time).  Motor_Set_Pulse() bypasses the public
 * dead-zone lift on purpose so that a low duty is reachable.
 *
 * COURSE_ENCODER_DYNAMIC_DUTY=1 additionally steps all four motors through
 * 10/20/30/20/10/0 % every sample.  It is off by default.
 */
#ifndef COURSE_TASK4_ENCODER_DEMO_CONFIG_H
#define COURSE_TASK4_ENCODER_DEMO_CONFIG_H

#ifndef COURSE_ENCODER_DRIVE_PULSE
#define COURSE_ENCODER_DRIVE_PULSE 0
#endif

#ifndef COURSE_ENCODER_DYNAMIC_DUTY
#define COURSE_ENCODER_DYNAMIC_DUTY 0
#endif

#ifndef COURSE_ENCODER_SAMPLE_MS
#define COURSE_ENCODER_SAMPLE_MS 1000
#endif

#if (COURSE_ENCODER_DRIVE_PULSE < 0) || (COURSE_ENCODER_DRIVE_PULSE > 4000)
#error "COURSE_ENCODER_DRIVE_PULSE must be in 0..4000"
#endif

#if COURSE_ENCODER_DYNAMIC_DUTY && (COURSE_ENCODER_DRIVE_PULSE <= 0)
#error "COURSE_ENCODER_DYNAMIC_DUTY requires a nonzero COURSE_ENCODER_DRIVE_PULSE"
#endif

#endif /* COURSE_TASK4_ENCODER_DEMO_CONFIG_H */
