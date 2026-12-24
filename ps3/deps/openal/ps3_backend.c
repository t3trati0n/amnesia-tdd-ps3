/* OpenAL Soft 1.19 playback backend for the PS3 (PSL1GHT libaudio).
 *
 * Mixes straight into the cellAudio port ring: a high-priority PPU thread
 * waits for the port's block notifications and keeps a few blocks ahead of
 * the hardware read position. Output is 48 kHz stereo float, which is the
 * port's native format (big-endian float, the PPU's own order). */
#include "config.h"

#include <stdlib.h>
#include <string.h>

#include <audio/audio.h>
#include <sys/event_queue.h>
#include <sys/thread.h>
#include <sys/systime.h>

/* Microseconds spent mixing, read (and reset) by the engine profiler. */
volatile unsigned long long ps3al_mix_us = 0;
static unsigned long long ps3al_now(void) { u64 s = 0, ns = 0; sysGetCurrentTime(&s, &ns); return s * 1000000ull + ns / 1000ull; }

#include "alMain.h"
#include "alu.h"
#include "threads.h"
#include "compat.h"
#include "backends/base.h"

#define PS3_BLOCKS     AUDIO_BLOCK_8
#define PS3_AHEAD      3

typedef struct ALCps3Backend {
    DERIVE_FROM_TYPE(ALCbackend);
    volatile int killNow;
    sys_ppu_thread_t thread;
    u32 port;
    audioPortConfig config;
    sys_event_queue_t queue;
    u64 queueKey;
    int portOpen;
} ALCps3Backend;

static void ALCps3Backend_Construct(ALCps3Backend *self, ALCdevice *device);
static void ALCps3Backend_Destruct(ALCps3Backend *self);
static ALCenum ALCps3Backend_open(ALCps3Backend *self, const ALCchar *name);
static ALCboolean ALCps3Backend_reset(ALCps3Backend *self);
static ALCboolean ALCps3Backend_start(ALCps3Backend *self);
static void ALCps3Backend_stop(ALCps3Backend *self);
static DECLARE_FORWARD2(ALCps3Backend, ALCbackend, ALCenum, captureSamples, void*, ALCuint)
static DECLARE_FORWARD(ALCps3Backend, ALCbackend, ALCuint, availableSamples)
static DECLARE_FORWARD(ALCps3Backend, ALCbackend, ClockLatency, getClockLatency)
static DECLARE_FORWARD(ALCps3Backend, ALCbackend, void, lock)
static DECLARE_FORWARD(ALCps3Backend, ALCbackend, void, unlock)
DECLARE_DEFAULT_ALLOCATORS(ALCps3Backend)
DEFINE_ALCBACKEND_VTABLE(ALCps3Backend);

static const ALCchar ps3Device[] = "PS3 Audio";

static void ALCps3Backend_Construct(ALCps3Backend *self, ALCdevice *device)
{
    ALCbackend_Construct(STATIC_CAST(ALCbackend, self), device);
    SET_VTABLE2(ALCps3Backend, ALCbackend, self);
    self->killNow = 1;
    self->portOpen = 0;
}

static void ALCps3Backend_Destruct(ALCps3Backend *self)
{
    ALCbackend_Destruct(STATIC_CAST(ALCbackend, self));
}



static void ALCps3Backend_mixerProc(void *ptr)
{
    ALCps3Backend *self = (ALCps3Backend*)ptr;
    ALCdevice *device = STATIC_CAST(ALCbackend, self)->mDevice;
    const u32 blocks = (u32)self->config.numBlocks;
    const u32 blockBytes = sizeof(float) * AUDIO_BLOCK_SAMPLES * (u32)self->config.channelCount;
    unsigned char *ring = (unsigned char*)(uintptr_t)self->config.audioDataStart;
    volatile u64 *readIndex = (volatile u64*)(uintptr_t)self->config.readIndex;
    u32 next = (u32)((*readIndex + 1) % blocks);

    while(!self->killNow)
    {
        sys_event_t event;
        sysEventQueueReceive(self->queue, &event, 50 * 1000);
        const u32 read = (u32)(*readIndex % blocks);
        /* Keep PS3_AHEAD blocks queued after the one being played. If we fell
         * behind (the next block is already being read), restart just ahead. */
        u32 ahead = (next + blocks - read) % blocks;
        if(ahead == 0) { next = (read + 1) % blocks; ahead = 1; }
        while(ahead <= PS3_AHEAD && !self->killNow)
        {
            const unsigned long long t0 = ps3al_now();
            ALCps3Backend_lock(self);
            aluMixData(device, ring + next * blockBytes, AUDIO_BLOCK_SAMPLES);
            ALCps3Backend_unlock(self);
            ps3al_mix_us += ps3al_now() - t0;
            next = (next + 1) % blocks;
            ++ahead;
        }
    }
    sysThreadExit(0);
}

static ALCenum ALCps3Backend_open(ALCps3Backend *self, const ALCchar *name)
{
    ALCdevice *device = STATIC_CAST(ALCbackend, self)->mDevice;
    if(!name) name = ps3Device;
    else if(strcmp(name, ps3Device) != 0) return ALC_INVALID_VALUE;
    alstr_copy_cstr(&device->DeviceName, name);
    return ALC_NO_ERROR;
}

static ALCboolean ALCps3Backend_reset(ALCps3Backend *self)
{
    ALCdevice *device = STATIC_CAST(ALCbackend, self)->mDevice;
    device->Frequency = 48000;
    device->FmtChans = DevFmtStereo;
    device->FmtType = DevFmtFloat;
    device->UpdateSize = AUDIO_BLOCK_SAMPLES;
    device->NumUpdates = PS3_AHEAD + 1;
    SetDefaultWFXChannelOrder(device);
    return ALC_TRUE;
}

static ALCboolean ALCps3Backend_start(ALCps3Backend *self)
{
    audioPortParam params;
    int ret;

    if(!self->portOpen)
    {
        audioInit();
        memset(&params, 0, sizeof(params));
        params.numChannels = AUDIO_PORT_2CH;
        params.numBlocks = PS3_BLOCKS;
        params.attrib = 0;
        params.level = 1.0f;
        if((ret = audioPortOpen(&params, &self->port)) != 0)
        {
            ERR("audioPortOpen failed: %d\n", ret);
            return ALC_FALSE;
        }
        audioGetPortConfig(self->port, &self->config);
        audioCreateNotifyEventQueue(&self->queue, &self->queueKey);
        audioSetNotifyEventQueue(self->queueKey);
        sysEventQueueDrain(self->queue);
        memset((void*)(uintptr_t)self->config.audioDataStart, 0, self->config.portSize);
        self->portOpen = 1;
    }
    audioPortStart(self->port);

    self->killNow = 0;
    /* Priority 400 outranks the game's main thread (about 1000). */
    if(sysThreadCreate(&self->thread, ALCps3Backend_mixerProc, self, 400, 0x40000,
                       THREAD_JOINABLE, "OpenAL ps3 mixer") != 0)
    {
        self->killNow = 1;
        audioPortStop(self->port);
        return ALC_FALSE;
    }
    return ALC_TRUE;
}

static void ALCps3Backend_stop(ALCps3Backend *self)
{
    u64 retval;
    if(self->killNow) return;
    self->killNow = 1;
    sysThreadJoin(self->thread, &retval);
    audioPortStop(self->port);
}

typedef struct ALCps3BackendFactory {
    DERIVE_FROM_TYPE(ALCbackendFactory);
} ALCps3BackendFactory;
#define ALCPS3BACKENDFACTORY_INITIALIZER { { GET_VTABLE2(ALCps3BackendFactory, ALCbackendFactory) } }

ALCbackendFactory *ALCps3BackendFactory_getFactory(void);
static ALCboolean ALCps3BackendFactory_init(ALCps3BackendFactory *self);
static DECLARE_FORWARD(ALCps3BackendFactory, ALCbackendFactory, void, deinit)
static ALCboolean ALCps3BackendFactory_querySupport(ALCps3BackendFactory *self, ALCbackend_Type type);
static void ALCps3BackendFactory_probe(ALCps3BackendFactory *self, enum DevProbe type, al_string *outnames);
static ALCbackend* ALCps3BackendFactory_createBackend(ALCps3BackendFactory *self, ALCdevice *device, ALCbackend_Type type);
DEFINE_ALCBACKENDFACTORY_VTABLE(ALCps3BackendFactory);

ALCbackendFactory *ALCps3BackendFactory_getFactory(void)
{
    static ALCps3BackendFactory factory = ALCPS3BACKENDFACTORY_INITIALIZER;
    return STATIC_CAST(ALCbackendFactory, &factory);
}

static ALCboolean ALCps3BackendFactory_init(ALCps3BackendFactory* UNUSED(self))
{
    return ALC_TRUE;
}

static ALCboolean ALCps3BackendFactory_querySupport(ALCps3BackendFactory* UNUSED(self), ALCbackend_Type type)
{
    return type == ALCbackend_Playback ? ALC_TRUE : ALC_FALSE;
}

static void ALCps3BackendFactory_probe(ALCps3BackendFactory* UNUSED(self), enum DevProbe type, al_string *outnames)
{
    if(type == ALL_DEVICE_PROBE)
        alstr_append_range(outnames, ps3Device, ps3Device+sizeof(ps3Device));
}

static ALCbackend* ALCps3BackendFactory_createBackend(ALCps3BackendFactory* UNUSED(self), ALCdevice *device, ALCbackend_Type type)
{
    if(type == ALCbackend_Playback)
    {
        ALCps3Backend *backend;
        NEW_OBJ(backend, ALCps3Backend)(device);
        if(!backend) return NULL;
        return STATIC_CAST(ALCbackend, backend);
    }
    return NULL;
}
