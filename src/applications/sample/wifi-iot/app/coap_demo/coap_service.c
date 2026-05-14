/*
 * Copyright (c) 2026.
 */

#include <stdio.h>
#include <string.h>

#include "hi_time.h"
#include "cmsis_os2.h"
#include "hi_types_base.h"

#include "coap2/coap.h"
#include "coap2/coap_time.h"
#include "coap_service.h"

static volatile int g_serv_running = 0;
static coap_context_t* g_serv_ctx = NULL;
static volatile unsigned int g_server_loop_count = 0;

/* The resource 'hello' GET method handler */
static void hello_handler(coap_context_t *ctx,
    struct coap_resource_t *resource,
    coap_session_t *session,
    coap_pdu_t *request,
    coap_binary_t *token,
    coap_string_t *query,
    coap_pdu_t *response)
{
    unsigned char buf[3];
    const char* response_data = "Hello world! CoAP";
    size_t len = 0;
    unsigned char *data = NULL;

    (void)ctx;
    (void)resource;
    (void)token;
    (void)query;

    printf("[coap_server] hello_handler session=%p req=%p code=0x%02X tid=%u token_len=%u\r\n",
        (void*)session, (void*)request, request != NULL ? request->code : 0,
        request != NULL ? (unsigned int)request->tid : 0,
        token != NULL ? (unsigned int)token->length : 0);
    response->code = COAP_RESPONSE_CODE(205);
    coap_add_option(response,
        COAP_OPTION_CONTENT_TYPE,
        coap_encode_var_safe(buf, sizeof(buf), COAP_MEDIATYPE_TEXT_PLAIN),
        buf);
    coap_add_data(response, strlen(response_data), (const unsigned char *)response_data);

    if (coap_get_data(request, &len, &data)) {
        printf("[%s][%d]len : %d, data : %.*s\n", __FUNCTION__, __LINE__, (int)len, (int)len, data);
    }
}

static void coap_server_thread(void *arg)
{
    coap_context_t* ctx = (coap_context_t*)arg;

    printf("[%s][%d] thread running\n", __FUNCTION__, __LINE__);
    while (g_serv_running == 1) {
        coap_tick_t now;
        coap_ticks(&now);
        coap_read(ctx, now);
        coap_check_notify_lwip(ctx);
        g_server_loop_count++;
        if ((g_server_loop_count % 50U) == 0U) {
            printf("[coap_server] alive loop=%u ctx=%p\r\n", g_server_loop_count, (void*)ctx);
        }
        osDelay(100);
    }

    if (g_serv_ctx != NULL) {
        coap_free_context_lwip(g_serv_ctx);
        g_serv_ctx = NULL;
    }

    printf("[%s][%d] thread exit\n", __FUNCTION__, __LINE__);
}

int coap_server_start(void)
{
    coap_address_t serv_addr;
    struct coap_resource_t* hello_resource;
    osThreadAttr_t attr;

    if (g_serv_running == 1) {
        return 0;
    }

    g_serv_running = 1;

    /* Prepare the CoAP server socket */
    coap_address_init(&serv_addr);
    ip_addr_set_any(false, &(serv_addr.addr));
    serv_addr.port = COAP_DEFAULT_PORT;

    g_serv_ctx = coap_new_context_lwip(&serv_addr);
    if (!g_serv_ctx) {
        g_serv_running = 0;
        return -1;
    }
    printf("[coap_server] context created ctx=%p port=%u\r\n", (void*)g_serv_ctx, serv_addr.port);

    /* Initialize the hello resource */
    hello_resource = coap_resource_init(coap_make_str_const("hello"), 0);
    if (hello_resource == NULL) {
        coap_free_context_lwip(g_serv_ctx);
        g_serv_ctx = NULL;
        g_serv_running = 0;
        return -1;
    }

    coap_register_handler(hello_resource, COAP_REQUEST_GET, hello_handler);
    coap_add_resource(g_serv_ctx, hello_resource);
    printf("[coap_server] resource '/hello' registered resource=%p\r\n", (void*)hello_resource);

    attr.name = "coap_srv";
    attr.attr_bits = 0U;
    attr.cb_mem = NULL;
    attr.cb_size = 0U;
    attr.stack_mem = NULL;
    attr.stack_size = 1024 * 8;
    attr.priority = osPriorityNormal;

    printf("task create coap_server threadin");
    if (osThreadNew(coap_server_thread, (void*)g_serv_ctx, &attr) == NULL) {
        printf("coap_server_thread create failed!\n");
        coap_free_context_lwip(g_serv_ctx);
        g_serv_ctx = NULL;
        g_serv_running = 0;
        return -1;
    }

    return 0;
}

void coap_server_stop(void)
{
    g_serv_running = 0;
}

