/*
 * Copyright (c) 2026.
 */

#ifndef COAP_CLIENT_H
#define COAP_CLIENT_H

int coap_client_start(int argc, char* argv[]);
int coap_client_send_msg(char* dst);
int coap_client_send(char* dst);

#endif
