#pragma once
// windows: posix's case-insensitive compares, by the crt's names
#include <string.h>
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
