/*
 * Short critical section wrapper for mission/route/result shared state.
 *
 * Firmware uses LiteOS-M interrupt locks only around small copies and cursor
 * updates. Host tests run single-threaded and compile with
 * ROUTE_CAR_HOST_TEST, where the lock is a no-op.
 */
#ifndef ROUTE_CAR_MISSION_LOCK_H
#define ROUTE_CAR_MISSION_LOCK_H

#include <stdint.h>

#ifdef ROUTE_CAR_HOST_TEST

static inline uint32_t mission_lock(void)
{
    return 0U;
}

static inline void mission_unlock(uint32_t key)
{
    (void)key;
}

#else /* firmware */

#include "los_interrupt.h"

static inline uint32_t mission_lock(void)
{
    return LOS_IntLock();
}

static inline void mission_unlock(uint32_t key)
{
    LOS_IntRestore(key);
}

#endif

#endif /* ROUTE_CAR_MISSION_LOCK_H */
