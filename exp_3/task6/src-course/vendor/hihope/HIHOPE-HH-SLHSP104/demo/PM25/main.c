#include <stdio.h>

#include "cmsis_os2.h"
#include "ohos_init.h"

#include "pm25.h"

#define SENSOR_TASK_STACK_SIZE (1024 * 5)
#define SENSOR_TASK_DELAY_MS 200

static void Sensor_Task(void *argument)
{
    float pm25_value;

    (void)argument;

    while (1)
    {
        pm25_value = pm25_get_data();
        if (pm25_value < 0.0f)
        {
            printf("pm25_value:invalid\r\n");
        }
        else
        {
            printf("pm25_value:%.2f\r\n", (double)pm25_value);
        }
        osDelay(SENSOR_TASK_DELAY_MS);
    }
}

static void MainEntry(void)
{
    osThreadAttr_t attr;

    printf("course_pm25 boot\r\n");
    printf("sensor=pm25 adc=ADC2_CH6 PA6 led=PC8 uart=USART1 PA9/PA10 115200 8N1\r\n");

    pm25_init();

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
