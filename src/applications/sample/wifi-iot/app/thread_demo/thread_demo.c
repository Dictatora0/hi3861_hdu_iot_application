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

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include "iot_gpio_ex.h"
#include "iot_pwm.h"
#include "iot_gpio.h"
#include "iot_i2c.h"
#include "iot_errno.h"
#include "hi_i2c.h"
#include "ohos_init.h"
#include "cmsis_os2.h"
#include "iot_watchdog.h"

#define STACK_SIZE                2048

#define RED_LED_DELAY_US          500000
#define IOT_PWM_PORT_PWM2         2
#define PWM_CHANGE_TIMES          99
#define PWM_FREQ                  65535
#define PWM_BREATH_STEP_DELAY_US  5000

#define I2C_IDX                   0
#define I2C_BAUDRATE              (400 * 1000)

#define BATTERY_TASK_DELAY_US     1000000
#define GYRO_TASK_DELAY_US        200000

#define CW2015_WRITE_ADDR         0xC4
#define CW2015_READ_ADDR          0xC5
#define CW2015_SOC_INT_REGISTER   0x04
#define CW2015_SOC_DEC_REGISTER   0x05
#define CW2015_WAKE_REGISTER      0x0A

#define LSM6DS_WRITE_ADDR         0xD4
#define LSM6DS_READ_ADDR          0xD5
#define LSM6DSL_WHO_AM_I          0x0F
#define LSM6DSL_STATUS_REG        0x1E
#define LSM6DSL_OUTX_L_G          0x22
#define LSM6DSL_CTRL1_XL          0x10
#define LSM6DSL_CTRL2_G           0x11
#define LSM6DSL_CTRL3_C           0x12
#define LSM6DSL_CTRL8_XL          0x17
#define LSM6DSL_CTRL10_C          0x19
#define LSM6DSL_TAP_CFG           0x58
#define LSM6DSL_TAP_THS_6D        0x59
#define LSM6DSL_WAKE_UP_THS       0x5B
#define LSM6DSL_WAKE_UP_DUR       0x5C

static osMutexId_t g_i2cMutex = NULL;

static void I2cLock(void)
{
    if (g_i2cMutex != NULL) {
        (void)osMutexAcquire(g_i2cMutex, osWaitForever);
    }
}

static void I2cUnlock(void)
{
    if (g_i2cMutex != NULL) {
        (void)osMutexRelease(g_i2cMutex);
    }
}

static uint32_t I2cWriteReg(uint16_t deviceAddr, uint8_t regAddr, uint8_t regValue)
{
    uint8_t buffer[2] = { regAddr, regValue };
    return IoTI2cWrite(I2C_IDX, deviceAddr, buffer, sizeof(buffer));
}

static uint32_t I2cReadReg(uint16_t deviceAddr, uint8_t regAddr, uint8_t *regValue)
{
    hi_i2c_data i2cData = { 0 };

    i2cData.send_buf = &regAddr;
    i2cData.send_len = 1;
    i2cData.receive_buf = regValue;
    i2cData.receive_len = 1;

    return hi_i2c_writeread(I2C_IDX, deviceAddr, &i2cData);
}

static uint32_t I2cReadCont(uint16_t deviceAddr, uint8_t regAddr, uint8_t *buffer, uint16_t len)
{
    hi_i2c_data i2cData = { 0 };

    i2cData.send_buf = &regAddr;
    i2cData.send_len = 1;
    i2cData.receive_buf = buffer;
    i2cData.receive_len = len;

    return hi_i2c_writeread(I2C_IDX, deviceAddr, &i2cData);
}

static void I2cBusInit(void)
{
    (void)IoTI2cInit(I2C_IDX, I2C_BAUDRATE);
    (void)IoTI2cSetBaudrate(I2C_IDX, I2C_BAUDRATE);
    (void)IoSetFunc(IOT_IO_NAME_GPIO_13, IOT_IO_FUNC_GPIO_13_I2C0_SDA);
    (void)IoSetFunc(IOT_IO_NAME_GPIO_14, IOT_IO_FUNC_GPIO_14_I2C0_SCL);
}

static void Cw2015Init(void)
{
    uint32_t ret;

    I2cLock();
    ret = I2cWriteReg(CW2015_WRITE_ADDR, CW2015_WAKE_REGISTER, 0x00);
    I2cUnlock();

    if (ret != IOT_SUCCESS) {
        printf("[Battery] CW2015 wakeup failed: 0x%X\n", ret);
    }
}

static float Cw2015ReadSocPercent(void)
{
    uint8_t socInt = 0;
    uint8_t socDec = 0;
    uint32_t ret;

    I2cLock();
    ret = I2cReadReg(CW2015_READ_ADDR, CW2015_SOC_INT_REGISTER, &socInt);
    if (ret == IOT_SUCCESS) {
        ret = I2cReadReg(CW2015_READ_ADDR, CW2015_SOC_DEC_REGISTER, &socDec);
    }
    I2cUnlock();

    if (ret != IOT_SUCCESS || socInt > 100) {
        return -1.0f;
    }
    return (float)socInt + ((float)socDec / 256.0f);
}

static void Lsm6dsInit(void)
{
    I2cLock();
    (void)I2cWriteReg(LSM6DS_WRITE_ADDR, LSM6DSL_CTRL3_C, 0x34);
    (void)I2cWriteReg(LSM6DS_WRITE_ADDR, LSM6DSL_CTRL2_G, 0x4C);
    (void)I2cWriteReg(LSM6DS_WRITE_ADDR, LSM6DSL_CTRL10_C, 0x38);
    (void)I2cWriteReg(LSM6DS_WRITE_ADDR, LSM6DSL_CTRL1_XL, 0x4F);
    (void)I2cWriteReg(LSM6DS_WRITE_ADDR, LSM6DSL_TAP_CFG, 0x10);
    (void)I2cWriteReg(LSM6DS_WRITE_ADDR, LSM6DSL_WAKE_UP_DUR, 0x00);
    (void)I2cWriteReg(LSM6DS_WRITE_ADDR, LSM6DSL_WAKE_UP_THS, 0x02);
    (void)I2cWriteReg(LSM6DS_WRITE_ADDR, LSM6DSL_TAP_THS_6D, 0x40);
    (void)I2cWriteReg(LSM6DS_WRITE_ADDR, LSM6DSL_CTRL8_XL, 0x01);
    I2cUnlock();
}

static uint32_t Lsm6dsReadWhoAmI(uint8_t *id)
{
    uint32_t ret;

    I2cLock();
    ret = I2cReadReg(LSM6DS_READ_ADDR, LSM6DSL_WHO_AM_I, id);
    I2cUnlock();

    return ret;
}

static int Lsm6dsReadGyroRaw(int16_t *gx, int16_t *gy, int16_t *gz)
{
    uint8_t status = 0;
    uint8_t buffer[6] = { 0 };
    uint32_t ret;

    I2cLock();
    ret = I2cReadReg(LSM6DS_READ_ADDR, LSM6DSL_STATUS_REG, &status);
    if (ret != IOT_SUCCESS || (status & 0x03u) == 0) {
        I2cUnlock();
        return 0;
    }

    ret = I2cReadCont(LSM6DS_READ_ADDR, LSM6DSL_OUTX_L_G, buffer, sizeof(buffer));
    I2cUnlock();

    if (ret != IOT_SUCCESS) {
        return 0;
    }

    *gx = (int16_t)(((uint16_t)buffer[1] << 8) | buffer[0]);
    *gy = (int16_t)(((uint16_t)buffer[3] << 8) | buffer[2]);
    *gz = (int16_t)(((uint16_t)buffer[5] << 8) | buffer[4]);
    return 1;
}

void YellowLedControl(const char *arg)
{
    int i;

    (void)arg;
    while (1) {
        for (i = 0; i <= PWM_CHANGE_TIMES; i++) {
            IoTPwmStart(IOT_PWM_PORT_PWM2, (unsigned short)i, PWM_FREQ);
            usleep(PWM_BREATH_STEP_DELAY_US);
        }
        for (i = PWM_CHANGE_TIMES; i >= 0; i--) {
            IoTPwmStart(IOT_PWM_PORT_PWM2, (unsigned short)i, PWM_FREQ);
            usleep(PWM_BREATH_STEP_DELAY_US);
        }
    }
}

void RedLedControl(const char *arg)
{
    (void)arg;
    while (1) {
        IoTGpioSetOutputVal(IOT_IO_NAME_GPIO_9, IOT_GPIO_VALUE1);
        usleep(RED_LED_DELAY_US);
        IoTGpioSetOutputVal(IOT_IO_NAME_GPIO_9, IOT_GPIO_VALUE0);
        usleep(RED_LED_DELAY_US);
    }
}

void BatteryDetectTask(const char *arg)
{
    float batteryPercent;

    (void)arg;
    Cw2015Init();

    while (1) {
        batteryPercent = Cw2015ReadSocPercent();
        if (batteryPercent < 0.0f) {
            printf("[Battery] read failed\n");
        } else {
            printf("[Battery] level = %.1f%%\n", batteryPercent);
        }
        usleep(BATTERY_TASK_DELAY_US);
    }
}

void GyroDetectTask(const char *arg)
{
    int16_t gx;
    int16_t gy;
    int16_t gz;
    float gxDps;
    float gyDps;
    float gzDps;
    uint8_t whoAmI = 0;

    (void)arg;
    Lsm6dsInit();

    if (Lsm6dsReadWhoAmI(&whoAmI) == IOT_SUCCESS) {
        printf("[Gyro] WHO_AM_I = 0x%02X\n", whoAmI);
    } else {
        printf("[Gyro] WHO_AM_I read failed\n");
    }

    while (1) {
        if (Lsm6dsReadGyroRaw(&gx, &gy, &gz)) {
            gxDps = (float)gx / 14.29f;
            gyDps = (float)gy / 14.29f;
            gzDps = (float)gz / 14.29f;
            printf("[Gyro] X=%.2f dps, Y=%.2f dps, Z=%.2f dps\n", gxDps, gyDps, gzDps);
        }
        usleep(GYRO_TASK_DELAY_US);
    }
}

void LedGpioInit(void)
{
    IoTGpioInit(IOT_IO_NAME_GPIO_9);
    IoSetFunc(IOT_IO_NAME_GPIO_9, IOT_IO_FUNC_GPIO_9_GPIO);
    IoTGpioSetDir(IOT_IO_NAME_GPIO_9, IOT_GPIO_DIR_OUT);
    IoTGpioSetOutputVal(IOT_IO_NAME_GPIO_9, IOT_GPIO_VALUE0);

    IoTGpioInit(IOT_IO_NAME_GPIO_5);
    IoSetFunc(IOT_IO_NAME_GPIO_5, IOT_IO_FUNC_GPIO_5_PWM2_OUT);
    IoTGpioSetDir(IOT_IO_NAME_GPIO_5, IOT_GPIO_DIR_OUT);
    IoTPwmInit(IOT_PWM_PORT_PWM2);
}

static void StartThread(const char *name, osThreadFunc_t threadFunc)
{
    osThreadAttr_t attr;

    memset(&attr, 0, sizeof(attr));
    attr.name = name;
    attr.stack_size = STACK_SIZE;
    attr.priority = osPriorityNormal;

    if (osThreadNew(threadFunc, NULL, &attr) == NULL) {
        printf("[%s] osThreadNew failed\n", name);
    }
}

void ThreadExampleEntry(void)
{
    IoTWatchDogDisable();
    I2cBusInit();

    g_i2cMutex = osMutexNew(NULL);
    if (g_i2cMutex == NULL) {
        printf("[I2C] osMutexNew failed\n");
    }

    StartThread("BatteryDetectTask", (osThreadFunc_t)BatteryDetectTask);
    StartThread("GyroDetectTask", (osThreadFunc_t)GyroDetectTask);
}

APP_FEATURE_INIT(ThreadExampleEntry);
