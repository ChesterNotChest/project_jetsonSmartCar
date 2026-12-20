/*
 * test_resources.c - 资源表创建顺序/容量/所有权/失败位主机测试（tasks.md 2.1/2.2/4.2）
 *
 * 编译：gcc -DROUTE_CAR_TEST_HOOKS ../../firmware/src/platform/route_car_resources.c
 *            test_resources.c host_stubs/cmsis_os2_fake.c
 * 运行：./test_resources
 * 断言：
 *  R1 创建顺序：4 互斥锁 -> 5 队列 -> 4 线程（名称顺序固定）
 *  R2 容量：线程栈 2048、motion 优先级 above_normal；队列 count/msg_size 与表一致
 *  R3 所有权冲突表覆盖 15 个必备条目
 *  R4 全部成功：fail_bits==0，resources_ok()==1，堆快照正确
 *  R5 注入第 3 次创建失败 -> RC_RES_FAIL_CALIB_MUTEX，ok()==0，摘要含 fail 码
 *  R6 注入线程创建失败 -> RC_RES_FAIL_MOTION_THREAD
 *  R7 重新初始化复位失败位
 */
#include <stdio.h>
#include <string.h>
#include "route_car_resources.h"
#include "cmsis_os2_fake.h"

/* 线程体引用到的平台接口桩（主机测试不运行线程体） */
void route_car_led_service(void) { }
void uart1_tx_service(void) { }

/* 堆快照桩：以绝对地址符号模拟链接脚本的 __heap_start/__heap_end，
 * 使 &__heap_end - &__heap_start == 0x16000（与真实 MAP 符号语义一致） */
static unsigned char g_fake_heap[0x16000];
__asm__(".globl __heap_start");
__asm__(".set __heap_start, g_fake_heap");
__asm__(".globl __heap_end");
__asm__(".set __heap_end, g_fake_heap + 0x16000");
uint32_t LOS_MemTotalUsedGet(void *pool)
{
    (void)pool;
    return 42u;
}

static int failures;

#define CHECK(cond, msg)                                                    \
    do {                                                                    \
        if (cond) {                                                         \
            printf("  PASS: %s\n", msg);                                    \
        } else {                                                            \
            printf("  FAIL: %s\n", msg);                                    \
            failures++;                                                     \
        }                                                                   \
    } while (0)

static const char *required_conflicts[] = {
    "TMR2_CH1_CH2_M1", "TMR2_CH3_CH4_M2", "TMR4_CH3_CH4_M3", "TMR9_CH1_CH2_M4",
    "EXINT2_ENC_M1", "EXINT0_ENC_M2", "EXINT15_10_ENC_M3", "EXINT9_5_ENC_M4",
    "USART1", "ADC2_IN4_MQ2", "ADC2_IN6_PM25", "GPIO_PC8_PM25_LED",
    "TMR3_PULSE", "GPIO_PC1_LED", "SysTick",
};

int main(void)
{
    uint32_t ret;
    char summary[160];
    const route_car_resources_t *res;
    uint32_t i;

    printf("R1/R2: creation order and capacities\n");
    fake_objs_reset();
    ret = route_car_resources_init();
    CHECK(ret == 0u, "init returns 0 fail_bits");
    CHECK(g_fake_obj_count == 13, "13 creations (4 mutex + 5 queue + 4 thread)");

    static const char *order[] = {
        "rc_state_mutex", "rc_result_mutex", "rc_calib_mutex", "rc_adc_mutex",
        "rc_tx_control_q", "rc_tx_telemetry_q", "rc_serial_cmd_q",
        "rc_sample_job_q", "rc_sample_result_q",
        "rc_motion", "rc_serial_rx_cmd", "rc_serial_tx", "rc_sampling",
    };
    int order_ok = 1;
    for (i = 0; i < 13; i++) {
        if (!g_fake_obj_log[i].name ||
            strcmp(g_fake_obj_log[i].name, order[i]) != 0) {
            printf("    pos %u: got '%s' want '%s'\n", (unsigned)i,
                   g_fake_obj_log[i].name ? g_fake_obj_log[i].name : "(null)",
                   order[i]);
            order_ok = 0;
        }
    }
    CHECK(order_ok, "creation order matches table");

    int kinds_ok = 1;
    for (i = 0; i < 4; i++) {
        if (g_fake_obj_log[i].kind != FAKE_OBJ_MUTEX) {
            kinds_ok = 0;
        }
    }
    for (i = 4; i < 9; i++) {
        if (g_fake_obj_log[i].kind != FAKE_OBJ_QUEUE) {
            kinds_ok = 0;
        }
    }
    for (i = 9; i < 13; i++) {
        if (g_fake_obj_log[i].kind != FAKE_OBJ_THREAD) {
            kinds_ok = 0;
        }
    }
    CHECK(kinds_ok, "object kinds grouped in order");

    CHECK(g_fake_obj_log[9].stack_size == RC_STACK_MOTION &&
          g_fake_obj_log[9].priority == (int)osPriorityAboveNormal &&
          g_fake_obj_log[9].has_static_mem,
          "motion thread 2048 B static stack, above_normal");
    CHECK(g_fake_obj_log[10].priority == (int)osPriorityNormal &&
          g_fake_obj_log[11].priority == (int)osPriorityNormal &&
          g_fake_obj_log[12].priority == (int)osPriorityNormal,
          "rx/tx/sampling threads normal priority");
    CHECK(g_fake_obj_log[4].msg_count == RC_Q_TX_CONTROL_COUNT &&
          g_fake_obj_log[4].msg_size == RC_Q_TX_CONTROL_MSG &&
          g_fake_obj_log[4].has_static_mem,
          "tx_control_q 8x256 static");
    CHECK(g_fake_obj_log[5].msg_count == RC_Q_TX_TELEMETRY_COUNT &&
          g_fake_obj_log[6].msg_count == RC_Q_SERIAL_CMD_COUNT &&
          g_fake_obj_log[7].msg_count == RC_Q_SAMPLE_JOB_COUNT &&
          g_fake_obj_log[8].msg_count == RC_Q_SAMPLE_RESULT_COUNT,
          "queue counts match table");

    printf("R3: conflict table coverage\n");
    int cover = 1;
    for (i = 0; i < sizeof(required_conflicts) / sizeof(required_conflicts[0]);
         i++) {
        uint32_t j;
        int found = 0;
        for (j = 0; j < ROUTE_CAR_CONFLICT_TABLE_LEN; j++) {
            if (strcmp(ROUTE_CAR_CONFLICT_TABLE[j].name,
                       required_conflicts[i]) == 0) {
                found = 1;
                break;
            }
        }
        if (!found) {
            printf("    conflict entry missing: %s\n", required_conflicts[i]);
            cover = 0;
        }
    }
    CHECK(cover, "15 required conflict entries present");

    printf("R4: success path and heap snapshot\n");
    res = route_car_resources_get();
    CHECK(route_car_resources_ok() == 1u, "resources_ok after success");
    CHECK(res->heap_total == 0x16000u, "heap_total = __heap_end - __heap_start");
    CHECK(res->heap_used == 42u && res->heap_free == 0x16000u - 42u,
          "heap snapshot used/free");
    CHECK(res->fail_bits == 0u, "fail_bits zero");
    route_car_resources_summary(summary, sizeof(summary));
    CHECK(strstr(summary, "fail=0x00000000") != NULL, "summary shows fail=0");

    printf("R5: injected mutex creation failure\n");
    fake_objs_reset();
    g_fake_fail_after = 3; /* 第 3 次创建 = calibration mutex */
    ret = route_car_resources_init();
    CHECK(ret == RC_RES_FAIL_CALIB_MUTEX, "fail bit = CALIB_MUTEX");
    CHECK(route_car_resources_ok() == 0u, "resources_ok false on failure");
    route_car_resources_summary(summary, sizeof(summary));
    CHECK(strstr(summary, "fail=0x00000800") != NULL,
          "summary shows fail=0x00000800");

    printf("R6: injected motion thread failure\n");
    fake_objs_reset();
    g_fake_fail_after = 10; /* 4 mutex + 5 queue 之后第一个线程 */
    ret = route_car_resources_init();
    CHECK(ret == RC_RES_FAIL_MOTION_THREAD, "fail bit = MOTION_THREAD");

    printf("R7: re-init resets failure state\n");
    fake_objs_reset();
    ret = route_car_resources_init();
    CHECK(ret == 0u && route_car_resources_ok() == 1u,
          "second init clears fail bits");

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "ALL PASS", failures);
    return failures ? 1 : 0;
}
