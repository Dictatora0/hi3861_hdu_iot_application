/*
 * Copyright (c) 2026.
 */

#include <stdio.h>
#include <string.h>

#include "cmsis_os2.h"
#include "coap2/coap.h"
#include "coap2/coap_session_internal.h"
#include "coap2/coap_time.h"
#include "coap_client.h"

#define DHCP_COAP_TOKEN_LEN 2
#define COAP_CLIENT_SERVER_IP_LEN 64
#define COAP_CLIENT_RETRY_INTERVAL_TICKS 500 /* about 5s on this platform */

static coap_context_t* g_cli_ctx = NULL;
static char g_server_ip[COAP_CLIENT_SERVER_IP_LEN] = {0};
static osThreadId_t g_coap_client_task_id = NULL;
static volatile int g_coap_client_task_running = 0;
static volatile unsigned int g_client_send_round = 0;

static const char* CoapClientNackToString(coap_nack_reason_t reason)
{
    switch (reason) {
        case COAP_NACK_TOO_MANY_RETRIES:
            return "TOO_MANY_RETRIES";
        case COAP_NACK_NOT_DELIVERABLE:
            return "NOT_DELIVERABLE";
        case COAP_NACK_RST:
            return "RST";
        case COAP_NACK_TLS_FAILED:
            return "TLS_FAILED";
        default:
            return "UNKNOWN";
    }
}

static void coap_client_nack_handler(struct coap_context_t *ctx,
    coap_session_t *session,
    coap_pdu_t *sent,
    coap_nack_reason_t reason,
    const coap_tid_t id)
{
    (void)ctx;
    printf("[coap_client] nack reason=%s(%d) session=%p sent=%p tid=%u code=0x%02X\n",
        CoapClientNackToString(reason), (int)reason, (void*)session, (void*)sent, (unsigned int)id,
        sent != NULL ? sent->code : 0);
}

static void TrimAsciiSpaces(const char* src, char* dst, size_t dstLen)
{
    const char* start = src;
    const char* end;
    size_t len;

    if (src == NULL || dst == NULL || dstLen == 0) {
        return;
    }

    while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') {
        start++;
    }

    end = start + strlen(start);
    while (end > start) {
        char ch = *(end - 1);
        if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
            break;
        }
        end--;
    }

    len = (size_t)(end - start);
    if (len >= dstLen) {
        len = dstLen - 1;
    }

    if (len > 0) {
        memcpy(dst, start, len);
    }
    dst[len] = '\0';
}

static void CoapClientPumpForTicks(uint32_t ticks)
{
    if (g_cli_ctx == NULL) {
        return;
    }

    for (uint32_t i = 0; i < ticks; i++) {
        coap_tick_t now;
        coap_ticks(&now);
        coap_read(g_cli_ctx, now);
        osDelay(1);
    }
}

static void message_handler(struct coap_context_t *ctx,
    coap_session_t *session,
    coap_pdu_t *sent,
    coap_pdu_t *received,
    const coap_tid_t id)
{
    unsigned char* data = NULL;
    size_t data_len = 0;

    (void)ctx;
    (void)sent;

    printf("[coap_client] response handler id=%u session=%p received=%p code=0x%02X\r\n",
        (unsigned int)id, (void*)session, (void*)received, received != NULL ? received->code : 0);
    if ((received != NULL) && (COAP_RESPONSE_CLASS(received->code) == 2)) {
        if (coap_get_data(received, &data_len, &data)) {
            printf("Received: %.*s\r\n", (int)data_len, data);
        }
    }
}

int coap_client_start(int argc, char* argv[])
{
    coap_address_t src_addr;

    (void)argc;
    (void)argv;

    if (g_cli_ctx != NULL) {
        return 0;
    }

    /* Prepare coap socket */
    coap_address_init(&src_addr);
    ip_addr_set_any(false, &(src_addr.addr));
    src_addr.port = 23456;

    g_cli_ctx = coap_new_context_lwip(&src_addr);
    if (!g_cli_ctx) {
        return -1;
    }

    printf("[coap_client] context created ctx=%p local_port=%u\r\n", (void*)g_cli_ctx, src_addr.port);
    coap_register_response_handler(g_cli_ctx, message_handler);
    coap_register_nack_handler(g_cli_ctx, coap_client_nack_handler);
    return 0;
}

int coap_client_send_msg(char* dst)
{
    coap_address_t dst_addr;
    coap_address_t listen_addr;
    static coap_uri_t uri;
    coap_pdu_t* request;
    coap_session_t *session = NULL;
    char server_uri[128] = {0};
    char trimmedDst[COAP_CLIENT_SERVER_IP_LEN] = {0};
    uint8_t temp_token[DHCP_COAP_TOKEN_LEN] = {0};
    unsigned char get_method = COAP_REQUEST_GET;

    if (g_cli_ctx == NULL || dst == NULL) {
        return -1;
    }

    TrimAsciiSpaces(dst, trimmedDst, sizeof(trimmedDst));
    if (trimmedDst[0] == '\0') {
        printf("empty ip4 addr\n");
        return -1;
    }

    /* The destination endpoint */
    coap_address_init(&dst_addr);
    printf("[%s][%d]server : %s\n", __FUNCTION__, __LINE__, trimmedDst);
    if (!ipaddr_aton(trimmedDst, &(dst_addr.addr))) {
        printf("invalid ip4 addr\n");
        return -1;
    }

    dst_addr.port = COAP_DEFAULT_PORT;

    /* try to reuse existed session */
    session = coap_session_get_by_peer(g_cli_ctx, &dst_addr, 0);
    if (session == NULL) {
        coap_address_init(&listen_addr);
        ip_addr_set_any(false, &(listen_addr.addr));
        listen_addr.port = 23456;

        session = coap_new_client_session(g_cli_ctx, &listen_addr, &dst_addr, COAP_PROTO_UDP);
        if (session == NULL) {
            printf("[%s][%d] new client session failed\n", __FUNCTION__, __LINE__);
            return -1;
        }

        if (g_cli_ctx->endpoint != NULL) {
            session->sock.pcb = g_cli_ctx->endpoint->sock.pcb;
            session->sock.endpoint = g_cli_ctx->endpoint;
            SESSIONS_ADD(g_cli_ctx->endpoint->sessions, session);
            printf("[coap_client] attached session=%p to endpoint=%p endpoint_pcb=%p\n",
                (void*)session, (void*)g_cli_ctx->endpoint, (void*)g_cli_ctx->endpoint->sock.pcb);
        } else {
            printf("[coap_client] context endpoint is NULL for session=%p\n", (void*)session);
        }

    }

    /* Prepare the request */
    strcpy(server_uri, "/hello");
    if (coap_split_uri((unsigned char *)server_uri, strlen(server_uri), &uri) < 0) {
        printf("[%s][%d] split uri failed\n", __FUNCTION__, __LINE__);
        return -1;
    }

    request = coap_new_pdu(session);
    if (request == NULL) {
        printf("[%s][%d] get pdu failed\n", __FUNCTION__, __LINE__);
        return -1;
    }

    request->type = COAP_MESSAGE_CON;
    request->tid = coap_new_message_id(session);
    temp_token[0] = (uint8_t)(request->tid & 0xFF);
    temp_token[1] = (uint8_t)((request->tid >> 8) & 0xFF);
    if (coap_add_token(request, DHCP_COAP_TOKEN_LEN, temp_token) == 0) {
        printf("[%s][%d] add token failed\n", __FUNCTION__, __LINE__);
    }

    request->code = get_method;
    coap_add_option(request, COAP_OPTION_URI_PATH, uri.path.length, uri.path.s);

    {
        char request_data[64] = {0};
        (void)snprintf(request_data, sizeof(request_data), "%s", "Hello coap");
        coap_add_data(request, strlen(request_data), (const unsigned char*)request_data);
    }

    printf("[coap_client] send round=%u session=%p tid=%u token=%02X%02X uri=%s can_exit=%d state=%u type=%u\n",
        g_client_send_round, (void*)session, (unsigned int)request->tid,
        temp_token[0], temp_token[1], server_uri, coap_can_exit(g_cli_ctx),
        (unsigned int)session->state, (unsigned int)session->type);
    {
        coap_tid_t sendTid = coap_send_lwip(session, request);
        printf("[coap_client] coap_send_lwip ret_tid=%d session=%p\n", (int)sendTid, (void*)session);
    }
    return 0;
}

static void coap_client_retry_task(void *arg)
{
    (void)arg;

    while (g_coap_client_task_running == 1) {
        if (g_server_ip[0] != '\0') {
            if (coap_can_exit(g_cli_ctx)) {
                g_client_send_round++;
                (void)coap_client_send_msg(g_server_ip);
            } else {
                printf("[coap_client_retry_task] pending request, skip round=%u\r\n", g_client_send_round + 1);
            }
        }
        CoapClientPumpForTicks(COAP_CLIENT_RETRY_INTERVAL_TICKS);
    }
}

int coap_client_send(char* dst)
{
    osThreadAttr_t attr;

    if (dst == NULL || dst[0] == '\0') {
        return -1;
    }

    TrimAsciiSpaces(dst, g_server_ip, sizeof(g_server_ip));
    if (g_server_ip[0] == '\0') {
        return -1;
    }
    printf("[coap_client] start retry task target_ip='%s'\r\n", g_server_ip);
    if (g_coap_client_task_running == 1) {
        return 0;
    }

    g_coap_client_task_running = 1;
    attr.name = "coap_cli";
    attr.attr_bits = 0U;
    attr.cb_mem = NULL;
    attr.cb_size = 0U;
    attr.stack_mem = NULL;
    attr.stack_size = 1024 * 8;
    attr.priority = osPriorityNormal;

    g_coap_client_task_id = osThreadNew(coap_client_retry_task, NULL, &attr);
    if (g_coap_client_task_id == NULL) {
        g_coap_client_task_running = 0;
        return -1;
    }

    return 0;
}

