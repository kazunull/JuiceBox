#pragma once
#include <stdint.h>
#include <stddef.h>

enum { PARTY_LIMIT = 2048, PARTY_REPLY = 10000 };
int party_private(uint32_t ip);
int party_request(char *request, size_t length, uint32_t ip, char *reply);
int party_random_id(char key[33]);
int party_address(char host[24], char key[33]);
int party_listen(void);
int party_close(void);
