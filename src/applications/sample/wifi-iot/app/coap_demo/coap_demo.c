/*
 * Copyright (c) 2026.
 */

#include <stdio.h>

#include "ohos_init.h"
#include "cmsis_os2.h"
#include "iot_watchdog.h"

#include "iot_sta.h"

static void CoapDemoTask(void)
{
    WifiStaReadyWait();
    while (1) {
        osDelay(100);
    }
}

static void StartCoapDemo(void)
{
    osThreadAttr_t attr;

    IoTWatchDogDisable();

    attr.name = "CoapDemoTask";
    attr.attr_bits = 0U;
    attr.cb_mem = NULL;
    attr.cb_size = 0U;
    attr.stack_mem = NULL;
    attr.stack_size = 1024 * 8;
    attr.priority = osPriorityNormal;

    if (osThreadNew((osThreadFunc_t)CoapDemoTask, NULL, &attr) == NULL) {
        printf("[StartCoapDemo] Failed to create CoapDemoTask!\n");
    }
}

APP_FEATURE_INIT(StartCoapDemo);
