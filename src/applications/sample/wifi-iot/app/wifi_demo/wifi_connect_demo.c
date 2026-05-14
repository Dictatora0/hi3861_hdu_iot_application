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
#include "ohos_init.h"
#include "cmsis_os2.h"

#include "wifi_connecter.h"

#define WIFI_PASSWORD "00000000"

static int TryConnectOneSsid(const char *ssid)
{
    WifiDeviceConfig apConfig = { 0 };

    strcpy(apConfig.ssid, ssid);
    strcpy(apConfig.preSharedKey, WIFI_PASSWORD);
    apConfig.securityType = WIFI_SEC_TYPE_PSK;

    printf("[STA] trying ssid: %s\r\n", apConfig.ssid);
    return ConnectToHotspot(&apConfig);
}

static void WifiConnectTask(void)
{
    osDelay(10); /* 10 = 100ms */

    /*
     * iPhone name may use either ASCII apostrophe (') or typographic apostrophe (¡¯).
     * Try both so users don't need to guess the exact character encoding.
     */
    const char *ssidCandidates[] = {
        "Lying's iPhone 16 Pro Max",
        "Lying\xE2\x80\x99s iPhone 16 Pro Max",
    };

    int netId = -1;
    for (unsigned int i = 0; i < sizeof(ssidCandidates) / sizeof(ssidCandidates[0]); i++) {
        netId = TryConnectOneSsid(ssidCandidates[i]);
        if (netId >= 0) {
            break;
        }
    }

    if (netId < 0) {
        printf("[STA] all ssid candidates failed. Check hotspot 2.4G + exact password.\r\n");
        return;
    }

    int timeout = 60;
    while (timeout--) {
        printf("After %d seconds I will disconnect with AP!\r\n", timeout);
        osDelay(100); /* 100 = 1s */
    }

    DisconnectWithHotspot(netId);
}

static void WifiConnectDemo(void)
{
    osThreadAttr_t attr;

    attr.name = "WifiConnectTask";
    attr.attr_bits = 0U;
    attr.cb_mem = NULL;
    attr.cb_size = 0U;
    attr.stack_mem = NULL;
    attr.stack_size = 10240;
    attr.priority = osPriorityNormal;

    if (osThreadNew((osThreadFunc_t)WifiConnectTask, NULL, &attr) == NULL) {
        printf("[WifiConnectDemo] Falied to create WifiConnectTask!\n");
    }
}

SYS_RUN(WifiConnectDemo);
