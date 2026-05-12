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
#include "iot_config.h"
#include "iot_main.h"
#include "iot_profile.h"
#include "ohos_init.h"
#include "cmsis_os2.h"
#include "wifi_connecter.h"
#include "iot_gpio_ex.h"
#include "iot_gpio.h"
#include "iot_watchdog.h"
#include "cjson_init.h"
#include "hi_stdlib.h"
#include "iot_i2c.h"
#include "iot_errno.h"
#include "hi_i2c.h"
#include "app_demo_iot.h"

/* attribute initiative to report */
#define TAKE_THE_INITIATIVE_TO_REPORT
/* oc request id */
#define CN_COMMAND_INDEX                    "commands/request_id="
/* oc report HiSpark attribute */
#define TRAFFIC_LIGHT_CMD_CONTROL_MODE      "ControlModule"
#define TRAFFIC_LIGHT_RED_ON_PAYLOAD        "RED_LED_ON"
#define TRAFFIC_LIGHT_RED_OFF_PAYLOAD        "RED_LED_OFF"

#define TASK_SLEEP_1000MS (1000)
#define I2C_IDX                   0
#define I2C_BAUDRATE              (400 * 1000)
#define SENSOR_POLL_DELAY_MS      200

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

int g_lightStatus = -1;
static osMutexId_t g_i2cMutex = NULL;
static float g_batteryPercent = -1.0f;
static float g_gyroX = 0.0f;
static float g_gyroY = 0.0f;
static float g_gyroZ = 0.0f;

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
    hi_i2c_data i2cData = {0};
    i2cData.send_buf = &regAddr;
    i2cData.send_len = 1;
    i2cData.receive_buf = regValue;
    i2cData.receive_len = 1;
    return hi_i2c_writeread(I2C_IDX, deviceAddr, &i2cData);
}

static uint32_t I2cReadCont(uint16_t deviceAddr, uint8_t regAddr, uint8_t *buffer, uint16_t len)
{
    hi_i2c_data i2cData = {0};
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
        printf("[Battery] CW2015 wakeup failed: 0x%X\r\n", ret);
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

static int Lsm6dsReadGyroRaw(int16_t *gx, int16_t *gy, int16_t *gz)
{
    uint8_t status = 0;
    uint8_t buffer[6] = {0};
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

static void SensorPollTask(const char *arg)
{
    int16_t gx;
    int16_t gy;
    int16_t gz;
    (void)arg;

    Cw2015Init();
    Lsm6dsInit();

    while (1) {
        float batteryPercent = Cw2015ReadSocPercent();
        if (batteryPercent >= 0.0f) {
            g_batteryPercent = batteryPercent;
        }

        if (Lsm6dsReadGyroRaw(&gx, &gy, &gz)) {
            g_gyroX = (float)gx / 14.29f;
            g_gyroY = (float)gy / 14.29f;
            g_gyroZ = (float)gz / 14.29f;
        }

        osDelay(SENSOR_POLL_DELAY_MS / 10);
    }
}

void RedLedInit(void)
{
    IoTGpioInit(IOT_IO_NAME_GPIO_9);
    // 设置GPIO9的管脚复用关系为GPIO
    IoSetFunc(IOT_IO_NAME_GPIO_9, IOT_IO_FUNC_GPIO_9_GPIO);
    // GPIO方向设置为输出
    IoTGpioSetDir(IOT_IO_NAME_GPIO_9, IOT_GPIO_DIR_OUT);
}

void RedLight(void)
{
    IoTGpioSetOutputVal(IOT_IO_NAME_GPIO_9, IOT_GPIO_VALUE1);
    g_lightStatus = 0;
}

void RedOff(void)
{
    IoTGpioSetOutputVal(IOT_IO_NAME_GPIO_9, IOT_GPIO_VALUE0);
    g_lightStatus = 1;
}

static void TrafficLightMsgRcvCallBack(char *payload)
{
    printf("PAYLOAD:%s\r\n", payload);
    if (strstr(payload, TRAFFIC_LIGHT_CMD_CONTROL_MODE) != NULL) {
        if (strstr(payload, TRAFFIC_LIGHT_RED_ON_PAYLOAD) != NULL) { // RED LED
            RedLight();
        } else if (strstr(payload, TRAFFIC_LIGHT_RED_OFF_PAYLOAD) != NULL) {
            RedOff();
        }
    }
}

// /< this is the callback function, set to the mqtt, and if any messages come, it will be called
// /< The payload here is the json string
static void DemoMsgRcvCallBack(int qos, char *topic, char *payload)
{
    const char *requesID;
    char *tmp;
    IoTCmdResp resp;
    printf("RCVMSG:QOS:%d TOPIC:%s PAYLOAD:%s\r\n", qos, topic, payload);
    /* app 下发的操作 */
    TrafficLightMsgRcvCallBack(payload);
    tmp = strstr(topic, CN_COMMAND_INDEX);
    if (tmp != NULL) {
        // /< now you could deal your own works here --THE COMMAND FROM THE PLATFORM
        // /< now er roport the command execute result to the platform
        requesID = tmp + strlen(CN_COMMAND_INDEX);
        resp.requestID = requesID;
        resp.respName = NULL;
        resp.retCode = 0;   ////< which means 0 success and others failed
        resp.paras = NULL;
        (void)IoTProfileCmdResp(CONFIG_DEVICE_PWD, &resp);
    }
}

/* traffic light:1.control module */
void IotPublishSample(void)
{
    IoTProfileService service;
    IoTProfileKV lightProperty;
    IoTProfileKV batteryProperty;
    IoTProfileKV gyroXProperty;
    IoTProfileKV gyroYProperty;
    IoTProfileKV gyroZProperty;

    memset_s(&lightProperty, sizeof(lightProperty), 0, sizeof(lightProperty));
    memset_s(&batteryProperty, sizeof(batteryProperty), 0, sizeof(batteryProperty));
    memset_s(&gyroXProperty, sizeof(gyroXProperty), 0, sizeof(gyroXProperty));
    memset_s(&gyroYProperty, sizeof(gyroYProperty), 0, sizeof(gyroYProperty));
    memset_s(&gyroZProperty, sizeof(gyroZProperty), 0, sizeof(gyroZProperty));

    lightProperty.type = EN_IOT_DATATYPE_STRING;
    lightProperty.key = "ControlModule";
    if (g_lightStatus == 0) {
        lightProperty.value = "RED_LED_ON";
    } else {
        lightProperty.value = "RED_LED_OFF";
    }

    batteryProperty.type = EN_IOT_DATATYPE_FLOAT;
    batteryProperty.key = "BatteryLevel";
    batteryProperty.fValue = g_batteryPercent;

    gyroXProperty.type = EN_IOT_DATATYPE_FLOAT;
    gyroXProperty.key = "GyroX";
    gyroXProperty.fValue = g_gyroX;

    gyroYProperty.type = EN_IOT_DATATYPE_FLOAT;
    gyroYProperty.key = "GyroY";
    gyroYProperty.fValue = g_gyroY;

    gyroZProperty.type = EN_IOT_DATATYPE_FLOAT;
    gyroZProperty.key = "GyroZ";
    gyroZProperty.fValue = g_gyroZ;

    lightProperty.nxt = &batteryProperty;
    batteryProperty.nxt = &gyroXProperty;
    gyroXProperty.nxt = &gyroYProperty;
    gyroYProperty.nxt = &gyroZProperty;
    gyroZProperty.nxt = NULL;

    memset_s(&service, sizeof(service), 0, sizeof(service));
    service.serviceID = "TrafficLight";
    service.serviceProperty = &lightProperty;

    printf("[Report] light=%s battery=%.2f%% gyro=(%.2f, %.2f, %.2f)\r\n",
        (const char *)lightProperty.value,
        batteryProperty.fValue,
        gyroXProperty.fValue,
        gyroYProperty.fValue,
        gyroZProperty.fValue);
    IoTProfilePropertyReport(CONFIG_DEVICE_ID, &service);
}

// /< this is the demo main task entry,here we will set the wifi/cjson/mqtt ready ,and
// /< wait if any work to do in the while
static void DemoEntry(void)
{
    osThreadAttr_t sensorAttr;

    ConnectToHotspot();
    I2cBusInit();
    g_i2cMutex = osMutexNew(NULL);
    if (g_i2cMutex == NULL) {
        printf("[I2C] osMutexNew failed\r\n");
    } else {
        memset_s(&sensorAttr, sizeof(sensorAttr), 0, sizeof(sensorAttr));
        sensorAttr.name = "SensorPollTask";
        sensorAttr.stack_size = 0x1000;
        sensorAttr.priority = osPriorityNormal;
        if (osThreadNew((osThreadFunc_t)SensorPollTask, NULL, &sensorAttr) == NULL) {
            printf("[SensorPollTask] create failed\r\n");
        }
    }

    RedLedInit();
    CJsonInit();
    IoTMain();
    IoTSetMsgCallback(DemoMsgRcvCallBack);
    TaskMsleep(30000); // 30000 = 3s连接华为云
/* 主动上报 */
    while (1) {
        // here you could add your own works here--we report the data to the IoTplatform
        TaskMsleep(TASK_SLEEP_1000MS);
        // know we report the data to the iot platform
        IotPublishSample();
    }
}

// This is the demo entry, we create a task here, and all the works has been done in the demo_entry
#define CN_IOT_TASK_STACKSIZE  0x1000
#define CN_IOT_TASK_PRIOR 28
#define CN_IOT_TASK_NAME "IOTDEMO"
static void AppDemoIot(void)
{
    osThreadAttr_t attr;
    IoTWatchDogDisable();
    attr.name = "IOTDEMO";
    attr.attr_bits = 0U;
    attr.cb_mem = NULL;
    attr.cb_size = 0U;
    attr.stack_mem = NULL;
    attr.stack_size = CN_IOT_TASK_STACKSIZE;
    attr.priority = CN_IOT_TASK_PRIOR;

    if (osThreadNew((osThreadFunc_t)DemoEntry, NULL, &attr) == NULL) {
        printf("[TrafficLight] Failed to create IOTDEMO!\n");
    }
}

SYS_RUN(AppDemoIot);
