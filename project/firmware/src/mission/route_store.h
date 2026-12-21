/*
 * route_car route staging/active buffers and canonical route CRC.
 *
 * Two fixed route buffers are used: staging receives BEGIN/POINT updates and
 * active is replaced atomically only after full validation and CRC match in
 * COMMIT. A failed BEGIN/POINT/COMMIT never alters the active route.
 */
#ifndef ROUTE_CAR_ROUTE_STORE_H
#define ROUTE_CAR_ROUTE_STORE_H

#include <stdbool.h>
#include <stdint.h>

#include "mission/mission_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int32_t x_mm;
    int32_t y_mm;
    uint16_t dwell_ms;
    uint8_t sample; /* 0 or 1 */
    uint8_t reserved;
} route_point_t;

typedef struct {
    uint32_t route_id;
    uint16_t count;
    uint16_t speed_mm_s;
    uint32_t turn_rate_mdeg_s;
    uint8_t policy; /* route_policy_t */
    uint8_t reserved[3];
    route_point_t points[MISSION_MAX_POINTS];
} route_data_t;

typedef enum {
    ROUTE_STORE_OK = 0,
    ROUTE_STORE_ERR_STALE_ROUTE,
    ROUTE_STORE_ERR_RANGE,
    ROUTE_STORE_ERR_INCOMPLETE,
    ROUTE_STORE_ERR_ROUTE_CRC,
    ROUTE_STORE_ERR_CONFLICT,
} route_store_result_t;

void route_store_init(void);
void route_store_reset(void);

/* now_ms is the shared monotonic millisecond clock. Staging expires after
 * MISSION_STAGING_TIMEOUT_MS without a valid BEGIN/POINT update. */
route_store_result_t route_store_begin(uint32_t route_id, uint16_t count,
                                       uint16_t speed_mm_s,
                                       uint32_t turn_rate_mdeg_s,
                                       uint8_t policy, uint32_t now_ms);
route_store_result_t route_store_point(uint32_t route_id, uint32_t index,
                                       int32_t x_mm, int32_t y_mm,
                                       uint8_t sample, uint16_t dwell_ms,
                                       uint32_t now_ms);
route_store_result_t route_store_validate_commit(uint32_t route_id,
                                                 uint32_t route_crc,
                                                 uint32_t now_ms);
route_store_result_t route_store_commit(uint32_t route_id, uint32_t route_crc,
                                        uint32_t now_ms);

void route_store_tick(uint32_t now_ms);

bool route_store_get_active(route_data_t *out);
bool route_store_has_active(void);
uint32_t route_store_active_id(void);
uint32_t route_store_route_high_water(void);
bool route_store_staging_present(void);
uint16_t route_store_staging_loaded_count(void);

/* Canonical little-endian route CRC-16/CCITT-FALSE. The returned value is in
 * [0, 0xFFFF] and is compared with the upper-case 4-hex CRC field. */
uint16_t route_store_crc16(const route_data_t *route);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_ROUTE_STORE_H */
