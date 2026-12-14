/*
 * First SMM2 integration step: verify that the static game archive and its
 * exported function tables are present. Guest functions are deliberately not
 * called until the runtime and its services have been ported.
 */
#include "gamelib.h"
#include "platform.h"
#include "smm2_game_probe.h"
#ifdef SMM2_RUNTIME_LINKED
#include "rt.h"
#endif

#include <stdio.h>

#ifndef SMM2_RUNTIME_LINKED
extern const GameLibTables *recomp_game_tables(void);
#endif

static char status_line[192] = "SMM2 code table has not been checked";
static const GameLibTables *game_tables;
static bool probe_checked;

bool smm2_game_probe(void)
{
   if (probe_checked)
      return game_tables != NULL;
   probe_checked = true;

#ifdef SMM2_RUNTIME_LINKED
   char why[256] = {0};
   if (!gamelib_load(NULL, why, sizeof why)) {
      snprintf(status_line, sizeof(status_line), "SMM2 runtime rejected game tables");
      say("SMM2 game library load failed: %s", why);
      return false;
   }
   const GameLibTables *tables = gamelib_tables();
#else
   const GameLibTables *tables = recomp_game_tables();
#endif
   if (!tables) {
      snprintf(status_line, sizeof(status_line), "No SMM2 game tables");
      say("SMM2 code probe failed: no game tables");
      return false;
   }

   const uint64_t main_count = tables->main_count ? *tables->main_count : 0;
   const uint64_t sdk_count = tables->sdk_count ? *tables->sdk_count : 0;
   const bool tables_valid = tables->abi == GAMELIB_ABI && tables->id && tables->id[0] &&
                             tables->main_addrs && tables->main_fns && tables->sdk_addrs && tables->sdk_fns &&
                             main_count && sdk_count;
   bool tick_svc_ok = false;
   if (tables_valid) {
      Cpu clock_cpu = {0};
      rt_svc(&clock_cpu, 0x1e, 0);
      tick_svc_ok = clock_cpu.x[0] != 0 && clock_cpu.x[0] <= rt_ticks();
   }
   const bool valid = tables_valid && tick_svc_ok;
   if (valid)
      game_tables = tables;
#ifdef SMM2_RUNTIME_LINKED
   if (valid)
      dispatch_init();
#endif

   snprintf(status_line, sizeof(status_line), "ABI %u | ID %.24s | main %llu | SDK %llu | tick SVC %s | %s",
            tables->abi, tables->id ? tables->id : "missing",
            (unsigned long long)main_count, (unsigned long long)sdk_count,
            tick_svc_ok ? "OK" : "FAIL",
            valid ? "ready for runtime" : "invalid table");
   say("SMM2 code probe: %s", status_line);
   return valid;
}

const char *smm2_game_probe_line(void)
{
   return status_line;
}

static GuestFn lookup_game_fn(uint64_t addr)
{
   if (!smm2_game_probe())
      return NULL;

   const uint64_t *addrs[2] = {game_tables->main_addrs, game_tables->sdk_addrs};
   const GuestFn *fns[2] = {game_tables->main_fns, game_tables->sdk_fns};
   const uint64_t counts[2] = {*game_tables->main_count, *game_tables->sdk_count};
   for (unsigned t = 0; t < 2; ++t) {
      uint64_t lo = 0, hi = counts[t];
      while (lo < hi) {
         const uint64_t mid = lo + (hi - lo) / 2;
         if (addrs[t][mid] < addr)
            lo = mid + 1;
         else
            hi = mid;
      }
      if (lo < counts[t] && addrs[t][lo] == addr)
         return fns[t][lo];
   }
   return NULL;
}

static GuestFn require_game_fn(uint64_t addr, const char *caller)
{
   GuestFn fn = lookup_game_fn(addr);
   if (!fn) {
      say("SMM2 dispatcher: %s has no game function at 0x%llx", caller,
          (unsigned long long)addr);
      __builtin_trap();
   }
   return fn;
}

/* Table-backed subset of runtime/dispatch.c; HLE and service addresses remain unsupported. */
#ifndef SMM2_RUNTIME_LINKED
void rt_dispatch(Cpu *c)
{
   GuestFn fn = require_game_fn(c->pc, "rt_dispatch");
   __attribute__((musttail)) return fn(c);
}
#endif

/* Matches games/smm2/mods/server.c: preserve LR while calling the original guest function. */
void guest_call_orig(Cpu *c, uint64_t addr)
{
   GuestFn fn = require_game_fn(addr, "guest_call_orig");
   const uint64_t lr = c->x[30];
   fn(c);
   c->x[30] = lr;
}

#ifndef SMM2_RUNTIME_LINKED
/* SMM2's kernel runtime exposes a 19.2 MHz monotonic system tick. */
uint64_t rt_ticks(void)
{
   return (uint64_t)(now_seconds() * 19200000.0);
}

/* First safe SVC subset: Switch SVC 0x1e returns the 19.2 MHz system tick. */
void rt_svc(Cpu *c, uint32_t imm, uint64_t pc)
{
   if (imm == 0x1e) {
      c->x[0] = rt_ticks();
      return;
   }

   say("SMM2 runtime: unsupported SVC 0x%x at guest PC 0x%llx", imm,
       (unsigned long long)pc);
   __builtin_trap();
}
#endif
