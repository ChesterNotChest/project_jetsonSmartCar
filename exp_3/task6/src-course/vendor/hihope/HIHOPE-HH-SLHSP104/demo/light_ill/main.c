#include <stdio.h>

#include "cmsis_os2.h"
#include "ohos_init.h"

#include "light_ill.h"

#define SENSOR_TASK_STACK_SIZE (1024 * 5)
#define SENSOR_TASK_DELAY_MS 200

static void Sensor_Task(void *argument)
{
    uint16_t light_value;

    (void)argument;

    while (1)
    {
        light_value = light_get_data();
        if (light_value == LIGHT_ILL_INVALID)
        {
            printf("light:invalid\r\n");
        }
        else
        {
            printf("light:%u%%\r\n", (unsigned int)light_value);
        }
        osDelay(SENSOR_TASK_DELAY_MS);
    }
}

static void MainEntry(void)
{
    osThreadAttr_t attr;

    printf("course_light boot\r\n");
    printf("sensor=light adc=ADC2_CH5 PA5 uart=USART1 PA9/PA10 115200 8N1\r\n");

    light_init();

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
