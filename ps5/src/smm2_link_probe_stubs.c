/*
 * Link-only placeholders for runtime services referenced by the lifted game
 * objects. The diagnostic title never calls guest functions. Any accidental
 * entry fails loudly, rather than pretending a missing runtime service works.
 */
#include "cpu.h"
#include "platform.h"

#include <stdbool.h>
#include <stdint.h>

volatile int g_fnprof = 0;

static void missing_runtime(const char *symbol) __attribute__((noreturn));

static void missing_runtime(const char *symbol)
{
   say("SMM2 link probe error: %s called before runtime integration", symbol);
   __builtin_trap();
}

void fnprof_hit(uint64_t addr, uint64_t lr, uint64_t x0)
{
   (void)addr; (void)lr; (void)x0;
   missing_runtime("fnprof_hit");
}

void guest_call_orig(Cpu *c, uint64_t addr)
{
   (void)c; (void)addr;
   missing_runtime("guest_call_orig");
}

void rt_dispatch(Cpu *c)
{
   (void)c;
   missing_runtime("rt_dispatch");
}

void rt_svc(Cpu *c, uint32_t imm, uint64_t pc)
{
   (void)c; (void)imm; (void)pc;
   missing_runtime("rt_svc");
}

void rt_udf(Cpu *c, uint64_t pc)
{
   (void)c; (void)pc;
   missing_runtime("rt_udf");
}

uint64_t rt_ticks(void)
{
   missing_runtime("rt_ticks");
   return 0;
}

void smm1_extras_after(Cpu *c, uint64_t addr)
{
   (void)c; (void)addr;
   missing_runtime("smm1_extras_after");
}

void smm2_mod_after(Cpu *c, uint64_t addr)
{
   (void)c; (void)addr;
   missing_runtime("smm2_mod_after");
}

bool smm2_ocw_header(Cpu *c)
{
   (void)c;
   missing_runtime("smm2_ocw_header");
   return false;
}

void smm2_player_hook(Cpu *c)
{
   (void)c;
   missing_runtime("smm2_player_hook");
}

bool smm2_relax_ok(uint64_t addr)
{
   (void)addr;
   missing_runtime("smm2_relax_ok");
   return false;
}
