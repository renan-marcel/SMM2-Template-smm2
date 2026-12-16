#include <errno.h>
/*
 * The runtime's Vulkan renderer (nvn/vulkan/device.c) in the SMM2 title: what it asks of the desktop host.
 *
 * The overlay is runtime/ui/ps5_presenter.mm (the settings preview: menu_render / menu_redraw / menu_handle_event /
 * menu_input_captured). The PC's settings window (ui/menu), the touchpad pointer, the settings file and the test-run
 * hooks are not linked: these answer for them with "nothing to do".
 */
#include <stdbool.h>
#include <stdint.h>

typedef union SDL_Event SDL_Event;
typedef struct SDL_Window SDL_Window;


/* ui/menu: the window requests and the test opening (the overlay itself: runtime/ui/ps5_presenter.mm) */
void menu_apply_window_requests(void *sdl_window) { (void)sdl_window; }
void menu_test_open(void) {}

/* hle/input.c (linked: the PS5 pads through SDL's ps5 gamepad driver) asks the overlay menu and the touchpad: the
 * confirm button is not swapped, the name entry is cancelled, no touchpad pointer (whether the overlay holds the
 * input: ps5_presenter.mm's menu_input_captured) */
bool menu_ab_swapped(void) { return false; }
int menu_keyboard_run(const char *initial, int max_len, char *out, int cap) {
    (void)initial, (void)max_len, (void)out, (void)cap;
    return 0;
}
bool touchpad_handle_event(const SDL_Event *e) { (void)e; return false; }
void touchpad_state(uint64_t *buttons, int32_t *lx, int32_t *ly) { *buttons = 0, *lx = 0, *ly = 0; }

/* runtime/main.c, ui: one boot, no icon (settings.c is linked: ps5/CMakeLists.txt) */
int rt_reboot_requested(void) { return 0; }
void reboot_test_frame(uint64_t frame) { (void)frame; }
void rt_window_icon(SDL_Window *w) { (void)w; }


/* libc++'s std::filesystem (operations.cpp, pulled by the renderer) asks pathconf for path limits; no module a
 * title loads exports it. Fixed limits, hidden so the title does not export it either. */
#include <unistd.h>
__asm__(".hidden pathconf");
long pathconf(const char *path, int name) {
    (void)path;
    return name == _PC_NAME_MAX ? 255 : 1024;
}

/* ---- diagnostics: SDL's messages (the pads, the video driver) and the frame rate in the title's log ---- */
#include <pthread.h>
#include <time.h>

void rt_log(const char *fmt, ...);
void rt_boot_trace(const char *fmt, ...);
uint64_t renderer_present_count(void);
typedef void (*Smm2SdlLogOutput)(void *userdata, int category, int priority, const char *message);
void SDL_SetLogOutputFunction(Smm2SdlLogOutput callback, void *userdata);

static void sdl_log_to_runtime(void *userdata, int category, int priority, const char *message) {
    (void)userdata;
    rt_log("[sdl] (%d/%d) %s\n", category, priority, message ? message : "");
}

extern unsigned long long Smm2PS5_pad_reads;  /* platform/ps5/gamepad.c (libSDL3.a) */

static double cpu_seconds(void) {
    struct timespec c;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c);
    return (double)c.tv_sec + (double)c.tv_nsec / 1e9;
}

static void *perf_heartbeat(void *arg) {
    (void)arg;
    struct timespec t0, now;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    uint64_t last = 0;
    unsigned long long last_reads = 0;
    double last_cpu = cpu_seconds();
    for (int s = 5;; s += 5) {
        struct timespec d = {5, 0};
        nanosleep(&d, NULL);
        clock_gettime(CLOCK_MONOTONIC, &now);
        uint64_t f = renderer_present_count();
        double cpu = cpu_seconds();
        unsigned long long reads = Smm2PS5_pad_reads;
        /* cores busy: process CPU time over wall time; pad reads per second: how often SDL pumps the pads */
        rt_boot_trace("boot.perf t=%ds frames=%llu fps=%.1f cores_busy=%.2f pad_reads_s=%.0f", (int)(now.tv_sec - t0.tv_sec),
                      (unsigned long long)f, (double)(f - last) / 5.0, (cpu - last_cpu) / 5.0, (double)(reads - last_reads) / 5.0);
        last = f, last_cpu = cpu, last_reads = reads;
        (void)s;
    }
    return NULL;
}

/* The CPUs the title may run on. The process measured exactly one busy core (boot.perf cores_busy=1.00 over every
 * interval, log 41): a title's threads may start confined to a small CPU set. Logged, then widened to the root set
 * (every CPU the system gives the process) for every thread of the process. */
#include <sys/param.h>
#include <sys/cpuset.h>
static int cpu_count(const cpuset_t *m) {
    int n = 0;
    for (int i = 0; i < CPU_SETSIZE; i++) n += CPU_ISSET(i, m) ? 1 : 0;
    return n;
}
static unsigned long long cpu_bits(const cpuset_t *m) {
    unsigned long long b = 0;
    for (int i = 0; i < 64 && i < CPU_SETSIZE; i++) if (CPU_ISSET(i, m)) b |= 1ull << i;
    return b;
}
static void widen_cpus(void) {
    cpuset_t cur, root, thr;
    CPU_ZERO(&cur);
    CPU_ZERO(&root);
    CPU_ZERO(&thr);
    int rc = cpuset_getaffinity(CPU_LEVEL_WHICH, CPU_WHICH_PID, -1, sizeof cur, &cur);
    int rr = cpuset_getaffinity(CPU_LEVEL_ROOT, CPU_WHICH_PID, -1, sizeof root, &root);
    int rt = cpuset_getaffinity(CPU_LEVEL_WHICH, CPU_WHICH_TID, -1, sizeof thr, &thr);
    rt_boot_trace("boot.cpus process=%#llx (%d, rc %d) root=%#llx (%d, rc %d) this_thread=%#llx (rc %d)", cpu_bits(&cur),
                  cpu_count(&cur), rc, cpu_bits(&root), cpu_count(&root), rr, cpu_bits(&thr), rt);
    if (rr != 0 || cpu_count(&root) <= cpu_count(&cur)) return;
    int rs = cpuset_setaffinity(CPU_LEVEL_WHICH, CPU_WHICH_PID, -1, sizeof root, &root);
    CPU_ZERO(&cur);
    cpuset_getaffinity(CPU_LEVEL_WHICH, CPU_WHICH_PID, -1, sizeof cur, &cur);
    rt_boot_trace("boot.cpus widened rc=%d errno=%d process=%#llx (%d)", rs, rs ? errno : 0, cpu_bits(&cur), cpu_count(&cur));
}

void smm2_host_diagnostics_start(void) {
    widen_cpus();
    SDL_SetLogOutputFunction(sdl_log_to_runtime, NULL);
    pthread_t t;
    if (pthread_create(&t, NULL, perf_heartbeat, NULL) == 0) pthread_detach(t);
}
