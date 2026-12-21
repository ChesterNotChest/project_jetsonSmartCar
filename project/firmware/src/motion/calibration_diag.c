/*
 * Local diagnostic entry for change 02 CALIBRATE actions.
 *
 * Production resolution:
 *  - standard actions and DIAG use route_port_calibration_dispatch(), which
 *    serializes with the serial service through the calibration mutex;
 *  - SAVE/LOAD/DEFAULTS use mission_hal_persist_execute(), which holds the
 *    same calibration mutex and calls platform/calibration_persist_command
 *    (parking checks, Flash store and platform error codes);
 *  - when a unit test links only motion sources, weak references are absent
 *    and standard actions fall back to calibration_command(); a registered
 *    dispatcher can supply persistence behavior for host tests.
 */
#include "calibration_diag.h"

#include <stdio.h>
#include <string.h>

#include "cmsis_os2.h"
#include "calibration.h"

#if defined(__has_include)
#  if __has_include("serial/protocol_port.h")
#    include "serial/protocol_port.h"
#    define DIAG_HAVE_PROTOCOL_PORT_HEADER 1
#  endif
#  if __has_include("mission/mission_hal.h")
#    include "mission/mission_hal.h"
#    define DIAG_HAVE_MISSION_HAL_HEADER 1
#  endif
#endif

#ifndef DIAG_HAVE_PROTOCOL_PORT_HEADER
typedef struct {
    bool ok;
    char action_name[24];
    char error_code[24];
    char payload[224];
} route_port_calibration_result_t;
#endif

#ifndef DIAG_HAVE_MISSION_HAL_HEADER
#define MISSION_PERSIST_ACTION_SAVE 1U
#define MISSION_PERSIST_ACTION_LOAD 2U
#define MISSION_PERSIST_ACTION_DEFAULTS 3U
typedef struct {
    bool ok;
    char action_name[24];
    char error_code[24];
    char payload[224];
} mission_persist_result_t;
#endif

extern int route_port_calibration_dispatch(
    const char *action, const char *const *args, uint32_t arg_count,
    route_port_calibration_result_t *out) __attribute__((weak));
extern bool mission_hal_persist_execute(uint8_t action,
                                        mission_persist_result_t *out)
    __attribute__((weak));
extern int calibration_persist_command(const char *action,
                                       calibration_result_t *result)
    __attribute__((weak));
extern osMutexId_t route_car_calibration_mutex(void) __attribute__((weak));
extern osStatus_t osMutexAcquire(osMutexId_t mutex_id, uint32_t timeout)
    __attribute__((weak));
extern osStatus_t osMutexRelease(osMutexId_t mutex_id) __attribute__((weak));

typedef enum {
    DIAG_LOCK_UNAVAILABLE = 0,
    DIAG_LOCK_ACQUIRED = 1,
    DIAG_LOCK_FAILED = 2,
} diag_lock_state_t;

static calibration_diag_dispatcher_t s_dispatcher;

void calibration_diag_set_dispatcher(calibration_diag_dispatcher_t dispatcher)
{
    s_dispatcher = dispatcher;
}

calibration_diag_dispatcher_t calibration_diag_get_dispatcher(void)
{
    return s_dispatcher;
}

static void copy_text(char *dst, size_t dst_size, const char *src)
{
    if (dst == NULL || dst_size == 0U) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, dst_size, "%s", src);
}

static void normalize_result(const char *action_name,
                             calibration_result_t *result)
{
    if (result == NULL) {
        return;
    }
    if (result->action_name[0] == '\0' && action_name != NULL) {
        copy_text(result->action_name, sizeof(result->action_name), action_name);
    }
    if (!result->ok && result->error_code[0] == '\0') {
        copy_text(result->error_code, sizeof(result->error_code), "BAD_ACTION");
    }
}

static int set_error_result(const char *action_name, const char *error_code,
                            calibration_result_t *result)
{
    memset(result, 0, sizeof(*result));
    result->ok = false;
    copy_text(result->action_name, sizeof(result->action_name), action_name);
    copy_text(result->error_code, sizeof(result->error_code), error_code);
    return -1;
}

static diag_lock_state_t diag_lock_acquire(osMutexId_t *mutex_out)
{
    osMutexId_t mutex;

    *mutex_out = NULL;
    if (route_car_calibration_mutex == NULL || osMutexAcquire == NULL ||
        osMutexRelease == NULL) {
        return DIAG_LOCK_UNAVAILABLE;
    }
    mutex = route_car_calibration_mutex();
    if (mutex == NULL) {
        return DIAG_LOCK_FAILED;
    }
    if (osMutexAcquire(mutex, osWaitForever) != osOK) {
        return DIAG_LOCK_FAILED;
    }
    *mutex_out = mutex;
    return DIAG_LOCK_ACQUIRED;
}

static void diag_lock_release(osMutexId_t mutex, diag_lock_state_t state)
{
    if (state == DIAG_LOCK_ACQUIRED && mutex != NULL &&
        osMutexRelease != NULL) {
        (void)osMutexRelease(mutex);
    }
}

static int dispatch_standard(const char *action_name,
                             const char *const *args, uint32_t arg_count,
                             calibration_result_t *result)
{
    int rc;

    if (route_port_calibration_dispatch != NULL) {
        route_port_calibration_result_t port_result;
        memset(&port_result, 0, sizeof(port_result));
        rc = route_port_calibration_dispatch(action_name, args, arg_count,
                                             &port_result);
        memset(result, 0, sizeof(*result));
        result->ok = port_result.ok;
        copy_text(result->action_name, sizeof(result->action_name),
                  port_result.action_name[0] != '\0' ? port_result.action_name
                                                     : action_name);
        copy_text(result->error_code, sizeof(result->error_code),
                  port_result.error_code);
        copy_text(result->payload, sizeof(result->payload),
                  port_result.payload);
        normalize_result(action_name, result);
        return rc;
    }

    {
        osMutexId_t mutex = NULL;
        diag_lock_state_t lock = diag_lock_acquire(&mutex);
        if (lock == DIAG_LOCK_FAILED) {
            return set_error_result(action_name, "BUSY", result);
        }
        rc = calibration_command(action_name, args, arg_count, result);
        diag_lock_release(mutex, lock);
        normalize_result(action_name, result);
        return rc;
    }
}

static int dispatch_diag(const char *action_name,
                         const char *const *args, uint32_t arg_count,
                         calibration_result_t *result)
{
    if (route_port_calibration_dispatch != NULL) {
        return dispatch_standard(action_name, args, arg_count, result);
    }
    if (calibration_persist_command != NULL) {
        osMutexId_t mutex = NULL;
        diag_lock_state_t lock = diag_lock_acquire(&mutex);
        int rc;
        if (lock == DIAG_LOCK_FAILED) {
            return set_error_result(action_name, "BUSY", result);
        }
        rc = calibration_persist_command(action_name, result);
        diag_lock_release(mutex, lock);
        normalize_result(action_name, result);
        return rc;
    }
    return dispatch_standard(action_name, args, arg_count, result);
}

static uint8_t persist_action_id(const char *action_name, bool *matched)
{
    *matched = true;
    if (strcmp(action_name, "SAVE") == 0) {
        return MISSION_PERSIST_ACTION_SAVE;
    }
    if (strcmp(action_name, "LOAD") == 0) {
        return MISSION_PERSIST_ACTION_LOAD;
    }
    if (strcmp(action_name, "DEFAULTS") == 0) {
        return MISSION_PERSIST_ACTION_DEFAULTS;
    }
    *matched = false;
    return 0U;
}

static int dispatch_persistence(const char *action_name,
                                calibration_result_t *result)
{
    bool matched = false;
    uint8_t action_id = persist_action_id(action_name, &matched);
    int rc;

    (void)matched;
    if (mission_hal_persist_execute != NULL) {
        mission_persist_result_t mission_result;
        bool ok;
        memset(&mission_result, 0, sizeof(mission_result));
        ok = mission_hal_persist_execute(action_id, &mission_result);
        memset(result, 0, sizeof(*result));
        result->ok = mission_result.ok;
        copy_text(result->action_name, sizeof(result->action_name),
                  mission_result.action_name[0] != '\0'
                      ? mission_result.action_name
                      : action_name);
        copy_text(result->error_code, sizeof(result->error_code),
                  mission_result.error_code);
        copy_text(result->payload, sizeof(result->payload),
                  mission_result.payload);
        normalize_result(action_name, result);
        return (ok && result->ok) ? 0 : -1;
    }
    if (calibration_persist_command != NULL) {
        osMutexId_t mutex = NULL;
        diag_lock_state_t lock = diag_lock_acquire(&mutex);
        if (lock == DIAG_LOCK_FAILED) {
            return set_error_result(action_name, "BUSY", result);
        }
        rc = calibration_persist_command(action_name, result);
        diag_lock_release(mutex, lock);
        normalize_result(action_name, result);
        return rc;
    }
    return set_error_result(action_name, "BAD_ACTION", result);
}

static int dispatch_action(const char *action_name,
                           const char *const *args, uint32_t arg_count,
                           calibration_result_t *result)
{
    bool is_save;
    bool is_load;
    bool is_defaults;
    bool is_diag;

    memset(result, 0, sizeof(*result));
    if (action_name == NULL) {
        return set_error_result(NULL, "BAD_ACTION", result);
    }
    copy_text(result->action_name, sizeof(result->action_name), action_name);
    is_save = (strcmp(action_name, "SAVE") == 0);
    is_load = (strcmp(action_name, "LOAD") == 0);
    is_defaults = (strcmp(action_name, "DEFAULTS") == 0);
    is_diag = (strcmp(action_name, "DIAG") == 0);
    if ((is_save || is_load || is_defaults || is_diag) && arg_count != 0U) {
        return set_error_result(action_name, "BAD_FRAME", result);
    }

    if (s_dispatcher != NULL) {
        int rc = s_dispatcher(action_name, args, arg_count, result);
        normalize_result(action_name, result);
        return rc;
    }
    if (is_save || is_load || is_defaults) {
        return dispatch_persistence(action_name, result);
    }
    if (is_diag) {
        return dispatch_diag(action_name, args, arg_count, result);
    }
    return dispatch_standard(action_name, args, arg_count, result);
}

int calibration_diag_execute(const char *action_name,
                             const char *const *args, uint32_t arg_count,
                             char *response, size_t response_size)
{
    calibration_result_t result;
    int rc;
    int written = 0;

    rc = dispatch_action(action_name, args, arg_count, &result);
    if (response == NULL || response_size == 0U) {
        return rc;
    }
    if (result.ok) {
        if (result.payload[0] != '\0') {
            written = snprintf(response, response_size, "OK|CALIBRATE|%s|%s",
                               result.action_name, result.payload);
        } else {
            written = snprintf(response, response_size, "OK|CALIBRATE|%s",
                               result.action_name);
        }
    } else {
        written = snprintf(response, response_size, "ERR|CALIBRATE|%s",
                           result.error_code);
    }
    if (written < 0 || (size_t)written >= response_size) {
        response[response_size - 1U] = '\0';
    }
    return rc;
}

#ifdef CALIBRATION_DIAG_STANDALONE
#include <stdlib.h>

extern int route_car_calibration_restore(void) __attribute__((weak));

static int diag_standalone_backend_start(
    const calibration_motion_request_t *request)
{
    (void)request;
    /* Standalone loop has no motion thread; accept valid requests only. */
    return 0;
}

static void diag_standalone_backend_stop(void)
{
}

static int run_tokens(int argc, char **argv)
{
    char response[384];
    const char *args[16];
    uint32_t i;
    int rc;

    if (argc < 1) {
        return -1;
    }
    for (i = 0U; i < 16U; i++) {
        args[i] = NULL;
    }
    for (i = 1U; i < (uint32_t)argc && i <= 16U; i++) {
        args[i - 1U] = argv[i];
    }
    rc = calibration_diag_execute(argv[0], args,
                                  (argc > 17) ? 16U : (uint32_t)(argc - 1),
                                  response, sizeof(response));
    printf("%s\n", response);
    fflush(stdout);
    return rc;
}

int main(int argc, char **argv)
{
    calibration_motion_backend_t backend;
    char line[512];

    calibration_init();
    if (route_car_calibration_restore != NULL) {
        (void)route_car_calibration_restore();
    }
    memset(&backend, 0, sizeof(backend));
    backend.start = diag_standalone_backend_start;
    backend.stop = diag_standalone_backend_stop;
    calibration_set_motion_backend(&backend);

    if (argc > 1) {
        return run_tokens(argc - 1, argv + 1) == 0 ? 0 : 1;
    }
    while (fgets(line, (int)sizeof(line), stdin) != NULL) {
        char *tokens[18];
        int count = 0;
        char *p = line;

        while (*p != '\0' && count < 18) {
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
                p++;
            }
            if (*p == '\0') {
                break;
            }
            tokens[count++] = p;
            while (*p != '\0' && *p != ' ' && *p != '\t' &&
                   *p != '\r' && *p != '\n') {
                p++;
            }
            if (*p != '\0') {
                *p++ = '\0';
            }
        }
        if (count == 0) {
            continue;
        }
        if (strcmp(tokens[0], "QUIT") == 0) {
            break;
        }
        (void)run_tokens(count, tokens);
    }
    return 0;
}
#endif
