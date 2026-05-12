/*
 * Copyright (c) 2026.
 */

#include <stdio.h>
#include <string.h>

#include "cmsis_os2.h"
#include "ohos_init.h"
#include "lwip/api.h"
#include "wifi_device.h"
#include "lwip/netifapi.h"
#include "lwip/api_shell.h"

#include "iot_config.h"
#include "coap_service.h"
#include "coap_client.h"
#include "iot_sta.h"

#define CONNECT_WAIT_ROUNDS 300 /* 300 * 100ms = 30s */
#define WIFI_SCAN_WAIT_TICKS 30 /* 300ms */
#define WIFI_SCAN_RETRY_ROUNDS 5

static volatile int g_connected = 0;

static void PrintLinkedInfo(WifiLinkedInfo* info)
{
    if (info == NULL) {
        return;
    }

    char macAddress[32] = {0};
    unsigned char* mac = info->bssid;
    (void)snprintf(macAddress, sizeof(macAddress), "%02X:%02X:%02X:%02X:%02X:%02X",
        mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    printf("bssid:%s rssi:%d state:%d reason:%d ssid:%s\r\n",
        macAddress, info->rssi, info->connState, info->disconnectedReason, info->ssid);
}

static void OnWifiConnectionChanged(int state, WifiLinkedInfo* info)
{
    printf("%s state:%d\r\n", __FUNCTION__, state);
    PrintLinkedInfo(info);

    if (state == WIFI_STATE_AVALIABLE) {
        g_connected = 1;
    } else {
        g_connected = 0;
    }
}

static void OnWifiScanStateChanged(int state, int size)
{
    printf("%s state:%d size:%d\r\n", __FUNCTION__, state, size);
}

static WifiEvent g_wifiEventListener = {
    .OnWifiConnectionChanged = OnWifiConnectionChanged,
    .OnWifiScanStateChanged = OnWifiScanStateChanged,
};

static struct netif* g_iface = NULL;

static void PrintStaIpInfo(void)
{
    char ip[16] = {0};
    u32_t ret;

    ret = lwip_get_ipv4(ip, sizeof(ip), "wlan0");
    printf("lwip_get_ipv4: %u, STA ip='%s'\r\n", (unsigned int)ret, ip);
}

static unsigned int NormalizeSsid(const char* src, char* dst, unsigned int dstLen)
{
    unsigned int idx = 0;

    if (src == NULL || dst == NULL || dstLen == 0) {
        return 0;
    }

    while (*src != '\0' && idx + 1 < dstLen) {
        unsigned char ch = (unsigned char)(*src++);
        if (ch >= '0' && ch <= '9') {
            dst[idx++] = (char)ch;
            continue;
        }
        if (ch >= 'a' && ch <= 'z') {
            dst[idx++] = (char)ch;
            continue;
        }
        if (ch >= 'A' && ch <= 'Z') {
            dst[idx++] = (char)(ch - 'A' + 'a');
            continue;
        }
        /* Skip separators/punctuation to tolerate hotspot naming variants. */
    }
    dst[idx] = '\0';
    return idx;
}

static int IsSsidFuzzyMatched(const char* a, const char* b)
{
    char normA[WIFI_MAX_SSID_LEN] = {0};
    char normB[WIFI_MAX_SSID_LEN] = {0};
    unsigned int lenA;
    unsigned int lenB;

    if (a == NULL || b == NULL) {
        return 0;
    }

    if (strcmp(a, b) == 0) {
        return 1;
    }

    lenA = NormalizeSsid(a, normA, sizeof(normA));
    lenB = NormalizeSsid(b, normB, sizeof(normB));
    if (lenA == 0 || lenB == 0) {
        return 0;
    }
    return (strcmp(normA, normB) == 0) ? 1 : 0;
}

static int SelectSsidFromScan(const char* targetSsid, char* outSsid, unsigned int outSsidLen, int* outSecType)
{
    WifiScanInfo scanList[WIFI_SCAN_HOTSPOT_LIMIT] = {0};
    unsigned int size = WIFI_SCAN_HOTSPOT_LIMIT;
    WifiErrorCode errCode = GetScanInfoList(scanList, &size);
    int exactIndex = -1;
    int fuzzyIndex = -1;
    int fuzzyBestRssi = -100000;

    printf("GetScanInfoList: %d, size=%u\r\n", errCode, size);
    if (errCode != WIFI_SUCCESS) {
        return -1;
    }

    for (unsigned int i = 0; i < size; i++) {
        printf("[scan %u] ssid='%s' rssi=%d sec=%d freq=%d\r\n",
            i, scanList[i].ssid, scanList[i].rssi, scanList[i].securityType, scanList[i].frequency);

        if (exactIndex < 0 && strcmp(scanList[i].ssid, targetSsid) == 0) {
            exactIndex = (int)i;
            continue;
        }

        if (IsSsidFuzzyMatched(scanList[i].ssid, targetSsid) &&
            (fuzzyIndex < 0 || scanList[i].rssi > fuzzyBestRssi)) {
            printf("Fuzzy matched ssid: scan='%s' target='%s' rssi=%d\r\n",
                scanList[i].ssid, targetSsid, scanList[i].rssi);
            fuzzyIndex = (int)i;
            fuzzyBestRssi = scanList[i].rssi;
        }
    }

    int targetIndex = (exactIndex >= 0) ? exactIndex : fuzzyIndex;
    if (targetIndex < 0) {
        return -1;
    }

    strncpy(outSsid, scanList[targetIndex].ssid, outSsidLen - 1);
    if (outSecType != NULL) {
        *outSecType = scanList[targetIndex].securityType;
    }

    printf("Selected hotspot: '%s' (sec=%d, exact=%d)\r\n",
        outSsid, scanList[targetIndex].securityType, (exactIndex >= 0) ? 1 : 0);
    return 0;
}

static int ResolveHotspotByScan(WifiDeviceConfig* apConfig)
{
    char selectedSsid[WIFI_MAX_SSID_LEN] = {0};
    int selectedSecType = WIFI_SEC_TYPE_PSK;

    if (apConfig == NULL) {
        return -1;
    }

    for (int round = 0; round < WIFI_SCAN_RETRY_ROUNDS; round++) {
        WifiErrorCode errCode = Scan();
        printf("Scan round %d/%d: %d\r\n", round + 1, WIFI_SCAN_RETRY_ROUNDS, errCode);
        osDelay(WIFI_SCAN_WAIT_TICKS);

        if (SelectSsidFromScan(apConfig->ssid, selectedSsid, sizeof(selectedSsid), &selectedSecType) == 0) {
            strncpy(apConfig->ssid, selectedSsid, sizeof(apConfig->ssid) - 1);
            if (selectedSecType >= WIFI_SEC_TYPE_OPEN && selectedSecType <= WIFI_SEC_TYPE_SAE) {
                apConfig->securityType = selectedSecType;
            } else {
                /* Some APs report unknown security in scan result; keep configured PSK. */
                apConfig->securityType = WIFI_SEC_TYPE_PSK;
            }
            apConfig->isHiddenSsid = 0;
            return 0;
        }
    }

    printf("Target ssid '%s' not found in scan, fallback to hidden ssid connect\r\n", apConfig->ssid);
    apConfig->isHiddenSsid = 1;
    return -1;
}

static int ConnectWithConfig(const WifiDeviceConfig* apConfig, int* netIdOut)
{
    WifiErrorCode errCode;
    int netId = -1;

    if (apConfig == NULL || netIdOut == NULL) {
        return -1;
    }

    errCode = AddDeviceConfig(apConfig, &netId);
    printf("AddDeviceConfig: %d (ssid='%s', sec=%d, hidden=%d)\r\n",
        errCode, apConfig->ssid, apConfig->securityType, apConfig->isHiddenSsid);
    if (errCode != WIFI_SUCCESS) {
        return -1;
    }

    g_connected = 0;
    errCode = ConnectTo(netId);
    printf("ConnectTo(%d): %d\r\n", netId, errCode);
    if (errCode != WIFI_SUCCESS) {
        (void)RemoveDevice(netId);
        return -1;
    }

    int waitRounds = CONNECT_WAIT_ROUNDS;
    while (!g_connected && waitRounds-- > 0) {
        osDelay(10);
    }

    if (!g_connected) {
        printf("Connect timeout for ssid=%s\r\n", apConfig->ssid);
        (void)Disconnect();
        (void)RemoveDevice(netId);
        return -1;
    }

    *netIdOut = netId;
    return 0;
}

int wifi_start_sta(void)
{
    WifiDeviceConfig apConfig = {0};
    WifiDeviceConfig fallbackConfig = {0};
    WifiErrorCode errCode;
    int netId = -1;

    strncpy(apConfig.ssid, CONFIG_AP_SSID, sizeof(apConfig.ssid) - 1);
    strncpy(apConfig.preSharedKey, CONFIG_AP_PWD, sizeof(apConfig.preSharedKey) - 1);
    apConfig.securityType = WIFI_SEC_TYPE_PSK;
    apConfig.isHiddenSsid = 0;

    strncpy(fallbackConfig.ssid, CONFIG_AP_SSID, sizeof(fallbackConfig.ssid) - 1);
    strncpy(fallbackConfig.preSharedKey, CONFIG_AP_PWD, sizeof(fallbackConfig.preSharedKey) - 1);
    fallbackConfig.securityType = WIFI_SEC_TYPE_PSK;
    fallbackConfig.isHiddenSsid = 1;

    errCode = RegisterWifiEvent(&g_wifiEventListener);
    printf("RegisterWifiEvent: %d\r\n", errCode);

    errCode = EnableWifi();
    printf("EnableWifi: %d\r\n", errCode);

    (void)ResolveHotspotByScan(&apConfig);
    if (ConnectWithConfig(&apConfig, &netId) != 0) {
        printf("Primary connect failed, retry with hidden ssid profile\r\n");
        if (ConnectWithConfig(&fallbackConfig, &netId) != 0) {
            printf("Fallback connect failed for ssid=%s\r\n", fallbackConfig.ssid);
            return -1;
        }
    }

    g_iface = netifapi_netif_find("wlan0");
    if (g_iface != NULL) {
        err_t ret = netifapi_dhcp_start(g_iface);
        printf("netifapi_dhcp_start: %d\r\n", ret);
        osDelay(100);
        ret = netifapi_netif_common(g_iface, dhcp_clients_info_show, NULL);
        printf("netifapi_netif_common: %d\r\n", ret);
    }
    PrintStaIpInfo();

    return netId;
}

void WifiStaReadyWait(void)
{
    int netId = wifi_start_sta();
    if (netId < 0) {
        printf("wifi_start_sta failed\r\n");
        return;
    }

    printf("[DEBUG][WifiStaReadyWait] wifi sta dhcp done, role=%s\r\n",
#if COAP_RUN_AS_SERVER
        "server"
#else
        "client"
#endif
    );

#if COAP_RUN_AS_SERVER
    (void)coap_server_start();
#else
    if (coap_client_start(0, NULL) == 0) {
        (void)coap_client_send((char*)COAP_SERVER_IP);
    }
#endif
    return;
}
