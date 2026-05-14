/*
 * Copyright (c) 2026.
 */

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>

#include "hi_time.h"
#include "iot_i2c.h"
#include "iot_gpio.h"
#include "iot_gpio_ex.h"
#include "iot_errno.h"
#include "hi_errno.h"
#include "hi_i2c.h"

#include "oled_ssd1306.h"
#include "display_control.h"

#define IOT_I2C_IDX_BAUDRATE (400 * 1000)

#define CW2015_I2C_IDX        0
#define CW2015_READ_ADDR      0xC5
#define CW2015_WRITE_ADDR     0xC4
#define CW2015_HIGHT_REGISTER 0x02
#define CW2015_LOW_REGISTER   0x03
#define CW2015_SOC_INT_REG    0x04
#define CW2015_SOC_DEC_REG    0x05
#define CW2015_WAKE_REGISTER  0x0A

#define LSM6DS_I2C_IDX 0
#define LSM6DS_WRITE_ADDR 0xD4
#define LSM6DS_READ_ADDR  0xD5
#define LSM6DSL_OUTX_L_G  0x22
#define LSM6DSL_CTRL1_XL  0x10
#define LSM6DSL_CTRL2_G   0x11
#define LSM6DSL_CTRL3_C   0x12
#define LSM6DSL_CTRL10_C  0x19
#define LSM6DSL_STATUS_REG 0x1E

#define INS5902_I2C_IDX        0
#define INS5902_WRITE_ADDRESS  0x64
#define INS5902_READ_ADDRESS   0x65
#define BATTERY_REGISTER       0x21
#define BATTERY_SWITCH         0x80
#define RTC_SECOND_REGISTER    0x00
#define RTC_MINUTE_REGISTER    0x01
#define RTC_HOUR_REGISTER      0x02
#define RTC_DATE_REGISTER      0x04
#define RTC_MONTH_REGISTER     0x05
#define RTC_YEAR_REGISTER      0x06

#define DISPLAY_REFRESH_MS 200

static hi_display_mode g_display_mode = DISPLAY_MODE_STOP;
static uint64_t g_last_refresh_ms = 0;
static int g_display_inited = 0;

static uint32_t Cw20WriteRead(uint8_t reg_high_8bit_cmd, uint8_t send_len, uint8_t read_len)
{
    uint8_t recv_data[8] = { 0 };
    hi_i2c_data i2c_attr = { 0 };
    uint8_t send_user_cmd[1] = { reg_high_8bit_cmd };

    i2c_attr.send_buf = send_user_cmd;
    i2c_attr.send_len = send_len;
    i2c_attr.receive_buf = recv_data;
    i2c_attr.receive_len = read_len;

    uint32_t status = hi_i2c_writeread(CW2015_I2C_IDX, CW2015_READ_ADDR, &i2c_attr);
    if (status != IOT_SUCCESS) {
        printf("cw2015 read failed: 0x%x\n", status);
        return 0;
    }
    return recv_data[0];
}

static uint32_t Cw20Write(uint8_t addr, uint8_t write_data)
{
    uint8_t buffer[2] = { addr, write_data };
    return IoTI2cWrite(CW2015_I2C_IDX, CW2015_WRITE_ADDR, buffer, sizeof(buffer));
}

static void CW2015InitOnce(void)
{
    (void)IoTI2cInit(CW2015_I2C_IDX, IOT_I2C_IDX_BAUDRATE);
    (void)IoTI2cSetBaudrate(CW2015_I2C_IDX, IOT_I2C_IDX_BAUDRATE);
    IoSetFunc(IOT_IO_NAME_GPIO_13, IOT_IO_FUNC_GPIO_13_I2C0_SDA);
    IoSetFunc(IOT_IO_NAME_GPIO_14, IOT_IO_FUNC_GPIO_14_I2C0_SCL);
    (void)Cw20Write(CW2015_WAKE_REGISTER, 0x00);
}

static float GetBatteryPercent(void)
{
    uint8_t soc_int = (uint8_t)Cw20WriteRead(CW2015_SOC_INT_REG, 1, 1);
    uint8_t soc_dec = (uint8_t)Cw20WriteRead(CW2015_SOC_DEC_REG, 1, 1);
    return (float)soc_int + ((float)soc_dec / 256.0f);
}

static uint32_t LSM6DSWriteRead(uint8_t reg_high_8bit_cmd, uint8_t send_len, uint8_t read_len)
{
    uint8_t recv_data[8] = { 0 };
    hi_i2c_data i2c_attr = { 0 };
    uint8_t send_user_cmd[1] = { reg_high_8bit_cmd };

    i2c_attr.send_buf = send_user_cmd;
    i2c_attr.send_len = send_len;
    i2c_attr.receive_buf = recv_data;
    i2c_attr.receive_len = read_len;

    uint32_t status = hi_i2c_writeread(LSM6DS_I2C_IDX, LSM6DS_READ_ADDR, &i2c_attr);
    if (status != IOT_SUCCESS) {
        printf("lsm6ds read failed: 0x%x\n", status);
        return 0;
    }
    return recv_data[0];
}

static uint32_t LSM6DSReadCont(uint8_t reg_addr, uint8_t *buffer, uint16_t read_len)
{
    hi_i2c_data i2c_attr = { 0 };

    i2c_attr.send_buf = &reg_addr;
    i2c_attr.send_len = 1;
    i2c_attr.receive_buf = buffer;
    i2c_attr.receive_len = read_len;

    return hi_i2c_writeread(LSM6DS_I2C_IDX, LSM6DS_READ_ADDR, &i2c_attr);
}

static uint32_t LSM6DSWrite(uint8_t addr, uint8_t write_data)
{
    uint8_t buffer[2] = { addr, write_data };
    return IoTI2cWrite(LSM6DS_I2C_IDX, LSM6DS_WRITE_ADDR, buffer, sizeof(buffer));
}

static void LSM6DSInitOnce(void)
{
    (void)IoTI2cInit(LSM6DS_I2C_IDX, IOT_I2C_IDX_BAUDRATE);
    (void)IoTI2cSetBaudrate(LSM6DS_I2C_IDX, IOT_I2C_IDX_BAUDRATE);
    IoSetFunc(IOT_IO_NAME_GPIO_13, IOT_IO_FUNC_GPIO_13_I2C0_SDA);
    IoSetFunc(IOT_IO_NAME_GPIO_14, IOT_IO_FUNC_GPIO_14_I2C0_SCL);

    (void)LSM6DSWrite(LSM6DSL_CTRL3_C, 0x34);
    (void)LSM6DSWrite(LSM6DSL_CTRL2_G, 0x4C);
    (void)LSM6DSWrite(LSM6DSL_CTRL10_C, 0x38);
    (void)LSM6DSWrite(LSM6DSL_CTRL1_XL, 0x4F);
}

static float ReadYawDeg(void)
{
    static float yaw_deg = 0.0f;
    static uint64_t last_ms = 0;

    uint8_t buf[12] = { 0 };
    if ((LSM6DSWriteRead(LSM6DSL_STATUS_REG, 1, 1) & 0x03) == 0) {
        return yaw_deg;
    }
    if (LSM6DSReadCont(LSM6DSL_OUTX_L_G, buf, sizeof(buf)) != IOT_SUCCESS) {
        return yaw_deg;
    }

    uint64_t now_ms = (uint64_t)hi_get_milli_seconds();
    float dt = 0.01f;
    if (last_ms != 0 && now_ms > last_ms) {
        dt = (float)(now_ms - last_ms) / 1000.0f;
        if (dt <= 0.0f || dt > 0.5f) {
            dt = 0.01f;
        }
    }
    last_ms = now_ms;

    int16_t ang_rate_z = (int16_t)((buf[5] << 8) | buf[4]);
    float ang_rate_z_rad = 3.1415926f / 180.0f * ang_rate_z / 14.29f;

    float step = (fabsf(ang_rate_z_rad) < 0.04f) ? 0.0f : (ang_rate_z_rad * dt);
    yaw_deg += step * 57.32f;

    if (yaw_deg > 360.0f) {
        yaw_deg -= 360.0f;
    } else if (yaw_deg < -360.0f) {
        yaw_deg += 360.0f;
    }
    return yaw_deg;
}

static uint8_t BcdToDec(uint8_t bcd)
{
    return (uint8_t)(((bcd >> 4) * 10) + (bcd & 0x0F));
}

static uint32_t Ins5902WriteReg(uint8_t reg, uint8_t val)
{
    uint8_t buffer[2] = { reg, val };
    return IoTI2cWrite(INS5902_I2C_IDX, INS5902_WRITE_ADDRESS, buffer, sizeof(buffer));
}

static uint8_t Ins5902ReadReg(uint8_t reg)
{
    uint8_t send = reg;
    uint8_t recv = 0;
    hi_i2c_data i2c_attr = { 0 };

    i2c_attr.send_buf = &send;
    i2c_attr.send_len = 1;
    i2c_attr.receive_buf = &recv;
    i2c_attr.receive_len = 1;

    if (hi_i2c_writeread(INS5902_I2C_IDX, INS5902_READ_ADDRESS, &i2c_attr) != HI_ERR_SUCCESS) {
        return 0;
    }
    return recv;
}

static void RTCInitOnce(void)
{
    (void)IoTI2cInit(INS5902_I2C_IDX, IOT_I2C_IDX_BAUDRATE);
    (void)IoTI2cSetBaudrate(INS5902_I2C_IDX, IOT_I2C_IDX_BAUDRATE);
    IoSetFunc(IOT_IO_NAME_GPIO_13, IOT_IO_FUNC_GPIO_13_I2C0_SDA);
    IoSetFunc(IOT_IO_NAME_GPIO_14, IOT_IO_FUNC_GPIO_14_I2C0_SCL);

    (void)Ins5902WriteReg(BATTERY_REGISTER, BATTERY_SWITCH);
}

static void DisplayBattery(void)
{
    char line1[32] = { 0 };
    char line2[32] = { 0 };
    float battery = GetBatteryPercent();

    (void)snprintf(line1, sizeof(line1), "Battery");
    (void)snprintf(line2, sizeof(line2), "%.1f%%", battery);

    OledFillScreen(0);
    OledShowString(0, 2, line1, FONT8_X16);
    OledShowString(0, 5, line2, FONT6_X8);
}

static void DisplayImu(void)
{
    char line1[32] = { 0 };
    char line2[32] = { 0 };
    float yaw = ReadYawDeg();

    (void)snprintf(line1, sizeof(line1), "Gyroscope");
    (void)snprintf(line2, sizeof(line2), "Yaw: %.1f", yaw);

    OledFillScreen(0);
    OledShowString(0, 2, line1, FONT8_X16);
    OledShowString(0, 5, line2, FONT6_X8);
}

static void DisplayRtc(void)
{
    char line1[32] = { 0 };
    char line2[32] = { 0 };

    uint8_t year = BcdToDec(Ins5902ReadReg(RTC_YEAR_REGISTER));
    uint8_t month = BcdToDec(Ins5902ReadReg(RTC_MONTH_REGISTER));
    uint8_t day = BcdToDec(Ins5902ReadReg(RTC_DATE_REGISTER));
    uint8_t hour = BcdToDec(Ins5902ReadReg(RTC_HOUR_REGISTER));
    uint8_t minute = BcdToDec(Ins5902ReadReg(RTC_MINUTE_REGISTER));
    uint8_t second = BcdToDec(Ins5902ReadReg(RTC_SECOND_REGISTER));

    (void)snprintf(line1, sizeof(line1), "RTC 20%02u-%02u-%02u", year, month, day);
    (void)snprintf(line2, sizeof(line2), "%02u:%02u:%02u", hour, minute, second);

    OledFillScreen(0);
    OledShowString(0, 2, line1, FONT6_X8);
    OledShowString(0, 4, line2, FONT8_X16);
}

void DisplayControlInit(void)
{
    if (g_display_inited) {
        return;
    }

    IoSetFunc(IOT_IO_NAME_GPIO_13, IOT_IO_FUNC_GPIO_13_I2C0_SDA);
    IoSetFunc(IOT_IO_NAME_GPIO_14, IOT_IO_FUNC_GPIO_14_I2C0_SCL);
    (void)IoTI2cInit(0, IOT_I2C_IDX_BAUDRATE);
    (void)IoTI2cSetBaudrate(0, IOT_I2C_IDX_BAUDRATE);

    (void)OledInit();
    OledFillScreen(0);

    CW2015InitOnce();
    LSM6DSInitOnce();
    RTCInitOnce();

    g_display_inited = 1;
}

void DisplayControlSetMode(hi_display_mode mode)
{
    if (!g_display_inited) {
        DisplayControlInit();
    }

    g_display_mode = mode;
    g_last_refresh_ms = 0;

    if (mode == DISPLAY_MODE_STOP) {
        OledFillScreen(0);
        OledShowString(0, 3, "Display Stop", FONT6_X8);
    }
}

void DisplayControlProcess(void)
{
    if (!g_display_inited || g_display_mode == DISPLAY_MODE_STOP) {
        return;
    }

    uint64_t now_ms = (uint64_t)hi_get_milli_seconds();
    if (g_last_refresh_ms != 0 && (now_ms - g_last_refresh_ms) < DISPLAY_REFRESH_MS) {
        return;
    }
    g_last_refresh_ms = now_ms;

    switch (g_display_mode) {
        case DISPLAY_MODE_BATTERY:
            DisplayBattery();
            break;
        case DISPLAY_MODE_IMU:
            DisplayImu();
            break;
        case DISPLAY_MODE_RTC:
            DisplayRtc();
            break;
        default:
            break;
    }
}




