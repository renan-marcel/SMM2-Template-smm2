/* NVN backend for the PS5 template while the Vulkan backend is not linked: the NVN layer (runtime/nvn/objects.c,
 * cmdbuf.c) records the game's command lists, and this backend does only what the game's CPU side can see of the
 * GPU's work, as runtime/nvn/null/null.c does on the desktop (no SDL, no window loop, no per-frame mod hooks here):
 * - report values and counters written to guest memory;
 * - buffer fills, buffer copies, uniform updates and fence syncs;
 * - nested lists (CMD_CALL, CMD_JUMP).
 * Nothing is drawn. Every submission is complete at once: fences are signalled by number, waits return. */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "rt.h"
#include "nvn/nvn.h"

static uint64_t total_frames;
static uint64_t submissions;
static uint64_t counter_ticks; /* the fixed GPU clock of the reports (19.2 MHz ticks) */

static void walk(uint64_t handle, int depth)
{
   uint64_t p = handle;
   for (int guard = 0; guard < 10000000; guard++) {
      CmdRec *r = (CmdRec *)(uintptr_t)p;
      const void *x = r->extra;
      switch (r->op) {
      case CMD_END: return;
      case CMD_JUMP: p = r->x[0]; continue;
      case CMD_CALL: {
         const uint64_t *h = x;
         for (uint64_t i = 0; i < r->x[0] && depth < 8; i++) walk(h[i], depth + 1);
         break;
      }
      case CMD_REPORT_VALUE: { /* {value, timestamp} */
         uint64_t *out = (uint64_t *)(uintptr_t)r->x[1];
         counter_ticks += 16;
         if (out) { out[0] = (uint32_t)r->x[0]; out[1] = counter_ticks; }
         break;
      }
      case CMD_REPORT_COUNTER: { /* {0, timestamp} */
         uint64_t *out = (uint64_t *)(uintptr_t)r->x[1];
         counter_ticks += 16;
         if (out) { out[0] = 0; out[1] = counter_ticks; }
         break;
      }
      case CMD_CLEAR_BUFFER: { /* ClearBuffer(address, size, value): 32-bit fill */
         uint32_t *out = (uint32_t *)(uintptr_t)r->x[0];
         if (out)
            for (uint64_t i = 0; i < r->x[1] / 4; i++) out[i] = (uint32_t)r->x[2];
         break;
      }
      case CMD_COPY_BUFFER_TO_BUFFER:
         memmove((void *)(uintptr_t)r->x[1], (void *)(uintptr_t)r->x[0], r->x[2]);
         break;
      case CMD_UPDATE_UNIFORM_BUFFER:
         memcpy((void *)(uintptr_t)(r->x[0] + r->x[2]), x, r->x[3]);
         break;
      case CMD_FENCE_SYNC: {
         extern void nvn_sync_set_seq(uint64_t guest, uint64_t seq);
         if (r->x[1]) nvn_sync_set_seq(r->x[1], submissions + 1);
         break;
      }
      default: break; /* draws, clears, binds, texture copies, dispatches: GPU-only */
      }
      p += r->size;
   }
}

void backend_init(void) { rt_boot_trace("boot.nvn backend=headless (nothing is drawn yet)"); }
void backend_execute(uint64_t handle)
{
   walk(handle, 0);
   submissions++;
}
void backend_prefetch(const uint64_t *handles, int n) { (void)handles; (void)n; }
void renderer_prefetch_verify(void) {}
void backend_texture_destroyed(NvnTexture *t) { (void)t; }
void backend_pool_written(uint64_t addr, uint64_t size) { (void)addr; (void)size; }
void backend_represent(void) {}

uint64_t renderer_fence_seq(void) { return submissions; }
void renderer_wait_seq(uint64_t seq) { (void)seq; }
void renderer_sync(void) {}
void renderer_flush(void) {}

void backend_present(NvnTexture *t)
{
   (void)t;
   total_frames++;
   if (total_frames <= 10 || total_frames % 600 == 0)
      rt_boot_trace("boot.nvn present frame=%llu", (unsigned long long)total_frames);
}

/* Game hooks (runtime/game_hooks.c keeps the weak defaults; it is not linked in the template yet). */
void game_texture_init(uint64_t addr, uint32_t width, uint32_t height, uint32_t format)
{
   (void)addr; (void)width; (void)height; (void)format;
}
void game_texture_final(uint64_t addr) { (void)addr; }
const uint8_t *game_overlay_image(int *w, int *h, int *full, uint64_t *seq)
{
   (void)w; (void)h; (void)full; (void)seq;
   return NULL;
}

/* Shader prefetch ahead of time: off until the settings store is ported. */
bool settings_ahead_fast(void) { return false; }
