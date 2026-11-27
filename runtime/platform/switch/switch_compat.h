/*
 * Force-included into every runtime source on Switch 2 (build.py) -- the counterpart of
 * platform/win32_compat.h: what newlib does not declare or does not have, spelled the POSIX way so the
 * call sites stay as they are.
 *
 * The shim headers live beside this file (include/: dlfcn.h, execinfo.h, ifaddrs.h, sys/utsname.h);
 * their functions are in switch_compat.c.
 */
#ifndef ATIV_SWITCH_COMPAT_H
#define ATIV_SWITCH_COMPAT_H

#include <sys/types.h>
#include <stdint.h>
#include <setjmp.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif

/* display.c calls mkdir without <sys/stat.h> (Windows' win32_compat.h declares it too). This file is also
 * force-included into the C++ translation units (imgui, overlay.cpp), where the declarations must have C
 * linkage or newlib's own -- declared inside its own extern "C" -- conflict with them. */
int mkdir(const char *path, mode_t mode);

/* newlib has setjmp/longjmp but not the BSD names. main.c's guest setjmp support and the code recomp.py
 * emits both call _setjmp/_longjmp, so they are real functions here: _setjmp saves the context at its own
 * frame, which returns into the caller when _longjmp restores it -- the frame the guest resumes in is the
 * generated function's, exactly as on the other hosts. */
int _setjmp(jmp_buf env);
void _longjmp(jmp_buf env, int val) __attribute__((noreturn));

/* newlib has no thread names. These keep one per thread (the guest threads' names, which kernel.c sets
 * so diagnostics and profilers can say which thread is which); plat_thread_name() reads it back. */
int pthread_setname_np(pthread_t thread, const char *name);
int pthread_getname_np(pthread_t thread, char *name, size_t len);

/* io.c: a SceRtc date to a time_t, UTC (newlib has no timegm) */
time_t timegm(struct tm *tm);

/* file IO: newlib has no pread/pwrite, no flock, and no sync */
ssize_t pread(int fd, void *buf, size_t n, off_t off);
ssize_t pwrite(int fd, const void *buf, size_t n, off_t off);
int flock(int fd, int operation);
void sync(void);

#ifdef __cplusplus
}
#endif

#endif
