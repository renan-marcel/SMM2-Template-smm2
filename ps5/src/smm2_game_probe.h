#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool smm2_game_probe(void);
const char *smm2_game_probe_line(void);

#ifdef __cplusplus
}
#endif
