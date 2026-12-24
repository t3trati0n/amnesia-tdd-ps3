/* POSIX functions that newlib on PSL1GHT declares but does not provide. */
#include <errno.h>
#include <malloc.h>
#include <stddef.h>
#include <time.h>
#include <unistd.h>
#include <sys/systime.h>

int posix_memalign(void** out, size_t align, size_t size)
{
	void* p;
	if (align < sizeof(void*) || (align & (align - 1)) != 0) return EINVAL;
	p = memalign(align, size);
	if (!p) return ENOMEM;
	*out = p;
	return 0;
}

int nanosleep(const struct timespec* req, struct timespec* rem)
{
	unsigned long long us;
	if (!req || req->tv_nsec < 0 || req->tv_nsec >= 1000000000L) { errno = EINVAL; return -1; }
	us = (unsigned long long)req->tv_sec * 1000000ULL + (req->tv_nsec + 999) / 1000;
	while (us > 0) {
		unsigned int chunk = us > 0xFFFFFFFFULL ? 0xFFFFFFFFU : (unsigned int)us;
		sysUsleep(chunk);
		us -= chunk;
	}
	if (rem) { rem->tv_sec = 0; rem->tv_nsec = 0; }
	return 0;
}

long sysconf(int name)
{
	switch (name) {
	case _SC_NPROCESSORS_ONLN:
	case _SC_NPROCESSORS_CONF:
		return 2; /* the PPE runs two hardware threads */
	case _SC_PAGESIZE:
		return 4096;
	default:
		errno = EINVAL;
		return -1;
	}
}

ssize_t readlink(const char* path, char* buf, size_t len)
{
	(void)path; (void)buf; (void)len;
	errno = EINVAL; /* no symlinks on the PS3 filesystem */
	return -1;
}

/* ------------------------------------------------------------------------
 * Relative paths.
 *
 * PSL1GHT's librt keeps a current directory for chdir/getcwd, but open,
 * stat, opendir and the rest hand the path to lv2 unchanged, and lv2 only
 * accepts absolute paths. The engine chdir()s into the game data folder and
 * opens everything relative to it ("config/main_init.cfg"), so every such
 * open failed. Wrap the path-taking entries of newlib's syscall table to
 * resolve relative paths against getcwd first.
 * ---------------------------------------------------------------------- */
#include <sys/syscalls.h>
#include <sys/reent.h>
#include <sys/stat.h>
#include <limits.h>
#include <string.h>

#ifndef PATH_MAX
#define PATH_MAX 1024
#endif

static struct __syscalls_t g_ps3_orig_syscalls;

/* Returns apPath itself when absolute, else apBuf holding cwd/path with
 * "." and ".." segments folded. */
static const char *ps3_abs_path(struct _reent *r, const char *apPath, char *apBuf)
{
	if (apPath == NULL || apPath[0] == '/' || apPath[0] == '\0') return apPath;
	/* device-style roots, e.g. "/dev_hdd0" always start with '/', so anything
	 * else is relative */
	char cwd[PATH_MAX];
	if (g_ps3_orig_syscalls.getcwd_r == NULL ||
		g_ps3_orig_syscalls.getcwd_r(r, cwd, sizeof(cwd)) == NULL)
		strcpy(cwd, "/");

	size_t lc = strlen(cwd), lp = strlen(apPath);
	if (lc + 1 + lp + 1 > PATH_MAX) return apPath;
	char tmp[PATH_MAX];
	memcpy(tmp, cwd, lc);
	tmp[lc] = '/';
	memcpy(tmp + lc + 1, apPath, lp + 1);

	/* fold the segments */
	size_t out = 0;
	const char *p = tmp;
	apBuf[0] = '\0';
	while (*p) {
		while (*p == '/') ++p;
		if (!*p) break;
		const char *e = p;
		while (*e && *e != '/') ++e;
		size_t n = (size_t)(e - p);
		if (n == 1 && p[0] == '.') {
			/* skip */
		} else if (n == 2 && p[0] == '.' && p[1] == '.') {
			while (out > 0 && apBuf[out - 1] != '/') --out;
			if (out > 0) --out;
		} else {
			apBuf[out++] = '/';
			memcpy(apBuf + out, p, n);
			out += n;
		}
		p = e;
	}
	if (out == 0) apBuf[out++] = '/';
	apBuf[out] = '\0';
	return apBuf;
}

#define PS3_ABS(var, path) char var##_buf[PATH_MAX]; const char *var = ps3_abs_path(r, path, var##_buf)

static int ps3_open_r(struct _reent *r, const char *file, int flags, int mode)
{ PS3_ABS(p, file); return g_ps3_orig_syscalls.open_r(r, p, flags, mode); }
static int ps3_stat_r(struct _reent *r, const char *path, struct stat *st)
{ PS3_ABS(p, path); return g_ps3_orig_syscalls.stat_r(r, p, st); }
static int ps3_stat64_r(struct _reent *r, const char *path, struct stat *st)
{ PS3_ABS(p, path); return g_ps3_orig_syscalls.stat64_r(r, p, st); }
static int ps3_truncate_r(struct _reent *r, const char *path, off_t len)
{ PS3_ABS(p, path); return g_ps3_orig_syscalls.truncate_r(r, p, len); }
static int ps3_unlink_r(struct _reent *r, const char *name)
{ PS3_ABS(p, name); return g_ps3_orig_syscalls.unlink_r(r, p); }
static int ps3_chmod_r(struct _reent *r, const char *path, mode_t mode)
{ PS3_ABS(p, path); return g_ps3_orig_syscalls.chmod_r(r, p, mode); }
static int ps3_rename_r(struct _reent *r, const char *o, const char *n)
{ PS3_ABS(a, o); PS3_ABS(b, n); return g_ps3_orig_syscalls.rename_r(r, a, b); }
static int ps3_utime_r(struct _reent *r, const char *path, const struct utimbuf *t)
{ PS3_ABS(p, path); return g_ps3_orig_syscalls.utime_r(r, p, t); }
static int ps3_mkdir_r(struct _reent *r, const char *path, mode_t mode)
{ PS3_ABS(p, path); return g_ps3_orig_syscalls.mkdir_r(r, p, mode); }
static int ps3_rmdir_r(struct _reent *r, const char *path)
{ PS3_ABS(p, path); return g_ps3_orig_syscalls.rmdir_r(r, p); }
static DIR *ps3_opendir_r(struct _reent *r, const char *path)
{ PS3_ABS(p, path); return g_ps3_orig_syscalls.opendir_r(r, p); }

/* After crt1's table fill (priority 104), before C++ constructors. */
static void ps3_relpath_init(void) __attribute__((constructor(110)));
static void ps3_relpath_init(void)
{
	g_ps3_orig_syscalls = __syscalls;
#define HOOK(f) if (__syscalls.f) __syscalls.f = ps3_##f
	HOOK(open_r); HOOK(stat_r); HOOK(stat64_r); HOOK(truncate_r);
	HOOK(unlink_r); HOOK(chmod_r); HOOK(rename_r); HOOK(utime_r);
	HOOK(mkdir_r); HOOK(rmdir_r); HOOK(opendir_r);
#undef HOOK
}

