/* dlfcn.h for Horizon: there is no dynamic loading. ngs.c includes it for dladdr, which names a function
 * in a profiling chain; the shim answers "not found" and the chain loses a label. */
#ifndef ATIV_SWITCH_DLFCN_H
#define ATIV_SWITCH_DLFCN_H

#define RTLD_LAZY 1
#define RTLD_NOW  2
#define RTLD_LOCAL 0
#define RTLD_GLOBAL 0

typedef struct {
	const char *dli_fname;
	void *dli_fbase;
	const char *dli_sname;
	void *dli_saddr;
} Dl_info;

int dladdr(const void *addr, Dl_info *info);
void *dlopen(const char *file, int mode);
void *dlsym(void *handle, const char *name);
int dlclose(void *handle);
char *dlerror(void);

#endif
