// 获取温湿度的值
#include <stdio.h>
#include <stdint.h>

#include "cmsis_os2.h"
#include "ohos_init.h"
#include "tem_hum.h"

static void TEM_HUM_TASK(void *argument)
{
    float tem_value = 0;
    float hum_value = 0;
    int32_t ret = 0;

    (void)argument;

    while (1)
    {
        ret = tem_hum_get_data(&tem_value, &hum_value);
        if (ret != 0)
        {
            printf("TEM_HUM_TASK ERROR rc=%ld\n", (long)ret);
            /* A reset releases MCU state; clock out any incomplete sensor byte. */
            tem_hum_init();
        }
        else
        {
            printf("tem:%.2f hum:%.2f\n", tem_value, hum_value);
        }
        osDelay(200);
    }
}

static void MAIN_Entry(void)
{
    printf("[TEM_HUM] build=i2c-diag-4 I2C1 PB6/SCL PB7/SDA addr=0x38 CRC8\n");
    /********sensor init*******/
    // Tem&Hum
    tem_hum_init();

    osThreadAttr_t attr;
    attr.name = "TEM_HUM_TASK";
    attr.attr_bits = 0U;
    attr.cb_mem = NULL;
    attr.cb_size = 0U;
    attr.stack_mem = NULL;
    attr.stack_size = 1024 * 5;
    attr.priority = osPriorityNormal;

    if (osThreadNew((osThreadFunc_t)TEM_HUM_TASK, NULL, &attr) == NULL)
    {
        printf("[MAIN_Entry] create TEM_HUM_TASK NG\n");
    }
    else
    {
        printf("[MAIN_Entry] create TEM_HUM_TASK OK\n");
    }
}
APP_FEATURE_INIT(MAIN_Entry);
