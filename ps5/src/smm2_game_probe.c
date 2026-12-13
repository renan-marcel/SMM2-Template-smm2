/*
 * First SMM2 integration step: verify that the static game archive and its
 * exported function tables are present. Guest functions are deliberately not
 * called until the runtime and its services have been ported.
 */
#include "gamelib.h"
#include "platform.h"
#include "smm2_game_probe.h"

#include <stdio.h>

extern const GameLibTables *recomp_game_tables(void);

static char status_line[192] = "SMM2 code table has not been checked";

bool smm2_game_probe(void)
{
   const GameLibTables *tables = recomp_game_tables();
   if (!tables) {
      snprintf(status_line, sizeof(status_line), "No SMM2 game tables");
      say("SMM2 code probe failed: no game tables");
      return false;
   }

   const uint64_t main_count = tables->main_count ? *tables->main_count : 0;
   const uint64_t sdk_count = tables->sdk_count ? *tables->sdk_count : 0;
   const bool valid = tables->abi == GAMELIB_ABI && tables->id && tables->id[0] &&
                      tables->main_addrs && tables->main_fns && tables->sdk_addrs && tables->sdk_fns &&
                      main_count && sdk_count;

   snprintf(status_line, sizeof(status_line), "ABI %u | ID %.24s | main %llu | SDK %llu | %s",
            tables->abi, tables->id ? tables->id : "missing",
            (unsigned long long)main_count, (unsigned long long)sdk_count,
            valid ? "ready for runtime" : "invalid table");
   say("SMM2 code probe: %s", status_line);
   return valid;
}

const char *smm2_game_probe_line(void)
{
   return status_line;
}
