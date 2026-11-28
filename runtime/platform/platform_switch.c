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
	FILE *f = fopen(SW2_LOG, "w");
	if (!f) {
		return;
	}
	setvbuf(f, NULL, _IONBF, 0);
	dup2(fileno(f), 1);
	dup2(fileno(f), 2);
	fprintf(stderr, "=== Phantasy Star Nova -- Switch 2 (kaiHEN, libounce, OunceVK) ===\n");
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

void plat_exit(int rc)
{
	/* Where the console goes next. A NRO cannot just return: the loader keeps the process alive and the
	 * GPU/window state has to be handed over properly. SW2_NEXT_LOAD (env.txt) names the program; the dev
	 * loop points it at the SSH server, so the session that launched us can fetch this log. */
	const char *next = getenv("SW2_NEXT_LOAD");
	fprintf(stderr, "[host] exiting (%d), next load: %s\n", rc, next && *next ? next : "(none)");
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
	/* NVIDIA's per-exe-name shader cache is a Windows driver detail; OunceVK's cache lives where the
	 * app puts it (gfx_gpu.c's own path). */
}
