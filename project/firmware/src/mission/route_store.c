#include "mission/route_store.h"

#include <stddef.h>
#include <string.h>

#include "mission/mission_lock.h"
#include "serial/protocol_codec.h"

static route_data_t s_staging;
static route_data_t s_active;
static uint32_t s_staging_bits;
static bool s_has_staging;
static bool s_has_active;
static uint32_t s_staging_id;
static uint32_t s_high_water;
static uint32_t s_staging_last_ms;

static bool point_ranges_valid(const route_point_t *p)
{
    if (p->x_mm < MISSION_X_MIN_MM || p->x_mm > MISSION_X_MAX_MM ||
        p->y_mm < MISSION_Y_MIN_MM || p->y_mm > MISSION_Y_MAX_MM) {
        return false;
    }
    if (p->sample > 1U || p->dwell_ms > MISSION_DWELL_MAX_MS) {
        return false;
    }
    return true;
}

static bool route_header_valid(uint16_t count, uint16_t speed_mm_s,
                               uint32_t turn_rate_mdeg_s, uint8_t policy)
{
    if (count < MISSION_MIN_POINTS || count > MISSION_MAX_POINTS) {
        return false;
    }
    if (speed_mm_s < MISSION_SPEED_MIN_MM_S ||
        speed_mm_s > MISSION_SPEED_MAX_MM_S) {
        return false;
    }
    if (turn_rate_mdeg_s < MISSION_TURN_MIN_MDEG_S ||
        turn_rate_mdeg_s > MISSION_TURN_MAX_MDEG_S) {
        return false;
    }
    if (policy != (uint8_t)ROUTE_POLICY_CONTINUE &&
        policy != (uint8_t)ROUTE_POLICY_STOP) {
        return false;
    }
    return true;
}

static uint32_t count_mask(uint16_t count)
{
    if (count >= 32U) {
        return 0xFFFFFFFFU;
    }
    return (1UL << count) - 1UL;
}

static void staging_expire_if_needed(uint32_t now_ms)
{
    if (s_has_staging &&
        (uint32_t)(now_ms - s_staging_last_ms) >= MISSION_STAGING_TIMEOUT_MS) {
        s_has_staging = false;
        s_staging_bits = 0U;
        memset(&s_staging, 0, sizeof(s_staging));
    }
}

static void crc_put_u16(uint16_t *crc, uint16_t v)
{
    *crc = protocol_crc16_update(*crc, (uint8_t)(v & 0xFFU));
    *crc = protocol_crc16_update(*crc, (uint8_t)((v >> 8) & 0xFFU));
}

static void crc_put_u32(uint16_t *crc, uint32_t v)
{
    *crc = protocol_crc16_update(*crc, (uint8_t)(v & 0xFFU));
    *crc = protocol_crc16_update(*crc, (uint8_t)((v >> 8) & 0xFFU));
    *crc = protocol_crc16_update(*crc, (uint8_t)((v >> 16) & 0xFFU));
    *crc = protocol_crc16_update(*crc, (uint8_t)((v >> 24) & 0xFFU));
}

uint16_t route_store_crc16(const route_data_t *route)
{
    uint16_t crc = PROTOCOL_CRC_INIT;
    uint16_t i;

    if (route == NULL) {
        return 0U;
    }
    crc_put_u32(&crc, route->route_id);
    crc_put_u16(&crc, route->count);
    crc_put_u16(&crc, route->speed_mm_s);
    crc_put_u32(&crc, route->turn_rate_mdeg_s);
    crc = protocol_crc16_update(crc, route->policy);
    for (i = 0U; i < route->count && i < MISSION_MAX_POINTS; ++i) {
        const route_point_t *p = &route->points[i];
        crc_put_u32(&crc, (uint32_t)p->x_mm);
        crc_put_u32(&crc, (uint32_t)p->y_mm);
        crc = protocol_crc16_update(crc, p->sample);
        crc_put_u16(&crc, p->dwell_ms);
    }
    return crc;
}

void route_store_init(void)
{
    uint32_t key = mission_lock();
    memset(&s_staging, 0, sizeof(s_staging));
    memset(&s_active, 0, sizeof(s_active));
    s_staging_bits = 0U;
    s_has_staging = false;
    s_has_active = false;
    s_staging_id = 0U;
    s_high_water = 0U;
    s_staging_last_ms = 0U;
    mission_unlock(key);
}

void route_store_reset(void)
{
    route_store_init();
}

void route_store_tick(uint32_t now_ms)
{
    uint32_t key = mission_lock();
    staging_expire_if_needed(now_ms);
    mission_unlock(key);
}

route_store_result_t route_store_begin(uint32_t route_id, uint16_t count,
                                       uint16_t speed_mm_s,
                                       uint32_t turn_rate_mdeg_s,
                                       uint8_t policy, uint32_t now_ms)
{
    uint32_t key;
    route_store_result_t result = ROUTE_STORE_OK;

    if (route_id == 0U) {
        return ROUTE_STORE_ERR_RANGE;
    }
    if (!route_header_valid(count, speed_mm_s, turn_rate_mdeg_s, policy)) {
        return ROUTE_STORE_ERR_RANGE;
    }
    key = mission_lock();
    staging_expire_if_needed(now_ms);
    if (route_id <= s_high_water) {
        mission_unlock(key);
        return ROUTE_STORE_ERR_STALE_ROUTE;
    }
    memset(&s_staging, 0, sizeof(s_staging));
    s_staging.route_id = route_id;
    s_staging.count = count;
    s_staging.speed_mm_s = speed_mm_s;
    s_staging.turn_rate_mdeg_s = turn_rate_mdeg_s;
    s_staging.policy = policy;
    s_staging_bits = 0U;
    s_staging_id = route_id;
    s_staging_last_ms = now_ms;
    s_has_staging = true;
    s_high_water = route_id;
    mission_unlock(key);
    return result;
}

route_store_result_t route_store_point(uint32_t route_id, uint32_t index,
                                       int32_t x_mm, int32_t y_mm,
                                       uint8_t sample, uint16_t dwell_ms,
                                       uint32_t now_ms)
{
    uint32_t key;
    route_point_t candidate;
    route_store_result_t result = ROUTE_STORE_OK;

    candidate.x_mm = x_mm;
    candidate.y_mm = y_mm;
    candidate.sample = sample;
    candidate.dwell_ms = dwell_ms;
    candidate.reserved = 0U;
    if (!point_ranges_valid(&candidate)) {
        return ROUTE_STORE_ERR_RANGE;
    }
    if (index >= MISSION_MAX_POINTS) {
        return ROUTE_STORE_ERR_RANGE;
    }
    if (index == 0U && (x_mm != 0 || y_mm != 0)) {
        return ROUTE_STORE_ERR_RANGE;
    }
    key = mission_lock();
    staging_expire_if_needed(now_ms);
    if (!s_has_staging || s_staging.route_id != route_id) {
        result = (route_id < s_high_water) ? ROUTE_STORE_ERR_STALE_ROUTE
                                           : ROUTE_STORE_ERR_INCOMPLETE;
        mission_unlock(key);
        return result;
    }
    if (index >= s_staging.count) {
        mission_unlock(key);
        return ROUTE_STORE_ERR_RANGE;
    }
    if ((s_staging_bits & (1UL << index)) != 0U) {
        const route_point_t *old = &s_staging.points[index];
        if (old->x_mm != x_mm || old->y_mm != y_mm ||
            old->sample != sample || old->dwell_ms != dwell_ms) {
            mission_unlock(key);
            return ROUTE_STORE_ERR_CONFLICT;
        }
        s_staging_last_ms = now_ms;
        mission_unlock(key);
        return ROUTE_STORE_OK;
    }
    s_staging.points[index] = candidate;
    s_staging_bits |= (1UL << index);
    s_staging_last_ms = now_ms;
    mission_unlock(key);
    return ROUTE_STORE_OK;
}

static route_store_result_t validate_staging_locked(uint32_t route_id,
                                                    uint32_t route_crc,
                                                    uint32_t now_ms)
{
    uint16_t i;

    staging_expire_if_needed(now_ms);
    if (!s_has_staging || s_staging.route_id != route_id) {
        if (route_id < s_high_water) {
            return ROUTE_STORE_ERR_STALE_ROUTE;
        }
        return ROUTE_STORE_ERR_INCOMPLETE;
    }
    if (route_id == 0U ||
        !route_header_valid(s_staging.count, s_staging.speed_mm_s,
                            s_staging.turn_rate_mdeg_s, s_staging.policy)) {
        return ROUTE_STORE_ERR_RANGE;
    }
    if (s_staging.count < MISSION_MIN_POINTS ||
        s_staging.count > MISSION_MAX_POINTS) {
        return ROUTE_STORE_ERR_RANGE;
    }
    if ((s_staging_bits & count_mask(s_staging.count)) !=
        count_mask(s_staging.count)) {
        return ROUTE_STORE_ERR_INCOMPLETE;
    }
    for (i = 0U; i < s_staging.count; ++i) {
        const route_point_t *p = &s_staging.points[i];
        if (!point_ranges_valid(p)) {
            return ROUTE_STORE_ERR_RANGE;
        }
        if (i == 0U && (p->x_mm != 0 || p->y_mm != 0)) {
            return ROUTE_STORE_ERR_RANGE;
        }
        if (i > 0U) {
            int64_t dx = (int64_t)p->x_mm - (int64_t)s_staging.points[i - 1U].x_mm;
            int64_t dy = (int64_t)p->y_mm - (int64_t)s_staging.points[i - 1U].y_mm;
            int64_t dist2 = dx * dx + dy * dy;
            if (dist2 < (int64_t)MISSION_MIN_SEGMENT_MM * MISSION_MIN_SEGMENT_MM) {
                return ROUTE_STORE_ERR_RANGE;
            }
        }
    }
    if ((uint32_t)route_store_crc16(&s_staging) != route_crc) {
        return ROUTE_STORE_ERR_ROUTE_CRC;
    }
    return ROUTE_STORE_OK;
}

route_store_result_t route_store_validate_commit(uint32_t route_id,
                                                 uint32_t route_crc,
                                                 uint32_t now_ms)
{
    uint32_t key = mission_lock();
    route_store_result_t result = validate_staging_locked(route_id, route_crc, now_ms);
    mission_unlock(key);
    return result;
}

route_store_result_t route_store_commit(uint32_t route_id, uint32_t route_crc,
                                        uint32_t now_ms)
{
    uint32_t key = mission_lock();
    route_store_result_t result = validate_staging_locked(route_id, route_crc, now_ms);

    if (result == ROUTE_STORE_OK) {
        s_active = s_staging;
        s_has_active = true;
        memset(&s_staging, 0, sizeof(s_staging));
        s_staging_bits = 0U;
        s_has_staging = false;
        s_staging_id = 0U;
    }
    mission_unlock(key);
    return result;
}

bool route_store_get_active(route_data_t *out)
{
    uint32_t key;
    bool ok;

    if (out == NULL) {
        return false;
    }
    key = mission_lock();
    ok = s_has_active;
    if (ok) {
        *out = s_active;
    }
    mission_unlock(key);
    return ok;
}

bool route_store_has_active(void)
{
    uint32_t key = mission_lock();
    bool ok = s_has_active;
    mission_unlock(key);
    return ok;
}

uint32_t route_store_active_id(void)
{
    uint32_t key = mission_lock();
    uint32_t id = s_has_active ? s_active.route_id : 0U;
    mission_unlock(key);
    return id;
}

uint32_t route_store_route_high_water(void)
{
    uint32_t key = mission_lock();
    uint32_t id = s_high_water;
    mission_unlock(key);
    return id;
}

bool route_store_staging_present(void)
{
    uint32_t key = mission_lock();
    bool present = s_has_staging;
    mission_unlock(key);
    return present;
}

uint16_t route_store_staging_loaded_count(void)
{
    uint32_t key = mission_lock();
    uint16_t count = 0U;
    uint16_t i;

    if (s_has_staging) {
        for (i = 0U; i < s_staging.count; ++i) {
            if ((s_staging_bits & (1UL << i)) != 0U) {
                ++count;
            }
        }
    }
    mission_unlock(key);
    return count;
}
