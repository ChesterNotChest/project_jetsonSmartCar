/*
 * route_car four-channel EXINT quadrature encoder driver.
 * Physical M1..M4 follow iCar id0..id3: M1/id0 PB14/PB15 EXINT14 (shared
 * EXINT15_10), M2/id1 PB8/PB9 EXINT8 (shared EXINT9_5), M3/id2 PA2/PA3
 * EXINT2, M4/id3 PB0/PB1 EXINT0. Strong Flash-vector handlers replace the
 * weak defaults; no LOS_HwiCreate is used.
 */
#ifndef ROUTE_CAR_MOTION_ENCODER_H
#define ROUTE_CAR_MOTION_ENCODER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ENCODER_CHANNEL_COUNT 4U
#define ENCODER_PPR 11U
#define ENCODER_GEAR_RATIO 56U
#define ENCODER_EDGES_PER_PULSE 2U
#define ENCODER_THEORY_COUNTS_PER_REV \
    (ENCODER_PPR * ENCODER_GEAR_RATIO * ENCODER_EDGES_PER_PULSE)

/* Configure four inputs, EXINT lines and NVIC priority 1. Returns 0 on
 * success, -1 on EXINT read-back mismatch. */
int encoder_init(void);

/* Atomically copy and clear all four 32-bit physical M1..M4 deltas in one
 * short LOS_IntLock/LOS_IntRestore section. No formatting/sign math inside. */
void encoder_read_and_clear(int32_t physical_counts[ENCODER_CHANNEL_COUNT]);

/* Apply logical wheel map and encoder_sign outside the critical section. */
void encoder_read_logical(const uint8_t wheel_map[ENCODER_CHANNEL_COUNT],
                          const int8_t encoder_sign[ENCODER_CHANNEL_COUNT],
                          int32_t logical_counts[ENCODER_CHANNEL_COUNT]);

/* Clear all accumulated counts (does not reset EXINT configuration). */
void encoder_clear_counts(void);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_MOTION_ENCODER_H */
