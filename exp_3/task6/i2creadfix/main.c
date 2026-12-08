#include <stdio.h>

#include "cmsis_os2.h"
#include "ohos_init.h"

#include "bme280.h"

#define SENSOR_TASK_STACK_SIZE (1024 * 5)
#define SENSOR_TASK_DELAY_MS 1000

static void Sensor_Task(void *argument)
{
    float temperature;
    float pressure;

    (void)argument;

    while (1)
    {
        if (bme280_read(&temperature, &pressure) == 0)
        {
            printf("bme280:pressure:%.2f hPa temperature:%.2f C\r\n",
                   (double)pressure, (double)temperature);
        }
        else
        {
            printf("bme280:invalid\r\n");
        }
        osDelay(SENSOR_TASK_DELAY_MS);
    }
}

static void MainEntry(void)
{
    osThreadAttr_t attr;

    printf("course_bme280 boot; i2c receive timing v2\r\n");
    printf("sensor=bme280 i2c=I2C3 PA8/PC9 addr=0x76 uart=USART1 PA9/PA10 115200 8N1\r\n");

    bme280_init();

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
