#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

bool smm2_game_probe(void);
const char *smm2_game_probe_line(void);
bool smm2_exefs_probe(void);
const char *smm2_exefs_probe_line(void);
bool smm2_romfs_probe(void);
const char *smm2_romfs_probe_line(void);
bool smm2_load_modules_probe(void);
const char *smm2_load_modules_probe_line(void);
size_t smm2_unimplemented_import_count(void);
const char *smm2_unimplemented_import(size_t index);
bool smm2_startup_preflight(void);
const char *smm2_startup_preflight_line(void);
bool smm2_kernel_preflight(void);
const char *smm2_kernel_preflight_line(void);
bool smm2_fs_hle_probe(void);
const char *smm2_fs_hle_probe_line(void);
bool smm2_hipc_fs_probe(void);
const char *smm2_hipc_fs_probe_line(void);
void smm2_startup_services_probe(void);
const char *smm2_startup_services_probe_line(void);
void smm2_boot_checkpoint_probe(void);
/* true: the game runs with no time budget (the title's direct boot, main.cpp) */
extern bool smm2_boot_unbounded;
const char *smm2_boot_checkpoint_probe_line(void);
const char *smm2_probe_log_path(void);

#ifdef __cplusplus
}
#endif
