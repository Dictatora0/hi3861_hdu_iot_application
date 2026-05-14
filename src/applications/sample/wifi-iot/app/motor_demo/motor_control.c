/*
 * Copyright (c) 2022 HiSilicon (Shanghai) Technologies CO., LIMITED.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * PWM extension experiment:
 * 1) GPIO12 multiplexed to PWM3 for buzzer sound control.
 * 2) GPIO5 multiplexed to PWM2 for yellow traffic light brightness control.
 */

#include <stdio.h>
#include <unistd.h>

#include "iot_gpio_ex.h"
#include "ohos_init.h"
#include "cmsis_os2.h"
#include "iot_gpio.h"
#include "iot_watchdog.h"
#include "iot_pwm.h"

#define IOT_PWM_PORT_PWM0        0
#define IOT_PWM_PORT_PWM2        2
#define IOT_PWM_PORT_PWM3        3

#define PWM_LED_FREQ             65535
#define PWM_LED_MIN_DUTY         1
#define PWM_LED_MAX_DUTY         99
#define PWM_LED_STEP_US          15000

#define PWM_BEEP_DUTY            80
#define PWM_BEEP_FREQ            3000
#define PWM_BEEP_ON_MS           200
#define PWM_BEEP_OFF_MS          200
#define PWM_BEEP_TIMES           3

static void BuzzerInit(void)
{
    // Manual hint path: GPIO12 -> PWM3
    IoTGpioInit(IOT_IO_NAME_GPIO_12);
    IoSetFunc(IOT_IO_NAME_GPIO_12, IOT_IO_FUNC_GPIO_12_PWM3_OUT);
    IoTGpioSetDir(IOT_IO_NAME_GPIO_12, IOT_GPIO_DIR_OUT);
    IoTPwmInit(IOT_PWM_PORT_PWM3);
    IoTPwmStop(IOT_PWM_PORT_PWM3);

    // Compatibility path: some board variants route buzzer to GPIO9 -> PWM0
    IoTGpioInit(IOT_IO_NAME_GPIO_9);
    IoSetFunc(IOT_IO_NAME_GPIO_9, IOT_IO_FUNC_GPIO_9_PWM0_OUT);
    IoTGpioSetDir(IOT_IO_NAME_GPIO_9, IOT_GPIO_DIR_OUT);
    IoTPwmInit(IOT_PWM_PORT_PWM0);
    IoTPwmStop(IOT_PWM_PORT_PWM0);
}

static void YellowLedInit(void)
{
    IoTGpioInit(IOT_IO_NAME_GPIO_5);
    IoSetFunc(IOT_IO_NAME_GPIO_5, IOT_IO_FUNC_GPIO_5_PWM2_OUT);
    IoTGpioSetDir(IOT_IO_NAME_GPIO_5, IOT_GPIO_DIR_OUT);
    IoTPwmInit(IOT_PWM_PORT_PWM2);
}

static void BuzzerBeepTimes(unsigned int times)
{
    for (unsigned int i = 0; i < times; i++) {
        IoTPwmStart(IOT_PWM_PORT_PWM3, PWM_BEEP_DUTY, PWM_BEEP_FREQ);
        IoTPwmStart(IOT_PWM_PORT_PWM0, PWM_BEEP_DUTY, PWM_BEEP_FREQ);
        TaskMsleep(PWM_BEEP_ON_MS);
        IoTPwmStop(IOT_PWM_PORT_PWM3);
        IoTPwmStop(IOT_PWM_PORT_PWM0);
        TaskMsleep(PWM_BEEP_OFF_MS);
    }
}

static void YellowLedBreathOnce(void)
{
    for (unsigned int duty = PWM_LED_MIN_DUTY; duty <= PWM_LED_MAX_DUTY; duty++) {
        IoTPwmStart(IOT_PWM_PORT_PWM2, (unsigned short)duty, PWM_LED_FREQ);
        usleep(PWM_LED_STEP_US);
    }

    for (unsigned int duty = PWM_LED_MAX_DUTY; duty > PWM_LED_MIN_DUTY; duty--) {
        IoTPwmStart(IOT_PWM_PORT_PWM2, (unsigned short)duty, PWM_LED_FREQ);
        usleep(PWM_LED_STEP_US);
    }
}

static void PwmExtensionTask(void)
{
    BuzzerInit();
    YellowLedInit();

    while (1) {
        BuzzerBeepTimes(PWM_BEEP_TIMES);
        YellowLedBreathOnce();
        TaskMsleep(300);
    }
}

void GA12N20SampleEntry(void)
{
    osThreadAttr_t attr;
    IoTWatchDogDisable();

    attr.name = "PwmExtTask";
    attr.attr_bits = 0U;
    attr.cb_mem = NULL;
    attr.cb_size = 0U;
    attr.stack_mem = NULL;
    attr.stack_size = 1024 * 5;
    attr.priority = osPriorityNormal;

    if (osThreadNew((osThreadFunc_t)PwmExtensionTask, NULL, &attr) == NULL) {
        printf("[PwmExtTask] Failed to create task!\n");
    }
}

APP_FEATURE_INIT(GA12N20SampleEntry);
