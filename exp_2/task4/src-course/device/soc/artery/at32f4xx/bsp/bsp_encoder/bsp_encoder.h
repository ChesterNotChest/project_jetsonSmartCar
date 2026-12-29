/*
 * Course task 17 quadrature encoder BSP for the real course package.
 *
 * Encoder M1..M4 follow the working route_car encoder mapping in
 * project/firmware/src/motion/encoder.c:
 *   M1: PB14 / PB15 EXINT14 (shared EXINT15_10)
 *   M2: PB8  / PB9  EXINT8  (shared EXINT9_5)
 *   M3: PA2  / PA3  EXINT2
 *   M4: PB0  / PB1  EXINT0
 * Only the A phase is on EXINT (both edges); B is sampled in the handler.
 * The older schematic-derived PB13/PB12 and PB9/PB8 assignment for M1/M2
 * is superseded by the working project mapping above.
 *
 * Count width: int32_t per channel, read and cleared inside a short
 * interrupt-locked critical section.  One second at the encoder's 100 kHz
 * response limit is 100000 counts, far below INT32_MAX.
 *
 * This code is compile-verified only.  It has NOT been run on the car in
 * this adaptation revision.
 */
#ifndef COURSE_TASK4_BSP_ENCODER_H
#define COURSE_TASK4_BSP_ENCODER_H

#include <stdint.h>

#include "at32f403a_407.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ENCODER_PPR                         11
#define ENCODER_GEAR_RATIO                  56
#define ENCODER_EDGES_PER_PULSE             2
#define ENCODER_COUNTS_PER_OUTPUT_REV       (ENCODER_GEAR_RATIO * ENCODER_PPR * ENCODER_EDGES_PER_PULSE)

typedef enum {
    ENCODER_ID_M1 = 0,
    ENCODER_ID_M2,
    ENCODER_ID_M3,
    ENCODER_ID_M4,
    ENCODER_MAX
} Encoder_ID;

/*
 * Configure the eight GPIO inputs, four EXINT lines and NVIC IRQs.
 * Returns 0 on success, -1 on read-back mismatch.
 *
 * The course package's target_config.h sets
 * LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT=0, so this BSP uses the Flash vector
 * table and strong EXINTx_IRQHandler() definitions.  It does NOT call
 * LOS_HwiCreate(); the old openharmony-car adaptation did, because it was
 * built against a support package with the opposite setting.
 */
int encoder_init(void);

/*
 * Atomically snapshot and clear the four 32-bit deltas.
 * Must be called from thread context; the critical section contains only
 * four copies and four stores, no printf or floating point.
 */
void encoder_read_and_clear(int32_t counts[ENCODER_MAX]);

/* Print the pin/EXINT/IRQ table and the 56*11*2 calibration. */
void encoder_log_config(void);

#ifdef __cplusplus
}
#endif

#endif /* COURSE_TASK4_BSP_ENCODER_H */
