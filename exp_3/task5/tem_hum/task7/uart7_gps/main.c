#include <stdio.h>

#include "cmsis_os2.h"
#include "ohos_init.h"
#include "uart7_gps.h"

static void GPS_TASK(void *argument)
{
    (void)argument;
#if GPS_DEBUG
    uint32_t iterations = 0;
#endif

    while (1)
    {
        for (unsigned int i = 0; i < GPS_QUEUE_DEPTH && Save_Data.isGetData; ++i)
        {
            parseGpsBuffer();
            printGpsBuffer();
        }
        gps_probe_step(100U);
#if GPS_DEBUG
        if (++iterations % 20U == 0U) {
            gps_print_rx_status();
            printf("[GPS RX] PE7_level=%u\n",
                   (unsigned int)gpio_input_data_bit_read(GPIOE, GPIO_PINS_7));
        }
#endif
        osDelay(100);
    }
}

static void GpsExampleEntry(void)
{
    gps_probe_start();
    printf("GPS START!\n");

    osThreadAttr_t attr = {0};
    attr.name = "GPS_TASK";
    attr.attr_bits = 0U;
    attr.cb_mem = NULL;
    attr.cb_size = 0U;
    attr.stack_mem = NULL;
    attr.stack_size = 1024 * 4;
    attr.priority = osPriorityNormal;

    if (osThreadNew((osThreadFunc_t)GPS_TASK, NULL, &attr) == NULL)
    {
        printf("[GpsExampleEntry] create GPS_TASK NG\n");
    }
    else
    {
        printf("[GpsExampleEntry] create GPS_TASK OK\n");
    }
}
APP_FEATURE_INIT(GpsExampleEntry);
