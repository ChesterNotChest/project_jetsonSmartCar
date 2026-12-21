#include "mission/mission_types.h"

const char *mission_state_name(mission_state_t state)
{
    switch (state) {
    case MISSION_STATE_IDLE:
        return "idle";
    case MISSION_STATE_READY:
        return "ready";
    case MISSION_STATE_COUNTDOWN:
        return "countdown";
    case MISSION_STATE_RUNNING:
        return "running";
    case MISSION_STATE_COMPLETED:
        return "completed";
    case MISSION_STATE_CANCELLED:
        return "cancelled";
    case MISSION_STATE_FAULT:
        return "fault";
    default:
        return "fault";
    }
}

const char *mission_fault_name(mission_fault_t fault)
{
    switch (fault) {
    case MISSION_FAULT_NONE:
        return "NONE";
    case MISSION_FAULT_TX_TIMEOUT:
        return "TX_TIMEOUT";
    case MISSION_FAULT_WHEEL_NO_COUNT:
        return "WHEEL_NO_COUNT";
    case MISSION_FAULT_CONTROL_OVERRUN:
        return "CONTROL_OVERRUN";
    case MISSION_FAULT_SEGMENT_TIMEOUT:
        return "SEGMENT_TIMEOUT";
    case MISSION_FAULT_SETTLE_TIMEOUT:
        return "SETTLE_TIMEOUT";
    case MISSION_FAULT_ENDPOINT_MISS:
        return "ENDPOINT_MISS";
    case MISSION_FAULT_SAMPLE_TIMEOUT:
        return "SAMPLE_TIMEOUT";
    case MISSION_FAULT_SAMPLE_INVALID:
        return "SAMPLE_INVALID";
    case MISSION_FAULT_SAMPLE_CAPACITY:
        return "SAMPLE_CAPACITY";
    default:
        return "NONE";
    }
}

const char *sample_quality_name(sample_quality_t quality)
{
    switch (quality) {
    case SAMPLE_QUALITY_OK:
        return "OK";
    case SAMPLE_QUALITY_TIMEOUT:
        return "TIMEOUT";
    case SAMPLE_QUALITY_INVALID:
        return "INVALID";
    default:
        return "INVALID";
    }
}
