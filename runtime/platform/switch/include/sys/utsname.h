/* sys/utsname.h for Horizon: gfx_gpu.c includes it to name the OS release in the Metal shader cache
 * header, which is not used on this target. The header is here so the include resolves; uname() is in
 * switch_compat.c. */
#ifndef ATIV_SWITCH_SYS_UTSNAME_H
#define ATIV_SWITCH_SYS_UTSNAME_H
struct utsname {
	char sysname[65];
	char nodename[65];
	char release[65];
	char version[65];
	char machine[65];
};
int uname(struct utsname *u);
#endif
