/*
 * Copyright (c) 2026.
 */

#ifndef COAP_IOT_CONFIG_H
#define COAP_IOT_CONFIG_H

/* Please modify to your own router credentials */
#define CONFIG_AP_SSID "DESKTOP-CUBQ0I34582"
#define CONFIG_AP_PWD "LFL-COAP"

/* CoAP role selection:
 * 1: board works as server (responds to /hello)
 * 0: board works as client (sends GET /hello)
 */
#define COAP_RUN_AS_SERVER 0

/* Set server IP when COAP_RUN_AS_SERVER is 0 */
#define COAP_SERVER_IP "192.168.137.41"

#endif
