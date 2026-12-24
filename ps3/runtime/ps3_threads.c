/* Fixes for the toolchain's pthread library (pthread-emb), linked in with
 * --wrap (see build-game.sh).
 *
 * 1. pthread_cond_wait and sem_wait poll: they try the semaphore and yield in
 *    a loop until it is signalled, so that pthread_cancel can interrupt them.
 *    A thread that waits for work then keeps one of the PPU's two hardware
 *    threads busy all the time. Nothing here cancels threads, so wait in the
 *    kernel instead.
 *
 * 2. A thread that was not made by pthread_create has no thread-local storage
 *    of its own and uses the main thread's. pthread_self() is stored there, so
 *    the OpenAL mixer, SDL's threads (the sound updaters) and the main thread
 *    look like one thread, and OpenAL's recursive locks let them all in at
 *    once. Give every such thread its own storage.
 *
 * And one for SDL2:
 *
 * 3. SDL_TryLockMutex waits for the mutex like SDL_LockMutex does. The game
 *    uses it so as not to wait while a stream reads the HDD. */
#include <stddef.h>
#include <string.h>
#include <pthread.h>
#include <sys/thread.h>

#define MAX_NATIVE 32
#define MAX_KEYS   64

/* --- 1 --- */
extern int __real_pte_osSemaphoreCancellablePend(s32 sem, unsigned int *timeoutMs);
extern int pte_osSemaphorePend(s32 sem, unsigned int *timeoutMs);

int __wrap_pte_osSemaphoreCancellablePend(s32 sem, unsigned int *timeoutMs)
{
	/* The kernel reads a timeout of 0 as "forever". */
	if (timeoutMs && *timeoutMs == 0)
		return __real_pte_osSemaphoreCancellablePend(sem, timeoutMs);
	return pte_osSemaphorePend(sem, timeoutMs);
}

/* --- 3 --- */
struct sdl_mutex {           /* SDL's generic mutex */
	int recursive;
	unsigned long owner;
	void *sem;
};
extern unsigned long SDL_ThreadID(void);
extern int SDL_SemTryWait(void *sem);

int __wrap_SDL_TryLockMutex(struct sdl_mutex *m)
{
	unsigned long self;
	int ret;
	if (m == NULL) return -1;
	self = SDL_ThreadID();
	if (m->owner == self) { ++m->recursive; return 0; }
	ret = SDL_SemTryWait(m->sem);
	if (ret == 0) { m->owner = self; m->recursive = 0; }
	return ret;
}

/* --- 2 --- */
struct native_thread {
	volatile int used;
	void *volatile tag;          /* r13, which differs for every live thread */
	void *values[MAX_KEYS];
	void (*entry)(void *);
	void *arg;
};
static struct native_thread g_native[MAX_NATIVE];
static volatile int g_native_count = 0;

static inline void *thread_tag(void) { void *p; __asm__ volatile("mr %0,13" : "=r"(p)); return p; }

static struct native_thread *find_native(void)
{
	void *tag = thread_tag();
	int i, n = g_native_count;
	for (i = 0; i < n; ++i)
		if (g_native[i].tag == tag) return &g_native[i];
	return NULL;
}

extern void *__real_pte_osTlsGetValue(unsigned int key);
extern int __real_pte_osTlsSetValue(unsigned int key, void *value);

void *__wrap_pte_osTlsGetValue(unsigned int key)
{
	struct native_thread *t = find_native();
	if (t) return key < MAX_KEYS ? t->values[key] : NULL;
	return __real_pte_osTlsGetValue(key);
}

int __wrap_pte_osTlsSetValue(unsigned int key, void *value)
{
	struct native_thread *t = find_native();
	if (t)
	{
		if (key >= MAX_KEYS) return 1; /* PTE_OS_NO_RESOURCES */
		t->values[key] = value;
		return 0;
	}
	return __real_pte_osTlsSetValue(key, value);
}

static void native_main(void *p)
{
	struct native_thread *t = (struct native_thread *)p;
	t->tag = thread_tag();
	t->entry(t->arg);
	sysThreadExit(0);
}

extern s32 __real_sysThreadCreate(sys_ppu_thread_t *id, void (*entry)(void *), void *arg,
	s32 priority, u64 stack, u64 flags, char *name);
extern void __real_sysThreadExit(u64 value);

s32 __wrap_sysThreadCreate(sys_ppu_thread_t *id, void (*entry)(void *), void *arg,
	s32 priority, u64 stack, u64 flags, char *name)
{
	struct native_thread *t = NULL;
	int i, n;
	s32 ret;
	/* pthread_create's own threads already have storage. */
	if (name == NULL || strncmp(name, "pthread", 7) != 0)
		for (i = 0; i < MAX_NATIVE && t == NULL; ++i)
			if (__sync_bool_compare_and_swap(&g_native[i].used, 0, 1)) t = &g_native[i];
	if (t == NULL)
		return __real_sysThreadCreate(id, entry, arg, priority, stack, flags, name);

	t->tag = NULL;
	memset(t->values, 0, sizeof(t->values));
	t->entry = entry;
	t->arg = arg;
	i = (int)(t - g_native) + 1;
	while ((n = g_native_count) < i && !__sync_bool_compare_and_swap(&g_native_count, n, i)) {}
	__sync_synchronize();
	ret = __real_sysThreadCreate(id, native_main, t, priority, stack, flags, name);
	if (ret != 0) t->used = 0;
	return ret;
}

void __wrap_sysThreadExit(u64 value)
{
	struct native_thread *t = find_native();
	if (t)
	{
		t->tag = NULL;
		__sync_synchronize();
		t->used = 0;
	}
	__real_sysThreadExit(value);
}
