/* OpenAL Soft 1.19.1 configuration for the PS3 (PSL1GHT PPU, newlib,
 * pthread-emb, SDL2 audio). Hand-written equivalent of config.h.in. */
#define AL_API
#define ALC_API
#define ALIGN(x) __attribute__((aligned(x)))
#define ASSUME_ALIGNED(x, y) __builtin_assume_aligned(x, y)

/* #undef ALSOFT_EMBED_HRTF_DATA */
#define HAVE_POSIX_MEMALIGN
#define HAVE_SDL2
#define HAVE_STAT
#define HAVE_LRINTF
#define HAVE_MODFF
#define HAVE_LOG2F
#define HAVE_CBRTF
#define HAVE_COPYSIGNF
#define HAVE_STRTOF
#define HAVE_STRNLEN
#define SIZEOF_LONG 8
#define SIZEOF_LONG_LONG 8
#define HAVE_C99_BOOL
#define HAVE_C11_STATIC_ASSERT
#define HAVE_C11_ALIGNAS
#define HAVE_GCC_DESTRUCTOR
#define HAVE_GCC_FORMAT
#define HAVE_STDINT_H
#define HAVE_STDBOOL_H
#define HAVE_STDALIGN_H
#define HAVE_MALLOC_H
#define HAVE_FLOAT_H
#define HAVE_DIRENT_H
