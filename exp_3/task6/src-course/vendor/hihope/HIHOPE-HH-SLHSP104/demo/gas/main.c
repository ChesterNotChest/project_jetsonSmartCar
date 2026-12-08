#include <stdio.h>

#include "cmsis_os2.h"
#include "ohos_init.h"

#include "gas.h"

#define SENSOR_TASK_STACK_SIZE (1024 * 5)
#define SENSOR_TASK_DELAY_MS 200

static void Sensor_Task(void *argument)
{
    uint16_t gas_value;

    (void)argument;

    while (1)
    {
        gas_value = gas_get_data();
        if (gas_value == GAS_INVALID)
        {
            printf("gas_value:invalid\r\n");
        }
        else
        {
            printf("gas_value:%u%%\r\n", (unsigned int)gas_value);
        }
        osDelay(SENSOR_TASK_DELAY_MS);
    }
}

static void MainEntry(void)
{
    osThreadAttr_t attr;

    printf("course_gas boot\r\n");
    printf("sensor=gas adc=ADC2_CH4 PA4 uart=USART1 PA9/PA10 115200 8N1\r\n");

    gas_init();

    attr.name = "Sensor_TASK";
    attr.attr_bits = 0U;
    attr.cb_mem = NULL;
    attr.cb_size = 0U;
    attr.stack_mem = NULL;
    attr.stack_size = SENSOR_TASK_STACK_SIZE;
    attr.priority = osPriorityNormal;

    if (osThreadNew((osThreadFunc_t)Sensor_Task, NULL, &attr) == NULL)
    {
        printf("[MainEntry] create Sensor_TASK NG\r\n");
    }
    else
    {
        printf("[MainEntry] create Sensor_TASK OK\r\n");
    }
}

APP_FEATURE_INIT(MainEntry);
