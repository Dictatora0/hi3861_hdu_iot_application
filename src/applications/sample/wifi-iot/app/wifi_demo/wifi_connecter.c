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
#include <string.h>

#include "wifi_device.h"
#include "cmsis_os2.h"

#include "lwip/netifapi.h"
#include "lwip/api_shell.h"

#define CONNECT_WAIT_ROUNDS  300  /* 300 * 100ms = 30s */

static void PrintLinkedInfo(WifiLinkedInfo* info)
{
    if (!info) return;

    static char macAddress[32] = {0};
    unsigned char* mac = info->bssid;
    int ret = snprintf(macAddress, sizeof(macAddress), "%02X:%02X:%02X:%02X:%02X:%02X",
        mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    if (ret != 17) {
        printf("ret failed = %d\r\n", ret);
    }
    printf("bssid: %s, rssi: %d, connState: %d, reason: %d, ssid: %s\r\n",
        macAddress, info->rssi, info->connState, info->disconnectedReason, info->ssid);
}

static volatile int g_connected = 0;

static void OnWifiConnectionChanged(int state, WifiLinkedInfo* info)
{
    if (!info) return;

    printf("%s %d, state = %d, info = \r\n", __FUNCTION__, __LINE__, state);
    PrintLinkedInfo(info);

    if (state == WIFI_STATE_AVALIABLE) {
        g_connected = 1;
    } else {
        g_connected = 0;
    }
}

static void OnWifiScanStateChanged(int state, int size)
{
    printf("%s %d, state = %X, size = %d\r\n", __FUNCTION__, __LINE__, state, size);
}

static WifiEvent g_defaultWifiEventListener = {
    .OnWifiConnectionChanged = OnWifiConnectionChanged,
    .OnWifiScanStateChanged = OnWifiScanStateChanged
};

static struct netif* g_iface = NULL;

static void DumpScanList(void)
{
    WifiErrorCode errCode = Scan();
    printf("Scan: %d\r\n", errCode);
    osDelay(30); /* 300ms, then read current scan cache */

    WifiScanInfo scanList[WIFI_SCAN_HOTSPOT_LIMIT] = {0};
    unsigned int size = WIFI_SCAN_HOTSPOT_LIMIT;
    errCode = GetScanInfoList(scanList, &size);
    printf("GetScanInfoList: %d, size=%u\r\n", errCode, size);
    if (errCode != WIFI_SUCCESS) {
        return;
    }

    for (unsigned int i = 0; i < size; i++) {
        printf("[scan %u] ssid='%s' rssi=%d sec=%d freq=%d\r\n",
               i, scanList[i].ssid, scanList[i].rssi, scanList[i].securityType, scanList[i].frequency);
    }
}

int ConnectToHotspot(WifiDeviceConfig* apConfig)
{
    WifiErrorCode errCode;
    int netId = -1;

    errCode = RegisterWifiEvent(&g_defaultWifiEventListener);
    printf("RegisterWifiEvent: %d\r\n", errCode);

    errCode = EnableWifi();
    printf("EnableWifi: %d\r\n", errCode);

    /* Scan once before connect, so we can see what SSID text the chip really sees. */
    DumpScanList();

    errCode = AddDeviceConfig(apConfig, &netId);
    printf("AddDeviceConfig: %d\r\n", errCode);
    if (errCode != WIFI_SUCCESS) {
        return -1;
    }

    g_connected = 0;
    errCode = ConnectTo(netId);
    printf("ConnectTo(%d): %d\r\n", netId, errCode);
    if (errCode != WIFI_SUCCESS) {
        RemoveDevice(netId);
        return -1;
    }

    int waitRounds = CONNECT_WAIT_ROUNDS;
    while (!g_connected && waitRounds-- > 0) {
        osDelay(10); /* 100ms */
    }

    if (!g_connected) {
        printf("Connect timeout, target ssid='%s'.\r\n", apConfig->ssid);
        DumpScanList();
        Disconnect();
        RemoveDevice(netId);
        return -1;
    }

    printf("g_connected: %d\r\n", g_connected);

    g_iface = netifapi_netif_find("wlan0");
    if (g_iface) {
        err_t ret = netifapi_dhcp_start(g_iface);
        printf("netifapi_dhcp_start: %d\r\n", ret);

        osDelay(100); /* wait 1s for DHCP */
        ret = netifapi_netif_common(g_iface, dhcp_clients_info_show, NULL);
        printf("netifapi_netif_common: %d\r\n", ret);
    }
    return netId;
}

void DisconnectWithHotspot(int netId)
{
    if (g_iface) {
        err_t ret = netifapi_dhcp_stop(g_iface);
        printf("netifapi_dhcp_stop: %d\r\n", ret);
    }

    WifiErrorCode errCode = Disconnect();
    printf("Disconnect: %d\r\n", errCode);

    errCode = UnRegisterWifiEvent(&g_defaultWifiEventListener);
    printf("UnRegisterWifiEvent: %d\r\n", errCode);

    if (netId >= 0) {
        errCode = RemoveDevice(netId);
        printf("RemoveDevice: %d\r\n", errCode);
    }

    errCode = DisableWifi();
    printf("DisableWifi: %d\r\n", errCode);
}
