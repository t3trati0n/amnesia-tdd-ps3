/* PSL1GHT has no mmap. OpenAL Soft only maps HRTF data files with it; the PS3
 * build ships without HRTF files, so mapping always fails and the caller
 * falls back as it does for a missing file. */
#ifndef PS3_SHIM_SYS_MMAN_H
#define PS3_SHIM_SYS_MMAN_H
#include <stddef.h>
#include <sys/types.h>
#include <errno.h>
#define PROT_READ   1
#define MAP_PRIVATE 2
#define MAP_FAILED  ((void *)-1)
static inline void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
	(void)addr; (void)len; (void)prot; (void)flags; (void)fd; (void)off;
	errno = ENOSYS;
	return MAP_FAILED;
}
static inline int munmap(void *addr, size_t len)
{
	(void)addr; (void)len;
	return 0;
}
#endif
