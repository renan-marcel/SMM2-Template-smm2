/* Game-specific mod hooks stay disabled until the SMM2 mod layer is ported. */
#include "cpu.h"
#include "platform.h"

#include <stdbool.h>
#include <stdint.h>

static void unavailable(const char *name) __attribute__((noreturn));

static void unavailable(const char *name)
{
   say("SMM2 mod hook %s called before mod integration", name);
   __builtin_trap();
}

/* Mods are not booted in this stage, so there is no crash marker to persist. */
void usermods_note_crash(void)
{
}

void smm1_extras_after(Cpu *c, uint64_t addr)
{
   (void)c; (void)addr;
   unavailable("smm1_extras_after");
}

void smm2_mod_after(Cpu *c, uint64_t addr)
{
   (void)c; (void)addr;
   unavailable("smm2_mod_after");
}

bool smm2_ocw_header(Cpu *c)
{
   (void)c;
   unavailable("smm2_ocw_header");
}

void smm2_player_hook(Cpu *c)
{
   (void)c;
   unavailable("smm2_player_hook");
}

bool smm2_relax_ok(uint64_t addr)
{
   (void)addr;
   unavailable("smm2_relax_ok");
}
