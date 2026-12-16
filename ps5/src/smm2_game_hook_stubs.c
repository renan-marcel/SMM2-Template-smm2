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

/* Local account services in the template run with networking disabled. */
NetBackend net_backend(void) { return NET_BACKEND_OURS; }
NetBackend net_backend_setting(void) { return NET_BACKEND_OURS; }
bool net_online(void) { return false; }
bool net_real_sockets(void) { return false; }
bool net_account_shared(uint64_t *id) { if (id) *id = 0; return false; }
uint64_t net_nsa_id(void) { return 0; }
size_t net_id_token(char *out, size_t cap) { if (out && cap) out[0] = 0; return 0; }
uint64_t nextendo_pid(void) { return 0; }
bool nextendo_prepare_game_login(int timeout_ms) { (void)timeout_ms; return false; }
bool nextendo_username(char *out, size_t cap) { if (out && cap) out[0] = 0; return false; }
bool nextendo_online_status(int timeout_ms, bool *allow, char *reason, size_t cap)
{
   (void)timeout_ms;
   if (allow) *allow = false;
   if (reason && cap) reason[0] = 0;
   return false;
}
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

/* services/nifm.c (linked: nn::nifm's RequestClient needs the service objects, log 35) asks the virtual LAN and the
 * online layer; the template runs offline: no virtual LAN, and the offline notice only goes to the log. */
bool vlan_active(void) { return false; }
uint32_t vlan_ip(void) { return 0; }
void online_offline_notice(void) { say("SMM2: offline (no network in this build)"); }
