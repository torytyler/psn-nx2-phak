/*
 * What newlib and libnx do not provide, for the Switch 2 build (the functions the shim headers beside
 * this file declare). Nothing here is game-specific.
 */
#include <errno.h>
#include <signal.h>
#include <sys/types.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <switch.h>

#include <dlfcn.h>
#include <execinfo.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/utsname.h>

/* --- setjmp/longjmp, BSD names -------------------------------------------------- */

int _setjmp(jmp_buf env)
{
	return setjmp(env);
}

void _longjmp(jmp_buf env, int val)
{
	longjmp(env, val);
}

/* --- thread names (newlib has none) -------------------------------------------- */

static __thread char sw2_thread_name[64];

int pthread_setname_np(pthread_t thread, const char *name)
{
	(void)thread;   /* libnx has no way to name another thread either; only the caller's own matters */
	snprintf(sw2_thread_name, sizeof sw2_thread_name, "%s", name ? name : "");
	return 0;
}

int pthread_getname_np(pthread_t thread, char *name, size_t len)
{
	(void)thread;
	if (!name || !len) {
		return EINVAL;
	}
	snprintf(name, len, "%s", sw2_thread_name);
	return 0;
}

/* --- timegm (newlib has none) --------------------------------------------------- */

/* days since 1970-01-01 for a civil date, by Howard Hinnant's algorithm: exact for every year it is
 * given, with no loops and no leap-second table. */
static long long days_from_civil(long long y, unsigned m, unsigned d)
{
	y -= m <= 2;
	const long long era = (y >= 0 ? y : y - 399) / 400;
	const unsigned yoe = (unsigned)(y - era * 400);              /* [0, 399] */
	const unsigned doy = (153u * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;   /* [0, 365] */
	const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;  /* [0, 146096] */
	return era * 146097 + (long long)doe - 719468;
}

time_t timegm(struct tm *tm)
{
	if (!tm) {
		return (time_t)-1;
	}
	long long year = (long long)tm->tm_year + 1900;
	long long mon = tm->tm_mon;                 /* 0..11, allowed to be out of range as mktime allows */
	year += mon / 12;
	mon %= 12;
	if (mon < 0) {
		mon += 12;
		year -= 1;
	}
	const long long days = days_from_civil(year, (unsigned)mon + 1, 1) + (tm->tm_mday - 1);
	const long long secs = days * 86400ll + tm->tm_hour * 3600ll + tm->tm_min * 60ll + tm->tm_sec;
	return (time_t)secs;
}

/* --- uname ---------------------------------------------------------------------- */

int uname(struct utsname *u)
{
	if (!u) {
		return -1;
	}
	memset(u, 0, sizeof *u);
	strcpy(u->sysname, "Horizon");
	strcpy(u->nodename, "switch2");
	strncpy(u->release, "20.0.0+", sizeof(u->release) - 1);
	strcpy(u->version, "libounce");
	strcpy(u->machine, "aarch64");
	return 0;
}

/* --- dl* (there is no dynamic loading) ------------------------------------------ */

int dladdr(const void *addr, Dl_info *info)
{
	(void)addr;
	if (info) {
		memset(info, 0, sizeof *info);
	}
	return 0;   /* "nothing known about this address" */
}

void *dlopen(const char *file, int mode)
{
	(void)file;
	(void)mode;
	return 0;
}

void *dlsym(void *handle, const char *name)
{
	(void)handle;
	(void)name;
	return 0;
}

int dlclose(void *handle)
{
	(void)handle;
	return -1;
}

char *dlerror(void)
{
	static char msg[] = "Horizon has no dynamic loading";
	return msg;
}

/* --- backtrace (nothing to walk) ------------------------------------------------ */

int backtrace(void **buffer, int size)
{
	(void)buffer;
	(void)size;
	return 0;
}

char **backtrace_symbols(void *const *buffer, int size)
{
	(void)buffer;
	(void)size;
	return 0;
}

void backtrace_symbols_fd(void *const *buffer, int size, int fd)
{
	(void)buffer;
	(void)size;
	(void)fd;
}

/* --- getifaddrs ---------------------------------------------------------------- */

/* Horizon has no interface list: NIFM reports one IPv4 address but only through a service session this
 * shim has no business opening (and net.c's caller runs without one). Reporting "no interfaces" is the
 * honest answer, and net.c handles it by keeping its 127.0.0.1 default -- Nova is an offline title, so
 * the only thing lost is the LOCAL IP line in a log. */
int getifaddrs(struct ifaddrs **out)
{
	if (out) {
		*out = NULL;
	}
	return -1;
}

void freeifaddrs(struct ifaddrs *list)
{
	(void)list;
}

/* --- file IO that newlib lacks ------------------------------------------------ */

/* Positions are exact reads and writes (the game's CPK archives are read this way). newlib has no pread and
 * no pwrite, so each is a seek/transfer/restore. Libnx's fds are devoptab entries whose offset lives in the
 * FILE, so the restore is not optional -- but two threads sharing one fd would still race, which is why the
 * lock is here: io.c and psarc.c both call this from the game's own threads. */
static pthread_mutex_t sw2_rw_lock = PTHREAD_MUTEX_INITIALIZER;

ssize_t pread(int fd, void *buf, size_t n, off_t off)
{
	pthread_mutex_lock(&sw2_rw_lock);
	const off_t cur = lseek(fd, 0, SEEK_CUR);
	ssize_t got = -1;
	if (cur >= 0 && lseek(fd, off, SEEK_SET) >= 0) {
		got = read(fd, buf, n);
		lseek(fd, cur, SEEK_SET);
	}
	pthread_mutex_unlock(&sw2_rw_lock);
	return got;
}

ssize_t pwrite(int fd, const void *buf, size_t n, off_t off)
{
	pthread_mutex_lock(&sw2_rw_lock);
	const off_t cur = lseek(fd, 0, SEEK_CUR);
	ssize_t put = -1;
	if (cur >= 0 && lseek(fd, off, SEEK_SET) >= 0) {
		put = write(fd, buf, n);
		lseek(fd, cur, SEEK_SET);
	}
	pthread_mutex_unlock(&sw2_rw_lock);
	return put;
}

void sync(void)
{
	/* libnx's devoptab has per-device caches; the game writes saves through write(2), and a disconnect
	 * from the SD is not something a title can recover from anyway. Nothing to flush here. */
}

int flock(int fd, int operation)
{
	(void)fd;
	(void)operation;
	return 0;   /* one process owns the card; there is no other opener to exclude */
}

/* --- process/signal odds and ends ---------------------------------------------- */

/* SDL_quit.c installs SIGINT/SIGTERM handlers so a console Ctrl+C quits; Horizon has no such signals and
 * the applet's own exit is the way out, so the installation is accepted and does nothing. */
int sigaction(int sig, const struct sigaction *act, struct sigaction *old)
{
	(void)sig;
	(void)act;
	if (old) {
		memset(old, 0, sizeof *old);
	}
	return 0;
}

/* ImGui's "open this link in a shell" path (imgui.cpp) forks and execs; Horizon has no processes. */
pid_t waitpid(pid_t pid, int *status, int options)
{
	(void)pid;
	(void)options;
	if (status) {
		*status = 0;
	}
	return (pid_t)-1;
}

int execvp(const char *file, char *const argv[])
{
	(void)file;
	(void)argv;
	return -1;
}

/* SDL_iostream flushes with fdatasync on a stdout that is a file */
int fdatasync(int fd)
{
	return fsync(fd);
}

/* --- the environment: env.txt -------------------------------------------------- */

/*
 * Horizon has no environment for a title to inherit: libnx's newlib answers every getenv with NULL, and the
 * runtime reads its whole configuration that way (RECOMP_FS, RECOMP_GFX, ...). This defines getenv itself --
 * an object file in the link wins over newlib's archive member, so no --wrap is needed -- and answers from
 * sdmc:/switch/psn-nx2/env.txt, "KEY=VALUE" per line, '#' comments.
 *
 * The file is read once, in place: every line is split at its '=' and '
' (both overwritten with NUL) and
 * its two halves kept as pointers, so the values stay valid and distinct for the life of the process --
 * getenv may be called for one setting while another's pointer is still held.
 */
#define SW2_ENV_FILE "/switch/psn-nx2/env.txt"
#define SW2_ENV_MAX  128

static char *sw2_env_value[SW2_ENV_MAX];
static char *sw2_env_name[SW2_ENV_MAX];
static int sw2_env_n = -1;   /* -1: not read yet */

static void sw2_env_load(void)
{
	if (sw2_env_n >= 0) {
		return;
	}
	sw2_env_n = 0;

	FILE *f = fopen(SW2_ENV_FILE, "rb");
	if (!f) {
		return;
	}
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (size <= 0 || size > (1 << 20)) {
		fclose(f);
		return;
	}
	char *buf = malloc((size_t)size + 1);
	if (!buf) {
		fclose(f);
		return;
	}
	size_t got = fread(buf, 1, (size_t)size, f);
	fclose(f);
	buf[got] = 0;

	char *p = buf;
	while (*p && sw2_env_n < SW2_ENV_MAX) {
		char *line = p;
		char *nl = strchr(p, '\n');
		if (nl) {
			*nl = 0;
			p = nl + 1;
		} else {
			p += strlen(p);
		}
		char *end = line + strlen(line);
		while (end > line && (end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t')) {
			*--end = 0;
		}
		while (*line == ' ' || *line == '\t') {
			line++;
		}
		if (!*line || *line == '#') {
			continue;
		}
		char *eq = strchr(line, '=');
		if (!eq) {
			continue;
		}
		*eq = 0;
		sw2_env_name[sw2_env_n] = line;
		sw2_env_value[sw2_env_n] = eq + 1;
		sw2_env_n++;
	}
	fprintf(stderr, "[host] env.txt: %d setting(s)%s\n", sw2_env_n,
	        sw2_env_n ? "" : " (none: /switch/psn-nx2/env.txt missing)");
}

char *getenv(const char *name)
{
	sw2_env_load();
	if (!name) {
		return NULL;
	}
	for (int i = 0; i < sw2_env_n; i++) {
		if (!strcmp(sw2_env_name[i], name)) {
			return sw2_env_value[i];
		}
	}
	return NULL;
}
