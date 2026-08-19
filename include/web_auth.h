#pragma once

#include <stddef.h>

constexpr size_t OPENRF_WEB_TOKEN_BYTES = 32;
constexpr size_t OPENRF_WEB_TOKEN_HEX_LENGTH = OPENRF_WEB_TOKEN_BYTES * 2;

bool webAuthTokenIsValid(const char* token);
bool webAuthTokenMatches(const char* expected, const char* presented);
bool webAuthRouteRequiresAuthentication(const char* path);
bool webAuthGenerateToken(char* output, size_t outputCapacity);
