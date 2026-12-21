#include "mission/result_store.h"

#include <stddef.h>
#include <string.h>

#include "mission/mission_lock.h"

_Static_assert(sizeof(sample_record_t) == 36U, "sample_record_t must be 36 bytes");

static result_summary_t s_summary;
static trace_record_t s_trace[MISSION_MAX_TRACE_POINTS];
static sample_record_t s_samples[MISSION_MAX_SAMPLES];
static uint32_t s_trace_count;
static uint32_t s_sample_count;
static uint32_t s_version;
static uint32_t s_replaced_run_id;

static void bump_version_locked(void)
{
    ++s_version;
    if (s_version == 0U) {
        s_version = 1U;
    }
}

static void clear_slot_locked(bool bump)
{
    if (s_summary.run_id != 0U) {
        s_replaced_run_id = s_summary.run_id;
    }
    memset(&s_summary, 0, sizeof(s_summary));
    memset(s_trace, 0, sizeof(s_trace));
    memset(s_samples, 0, sizeof(s_samples));
    s_trace_count = 0U;
    s_sample_count = 0U;
    s_summary.trace_interval_ms = MISSION_TRACE_INITIAL_INTERVAL_MS;
    if (bump) {
        bump_version_locked();
    }
}

void result_store_init(void)
{
    uint32_t key = mission_lock();
    memset(&s_summary, 0, sizeof(s_summary));
    memset(s_trace, 0, sizeof(s_trace));
    memset(s_samples, 0, sizeof(s_samples));
    s_summary.trace_interval_ms = MISSION_TRACE_INITIAL_INTERVAL_MS;
    s_trace_count = 0U;
    s_sample_count = 0U;
    s_version = 0U;
    s_replaced_run_id = 0U;
    mission_unlock(key);
}

void result_store_reset(void)
{
    uint32_t key = mission_lock();
    clear_slot_locked(true);
    s_replaced_run_id = 0U;
    mission_unlock(key);
}

void result_store_clear(void)
{
    uint32_t key = mission_lock();
    clear_slot_locked(true);
    mission_unlock(key);
}

void result_store_begin_run(uint32_t run_id, uint32_t route_id,
                            uint32_t route_crc, uint32_t calibration_version)
{
    uint32_t key = mission_lock();

    if (s_summary.run_id != 0U) {
        s_replaced_run_id = s_summary.run_id;
    }
    memset(&s_summary, 0, sizeof(s_summary));
    memset(s_trace, 0, sizeof(s_trace));
    memset(s_samples, 0, sizeof(s_samples));
    s_trace_count = 0U;
    s_sample_count = 0U;
    s_summary.run_id = run_id;
    s_summary.route_id = route_id;
    s_summary.route_crc = route_crc;
    s_summary.calibration_version = calibration_version;
    s_summary.state = MISSION_STATE_COUNTDOWN;
    s_summary.fault = MISSION_FAULT_NONE;
    s_summary.trace_interval_ms = MISSION_TRACE_INITIAL_INTERVAL_MS;
    s_summary.valid = 1U;
    bump_version_locked();
    mission_unlock(key);
}

void result_store_set_state(mission_state_t state)
{
    uint32_t key = mission_lock();
    if (s_summary.state != state) {
        s_summary.state = state;
        bump_version_locked();
    }
    mission_unlock(key);
}

void result_store_set_fault(mission_fault_t fault)
{
    uint32_t key = mission_lock();
    if (s_summary.fault != fault) {
        s_summary.fault = fault;
        bump_version_locked();
    }
    mission_unlock(key);
}

void result_store_set_reached_count(uint16_t reached_count)
{
    uint32_t key = mission_lock();
    if (s_summary.reached_count != reached_count) {
        s_summary.reached_count = reached_count;
        bump_version_locked();
    }
    mission_unlock(key);
}

void result_store_set_calibration_version(uint32_t version)
{
    uint32_t key = mission_lock();
    if (s_summary.calibration_version != version) {
        s_summary.calibration_version = version;
        bump_version_locked();
    }
    mission_unlock(key);
}

void result_store_set_max_control_interval_us(uint32_t max_interval_us)
{
    uint32_t key = mission_lock();
    if (s_summary.max_control_interval_us != max_interval_us) {
        s_summary.max_control_interval_us = max_interval_us;
        bump_version_locked();
    }
    mission_unlock(key);
}

void result_store_mark_truncated(void)
{
    uint32_t key = mission_lock();
    if (s_summary.records_truncated == 0U) {
        s_summary.records_truncated = 1U;
        bump_version_locked();
    }
    mission_unlock(key);
}

void result_store_finalize(mission_state_t state, mission_fault_t fault,
                           uint16_t reached_count, uint32_t max_interval_us,
                           uint32_t rx_overflow, uint32_t tx_dropped)
{
    uint32_t key = mission_lock();

    s_summary.state = state;
    s_summary.fault = fault;
    s_summary.reached_count = reached_count;
    s_summary.sample_count = (uint16_t)s_sample_count;
    s_summary.trace_count = (uint16_t)s_trace_count;
    s_summary.max_control_interval_us = max_interval_us;
    s_summary.rx_overflow = rx_overflow;
    s_summary.tx_dropped = tx_dropped;
    bump_version_locked();
    mission_unlock(key);
}

bool result_store_append_trace(uint32_t timestamp_ms, int32_t x_mm,
                               int32_t y_mm, int32_t heading_mdeg)
{
    uint32_t key = mission_lock();
    trace_record_t rec;
    uint32_t i;
    uint32_t out_index;

    rec.timestamp_ms = timestamp_ms;
    rec.x_mm = x_mm;
    rec.y_mm = y_mm;
    rec.heading_mdeg = heading_mdeg;
    if (s_trace_count < MISSION_MAX_TRACE_POINTS) {
        s_trace[s_trace_count++] = rec;
    } else {
        trace_record_t old_latest = s_trace[MISSION_MAX_TRACE_POINTS - 1U];

        out_index = 1U;
        for (i = 2U; i <= 252U; i += 2U) {
            s_trace[out_index++] = s_trace[i];
        }
        s_trace[out_index++] = old_latest; /* index 127 */
        s_trace[out_index++] = rec;        /* index 128 */
        s_trace_count = out_index;         /* 129 */
        s_summary.trace_interval_ms *= 2U;
        if (s_summary.trace_interval_ms == 0U ||
            s_summary.trace_interval_ms > 60000U) {
            s_summary.trace_interval_ms = 60000U;
        }
    }
    s_summary.trace_count = (uint16_t)s_trace_count;
    bump_version_locked();
    mission_unlock(key);
    return true;
}

bool result_store_update_last_trace(uint32_t timestamp_ms, int32_t x_mm,
                                    int32_t y_mm, int32_t heading_mdeg)
{
    uint32_t key = mission_lock();
    trace_record_t rec;

    rec.timestamp_ms = timestamp_ms;
    rec.x_mm = x_mm;
    rec.y_mm = y_mm;
    rec.heading_mdeg = heading_mdeg;
    if (s_trace_count == 0U) {
        s_trace[0] = rec;
        s_trace_count = 1U;
        s_summary.trace_count = 1U;
    } else {
        s_trace[s_trace_count - 1U] = rec;
    }
    bump_version_locked();
    mission_unlock(key);
    return true;
}

bool result_store_terminal_trace(uint32_t timestamp_ms, int32_t x_mm,
                                 int32_t y_mm, int32_t heading_mdeg)
{
    uint32_t key = mission_lock();
    trace_record_t rec;
    trace_record_t *last;

    rec.timestamp_ms = timestamp_ms;
    rec.x_mm = x_mm;
    rec.y_mm = y_mm;
    rec.heading_mdeg = heading_mdeg;
    if (s_trace_count > 0U) {
        last = &s_trace[s_trace_count - 1U];
        if ((int32_t)(timestamp_ms - last->timestamp_ms) < 0) {
            rec.timestamp_ms = last->timestamp_ms;
        }
        last = &s_trace[s_trace_count - 1U];
        if (last->timestamp_ms == rec.timestamp_ms ||
            (last->x_mm == rec.x_mm && last->y_mm == rec.y_mm &&
             last->heading_mdeg == rec.heading_mdeg)) {
            *last = rec;
            bump_version_locked();
            mission_unlock(key);
            return true;
        }
    }
    mission_unlock(key);
    return result_store_append_trace(rec.timestamp_ms, rec.x_mm, rec.y_mm,
                                     rec.heading_mdeg);
}

bool result_store_samples_full(void)
{
    uint32_t key = mission_lock();
    bool full = (s_sample_count >= MISSION_MAX_SAMPLES);
    mission_unlock(key);
    return full;
}

bool result_store_append_sample(const sample_record_t *record)
{
    uint32_t key;
    bool ok = true;

    if (record == NULL) {
        return false;
    }
    key = mission_lock();
    if (s_sample_count >= MISSION_MAX_SAMPLES) {
        if (s_summary.records_truncated == 0U) {
            s_summary.records_truncated = 1U;
            bump_version_locked();
        }
        ok = false;
    } else {
        s_samples[s_sample_count++] = *record;
        s_summary.sample_count = (uint16_t)s_sample_count;
        bump_version_locked();
    }
    mission_unlock(key);
    return ok;
}

uint32_t result_store_version(void)
{
    uint32_t key = mission_lock();
    uint32_t v = s_version;
    mission_unlock(key);
    return v;
}

bool result_store_has_result(void)
{
    uint32_t key = mission_lock();
    bool valid = (s_summary.valid != 0U);
    mission_unlock(key);
    return valid;
}

uint32_t result_store_current_run_id(void)
{
    uint32_t key = mission_lock();
    uint32_t id = s_summary.run_id;
    mission_unlock(key);
    return id;
}

uint32_t result_store_replaced_run_id(void)
{
    uint32_t key = mission_lock();
    uint32_t id = s_replaced_run_id;
    mission_unlock(key);
    return id;
}

bool result_store_get_summary(result_summary_t *out)
{
    uint32_t key;

    if (out == NULL) {
        return false;
    }
    key = mission_lock();
    *out = s_summary;
    if (s_summary.valid != 0U) {
        out->sample_count = (uint16_t)s_sample_count;
        out->trace_count = (uint16_t)s_trace_count;
    }
    mission_unlock(key);
    return out->valid != 0U;
}

uint32_t result_store_trace_count(void)
{
    uint32_t key = mission_lock();
    uint32_t count = s_trace_count;
    mission_unlock(key);
    return count;
}

uint32_t result_store_sample_count(void)
{
    uint32_t key = mission_lock();
    uint32_t count = s_sample_count;
    mission_unlock(key);
    return count;
}

uint32_t result_store_trace_interval_ms(void)
{
    uint32_t key = mission_lock();
    uint32_t interval = s_summary.trace_interval_ms;
    mission_unlock(key);
    return interval;
}

bool result_store_read_trace_page(uint32_t offset, uint32_t limit,
                                  trace_record_t *out, uint32_t *out_count,
                                  uint32_t *out_total)
{
    uint32_t key;
    uint32_t total;
    uint32_t count = 0U;

    if (out == NULL || out_count == NULL || out_total == NULL ||
        limit < 1U || limit > MISSION_RESULT_PAGE_MAX) {
        return false;
    }
    key = mission_lock();
    total = s_trace_count;
    if (offset > total) {
        mission_unlock(key);
        return false;
    }
    while (count < limit && (offset + count) < total) {
        out[count] = s_trace[offset + count];
        ++count;
    }
    *out_count = count;
    *out_total = total;
    mission_unlock(key);
    return true;
}

bool result_store_read_sample_page(uint32_t offset, uint32_t limit,
                                   sample_record_t *out, uint32_t *out_count,
                                   uint32_t *out_total)
{
    uint32_t key;
    uint32_t total;
    uint32_t count = 0U;

    if (out == NULL || out_count == NULL || out_total == NULL ||
        limit < 1U || limit > MISSION_RESULT_PAGE_MAX) {
        return false;
    }
    key = mission_lock();
    total = s_sample_count;
    if (offset > total) {
        mission_unlock(key);
        return false;
    }
    while (count < limit && (offset + count) < total) {
        out[count] = s_samples[offset + count];
        ++count;
    }
    *out_count = count;
    *out_total = total;
    mission_unlock(key);
    return true;
}
