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

/* ADC + line tracking extension:
 * - Left sensor:  ADC0 (GPIO12)
 * - Right sensor: ADC3 (GPIO7), auto fallback ADC5 (GPIO11) by signal level
 * - White side:   corresponding motor runs
 * - Black side:   corresponding motor stops
 */

#include <stdio.h>

#include "ohos_init.h"
#include "cmsis_os2.h"
#include "iot_gpio_ex.h"
#include "iot_gpio.h"
#include "iot_adc.h"
#include "hi_adc.h"
#include "iot_watchdog.h"
#include "iot_errno.h"

#define LEFT_SENSOR_CHANNEL            IOT_ADC_CHANNEL_0
#define RIGHT_SENSOR_CHANNEL_A         IOT_ADC_CHANNEL_3
#define RIGHT_SENSOR_CHANNEL_B         IOT_ADC_CHANNEL_5

/* Tune thresholds with your board. */
#define LEFT_WHITE_THRESHOLD           500
#define RIGHT_WHITE_THRESHOLD          1750

#define LEFT_WHITE_LEVEL_IS_HIGH       1
#define RIGHT_WHITE_LEVEL_IS_HIGH      1

/* Hysteresis to avoid jitter around threshold. */
#define SENSOR_HYSTERESIS              40

#define ADC_SAMPLE_COUNT               20
#define ADC_RST_CNT                    0xF0
#define RIGHT_CH_SELECT_MARGIN         100

#define LEFT_FORWARD_PIN               IOT_IO_NAME_GPIO_5
#define LEFT_BACKWARD_PIN              IOT_IO_NAME_GPIO_6
#define RIGHT_BACKWARD_PIN             IOT_IO_NAME_GPIO_9
#define RIGHT_FORWARD_PIN              IOT_IO_NAME_GPIO_10

#define CONTROL_PERIOD_MS              60
#define LOG_INTERVAL_MS                400

static void InfraredAdcGpioInit(void)
{
    IoTGpioInit(IOT_IO_NAME_GPIO_7);
    IoSetFunc(IOT_IO_NAME_GPIO_7, IOT_IO_FUNC_GPIO_7_GPIO);
    IoTGpioSetDir(IOT_IO_NAME_GPIO_7, IOT_GPIO_DIR_IN);

    IoTGpioInit(IOT_IO_NAME_GPIO_12);
    IoSetFunc(IOT_IO_NAME_GPIO_12, IOT_IO_FUNC_GPIO_12_GPIO);
    IoTGpioSetDir(IOT_IO_NAME_GPIO_12, IOT_GPIO_DIR_IN);
}

static void MotorGpioInit(void)
{
    IoTGpioInit(LEFT_FORWARD_PIN);
    IoTGpioInit(LEFT_BACKWARD_PIN);
    IoTGpioInit(RIGHT_BACKWARD_PIN);
    IoTGpioInit(RIGHT_FORWARD_PIN);

    IoSetFunc(LEFT_FORWARD_PIN, IOT_IO_FUNC_GPIO_5_GPIO);
    IoSetFunc(LEFT_BACKWARD_PIN, IOT_IO_FUNC_GPIO_6_GPIO);
    IoSetFunc(RIGHT_BACKWARD_PIN, IOT_IO_FUNC_GPIO_9_GPIO);
    IoSetFunc(RIGHT_FORWARD_PIN, IOT_IO_FUNC_GPIO_10_GPIO);

    IoTGpioSetDir(LEFT_FORWARD_PIN, IOT_GPIO_DIR_OUT);
    IoTGpioSetDir(LEFT_BACKWARD_PIN, IOT_GPIO_DIR_OUT);
    IoTGpioSetDir(RIGHT_BACKWARD_PIN, IOT_GPIO_DIR_OUT);
    IoTGpioSetDir(RIGHT_FORWARD_PIN, IOT_GPIO_DIR_OUT);
}

static void LeftMotorRun(void)
{
    IoTGpioSetOutputVal(LEFT_FORWARD_PIN, IOT_GPIO_VALUE1);
    IoTGpioSetOutputVal(LEFT_BACKWARD_PIN, IOT_GPIO_VALUE0);
}

static void LeftMotorStop(void)
{
    IoTGpioSetOutputVal(LEFT_FORWARD_PIN, IOT_GPIO_VALUE0);
    IoTGpioSetOutputVal(LEFT_BACKWARD_PIN, IOT_GPIO_VALUE0);
}

static void RightMotorRun(void)
{
    IoTGpioSetOutputVal(RIGHT_FORWARD_PIN, IOT_GPIO_VALUE1);
    IoTGpioSetOutputVal(RIGHT_BACKWARD_PIN, IOT_GPIO_VALUE0);
}

static void RightMotorStop(void)
{
    IoTGpioSetOutputVal(RIGHT_FORWARD_PIN, IOT_GPIO_VALUE0);
    IoTGpioSetOutputVal(RIGHT_BACKWARD_PIN, IOT_GPIO_VALUE0);
}

static int ReadInfraredAdcStable(IotAdcChannelIndex channel, unsigned short *data)
{
    unsigned int i;
    unsigned int sum = 0;
    unsigned short sample = 0;

    for (i = 0; i < ADC_SAMPLE_COUNT; i++) {
        if (AdcRead(channel, &sample, IOT_ADC_EQU_MODEL_4, IOT_ADC_CUR_BAIS_DEFAULT, ADC_RST_CNT) != IOT_SUCCESS) {
            printf("[LineTrack] adc read failed, ch=%d\n", channel);
            return IOT_FAILURE;
        }
        sum += sample;
    }

    *data = (unsigned short)(sum / ADC_SAMPLE_COUNT);
    return IOT_SUCCESS;
}

static int UpdateWhiteState(unsigned short adcValue, unsigned short threshold, int levelIsHigh, int prevState)
{
    if (levelIsHigh) {
        if (prevState) {
            return (adcValue >= (threshold - SENSOR_HYSTERESIS));
        }
        return (adcValue >= (threshold + SENSOR_HYSTERESIS));
    }

    if (prevState) {
        return (adcValue <= (threshold + SENSOR_HYSTERESIS));
    }
    return (adcValue <= (threshold - SENSOR_HYSTERESIS));
}

static IotAdcChannelIndex ChooseRightChannel(unsigned short adc3, unsigned short adc5)
{
    if (adc5 > (unsigned short)(adc3 + RIGHT_CH_SELECT_MARGIN)) {
        return RIGHT_SENSOR_CHANNEL_B;
    }
    return RIGHT_SENSOR_CHANNEL_A;
}

static void LineTrackTask(void)
{
    unsigned short leftAdc = 0;
    unsigned short rightAdc3 = 0;
    unsigned short rightAdc5 = 0;
    unsigned short rightAdc = 0;
    IotAdcChannelIndex rightActiveChannel = RIGHT_SENSOR_CHANNEL_A;

    int leftIsWhite = 0;
    int rightIsWhite = 0;
    unsigned int logTick = 0;

    InfraredAdcGpioInit();
    MotorGpioInit();
    LeftMotorStop();
    RightMotorStop();

    while (1) {
        if (ReadInfraredAdcStable(RIGHT_SENSOR_CHANNEL_A, &rightAdc3) != IOT_SUCCESS ||
            ReadInfraredAdcStable(RIGHT_SENSOR_CHANNEL_B, &rightAdc5) != IOT_SUCCESS ||
            ReadInfraredAdcStable(LEFT_SENSOR_CHANNEL, &leftAdc) != IOT_SUCCESS) {
            TaskMsleep(CONTROL_PERIOD_MS);
            continue;
        }

        rightActiveChannel = ChooseRightChannel(rightAdc3, rightAdc5);
        rightAdc = (rightActiveChannel == RIGHT_SENSOR_CHANNEL_B) ? rightAdc5 : rightAdc3;

        leftIsWhite = UpdateWhiteState(leftAdc, LEFT_WHITE_THRESHOLD, LEFT_WHITE_LEVEL_IS_HIGH, leftIsWhite);
        rightIsWhite = UpdateWhiteState(rightAdc, RIGHT_WHITE_THRESHOLD, RIGHT_WHITE_LEVEL_IS_HIGH, rightIsWhite);

        if (leftIsWhite) {
            LeftMotorRun();
        } else {
            LeftMotorStop();
        }

        if (rightIsWhite) {
            RightMotorRun();
        } else {
            RightMotorStop();
        }

        logTick += CONTROL_PERIOD_MS;
        if (logTick >= LOG_INTERVAL_MS) {
            logTick = 0;
            printf("[LineTrack] L=%u(th=%u,%s) R=%u(Rch=ADC%d,th=%u,%s) raw3=%u raw5=%u\r\n",
                   leftAdc, LEFT_WHITE_THRESHOLD, leftIsWhite ? "WHITE-RUN" : "BLACK-STOP",
                   rightAdc, (rightActiveChannel == RIGHT_SENSOR_CHANNEL_A) ? 3 : 5,
                   RIGHT_WHITE_THRESHOLD, rightIsWhite ? "WHITE-RUN" : "BLACK-STOP",
                   rightAdc3, rightAdc5);
        }

        TaskMsleep(CONTROL_PERIOD_MS);
    }
}

void ADCExampleEntry(void)
{
    osThreadAttr_t attr;

    IoTWatchDogDisable();
    attr.name = "lineTrackTask";
    attr.attr_bits = 0U;
    attr.cb_mem = NULL;
    attr.cb_size = 0U;
    attr.stack_mem = NULL;
    attr.stack_size = 5 * 1024;
    attr.priority = osPriorityNormal;

    if (osThreadNew((osThreadFunc_t)LineTrackTask, NULL, &attr) == NULL) {
        printf("[LineTrack] Failed to create task!\n");
    }
}

APP_FEATURE_INIT(ADCExampleEntry);
