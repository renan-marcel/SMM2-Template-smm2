/*
 * First SMM2 integration step: verify that the static game archive and its
 * exported function tables are present. Guest functions are deliberately not
 * called until the runtime and its services have been ported.
 */
#include "gamelib.h"
#ifdef SMM2_RUNTIME_LINKED
#include "hle.h"
#include "ipc.h"
#endif
#include "platform.h"
#include "smm2_game_probe.h"
#ifdef SMM2_RUNTIME_LINKED
#include "rt.h"
#endif

#include <stdio.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <ucontext.h>

#ifndef SMM2_RUNTIME_LINKED
extern const GameLibTables *recomp_game_tables(void);
#else
/* runtime/main.c is not linked into the template title; keep the filesystem root
 * slot here until the full runtime boot path is integrated. */
const char *g_romfs_dir;
#endif

#ifdef __PROSPERO__
bool plat_guest_range_committed(uint64_t addr, uint64_t size);
#endif

static FILE *probe_log;
static bool probe_log_opened;
static const char *probe_log_path = "not writable";
#ifdef SMM2_RUNTIME_LINKED
static pthread_mutex_t probe_log_lock = PTHREAD_MUTEX_INITIALIZER;
#endif

static void probe_log_open(void)
{
   if (probe_log_opened)
      return;
   probe_log_opened = true;
   probe_log = fopen("/app0/smm2-runtime.log", "w");
   if (probe_log) {
      probe_log_path = "/app0/smm2-runtime.log";
   } else {
      probe_log = fopen("/data/homebrew/SMMP20001/smm2-runtime.log", "w");
      if (probe_log)
         probe_log_path = "/data/homebrew/SMMP20001/smm2-runtime.log";
   }
   if (probe_log) {
      fprintf(probe_log, "SMM2 PS5 runtime probe log v1\n");
      fflush(probe_log);
   } else {
      say("SMM2 probe log: cannot open /app0 or title data directory for writing");
   }
}

static void probe_log_line(const char *fmt, ...)
{
#ifdef SMM2_RUNTIME_LINKED
   pthread_mutex_lock(&probe_log_lock);
#endif
   probe_log_open();
   if (probe_log) {
      va_list ap;
      va_start(ap, fmt);
      vfprintf(probe_log, fmt, ap);
      va_end(ap);
      fputc('\n', probe_log);
      fflush(probe_log);
   }
#ifdef SMM2_RUNTIME_LINKED
   pthread_mutex_unlock(&probe_log_lock);
#endif
}

const char *smm2_probe_log_path(void) { return probe_log_path; }

static char status_line[192] = "SMM2 code table has not been checked";
static const GameLibTables *game_tables;
static bool probe_checked;
static bool exefs_checked;
static bool exefs_valid;
static char exefs_status[192] = "ExeFS files have not been checked";
static bool romfs_checked;
static bool romfs_valid;
static char romfs_status[192] = "RomFS has not been checked";

bool smm2_romfs_probe(void)
{
   if (romfs_checked)
      return romfs_valid;
   romfs_checked = true;
   const char *path = "/app0/extracted/romfs/Pack/LayoutLocal.pack";
   FILE *f = fopen(path, "rb");
   if (!f) {
      snprintf(romfs_status, sizeof(romfs_status), "RomFS missing Pack/LayoutLocal.pack");
      probe_log_line("romfs.status=failed file=%s", path);
      return false;
   }
   bool readable = fseek(f, 0, SEEK_END) == 0;
   long size = readable ? ftell(f) : -1;
   fclose(f);
   romfs_valid = size > 0;
   snprintf(romfs_status, sizeof(romfs_status), "RomFS %s | LayoutLocal.pack %ld B",
            romfs_valid ? "readable" : "invalid", size);
   probe_log_line("romfs.status=%s file=%s bytes=%ld", romfs_valid ? "ok" : "failed", path, size);
   return romfs_valid;
}

const char *smm2_romfs_probe_line(void) { return romfs_status; }

/* Check that the user's extracted title files were packaged and can be read
 * from app0. This deliberately does not map guest memory or run game code. */
bool smm2_exefs_probe(void)
{
   if (exefs_checked)
      return exefs_valid;
   exefs_checked = true;
   probe_log_line("exefs.probe=started path=/app0/extracted/exefs");

   static const char *names[] = {"main", "sdk"};
   uint64_t sizes[2] = {0, 0};
   for (unsigned i = 0; i < 2; ++i) {
      char path[256];
      snprintf(path, sizeof(path), "/app0/extracted/exefs/%s", names[i]);
      FILE *f = fopen(path, "rb");
      if (!f) {
         snprintf(exefs_status, sizeof(exefs_status), "ExeFS missing %s (check title package)", names[i]);
         probe_log_line("exefs.error=%s path=%s", exefs_status, path);
         say("SMM2 ExeFS probe: cannot open %s", path);
         return false;
      }
      unsigned char magic[4];
      bool valid = fread(magic, 1, sizeof(magic), f) == sizeof(magic) && !memcmp(magic, "NSO0", 4);
      if (fseek(f, 0, SEEK_END) == 0) {
         long n = ftell(f);
         if (n > 0) sizes[i] = (uint64_t)n;
      }
      fclose(f);
      if (!valid || !sizes[i]) {
         snprintf(exefs_status, sizeof(exefs_status), "ExeFS %s is not a readable NSO", names[i]);
         probe_log_line("exefs.error=%s path=%s", exefs_status, path);
         say("SMM2 ExeFS probe: invalid %s", path);
         return false;
      }
   }

   exefs_valid = true;
   snprintf(exefs_status, sizeof(exefs_status), "ExeFS readable | main %llu B | SDK %llu B | execution not started",
            (unsigned long long)sizes[0], (unsigned long long)sizes[1]);
   probe_log_line("exefs.status=ok main_bytes=%llu sdk_bytes=%llu",
                  (unsigned long long)sizes[0], (unsigned long long)sizes[1]);
   say("SMM2 ExeFS probe: %s", exefs_status);
   return true;
}

const char *smm2_exefs_probe_line(void)
{
   return exefs_status;
}

static bool modules_checked;
static bool modules_loaded;
static char modules_status[256] = "Module loading not started";

bool smm2_load_modules_probe(void)
{
   if (modules_checked) return modules_loaded;
   modules_checked = true;
   probe_log_line("modules.load=started");
#ifdef SMM2_RUNTIME_LINKED
   if (!smm2_game_probe() || !smm2_exefs_probe()) {
      snprintf(modules_status, sizeof(modules_status), "Cannot load modules: ABI or ExeFS probe failed");
      probe_log_line("modules.error=%s", modules_status);
      return false;
   }
   if (g_nmodules) {
      snprintf(modules_status, sizeof(modules_status), "Loader already has %d modules", g_nmodules);
      probe_log_line("modules.error=%s", modules_status);
      return false;
   }
   if (!plat_reserve_guest(GUEST_LO, GUEST_HI)) {
      snprintf(modules_status, sizeof(modules_status), "Guest address range reservation failed");
      probe_log_line("modules.error=%s", modules_status);
      say("SMM2 module probe: guest range reservation failed");
      return false;
   }
   char why[160] = {0};
   if (!loader_try_load("/app0/extracted/exefs", why, sizeof(why))) {
      snprintf(modules_status, sizeof(modules_status), "Module load failed: %.140s", why);
      probe_log_line("modules.error=%s", modules_status);
      say("SMM2 module probe: %s", modules_status);
      return false;
   }
   if (g_nmodules != 2) {
      snprintf(modules_status, sizeof(modules_status), "Loader returned with %d modules (expected 2)", g_nmodules);
      probe_log_line("modules.error=%s", modules_status);
      return false;
   }
   modules_loaded = true;
   { extern void mods_boot(void); mods_boot(); }
   snprintf(modules_status, sizeof(modules_status),
            "Loaded and relocated main 0x%llx B + SDK 0x%llx B; guest code not started",
            (unsigned long long)g_modules[0].size, (unsigned long long)g_modules[1].size);
   probe_log_line("modules.status=ok main_bytes=%llu sdk_bytes=%llu",
                  (unsigned long long)g_modules[0].size, (unsigned long long)g_modules[1].size);
   probe_log_line("imports.unimplemented_count=%llu", (unsigned long long)loader_unimplemented_import_count());
   for (size_t i = 0; i < loader_unimplemented_import_count(); ++i)
      probe_log_line("imports.unimplemented[%llu]=%s", (unsigned long long)i,
                     loader_unimplemented_import(i));
   say("SMM2 module probe: %s", modules_status);
   return true;
#else
   snprintf(modules_status, sizeof(modules_status), "PS5 runtime loader is not linked");
   return false;
#endif
}

const char *smm2_load_modules_probe_line(void) { return modules_status; }

size_t smm2_unimplemented_import_count(void)
{
#ifdef SMM2_RUNTIME_LINKED
   return modules_loaded ? loader_unimplemented_import_count() : 0;
#else
   return 0;
#endif
}

const char *smm2_unimplemented_import(size_t index)
{
#ifdef SMM2_RUNTIME_LINKED
   return modules_loaded ? loader_unimplemented_import(index) : NULL;
#else
   (void)index;
   return NULL;
#endif
}

static bool startup_checked;
static bool startup_valid;
static char startup_status[256] = "Startup preflight not run";

bool smm2_startup_preflight(void)
{
   if (startup_checked)
      return startup_valid;
   startup_checked = true;
#ifdef SMM2_RUNTIME_LINKED
   if (!modules_loaded) {
      snprintf(startup_status, sizeof(startup_status), "Load and relocate modules first");
      probe_log_line("startup.preflight=failed reason=modules_not_loaded");
      return false;
   }

   const uint64_t start = loader_find_symbol("_ZN2nn4init5StartEmmPFvvES2_");
   Module *main = &g_modules[0];
   Module *sdk = &g_modules[1];
   Module *entry_module = NULL;
   Module *mods[] = {sdk, main};
   bool arrays_valid = true;
   for (unsigned i = 0; i < 2; ++i) {
      Module *m = mods[i];
      if (start >= m->base + m->text_off &&
          start - (m->base + m->text_off) < m->text_size)
         entry_module = m;
      if (m->init_array_sz % sizeof(uint64_t) != 0 ||
          (m->init_array_sz && (m->init_array < m->base ||
           m->init_array - m->base > m->size ||
           m->init_array_sz > m->size - (m->init_array - m->base))))
         arrays_valid = false;
   }
   if (!entry_module || !arrays_valid) {
      snprintf(startup_status, sizeof(startup_status),
               "Startup preflight failed: entry %s, constructor arrays %s",
               entry_module ? "OK" : "missing/outside module text",
               arrays_valid ? "OK" : "invalid range/size");
      probe_log_line("startup.preflight=failed symbol=%s entry_module=%s constructor_arrays=%s",
                     start ? "found" : "missing", entry_module ? entry_module->name : "outside_text",
                     arrays_valid ? "ok" : "invalid");
      return false;
   }

   snprintf(startup_status, sizeof(startup_status),
            "Preflight OK | nn::init::Start in %s+0x%llx | SDK init %llu | main init %llu | execution stopped",
            entry_module->name, (unsigned long long)(start - entry_module->base),
            (unsigned long long)(sdk->init ? 1 : sdk->init_array_sz / sizeof(uint64_t)),
            (unsigned long long)(main->init ? 1 : main->init_array_sz / sizeof(uint64_t)));
   startup_valid = true;
   say("SMM2 startup preflight: %s", startup_status);
   probe_log_line("startup.preflight=ok symbol=_ZN2nn4init5StartEmmPFvvES2_ module=%s offset=0x%llx sdk_init=%llu main_init=%llu execution=stopped",
                  entry_module->name, (unsigned long long)(start - entry_module->base),
                  (unsigned long long)(sdk->init ? 1 : sdk->init_array_sz / sizeof(uint64_t)),
                  (unsigned long long)(main->init ? 1 : main->init_array_sz / sizeof(uint64_t)));
   return true;
#else
   snprintf(startup_status, sizeof(startup_status), "PS5 runtime loader is not linked");
   return false;
#endif
}

const char *smm2_startup_preflight_line(void) { return startup_status; }

static bool kernel_checked;
static bool kernel_valid;
static char kernel_status[256] = "Kernel memory preflight not run";

#ifdef SMM2_RUNTIME_LINKED
static bool query_region(const char *name, uint64_t address, uint64_t expected_addr, uint64_t expected_size,
                         uint32_t expected_type, uint32_t expected_perm)
{
   uint64_t info[5] = {0};
   Cpu cpu = {0};
   cpu.x[0] = (uint64_t)(uintptr_t)info;
   cpu.x[2] = address;
   rt_svc(&cpu, 0x06, 0);
   const bool ok = cpu.x[0] == 0 && info[0] == expected_addr && info[1] == expected_size &&
                   info[2] == expected_type && info[3] == expected_perm;
   probe_log_line("kernel.region=%s result=%s query_rc=0x%llx addr=0x%llx size=0x%llx type=0x%llx perm=0x%llx",
                  name, ok ? "ok" : "failed", (unsigned long long)cpu.x[0],
                  (unsigned long long)info[0], (unsigned long long)info[1],
                  (unsigned long long)info[2], (unsigned long long)info[3]);
   return ok;
}
#endif

bool smm2_kernel_preflight(void)
{
   if (kernel_checked)
      return kernel_valid;
   kernel_checked = true;
#ifdef SMM2_RUNTIME_LINKED
   if (!startup_valid || g_nmodules != 2) {
      snprintf(kernel_status, sizeof(kernel_status), "Run startup preflight first");
      probe_log_line("kernel.preflight=failed reason=startup_preflight_not_ok");
      return false;
   }

   kernel_init();
   Module *main = &g_modules[0];
   Module *sdk = &g_modules[1];
   const bool main_text_ok = query_region("main.text", main->base + main->text_off, main->base + main->text_off,
                                          main->ro_off - main->text_off, 3, 5);
   const bool main_ro_ok = query_region("main.rodata", main->base + main->ro_off, main->base + main->ro_off,
                                        main->data_off - main->ro_off, 3, 1);
   const bool main_data_ok = query_region("main.data", main->base + main->data_off, main->base + main->data_off,
                                          main->size - main->data_off, 4, 3);
   const bool sdk_text_ok = query_region("sdk.text", sdk->base + sdk->text_off, sdk->base + sdk->text_off,
                                         sdk->ro_off - sdk->text_off, 3, 5);
   const bool sdk_data_ok = query_region("sdk.data", sdk->base + sdk->data_off, sdk->base + sdk->data_off,
                                         sdk->size - sdk->data_off, 4, 3);
   const bool maps_ok = main_text_ok && main_ro_ok && main_data_ok && sdk_text_ok && sdk_data_ok;
#ifdef __PROSPERO__
   const bool tls_mapped = plat_guest_range_committed(TLS_BASE, TLS_SIZE);
#else
   const bool tls_mapped = true;
#endif
   kernel_valid = maps_ok && tls_mapped;
   snprintf(kernel_status, sizeof(kernel_status), "Kernel preflight %s | QueryMemory segments %s | TLS mapping %s | guest stopped",
            kernel_valid ? "OK" : "FAILED", maps_ok ? "OK" : "FAILED", tls_mapped ? "OK" : "FAILED");
   probe_log_line("kernel.init=called");
   probe_log_line("kernel.svc_query_memory=%s tls_mapping=%s", maps_ok ? "ok" : "failed",
                  tls_mapped ? "ok" : "failed");
   say("SMM2 kernel preflight: %s", kernel_status);
   return kernel_valid;
#else
   snprintf(kernel_status, sizeof(kernel_status), "PS5 runtime kernel is not linked");
   return false;
#endif
}

const char *smm2_kernel_preflight_line(void) { return kernel_status; }

static bool fs_hle_checked;
static bool fs_hle_valid;
static char fs_hle_status[192] = "HLE filesystem probe not run";

bool smm2_fs_hle_probe(void)
{
   if (fs_hle_checked)
      return fs_hle_valid;
   fs_hle_checked = true;
#ifdef SMM2_RUNTIME_LINKED
   Service *fsp = service_lookup("fsp-srv");
   if (!fsp || !fsp->handler) {
      snprintf(fs_hle_status, sizeof(fs_hle_status), "fsp-srv service not registered");
      probe_log_line("fs_hle.status=failed reason=service_not_registered");
      return false;
   }

   IpcReq req = {0};
   IpcResp resp = {0};
   req.cmd = 200; /* OpenDataStorageByCurrentProcess */
   fsp->handler(fsp, &req, &resp);
   if (resp.result || resp.nobjects != 1 || !resp.objects[0] || !resp.objects[0]->handler) {
      snprintf(fs_hle_status, sizeof(fs_hle_status), "fsp-srv open failed result=0x%x objects=%d",
               resp.result, resp.nobjects);
      probe_log_line("fs_hle.status=failed stage=open result=0x%x objects=%d", resp.result, resp.nobjects);
      return false;
   }

   Service *storage = resp.objects[0];
   IpcReq size_req = {0};
   IpcResp size_resp = {0};
   size_req.cmd = 4; /* IStorage::GetSize */
   storage->handler(storage, &size_req, &size_resp);
   uint64_t image_size = 0;
   if (size_resp.data_size >= sizeof(image_size))
      memcpy(&image_size, size_resp.data, sizeof(image_size));
   if (size_resp.result || image_size < 0x200) {
      snprintf(fs_hle_status, sizeof(fs_hle_status), "IStorage size failed result=0x%x size=%llu",
               size_resp.result, (unsigned long long)image_size);
      probe_log_line("fs_hle.status=failed stage=get_size result=0x%x bytes=%llu", size_resp.result,
                     (unsigned long long)image_size);
      return false;
   }

   uint8_t image_header[0x200] = {0};
   uint64_t read_args[2] = {0, sizeof(image_header)};
   IpcReq read_req = {0};
   IpcResp read_resp = {0};
   read_req.cmd = 0; /* IStorage::Read(offset, size) -> B buffer */
   read_req.data = (const uint8_t *)read_args;
   read_req.data_size = sizeof(read_args);
   read_req.nb = 1;
   read_req.b[0].addr = (uint64_t)(uintptr_t)image_header;
   read_req.b[0].size = sizeof(image_header);
   storage->handler(storage, &read_req, &read_resp);
   bool header_nonzero = false;
   for (size_t i = 0; i < sizeof(image_header); ++i)
      header_nonzero |= image_header[i] != 0;
   fs_hle_valid = !read_resp.result && header_nonzero;
   snprintf(fs_hle_status, sizeof(fs_hle_status), "fsp-srv %s | RomFS image %llu B | header read %s",
            fs_hle_valid ? "OK" : "Read failed", (unsigned long long)image_size,
            header_nonzero ? "nonzero" : "zero");
   probe_log_line("fs_hle.status=%s service=fsp-srv open_cmd=200 storage_size=%llu read_cmd=0 read_offset=0 read_bytes=%u result=0x%x header_nonzero=%s dispatch=direct",
                  fs_hle_valid ? "ok" : "failed", (unsigned long long)image_size,
                  (unsigned)sizeof(image_header), read_resp.result, header_nonzero ? "yes" : "no");
   return fs_hle_valid;
#else
   snprintf(fs_hle_status, sizeof(fs_hle_status), "PS5 runtime IPC filesystem is not linked");
   return false;
#endif
}

const char *smm2_fs_hle_probe_line(void) { return fs_hle_status; }

#ifdef SMM2_RUNTIME_LINKED
SERVICE("smm2prb", descriptor_probe_service) {
   (void)s;
   IpcBuf *input = NULL;
   uint32_t kind = 0;
   if (req->nx == 1 && req->na == 0) {
      input = &req->x[0];
      kind = 1;
   } else if (req->na == 1 && req->nx == 0) {
      input = &req->a[0];
      kind = 2;
   }
   if (!input || !input->size || input->size > 32 || input->addr < TLS_BASE ||
       input->addr >= TLS_BASE + TLS_SIZE || input->size > TLS_BASE + TLS_SIZE - input->addr ||
       !plat_guest_range_committed(input->addr, input->size)) {
      resp->result = MAKE_RESULT(2, 6001);
      return;
   }
   OUT(uint32_t, 0) = kind;
   OUT(uint32_t, 4) = (uint32_t)input->size;
   OUT(uint64_t, 8) = input->addr;
   memcpy(resp->data + 16, (const void *)(uintptr_t)input->addr, (size_t)input->size);
   resp_size(resp, 16 + (uint32_t)input->size);
}
#endif

typedef struct {
   uint32_t transport_result;
   uint32_t result;
   uint32_t data_size;
   uint32_t ncopy;
   uint32_t first_copy;
   uint32_t nmove;
   uint32_t move[8];
   uint8_t data[0x200];
} ProbeHipcResponse;

static bool hipc_decode_response(uint32_t *msg, uint32_t transport_result, ProbeHipcResponse *response)
{
   response->transport_result = transport_result;
   if (transport_result)
      return false;
   uint32_t *raw = msg + 2;
   if (msg[1] & 0x80000000u) {
      const uint32_t hd = *raw++;
      if (hd & 1u)
         raw += 2;
      response->ncopy = (hd >> 1) & 0xfu;
      response->nmove = (hd >> 5) & 0xfu;
      if (response->ncopy > 8 || response->nmove > 8)
         return false;
      if (response->ncopy)
         response->first_copy = raw[0];
      raw += response->ncopy;
      for (uint32_t i = 0; i < response->nmove; ++i)
         response->move[i] = *raw++;
   }
   uint32_t *out = (uint32_t *)(((uintptr_t)raw + 15u) & ~(uintptr_t)15u);
   if (memcmp(out, "SFCO", 4))
      return false;
   response->result = out[2];
   uint32_t reply_words = msg[1] & 0x3ffu;
   response->data_size = reply_words > 8 ? (reply_words - 8u) * 4u : 0;
   if (response->data_size > (size_t)((msg + 64) - (out + 4)) * sizeof(*msg))
      return false;
   memcpy(response->data, out + 4, response->data_size);
   return true;
}

static bool hipc_call(uint32_t handle, uint32_t cmd, const void *args, size_t args_size,
                      uint64_t out_addr, uint64_t out_size, ProbeHipcResponse *response)
{
   _Alignas(16) uint32_t msg[64] = {0};
   uint32_t raw_words = 8u + (uint32_t)((args_size + 3) / 4);
   if (raw_words > 60 || args_size > sizeof(msg) - 32 || out_size > 0xffffffffu ||
       (out_size && (out_addr >> 39)))
      return false;
   msg[0] = 4u | (out_size ? (1u << 24) : 0); /* request, optional B output buffer */
   msg[1] = raw_words;
   uint32_t *p = msg + 2;
   if (out_size) {
      p[0] = (uint32_t)out_size;
      p[1] = (uint32_t)out_addr;
      p[2] = (uint32_t)(((out_addr >> 32) & 0xfu) << 28) |
             (uint32_t)(((out_addr >> 36) & 7u) << 2) |
             (uint32_t)(((out_size >> 32) & 0xfu) << 24);
      p += 3;
   }
   uint32_t *raw = (uint32_t *)(((uintptr_t)p + 15u) & ~(uintptr_t)15u);
   memcpy(raw, "SFCI", 4);
   raw[1] = 0;
   raw[2] = cmd;
   raw[3] = 0;
   if (args_size)
      memcpy(raw + 4, args, args_size);

   Cpu cpu = {0};
   cpu.tpidrro = (uint64_t)(uintptr_t)msg;
   memset(response, 0, sizeof(*response));
   return hipc_decode_response(msg, (uint32_t)ipc_handle_request(&cpu, handle), response);
}

static bool hipc_call_input_descriptor(uint32_t handle, uint32_t cmd, bool use_a,
                                       uint64_t addr, uint32_t size, ProbeHipcResponse *response)
{
   _Alignas(16) uint32_t msg[64] = {0};
   if (!size || size > 32 || (addr >> 39))
      return false;
   uint32_t *p = msg + 2;
   if (use_a) {
      msg[0] = 4u | (1u << 20); /* request, one A input descriptor */
      p[0] = size;
      p[1] = (uint32_t)addr;
      p[2] = (uint32_t)(((addr >> 32) & 0xfu) << 28) |
             (uint32_t)(((addr >> 36) & 7u) << 2);
      p += 3;
   } else {
      msg[0] = 4u | (1u << 16); /* request, one X input descriptor */
      p[0] = (size << 16) | (uint32_t)(((addr >> 32) & 0xfu) << 12) |
             (uint32_t)(((addr >> 36) & 7u) << 6);
      p[1] = (uint32_t)addr;
      p += 2;
   }
   msg[1] = 8; /* empty inline SFCI data follows the descriptors */
   uint32_t *raw = (uint32_t *)(((uintptr_t)p + 15u) & ~(uintptr_t)15u);
   memcpy(raw, "SFCI", 4);
   raw[1] = 0;
   raw[2] = cmd;
   raw[3] = 0;

   Cpu cpu = {0};
   cpu.tpidrro = (uint64_t)(uintptr_t)msg;
   memset(response, 0, sizeof(*response));
   return hipc_decode_response(msg, (uint32_t)ipc_handle_request(&cpu, handle), response);
}

static bool hipc_test_input_descriptor(uint32_t session, bool use_a, uint64_t addr,
                                       const void *expected, uint32_t size)
{
   ProbeHipcResponse resp;
   if (!hipc_call_input_descriptor(session, 0, use_a, addr, size, &resp) ||
       resp.result || resp.data_size < 16u + size)
      return false;
   uint32_t kind = 0, echoed_size = 0;
   uint64_t echoed_addr = 0;
   memcpy(&kind, resp.data, sizeof(kind));
   memcpy(&echoed_size, resp.data + 4, sizeof(echoed_size));
   memcpy(&echoed_addr, resp.data + 8, sizeof(echoed_addr));
   return kind == (use_a ? 2u : 1u) && echoed_size == size && echoed_addr == addr &&
          !memcmp(resp.data + 16, expected, size);
}

extern bool fs_romfs_file_info(const char *path, uint64_t *off, uint64_t *size);

static bool hipc_get_move_handle(const ProbeHipcResponse *response, uint32_t *handle)
{
   if (response->result || response->nmove != 1 || !response->move[0])
      return false;
   *handle = response->move[0];
   return true;
}

static bool hipc_checked;
static bool hipc_valid;
static char hipc_status[192] = "HIPC filesystem probe not run";

bool smm2_hipc_fs_probe(void)
{
   if (hipc_checked)
      return hipc_valid;
   hipc_checked = true;
#ifdef SMM2_RUNTIME_LINKED
   if (!kernel_valid) {
      snprintf(hipc_status, sizeof(hipc_status), "Run kernel preflight first");
      probe_log_line("hipc.status=failed reason=kernel_preflight_not_ok");
      return false;
   }

   uint32_t sm = ipc_connect_named_port("sm:");
   if (!sm) {
      snprintf(hipc_status, sizeof(hipc_status), "ConnectToNamedPort sm: failed");
      probe_log_line("hipc.status=failed stage=connect_sm");
      return false;
   }
   probe_log_line("hipc.connect_sm=ok handle=0x%x", sm);

   ProbeHipcResponse resp;
   if (!hipc_call(sm, 0, NULL, 0, 0, 0, &resp) || resp.result) {
      snprintf(hipc_status, sizeof(hipc_status), "sm:RegisterClient failed transport=0x%x result=0x%x",
               resp.transport_result, resp.result);
      probe_log_line("hipc.status=failed stage=register_client transport=0x%x result=0x%x",
                     resp.transport_result, resp.result);
      return false;
   }
   probe_log_line("hipc.sm_register_client=ok");

   const char service_name[8] = {'f','s','p','-','s','r','v',0};
   if (!hipc_call(sm, 1, service_name, sizeof(service_name), 0, 0, &resp) ||
       !hipc_get_move_handle(&resp, &sm)) {
      snprintf(hipc_status, sizeof(hipc_status), "sm:GetServiceHandle fsp-srv failed result=0x%x moves=%u",
               resp.result, resp.nmove);
      probe_log_line("hipc.status=failed stage=get_service result=0x%x moves=%u",
                     resp.result, resp.nmove);
      return false;
   }
   const uint32_t fsp = sm;
   probe_log_line("hipc.sm_get_service=ok name=fsp-srv session=0x%x", fsp);

   if (!hipc_call(fsp, 200, NULL, 0, 0, 0, &resp) || !hipc_get_move_handle(&resp, &sm)) {
      snprintf(hipc_status, sizeof(hipc_status), "fsp-srv OpenDataStorage failed result=0x%x moves=%u",
               resp.result, resp.nmove);
      probe_log_line("hipc.status=failed stage=open_storage result=0x%x moves=%u",
                     resp.result, resp.nmove);
      return false;
   }
   const uint32_t storage = sm;
   probe_log_line("hipc.fsp_open_storage=ok session=0x%x", storage);

   if (!hipc_call(storage, 4, NULL, 0, 0, 0, &resp) || resp.result || resp.data_size < sizeof(uint64_t)) {
      snprintf(hipc_status, sizeof(hipc_status), "IStorage GetSize failed result=0x%x data=%u",
               resp.result, resp.data_size);
      probe_log_line("hipc.status=failed stage=get_size result=0x%x data_bytes=%u",
                     resp.result, resp.data_size);
      return false;
   }
   uint64_t image_size = 0;
   memcpy(&image_size, resp.data, sizeof(image_size));
   probe_log_line("hipc.storage_size=ok bytes=%llu", (unsigned long long)image_size);
   uint64_t asset_offset = 0, asset_size = 0;
   const bool asset_found = fs_romfs_file_info("Pack/LayoutLocal.pack", &asset_offset, &asset_size);
   if (image_size <= 0x200 || !asset_found || asset_size < 0x200 ||
       !plat_guest_range_committed(TLS_BASE + 0x80000, 0x200)) {
      snprintf(hipc_status, sizeof(hipc_status), "HIPC storage read preflight failed | RomFS %llu B",
               (unsigned long long)image_size);
      probe_log_line("hipc.status=failed stage=read_preflight asset_found=%s asset_bytes=%llu scratch_mapping=%s",
                     asset_found ? "yes" : "no", (unsigned long long)asset_size,
                     plat_guest_range_committed(TLS_BASE + 0x80000, 0x200) ? "ok" : "failed");
      return false;
   }

   uint8_t *scratch = (uint8_t *)(uintptr_t)(TLS_BASE + 0x80000);
   uint8_t saved[0x200];
   uint8_t expected[0x200] = {0};
   memcpy(saved, scratch, sizeof(saved));
   memset(scratch, 0, sizeof(saved));
   FILE *asset_file = fopen("/app0/extracted/romfs/Pack/LayoutLocal.pack", "rb");
   const bool expected_ok = asset_file && fread(expected, 1, sizeof(expected), asset_file) == sizeof(expected);
   if (asset_file)
      fclose(asset_file);
   uint64_t read_args[2] = {asset_offset, sizeof(saved)};
   const bool transport_ok = hipc_call(storage, 0, read_args, sizeof(read_args),
                                       (uint64_t)(uintptr_t)scratch, sizeof(saved), &resp);
   bool header_nonzero = false;
   for (size_t i = 0; i < sizeof(saved); ++i)
      header_nonzero |= scratch[i] != 0;
   const bool data_match = expected_ok && !memcmp(scratch, expected, sizeof(expected));
   memcpy(scratch, saved, sizeof(saved));
   const bool read_ok = transport_ok && !resp.result && data_match;
   probe_log_line("hipc.storage_read=%s cmd=0 path=Pack/LayoutLocal.pack image_offset=%llu file_bytes=%llu bytes=%u result=0x%x data_match=%s nonzero=%s buffer=tls_restored",
                  read_ok ? "ok" : "failed", (unsigned long long)asset_offset,
                  (unsigned long long)asset_size, (unsigned)sizeof(saved), resp.result,
                  data_match ? "yes" : "no", header_nonzero ? "yes" : "no");
   hipc_valid = read_ok;
   snprintf(hipc_status, sizeof(hipc_status), "HIPC %s | LayoutLocal.pack B-read %s | %llu B | guest stopped",
            hipc_valid ? "OK" : "FAILED", data_match ? "matched" : "mismatch",
            (unsigned long long)image_size);
   probe_log_line("hipc.status=%s path=sm_to_fsp_to_storage image_bytes=%llu asset=Pack/LayoutLocal.pack data_match=%s dispatch=ipc_handle_request guest=stopped",
                  hipc_valid ? "ok" : "failed", (unsigned long long)image_size, data_match ? "yes" : "no");

   const uint64_t input_scratch_addr = TLS_BASE + 0x7f000;
   static const char input_payload[] = "ipc-input-desc";
   const uint32_t input_size = sizeof(input_payload);
   uint8_t input_saved[32];
   if (!plat_guest_range_committed(input_scratch_addr, sizeof(input_saved))) {
      probe_log_line("hipc.input_descriptors=failed reason=scratch_not_mapped");
      hipc_valid = false;
      return false;
   }
   uint8_t *input_scratch = (uint8_t *)(uintptr_t)input_scratch_addr;
   memcpy(input_saved, input_scratch, sizeof(input_saved));
   memset(input_scratch, 0, sizeof(input_saved));
   memcpy(input_scratch, input_payload, input_size);

   uint32_t sm_probe = ipc_connect_named_port("sm:");
   const char probe_name[8] = {'s','m','m','2','p','r','b',0};
   ProbeHipcResponse probe_resp;
   uint32_t probe_session = 0;
   const bool probe_service_ready = sm_probe &&
      hipc_call(sm_probe, 1, probe_name, sizeof(probe_name), 0, 0, &probe_resp) &&
      hipc_get_move_handle(&probe_resp, &probe_session);
   const bool x_ok = probe_service_ready &&
      hipc_test_input_descriptor(probe_session, false, input_scratch_addr, input_payload, input_size);
   const bool a_ok = probe_service_ready &&
      hipc_test_input_descriptor(probe_session, true, input_scratch_addr, input_payload, input_size);
   memcpy(input_scratch, input_saved, sizeof(input_saved));
   probe_log_line("hipc.input_x=%s size=%u address=0x%llx", x_ok ? "ok" : "failed", input_size,
                  (unsigned long long)input_scratch_addr);
   probe_log_line("hipc.input_a=%s size=%u address=0x%llx", a_ok ? "ok" : "failed", input_size,
                  (unsigned long long)input_scratch_addr);
   hipc_valid = hipc_valid && x_ok && a_ok;
   snprintf(hipc_status, sizeof(hipc_status), "HIPC %s | LayoutLocal.pack %s | X %s / A %s | guest stopped",
            hipc_valid ? "OK" : "FAILED", data_match ? "matched" : "mismatch",
            x_ok ? "OK" : "FAIL", a_ok ? "OK" : "FAIL");
   probe_log_line("hipc.descriptors.status=%s service=smm2prb x=%s a=%s buffer=tls_restored guest=stopped",
                  hipc_valid ? "ok" : "failed", x_ok ? "ok" : "failed", a_ok ? "ok" : "failed");
   probe_log_line("hipc.final_status=%s layout_data_match=%s input_x=%s input_a=%s guest=stopped",
                  hipc_valid ? "ok" : "failed", data_match ? "yes" : "no",
                  x_ok ? "ok" : "failed", a_ok ? "ok" : "failed");
   return hipc_valid;
#else
   snprintf(hipc_status, sizeof(hipc_status), "PS5 runtime IPC codec is not linked");
   return false;
#endif
}

const char *smm2_hipc_fs_probe_line(void) { return hipc_status; }

static char startup_services_status[128] = "Startup service checks not run";
static bool startup_services_valid;

#ifdef SMM2_RUNTIME_LINKED
/* The game language the runtime reports (runtime/services/hid_set.c: smm2.ini "language", or auto): any of the
 * Switch's codes, not only en-US - another one chosen in the menu must not stop the boot. */
static bool startup_language_valid(uint64_t value)
{
   static const char *const codes[] = {"ja", "en-US", "fr", "de", "it", "es", "zh-CN", "ko", "nl",
                                       "pt", "ru", "zh-TW", "en-GB", "fr-CA", "es-419", "zh-Hans",
                                       "zh-Hant", "pt-BR"};
   for (unsigned i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) {
      uint64_t code = 0;
      memcpy(&code, codes[i], strlen(codes[i]));
      if (value == code)
         return true;
   }
   return false;
}

static uint32_t startup_get_service(uint32_t sm, const char *name)
{
   char service_name[8] = {0};
   memcpy(service_name, name, strlen(name));
   ProbeHipcResponse resp = {0};
   uint32_t session = 0;
   if (sm && hipc_call(sm, 1, service_name, sizeof(service_name), 0, 0, &resp))
      (void)hipc_get_move_handle(&resp, &session);
   probe_log_line("startup.service=%s handle=0x%x result=0x%x transport=0x%x",
                  name, session, resp.result, resp.transport_result);
   return session;
}

static uint32_t startup_open_object(uint32_t session, uint32_t command, const char *name)
{
   ProbeHipcResponse resp = {0};
   uint32_t child = 0;
   if (session && hipc_call(session, command, NULL, 0, 0, 0, &resp))
      (void)hipc_get_move_handle(&resp, &child);
   probe_log_line("startup.object=%s handle=0x%x transport=0x%x result=0x%x",
                  name, child, resp.transport_result, resp.result);
   return child;
}

static bool startup_shared_memory_probe(const char *name, uint32_t handle, uint64_t addr,
                                        uint64_t size, bool clock)
{
   uint64_t info[5] = {0};
   Cpu cpu = {0};
   cpu.x[0] = (uint64_t)(uintptr_t)info;
   cpu.x[2] = addr;
   rt_svc(&cpu, 0x06, 0);
   if (!handle || cpu.x[0] || info[2] || addr < info[0] || addr - info[0] >= info[1] ||
       size > info[1] - (addr - info[0])) {
      probe_log_line("startup.check=%s status=failed stage=preflight handle=0x%x", name, handle);
      return false;
   }

   probe_log_line("startup.shmem=%s stage=map_started handle=0x%x", name, handle);
   cpu.x[0] = handle;
   cpu.x[1] = addr;
   cpu.x[2] = size;
   cpu.x[3] = 3;
   rt_svc(&cpu, 0x13, 0);
   const uint64_t map_rc = cpu.x[0];
   if (map_rc) {
      probe_log_line("startup.check=%s status=failed stage=map result=0x%llx", name,
                     (unsigned long long)map_rc);
      return false;
   }

   const bool region_ok = query_region(name, addr, addr, size, 6, 3);
   const uint8_t *data = (const uint8_t *)(uintptr_t)addr;
   bool content_ok = region_ok && plat_guest_range_committed(addr, size);
   if (content_ok && clock) {
      uint64_t wall_offset = 0;
      memcpy(&wall_offset, data + 0x40, sizeof(wall_offset));
      content_ok = wall_offset != 0 && !memcmp(data + 0x10, data + 0x50, 16);
   } else if (content_ok) {
      for (size_t i = 0; i < size; ++i)
         content_ok &= data[i] == 0;
   }

   cpu.x[0] = handle;
   cpu.x[1] = addr;
   cpu.x[2] = size;
   rt_svc(&cpu, 0x14, 0);
   const uint64_t unmap_rc = cpu.x[0];
   cpu.x[0] = (uint64_t)(uintptr_t)info;
   cpu.x[2] = addr;
   rt_svc(&cpu, 0x06, 0);
   KObject *object = handle_get(handle);
   const bool unmapped = !unmap_rc && !cpu.x[0] && info[2] == 0 &&
                         object && object->type == KOBJ_SHMEM && !((KSharedMem *)object)->guest_addr;
   const bool ok = region_ok && content_ok && unmapped;
   probe_log_line("startup.check=%s status=%s region=%s content=%s unmapped=%s unmap_rc=0x%llx",
                  name, ok ? "ok" : "failed", region_ok ? "ok" : "failed",
                  content_ok ? "ok" : "failed", unmapped ? "yes" : "no",
                  (unsigned long long)unmap_rc);
   return ok;
}
#endif

void smm2_startup_services_probe(void)
{
#ifdef SMM2_RUNTIME_LINKED
   static bool checked;
   if (checked || !kernel_valid)
      return;
   checked = true;
   uint32_t sm = ipc_connect_named_port("sm:");
   ProbeHipcResponse resp = {0};
   if (!sm || !hipc_call(sm, 0, NULL, 0, 0, 0, &resp) || resp.result)
      sm = 0;
   const uint32_t time_service = startup_get_service(sm, "time:u");
   const uint32_t settings = startup_get_service(sm, "set");
   const uint32_t hid = startup_get_service(sm, "hid");
   const uint32_t applet = startup_get_service(sm, "appletOE");
   const uint32_t account = startup_get_service(sm, "acc:u0");
   const uint32_t proxy = startup_open_object(applet, 0, "IApplicationProxy");
   const uint32_t common = startup_open_object(proxy, 0, "ICommonStateGetter");
   const uint32_t resource = startup_open_object(hid, 0, "IAppletResource");
   const struct {
      const char *name;
      uint32_t session;
      int open_cmd;
      uint32_t query_cmd;
      unsigned size;
      uint64_t expected;
   } checks[] = {
      {"system_clock", time_service, 0, 0, 8, 0},
      {"timezone_utc", time_service, 3, 0, 4, 0x00435455},
      {"language_code", settings, -1, 0, 8, 0},  /* (any valid code: startup_language_valid) */
      {"language_count", settings, -1, 6, 4, 18},
      {"region", settings, -1, 4, 4, 1},
      {"npad_styles", hid, -1, 101, 4, 0x1f},
      {"vibration_device_type", hid, -1, 200, 4, 1},
      {"operation_mode", common, -1, 5, 1, 1},
      {"performance_mode", common, -1, 6, 4, 1},
      {"focus_state", common, -1, 9, 1, 1},
      {"local_user_count", account, -1, 0, 4, 1},
   };
   unsigned passed = 0;
   const unsigned query_count = sizeof(checks) / sizeof(checks[0]);
   const char *pctl_services[] = {"pctl", "pctl:s", "pctl:a", "pctl:r"};
   const unsigned pctl_count = sizeof(pctl_services) / sizeof(pctl_services[0]);
   const unsigned count = query_count + 3 + pctl_count;
   for (unsigned i = 0; i < query_count; ++i) {
      uint32_t session = checks[i].session;
      memset(&resp, 0, sizeof(resp));
      const char *stage = "get_service";
      if (session && checks[i].open_cmd >= 0) {
         stage = "open_object";
         if (!hipc_call(session, (uint32_t)checks[i].open_cmd, NULL, 0, 0, 0, &resp) ||
             !hipc_get_move_handle(&resp, &session))
            session = 0;
      }
      uint64_t value = 0;
      bool ok = false;
      if (session) {
         stage = "query";
         if (hipc_call(session, checks[i].query_cmd, NULL, 0, 0, 0, &resp) &&
             !resp.result && resp.data_size >= checks[i].size) {
            memcpy(&value, resp.data, checks[i].size);
            ok = i == 0 ? value >= 946684800ull && value < 4102444800ull
                 : !strcmp(checks[i].name, "language_code") ? startup_language_valid(value)
                          : value == checks[i].expected;
         }
      }
      passed += ok;
      probe_log_line("startup.check=%s status=%s stage=%s transport=0x%x result=0x%x value=0x%llx",
                     checks[i].name, ok ? "ok" : "failed", stage,
                     resp.transport_result, resp.result, (unsigned long long)value);
   }
   memset(&resp, 0, sizeof(resp));
   KObject *shared = NULL;
   if (resource && hipc_call(resource, 0, NULL, 0, 0, 0, &resp) &&
       !resp.result && resp.ncopy == 1)
      shared = handle_get(resp.first_copy);
   const uint64_t shared_size = shared && shared->type == KOBJ_SHMEM ? ((KSharedMem *)shared)->size : 0;
   const bool shared_ok = shared_size == 0x40000;
   passed += shared_ok;
   probe_log_line("startup.check=hid_shared_memory status=%s handle=0x%x bytes=%llu transport=0x%x result=0x%x",
                  shared_ok ? "ok" : "failed", resp.first_copy, (unsigned long long)shared_size,
                  resp.transport_result, resp.result);
   passed += startup_shared_memory_probe("hid_map_cycle", shared_ok ? resp.first_copy : 0,
                                          ALIAS_BASE, 0x40000, false);
   uint32_t clock_handle = 0;
   if (time_service && hipc_call(time_service, 20, NULL, 0, 0, 0, &resp) &&
       !resp.result && resp.ncopy == 1) {
      KObject *clock = handle_get(resp.first_copy);
      if (clock && clock->type == KOBJ_SHMEM && ((KSharedMem *)clock)->size == 0x1000)
         clock_handle = resp.first_copy;
   }
   passed += startup_shared_memory_probe("time_map_cycle", clock_handle,
                                          ALIAS_BASE + 0x40000, 0x1000, true);
   for (unsigned i = 0; i < pctl_count; ++i) {
      const uint32_t root = startup_get_service(sm, pctl_services[i]);
      const uint32_t child = startup_open_object(root, 1, "IParentalControlService");
      KObject *object = handle_get(child);
      const bool ok = object && object->type == KOBJ_SESSION &&
                      !strcmp(((KSession *)object)->svc->name, "IParentalControlService");
      passed += ok;
      probe_log_line("startup.check=pctl_service service=%s status=%s handle=0x%x",
                     pctl_services[i], ok ? "ok" : "failed", child);
   }
   snprintf(startup_services_status, sizeof(startup_services_status),
            "Startup services: %u/%u checks passed", passed, count);
   startup_services_valid = passed == count;
   probe_log_line("startup.services=%s passed=%u total=%u hipc_fs=%s guest=stopped",
                  passed == count ? "ok" : "failed", passed, count, hipc_valid ? "ok" : "failed");
#else
   snprintf(startup_services_status, sizeof(startup_services_status), "Startup services are not linked");
#endif
}

const char *smm2_startup_services_probe_line(void) { return startup_services_status; }

static const char *boot_status = "Boot checkpoint not run";

#ifdef SMM2_RUNTIME_LINKED
static KThread *boot_thread;
static atomic_bool boot_nnmain_entered;
static atomic_bool boot_nnmain_returned;
static bool boot_sdk_initialized;
static atomic_uint boot_trace_count;
static bool boot_trace_calls;
static uint64_t boot_nnmain_address;
static GuestFn boot_nnmain_original;

#define BOOT_TRACE_LIMIT 100000u
#define BOOT_TRACE_SVC_LIMIT 20000u /* past it the SVC lines (most of the volume, each one flushed) are dropped */
static void boot_trace_to_log(const char *line)
{
   if (!boot_trace_calls && (!strncmp(line, "boot.svc ", 9) ||
                            !strncmp(line, "boot.ipc enter ", 15) ||
                            (!strncmp(line, "boot.ipc return ", 16) && strstr(line, " result=0x0"))))
      return;
   static atomic_uint svc_dropped;
   if (atomic_load(&boot_trace_count) >= BOOT_TRACE_SVC_LIMIT && !strncmp(line, "boot.svc ", 9)) {
      if (atomic_fetch_add(&svc_dropped, 1) == 0)
         probe_log_line("boot.trace_svc_off after=%u (IPC, threads, NVN and faults still logged)", BOOT_TRACE_SVC_LIMIT);
      return;
   }
   const unsigned count = atomic_fetch_add(&boot_trace_count, 1);
   if (count < BOOT_TRACE_LIMIT)
      probe_log_line("%s", line);
   else if (count == BOOT_TRACE_LIMIT)
      probe_log_line("boot.trace_limit=%u", BOOT_TRACE_LIMIT);
}

/* A fatal signal in the guest otherwise closes the title with nothing in the log: write the signal, the faulting
 * address, the native registers and the frame-pointer chain (eboot addresses: subtract the 0x400000 base and look
 * them up in build/ps5/link/llvm-pie.elf), then let the default action end the process. */
static void boot_fatal_signal(int sig, siginfo_t *info, void *ctx)
{
   const ucontext_t *uc = ctx;
   const mcontext_t *m = &uc->uc_mcontext;
   if (probe_log) {
      fprintf(probe_log, "boot.fatal signal=%d code=%d addr=0x%llx rip=0x%llx rsp=0x%llx rbp=0x%llx\n", sig,
              info ? info->si_code : 0, info ? (unsigned long long)(uintptr_t)info->si_addr : 0ull,
              (unsigned long long)m->mc_rip, (unsigned long long)m->mc_rsp, (unsigned long long)m->mc_rbp);
      fprintf(probe_log, "boot.fatal regs rax=0x%llx rbx=0x%llx rcx=0x%llx rdx=0x%llx rsi=0x%llx rdi=0x%llx\n",
              (unsigned long long)m->mc_rax, (unsigned long long)m->mc_rbx, (unsigned long long)m->mc_rcx,
              (unsigned long long)m->mc_rdx, (unsigned long long)m->mc_rsi, (unsigned long long)m->mc_rdi);
      fflush(probe_log);
      /* frame chain: a bad rbp faults again and ends the process, after the lines above are on disk */
      uint64_t fp = (uint64_t)m->mc_rbp;
      for (int i = 0; i < 24 && fp && !(fp & 7); i++) {
         const uint64_t *frame = (const uint64_t *)(uintptr_t)fp;
         fprintf(probe_log, "boot.fatal frame=%d ret=0x%llx\n", i, (unsigned long long)frame[1]);
         fflush(probe_log);
         if (frame[0] <= fp) break;
         fp = frame[0];
      }
   }
   signal(sig, SIG_DFL);
   raise(sig);
}

static void boot_install_fatal_handlers(void)
{
   static const int sigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP};
   struct sigaction sa;
   memset(&sa, 0, sizeof sa);
   sa.sa_sigaction = boot_fatal_signal;
   sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
   sigemptyset(&sa.sa_mask);
   for (size_t i = 0; i < sizeof sigs / sizeof *sigs; i++)
      sigaction(sigs[i], &sa, NULL);
}

static void boot_module_init(Cpu *cpu, const Module *module, const char *name)
{
   probe_log_line("boot.%s_init=started dt_init=0x%llx init_array_entries=%llu", name,
                  (unsigned long long)module->init,
                  (unsigned long long)(module->init_array_sz / sizeof(uint64_t)));
   /* The runtime's DT_INIT registers TLS and calls its own init array. */
   if (module->init) {
      guest_call(cpu, module->init);
   } else {
      const uint64_t *array = (const uint64_t *)(uintptr_t)module->init_array;
      for (size_t i = 0; i < module->init_array_sz / sizeof(*array); ++i) {
         if (array[i]) {
            probe_log_line("boot.%s_init_array index=%zu entry=0x%llx", name, i,
                           (unsigned long long)array[i]);
            guest_call(cpu, array[i]);
         }
      }
   }
   probe_log_line("boot.%s_init=ok", name);
}

static void boot_sdk_init(Cpu *cpu)
{
   boot_module_init(cpu, &g_modules[1], "sdk");
   boot_sdk_initialized = true;
}

static void boot_main_init(Cpu *cpu)
{
   if (boot_sdk_initialized) {
      probe_log_line("boot.checkpoint=before_main_constructors sdk_init=ok return_pc=0x%llx",
                     (unsigned long long)cpu->x[30]);
      boot_module_init(cpu, &g_modules[0], "main");
      probe_log_line("boot.checkpoint=after_main_constructors return_pc=0x%llx",
                     (unsigned long long)cpu->x[30]);
   } else {
      probe_log_line("boot.status=failed stage=main_callback_before_sdk_init");
      rt_svc(cpu, 0x0a, cpu->pc);
   }
}

bool smm2_boot_unbounded; /* the game itself (main.cpp): no time budget */

static void boot_nnmain(Cpu *cpu)
{
   probe_log_line("boot.nnmain=entered entry=0x%llx lr=0x%llx budget_ms=%s",
                  (unsigned long long)boot_nnmain_address, (unsigned long long)cpu->x[30],
                  smm2_boot_unbounded ? "none" : "120000");
   atomic_store(&boot_nnmain_entered, true);
   if (!smm2_boot_unbounded) /* the checkpoint: 120 s, room for the first loading screens */
      kernel_set_boot_probe_deadline(plat_now_ns() + 120000000000ull);
   /* Match guest_call's return sentinel while calling the original compiled entry. */
   const uint64_t lr = cpu->x[30];
   cpu->x[30] = 0;
   boot_nnmain_original(cpu);
   cpu->x[30] = lr;
   probe_log_line("boot.nnmain=returned");
   atomic_store(&boot_nnmain_returned, true);
   rt_svc(cpu, 0x0a, cpu->pc);
}
#endif

void smm2_prepare_startup(void)
{
#ifdef SMM2_RUNTIME_LINKED
   extern void ui_prepare_ps5_startup(void);
   rt_set_boot_trace_sink(boot_trace_to_log);
   ui_prepare_ps5_startup();
   rt_set_boot_trace_sink(NULL);
#endif
}

void smm2_boot_checkpoint_probe(void)
{
#ifdef SMM2_RUNTIME_LINKED
   if (boot_thread)
      return;
   if (!smm2_load_modules_probe() || !smm2_startup_preflight() ||
       !smm2_kernel_preflight() || !smm2_hipc_fs_probe()) {
      boot_status = "Boot blocked by runtime preflight";
      return;
   }
   smm2_startup_services_probe();
   if (!startup_services_valid || !probe_log) {
      boot_status = "Boot requires passing service checks and a writable log";
      return;
   }
   const uint64_t entry = loader_find_symbol("_ZN2nn4init5StartEmmPFvvES2_");
   boot_nnmain_address = loader_find_symbol("nnMain");
   boot_nnmain_original = dispatch_lookup(boot_nnmain_address);
   if (!boot_nnmain_original) {
      boot_status = "nnMain entry unavailable";
      probe_log_line("boot.status=failed stage=resolve_nnmain address=0x%llx",
                     (unsigned long long)boot_nnmain_address);
      return;
   }
   const uint64_t stack_size = 0x100000;
   const uint64_t stack_base = STACK_BASE + STACK_SIZE - stack_size;
   plat_commit(stack_base, stack_size);
   if (!entry || !dispatch_lookup(entry) || !plat_guest_range_committed(stack_base, stack_size)) {
      boot_status = "Boot entry or stack unavailable";
      probe_log_line("boot.status=failed stage=entry_or_stack");
      return;
   }
   const uint64_t sdk = hle_register("<probe_sdk_init>", boot_sdk_init);
   const uint64_t main = hle_register("<probe_main_init>", boot_main_init);
   hle_override(boot_nnmain_address, boot_nnmain, "<probe_nnmain>");
   boot_thread = kernel_create_main_thread(entry, stack_size, 44);
   probe_log_line("boot.status=starting entry=0x%llx handle=0x%x target=nnMain",
                  (unsigned long long)entry, boot_thread->handle);
   const char *trace_calls = getenv("SMM2_TRACE_BOOT_CALLS");
   boot_trace_calls = trace_calls && !strcmp(trace_calls, "1");
   probe_log_line("boot.trace_calls=%s", boot_trace_calls ? "verbose" : "errors_only");
   rt_set_boot_trace_sink(boot_trace_to_log);
   boot_install_fatal_handlers();
   kernel_run_main(boot_thread, boot_thread->handle, 0, sdk, main);
   if (!boot_thread->started) {
      rt_set_boot_trace_sink(NULL);
      probe_log_line("boot.status=failed stage=host_thread_start");
      boot_status = "Guest thread could not start";
   } else {
      boot_status = "Guest initialization running";
   }
#endif
}

const char *smm2_boot_checkpoint_probe_line(void)
{
#ifdef SMM2_RUNTIME_LINKED
   if (boot_thread && boot_thread->started) {
      pthread_mutex_lock(&g_klock);
      const bool finished = boot_thread->finished;
      pthread_mutex_unlock(&g_klock);
      if (finished && !strcmp(boot_status, "Guest initialization running")) {
         const bool entered = atomic_load(&boot_nnmain_entered);
         const bool returned = atomic_load(&boot_nnmain_returned);
         const bool expired = kernel_boot_probe_expired();
         const bool completed = entered && (returned || expired);
         rt_set_boot_trace_sink(NULL);
         probe_log_line("boot.status=%s target=nnMain entered=%s stop=%s",
                        completed ? "ok" : "exited_early", entered ? "yes" : "no",
                        returned ? "returned" : expired ? "time_budget" : "thread_exited");
         boot_status = completed ? "nnMain probe completed" : "Guest exited before probe completion";
      }
   }
#endif
   return boot_status;
}

bool smm2_game_probe(void)
{
   if (probe_checked)
      return game_tables != NULL;
   probe_checked = true;
   probe_log_line("session.start title=SMMP20001 content=UP9000-SMMP20001_00-SMM00001 execution=disabled");

#ifdef SMM2_RUNTIME_LINKED
   g_romfs_dir = "/app0/extracted/romfs";
   /* The data root: runtime/hle/pl.c reads fonts/*.bfttf and services/fs.c sysdata/<id>/ under it (extracted from
    * the user's own firmware by games/smm2/sysdata.py, uploaded by upload-smm2-sysroot.py). The title refuses chdir
    * (EPERM, logs 28-29), so the runtime is given the folder (g_data_dir) and builds absolute paths. */
   {
      static const char *const roots[] = {"/app0", "/data/homebrew/SMMP20001"};  /* (the first with the fonts) */
      g_data_dir = roots[0];
      for (size_t i = 0; i < sizeof roots / sizeof *roots; i++) {
         char probe[256];
         snprintf(probe, sizeof probe, "%s/fonts/nintendo_udsg-r_std_003.bfttf", roots[i]);
         if (!access(probe, R_OK)) { g_data_dir = roots[i]; break; }
      }
      char a[256], b[256], m[256];
      probe_log_line("data.root=%s std_font=%s ext_font=%s mii_data=%s", g_data_dir,
                     access(rt_data_file(a, sizeof a, "fonts/nintendo_udsg-r_std_003.bfttf"), R_OK) ? "missing" : "ok",
                     access(rt_data_file(b, sizeof b, "fonts/nintendo_ext_003.bfttf"), R_OK) ? "missing" : "ok",
                     access(rt_data_file(m, sizeof m, "sysdata/0100000000000802"), R_OK) ? "missing" : "ok");
   }
   char why[256] = {0};
   if (!gamelib_load(NULL, why, sizeof why)) {
      snprintf(status_line, sizeof(status_line), "SMM2 runtime rejected game tables");
      probe_log_line("game.abi=failed reason=runtime_rejected_tables detail=%s", why);
      say("SMM2 game library load failed: %s", why);
      return false;
   }
   const GameLibTables *tables = gamelib_tables();
#else
   const GameLibTables *tables = recomp_game_tables();
#endif
   if (!tables) {
      snprintf(status_line, sizeof(status_line), "No SMM2 game tables");
      probe_log_line("game.abi=failed reason=no_tables");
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
   probe_log_line("game.abi=%s id=%s main_functions=%llu sdk_functions=%llu tick_svc=%s",
                  valid ? "ok" : "failed", tables->id ? tables->id : "missing",
                  (unsigned long long)main_count, (unsigned long long)sdk_count,
                  tick_svc_ok ? "ok" : "failed");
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

#ifndef SMM2_RUNTIME_LINKED
/* Matches games/smm2/mods/server.c: preserve LR while calling the original guest function. */
void guest_call_orig(Cpu *c, uint64_t addr)
{
   GuestFn fn = require_game_fn(addr, "guest_call_orig");
   const uint64_t lr = c->x[30];
   fn(c);
   c->x[30] = lr;
}
#endif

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
