/* Game-specific mod hooks stay disabled until the SMM2 mod layer is ported. */
#include "cpu.h"
#include "platform.h"
#include "net/netcfg.h"
#include "net/nextendo.h"
#include "net/online.h"
#include "net/token.h"
#include "settings.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The hook points the generator patched into the game's code (games/smm2/mods/patches.py, smm1_extras.py, relax.py,
 * games/smm2/patches.py) run right after the game's own instruction. With the mods off each one leaves the game as it
 * is, as on the desktop: nothing changes, nothing is relaxed, the game makes its own WebSocket header. One is not a
 * mod: the worker request queue (games/smm2/mods/worker_guard.c, linked), the lock that closes a race between the
 * game's thread and its worker and the guard against a request for a destroyed object. */
#define SMM2_MAIN_ADDR(off) (GUEST_ORIGIN + (uint64_t)(off))

void smm2_mod_after(Cpu *c, uint64_t addr)
{
   if (addr >= SMM2_MAIN_ADDR(0x4d2d90) && addr <= SMM2_MAIN_ADDR(0x4d41e8)) {
      extern void worker_queue_after(Cpu *c, uint64_t addr);
      worker_queue_after(c, addr);
   }
}

bool smm2_ocw_header(Cpu *c)
{
   (void)c;
   return false;
}

void smm2_player_hook(Cpu *c)
{
   (void)c;
}

bool smm2_relax_ok(uint64_t addr)
{
   (void)addr;
   return false;
}

/* mods_dir / mods_overlay / mods_romfs_override, usermods_note_crash: runtime/mods.c and usermods.c, linked;
 * smm1_extras_after: games/smm2/mods/smm1_extras.c; game_audio_mix: mods/smm1/smm1_audio.c (the Mods tab). */
void flags_ext_save_written(const char *path, uint64_t addr, int64_t off, int64_t size)
{
   (void)path; (void)addr; (void)off; (void)size;
}
void romfs_file_read_hook(const char *path) { (void)path; }

/* g_settings, settings_language: runtime/settings.c, linked (ps5/CMakeLists.txt) */

/* The network layer (runtime/net, services/bsd.c, ssl.c, names.c), linked: the backend is smm2.ini's / the environment's. */
bool game_online_error(char *msg, size_t cap) { if (msg && cap) msg[0] = 0; return false; }
void menu_notice(const char *message, double seconds) { (void)seconds; say("%s", message); }

/* SDL3 (linked for the audio service) compares the real and effective ids before it trusts the environment; the
 * title's libraries export neither call. One id for all three: the title runs as one user. */
#include <sys/types.h>
int getresuid(uid_t *r, uid_t *e, uid_t *s)
{
   if (r) *r = 0;
   if (e) *e = 0;
   if (s) *s = 0;
   return 0;
}
int getresgid(gid_t *r, gid_t *e, gid_t *s)
{
   if (r) *r = 0;
   if (e) *e = 0;
   if (s) *s = 0;
   return 0;
}

/* SDL3's process API imports these; a title cannot start processes, so both fail (no title module exports them,
 * and the link refuses imports that would be null at run time). */
#include <errno.h>
__asm__(".hidden setsid\n.hidden vfork"); /* (unistd.h declared them first: the attribute alone is ignored) */
pid_t setsid(void)
{
   errno = ENOSYS;
   return -1;
}
pid_t vfork(void)
{
   errno = ENOSYS;
   return -1;
}

/* services/nifm.c asks the online layer: until the Online tab, the offline notice goes to the log. */
void online_offline_notice(void) { say("SMM2: offline (no online service chosen)"); }
