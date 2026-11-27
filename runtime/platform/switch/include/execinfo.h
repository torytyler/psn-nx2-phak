/* execinfo.h for Horizon: no unwind tables and no debugger, so a backtrace is empty. ngs.c includes it
 * for its profiling chain, which then reports nothing. */
#ifndef ATIV_SWITCH_EXECINFO_H
#define ATIV_SWITCH_EXECINFO_H
int backtrace(void **buffer, int size);
char **backtrace_symbols(void *const *buffer, int size);
void backtrace_symbols_fd(void *const *buffer, int size, int fd);
#endif
