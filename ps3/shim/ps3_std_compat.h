// PS3 (PSL1GHT) compatibility for C++ features missing from the toolchain.
// ppu-gcc uses the "single" thread model, so libstdc++ has no std::thread or
// std::mutex, and newlib lacks the wide printf family that std::to_wstring
// needs. This header is force-included (-include) into game sources and adds
// small pthread-backed replacements. lock_guard/unique_lock still come from
// libstdc++ and work with these types.
#ifndef PS3_STD_COMPAT_H
#define PS3_STD_COMPAT_H
#if defined(__PS3__) && defined(__cplusplus)
// pthread-emb's header has no extern "C" guard of its own.
extern "C" {
#include <pthread.h>
}
#include <sys/stat.h>
#include <cstdio>
#include <string>
#include <mutex>
#include <thread>
#include <utility>
#include <functional>

#ifndef _GLIBCXX_HAS_GTHREADS
namespace std {
class mutex {
public:
	mutex() { pthread_mutex_init(&m, NULL); }
	~mutex() { pthread_mutex_destroy(&m); }
	mutex(const mutex&) = delete;
	mutex& operator=(const mutex&) = delete;
	void lock() { pthread_mutex_lock(&m); }
	bool try_lock() { return pthread_mutex_trylock(&m) == 0; }
	void unlock() { pthread_mutex_unlock(&m); }
private:
	pthread_mutex_t m;
};

} // namespace std
namespace ps3compat {
// libstdc++ declares std::thread without gthreads but gives it no usable
// constructor, so the game uses this type through HPL2_THREAD_TYPE.
class thread {
	struct base { virtual ~base() {} virtual void run() = 0; };
	template <class F> struct impl : base { F f; impl(F&& a) : f(std::move(a)) {} void run() { f(); } };
	static void* entry(void* p) { base* b = static_cast<base*>(p); b->run(); delete b; return NULL; }
	pthread_t t; bool active;
public:
	thread() : active(false) {}
	template <class F, class... A> explicit thread(F&& f, A&&... a) : active(false) {
		auto fn = [f, a...]() mutable { std::invoke(f, a...); };
		base* b = new impl<decltype(fn)>(std::move(fn));
		if (pthread_create(&t, NULL, &entry, b) == 0) active = true; else delete b;
	}
	thread(const thread&) = delete;
	thread(thread&& o) : t(o.t), active(o.active) { o.active = false; }
	thread& operator=(thread&& o) { if (active) std::terminate(); t = o.t; active = o.active; o.active = false; return *this; }
	~thread() { if (active) std::terminate(); }
	bool joinable() const { return active; }
	void join() { if (active) { pthread_join(t, NULL); active = false; } }
	void detach() { if (active) { pthread_detach(t); active = false; } }
};
} // namespace ps3compat
#define HPL2_THREAD_TYPE ps3compat::thread
#endif

namespace std {
inline wstring ps3_widen(const char* s) { wstring w; for (; *s; ++s) w += (wchar_t)(unsigned char)*s; return w; }
inline wstring to_wstring(int v) { char b[32]; snprintf(b, sizeof b, "%d", v); return ps3_widen(b); }
inline wstring to_wstring(long v) { char b[32]; snprintf(b, sizeof b, "%ld", v); return ps3_widen(b); }
inline wstring to_wstring(long long v) { char b[32]; snprintf(b, sizeof b, "%lld", v); return ps3_widen(b); }
inline wstring to_wstring(unsigned v) { char b[32]; snprintf(b, sizeof b, "%u", v); return ps3_widen(b); }
inline wstring to_wstring(unsigned long v) { char b[32]; snprintf(b, sizeof b, "%lu", v); return ps3_widen(b); }
inline wstring to_wstring(unsigned long long v) { char b[32]; snprintf(b, sizeof b, "%llu", v); return ps3_widen(b); }
inline wstring to_wstring(double v) { char b[64]; snprintf(b, sizeof b, "%f", v); return ps3_widen(b); }
inline wstring to_wstring(long double v) { char b[64]; snprintf(b, sizeof b, "%Lf", v); return ps3_widen(b); }
} // namespace std

// The PS3 filesystem has no symlinks, so lstat is stat.
static inline int lstat(const char* p, struct stat* s) { return stat(p, s); }
#endif
#endif
