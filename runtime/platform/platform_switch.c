/*
 * platform.h on Nintendo Switch 2 (Horizon, kaiHEN + libounce).
 *
 * What changes, and why -- all of it measured on a retail console (STATE.md 5c):
 *
 * - Guest memory. There is no mmap, no lazy commit and no user-mode fault handler (port kit TRAPS 1
 *   and 9). plat_reserve is therefore one big allocation, zeroed up front, and everything that wants
 *   sparse or demand-backed pages is off: plat_protect reports failure, which is what makes
 *   gfx/guestwatch.c turn its texture write tracking off and hash instead of faulting. Pretending
 *   mprotect works would be worse than useless: the pages would stay writable, no fault would ever
 *   arrive, and textures would go stale silently.
 *
 *   memprobe on this console: heap 9049 MB total / 9006 MB free, memalign(4 KB, 4 GB) OK (base NOT
 *   4 GB-aligned), memalign(8 GB) OK, svcMapMemory into the alias/aslr region fails 0xDC01 and the
 *   block-mapping syscalls (0x51 transfer, 0x77 process-code) terminate the process.
 *
 * - Threads. pthreads come from libnx; stacks are physically backed, so they are the caller's
 *   business (kernel.c passes 16 MiB per guest thread -- watch the thread budget, kaiHEN parks at
 *   most 32 leftovers and then kills the donor game).
 *
 * - Time. svcSleepThread is nanosecond-precise, so plat_sleep_ns needs no timer trick (unlike
 *   Windows, where Sleep() quantises to 1-16 ms).
 */
#include "platform.h"

#include <stdlib.h>
#include <string.h>
#include <malloc.h>

#include <pthread.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <switch.h>

/* libnx's teardown; not declared by libounce's headers (see the port kit's code/port/main.cpp) */
void __libnx_exit(int rc) __attribute__((noreturn));

#define SW2_DIR "/switch/psn-nx2"
#define SW2_LOG SW2_DIR "/session.log"

/*
 * Open the log before anything else runs.
 *
 * Horizon gives a title-takeover process no console and no exception dump (port kit TRAPS 1), so a file is
 * the only channel: this runs as a constructor, before libnx's own initialisation has even finished printing
 * anything, and points both streams at it unbuffered. A run that dies leaves the last line it reached.
 */
__attribute__((constructor)) static void sw2_log_open(void)
{
	mkdir("/switch", 0777);
	mkdir(SW2_DIR, 0777);
	if (!freopen(SW2_LOG, "w", stderr)) {
		return;
	}
	setvbuf(stderr, NULL, _IOLBF, 8192);
	dup2(fileno(stderr), 1);
	setvbuf(stdout, NULL, _IOLBF, 8192);
	fprintf(stderr, "=== Phantasy Star Nova Recomp - Switch 2 (by phak) [psn-nx2-phak] ===\n");
	fprintf(stderr, "[host] build %s %s, applet %d, %d cores, guest fs %s\n",
	        __DATE__, __TIME__, (int)appletGetAppletType(), plat_cpu_count(),
	        getenv("RECOMP_FS") ? getenv("RECOMP_FS") : "(none)");
	/* Where the console goes when this program ends, set here and not only in plat_exit: a run that ends
	 * through the import budget (main.c: exit(0)) or a crash never reaches plat_exit, leaves the loader's
	 * next-load unset, and lands in hbmenu -- the SSH session that launched it never comes back, and the
	 * log on the card cannot be fetched. Setting it before anything can fail makes every exit path hand
	 * back to whatever SW2_NEXT_LOAD names (env.txt: the SSH server for the dev loop, hbmenu for a shipped
	 * build). plat_exit still sets it: the loader clears it, and a second set is harmless. */
	{ const char *next = getenv("SW2_NEXT_LOAD");
	  if (next && *next && envHasNextLoad()) envSetNextLoad(next, next); }
}

static u32 sw2_apm_original;
static int sw2_apm_applied;
static int sw2_apm_started;

static int sw2_read_clocks(u32 *gpu_hz, u32 *mem_hz)
{
	*gpu_hz = 0; *mem_hz = 0;
	if (R_FAILED(clkrstInitialize())) return 0;
	int ok = 1;
	ClkrstSession s;
	if (R_SUCCEEDED(clkrstOpenSession(&s, PcvModuleId_GPU, 3))) {
		ok &= R_SUCCEEDED(clkrstGetClockRate(&s, gpu_hz));
		clkrstCloseSession(&s);
	} else ok = 0;
	if (R_SUCCEEDED(clkrstOpenSession(&s, PcvModuleId_EMC, 3))) {
		ok &= R_SUCCEEDED(clkrstGetClockRate(&s, mem_hz));
		clkrstCloseSession(&s);
	} else ok = 0;
	clkrstExit();
	return ok;
}

static void *sw2_apm_thread(void *arg)
{
	(void)arg;
	if (R_FAILED(apmInitialize())) {
		fprintf(stderr, "[apm] apm unavailable; clocks unchanged\n");
		return NULL;
	}
	ApmPerformanceMode mode = ApmPerformanceMode_Invalid;
	if (R_FAILED(apmGetPerformanceMode(&mode)) || mode != ApmPerformanceMode_Normal) {
		fprintf(stderr, "[apm] not in handheld mode (%d); clocks unchanged\n", (int)mode);
		return NULL;
	}
	u32 gpu0 = 0, mem0 = 0;
	if (!sw2_read_clocks(&gpu0, &mem0)) {
		fprintf(stderr, "[apm] clkrst unavailable; clocks unchanged\n");
		return NULL;
	}
	if (gpu0 >= 460000000u) {
		fprintf(stderr, "[apm] handheld GPU already %.1f MHz (mem %.1f MHz); unchanged\n", gpu0 / 1e6, mem0 / 1e6);
		return NULL;
	}
	u32 orig = 0;
	int has_orig = R_SUCCEEDED(apmGetPerformanceConfiguration(mode, &orig));
	const u32 cfg = 0x92220008u;   /* official handheld GPU 460.8 MHz / mem 1331.2 MHz profile */
	if (R_FAILED(apmSetPerformanceConfiguration(mode, cfg))) {
		fprintf(stderr, "[apm] configuration %#x unavailable\n", cfg);
		return NULL;
	}
	if (has_orig) {
		sw2_apm_original = orig;
		__atomic_store_n(&sw2_apm_applied, 1, __ATOMIC_RELEASE);
	}
	u32 gpu1 = 0, mem1 = 0;
	int mem_ok = 1;
	for (int i = 0; i < 10; i++) {
		svcSleepThread(150000000LL);
		if (!sw2_read_clocks(&gpu1, &mem1)) { mem_ok = 0; break; }
		u32 d = mem1 > mem0 ? mem1 - mem0 : mem0 - mem1;
		if (d > 20000000u) { mem_ok = 0; break; }
	}
	if (!mem_ok) {
		if (has_orig) apmSetPerformanceConfiguration(mode, orig);
		__atomic_store_n(&sw2_apm_applied, 0, __ATOMIC_RELEASE);
		fprintf(stderr, "[apm] %#x moved memory clock (%.1f -> %.1f MHz); reverted\n", cfg, mem0 / 1e6, mem1 / 1e6);
		return NULL;
	}
	fprintf(stderr, "[apm] handheld GPU %.1f -> %.1f MHz, mem %.1f -> %.1f MHz (cfg %#x, was %#x)\n",
	        gpu0 / 1e6, gpu1 / 1e6, mem0 / 1e6, mem1 / 1e6, cfg, orig);
	return NULL;
}

static void sw2_apm_restore(void)
{
	if (__atomic_exchange_n(&sw2_apm_applied, 0, __ATOMIC_ACQ_REL)) {
		apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, sw2_apm_original);
		apmExit();
	}
}

void plat_exit(int rc)
{
	extern void kernel_shutdown(void);
	kernel_shutdown();
	sw2_apm_restore();
	/* Where the console goes next. A NRO cannot just return: the loader keeps the process alive and the
	 * GPU/window state has to be handed over properly. SW2_NEXT_LOAD (env.txt) names the program; the dev
	 * loop points it at the SSH server, so the session that launched us can fetch this log. */
	const char *next = getenv("SW2_NEXT_LOAD");
	fprintf(stderr, "[host] exiting (%d), next load: %s\n", rc, next && *next ? next : "(none)");
	fflush(stderr);
	fflush(stdout);
	if (next && *next && envHasNextLoad()) {
		envSetNextLoad(next, next);
	}
	__libnx_exit(rc);
}

/* --- memory --------------------------------------------------------------- */

void *plat_reserve(size_t bytes)
{
	/* One block, page-aligned. The base is not guaranteed to be 4 GB-aligned and on this console it
	 * is not, which is fine: the guest address space is base-relative (rt.h's G(a) = recomp_mem + a).
	 *
	 * The zeroing is not optional: the contract is "zeroed, read-write", the Vita's OS hands a title
	 * zeroed memory, and a guest that reads uninitialised words must see zeros rather than whatever
	 * the previous owner of these pages left. It costs a fraction of a second and 4 GB of resident
	 * pages; the alternative (touching pages on demand) needs a fault handler Horizon does not have. */
	void *p = memalign(0x1000, bytes);
	if (!p) {
		return 0;
	}
	memset(p, 0, bytes);
	return p;
}

void plat_thread_name(char *buf, size_t n)
{
	/* kernel.c names each host thread after its guest thread (switch_compat.c keeps the name); this
	 * reads it back so a breadcrumb or a stall dump can say which thread it is. */
	if (n) {
		pthread_getname_np(pthread_self(), buf, n);
	}
}

int plat_protect(void *p, size_t bytes, int writable)
{
	(void)p;
	(void)bytes;
	(void)writable;
	/* Deliberately a failure, not a no-op success: see the header comment. This is what switches the
	 * texture write/read watches off (gfx/guestwatch.c) instead of leaving them silently broken. */
	return -1;
}

size_t plat_page_size(void)
{
	return 0x1000;   /* Horizon's page is 4 KB */
}

/* --- faults --------------------------------------------------------------- */

void plat_add_fault_hook(PlatFaultHook hook)
{
	/* No user-mode exception reporting exists for a title-takeover process: the handler is
	 * unreachable, not broken (port kit TRAPS 1). The write/read watches that would install hooks are
	 * off already, because plat_protect fails. */
	(void)hook;
}

void plat_set_crash_handler(PlatCrashFn fn)
{
	(void)fn;
}

void plat_backtrace(FILE *f)
{
	(void)f;   /* there is nothing to walk: no unwind tables, no debugger, no core */
}

/* --- time and processors -------------------------------------------------- */

int plat_cpu_count(void)
{
	/* What this process may actually run on. kaiHEN hands a title-takeover process a 6-core mask
	 * (0x3f), which is what the worker pools size themselves from. */
	u64 mask = 0;
	if (R_FAILED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) || !mask) {
		return 6;
	}
	int n = 0;
	for (u64 m = mask; m; m >>= 1) {
		n += (int)(m & 1);
	}
	return n ? n : 6;
}

double plat_cpu_seconds(void)
{
	/* The runtime prints this in its metrics; Horizon exposes per-thread CPU time and no process
	 * total, and a wrong-but-plausible number is worse than an honest zero. */
	return 0.0;
}

uint64_t plat_now_us(void)
{
	/* The monotonic tick, scaled without dividing by a frequency that changes between firmwares. */
	return (uint64_t)armTicksToNs(armGetSystemTick()) / 1000ull;
}

void plat_random(void *buf, size_t n)
{
	randomGet(buf, n);
}

void plat_sleep_ns(uint64_t ns)
{
	svcSleepThread((s64)ns);
}

void plat_gpu_cache_private(void)
{
	/* Boost handheld GPU clock to 460.8 MHz via apm (same safe profile as Lost Odyssey Switch 2). */
	if (!__atomic_exchange_n(&sw2_apm_started, 1, __ATOMIC_ACQ_REL)) {
		pthread_t t;
		if (!pthread_create(&t, NULL, sw2_apm_thread, NULL)) pthread_detach(t);
	}
}
