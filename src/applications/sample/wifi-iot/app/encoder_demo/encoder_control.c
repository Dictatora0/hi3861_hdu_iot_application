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
 * Extension experiment:
 * 1) GPIO5/GPIO6 drive left motor.
 * 2) GPIO0/GPIO12 interrupt-count left encoder pulses.
 * 3) Print current counters once per second.
 * 4) Stop motor when total count reaches 500.
 */

#include <stdio.h>

#include "ohos_init.h"
#include "cmsis_os2.h"
#include "iot_gpio.h"
#include "iot_gpio_ex.h"
#include "iot_watchdog.h"

#define LEFT_MOTOR_PIN_A        IOT_IO_NAME_GPIO_5
#define LEFT_MOTOR_PIN_B        IOT_IO_NAME_GPIO_6
#define LEFT_MOTOR_PIN_A_FUNC   IOT_IO_FUNC_GPIO_5_GPIO
#define LEFT_MOTOR_PIN_B_FUNC   IOT_IO_FUNC_GPIO_6_GPIO

#define ENCODER_PIN_B           IOT_IO_NAME_GPIO_0
#define ENCODER_PIN_A           IOT_IO_NAME_GPIO_12

#define TARGET_COUNT            500
#define REPORT_INTERVAL_MS      1000
#define THREAD_STACK_SIZE       2048

static volatile unsigned int g_encoderACounter = 0;
static volatile unsigned int g_encoderBCounter = 0;
static volatile unsigned int g_totalCounter = 0;
static volatile unsigned int g_stopRequested = 0;

static void LeftMotorForward(void)
{
    /* Experiment hint: GPIO5/GPIO6 both high => forward */
    IoTGpioSetOutputVal(LEFT_MOTOR_PIN_A, IOT_GPIO_VALUE1);
    IoTGpioSetOutputVal(LEFT_MOTOR_PIN_B, IOT_GPIO_VALUE1);
}

static void LeftMotorStop(void)
{
    /* Remove drive after reaching the target count */
    IoTGpioSetOutputVal(LEFT_MOTOR_PIN_A, IOT_GPIO_VALUE0);
    IoTGpioSetOutputVal(LEFT_MOTOR_PIN_B, IOT_GPIO_VALUE0);
    IoTGpioSetDir(LEFT_MOTOR_PIN_A, IOT_GPIO_DIR_IN);
    IoTGpioSetDir(LEFT_MOTOR_PIN_B, IOT_GPIO_DIR_IN);
}

static void LeftEncoderACallback(char *arg)
{
    (void)arg;
    if (g_stopRequested) {
        return;
    }
    g_encoderACounter++;
    g_totalCounter++;
}

static void LeftEncoderBCallback(char *arg)
{
    (void)arg;
    if (g_stopRequested) {
        return;
    }
    g_encoderBCounter++;
    g_totalCounter++;
}

static void LeftMotorGpioInit(void)
{
    IoTGpioInit(LEFT_MOTOR_PIN_A);
    IoTGpioInit(LEFT_MOTOR_PIN_B);
    IoSetFunc(LEFT_MOTOR_PIN_A, LEFT_MOTOR_PIN_A_FUNC);
    IoSetFunc(LEFT_MOTOR_PIN_B, LEFT_MOTOR_PIN_B_FUNC);
    IoTGpioSetDir(LEFT_MOTOR_PIN_A, IOT_GPIO_DIR_OUT);
    IoTGpioSetDir(LEFT_MOTOR_PIN_B, IOT_GPIO_DIR_OUT);
}

static void EncoderGpioInit(void)
{
    IoTGpioInit(ENCODER_PIN_B);
    IoSetFunc(ENCODER_PIN_B, IOT_IO_FUNC_GPIO_0_GPIO);
    IoTGpioSetDir(ENCODER_PIN_B, IOT_GPIO_DIR_IN);
    IoSetPull(ENCODER_PIN_B, IOT_IO_PULL_UP);
    IoTGpioRegisterIsrFunc(ENCODER_PIN_B, IOT_INT_TYPE_EDGE,
                           IOT_GPIO_EDGE_RISE_LEVEL_HIGH, LeftEncoderBCallback, NULL);

    IoTGpioInit(ENCODER_PIN_A);
    IoSetFunc(ENCODER_PIN_A, IOT_IO_FUNC_GPIO_12_GPIO);
    IoTGpioSetDir(ENCODER_PIN_A, IOT_GPIO_DIR_IN);
    IoSetPull(ENCODER_PIN_A, IOT_IO_PULL_UP);
    IoTGpioRegisterIsrFunc(ENCODER_PIN_A, IOT_INT_TYPE_EDGE,
                           IOT_GPIO_EDGE_RISE_LEVEL_HIGH, LeftEncoderACallback, NULL);
}

static void EncoderMotorTask(void)
{
    unsigned int totalSnapshot;
    unsigned int aSnapshot;
    unsigned int bSnapshot;

    LeftMotorGpioInit();
    EncoderGpioInit();

    g_encoderACounter = 0;
    g_encoderBCounter = 0;
    g_totalCounter = 0;
    g_stopRequested = 0;

    LeftMotorForward();
    printf("[EncoderMotor] start counting...\r\n");

    while (1) {
        TaskMsleep(REPORT_INTERVAL_MS);

        aSnapshot = g_encoderACounter;
        bSnapshot = g_encoderBCounter;
        totalSnapshot = g_totalCounter;
        printf("[EncoderMotor] A=%u, B=%u, Total=%u\r\n", aSnapshot, bSnapshot, totalSnapshot);

        if (totalSnapshot >= TARGET_COUNT) {
            g_stopRequested = 1;
            LeftMotorStop();
            printf("[EncoderMotor] target reached (%u), motor stopped.\r\n", totalSnapshot);
            break;
        }
    }
}

static void EncoderControlTask(void)
{
    osThreadAttr_t attr;

    IoTWatchDogDisable();
    attr.name = "EncoderMotorDemo";
    attr.attr_bits = 0U;
    attr.cb_mem = NULL;
    attr.cb_size = 0U;
    attr.stack_mem = NULL;
    attr.stack_size = THREAD_STACK_SIZE;
    attr.priority = osPriorityNormal;

    if (osThreadNew((osThreadFunc_t)EncoderMotorTask, NULL, &attr) == NULL) {
        printf("[EncoderMotor] Failed to create task!\n");
    }
}

APP_FEATURE_INIT(EncoderControlTask);
