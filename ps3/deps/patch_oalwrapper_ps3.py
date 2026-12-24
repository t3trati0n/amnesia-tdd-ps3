#!/usr/bin/env python3
"""PS3 fixes for a copy of OALWrapper (after HPL2's PatchOALWrapper.cmake).

1. Share the Vita fixes (newlib-safe UTF-8 codec, non-blocking source
   locking) with the PS3, which also uses newlib.
2. SYS_ENDIANNESS keyed on __ppc__ only; the PS3 compiler defines __PPC__ and
   __BIG_ENDIAN__ instead, so Ogg would decode to little-endian PCM (noise).
3. The WAV loader read RIFF fields in host byte order; make it little-endian
   aware and swap 16-bit PCM to host order on big-endian targets.
"""
import pathlib
import re
import sys

root = pathlib.Path(sys.argv[1])
n_vita = 0
for p in list(root.glob("sources/*.cpp")) + list(root.glob("include/OALWrapper/*.h")):
    s = p.read_text()
    t = re.sub(r"#if defined\(HPL2_VITA\)(?! \|\| defined\(HPL2_PS3\))",
               "#if defined(HPL2_VITA) || defined(HPL2_PS3)", s)
    t = t.replace("#if defined(HPL2_VITA) || defined(__vita__)",
                  "#if defined(HPL2_VITA) || defined(__vita__) || defined(HPL2_PS3)")
    if t != s:
        n_vita += 1
        p.write_text(t)
print(f"vita guards extended in {n_vita} files")

p = root / "include/OALWrapper/OAL_Types.h"
s = p.read_text()
old = "#if defined(__ppc__)\n\t#define SYS_ENDIANNESS 1"
assert old in s, "SYS_ENDIANNESS block changed"
s = s.replace(old, "#if defined(__ppc__) || defined(__BIG_ENDIAN__) || \\\n\t(defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)\n\t#define SYS_ENDIANNESS 1")
p.write_text(s)

p = root / "sources/OAL_WAVSample.cpp"
s = p.read_text()
helpers = '''
// RIFF data is little-endian. Convert fields read with memcpy to host order.
static inline ogg_int32_t oal_le32(ogg_int32_t v)
{
#if SYS_ENDIANNESS
	const unsigned int u = (unsigned int)v;
	return (ogg_int32_t)((u >> 24) | ((u >> 8) & 0xff00u) | ((u << 8) & 0xff0000u) | (u << 24));
#else
	return v;
#endif
}
static inline ogg_int16_t oal_le16(ogg_int16_t v)
{
#if SYS_ENDIANNESS
	const unsigned short u = (unsigned short)v;
	return (ogg_int16_t)((u >> 8) | (u << 8));
#else
	return v;
#endif
}

static const char* find_chunk('''
assert "static const char* find_chunk(" in s
s = s.replace("\nstatic const char* find_chunk(", helpers, 1)
s = s.replace("\t\tptr += sizeof(RIFF_SubChunk) + chunk.subChunkSize;",
              "\t\tptr += sizeof(RIFF_SubChunk) + oal_le32(chunk.subChunkSize);")
old = """	memcpy(&dest, ptr, sizeof(T));
	ptr += sizeof(RIFF_SubChunk);
	ret = ptr;
	ptr += dest.subChunkSize;"""
assert old in s
s = s.replace(old, """	memcpy(&dest, ptr, sizeof(T));
	dest.subChunkSize = oal_le32(dest.subChunkSize);
	ptr += sizeof(RIFF_SubChunk);
	ret = ptr;
	ptr += dest.subChunkSize;""")
old = """	readStruct(wave_format, ptr);
"""
assert old in s
s = s.replace(old, """	readStruct(wave_format, ptr);
	wave_format.audioFormat = oal_le16(wave_format.audioFormat);
	wave_format.numChannels = oal_le16(wave_format.numChannels);
	wave_format.sampleRate = oal_le32(wave_format.sampleRate);
	wave_format.byteRate = oal_le32(wave_format.byteRate);
	wave_format.blockAlign = oal_le16(wave_format.blockAlign);
	wave_format.bitsPerSample = oal_le16(wave_format.bitsPerSample);
""")
old = """	cOAL_Buffer* pBuffer = mvBuffers[0];
	mbStatus = pBuffer->Feed((ALvoid*)base, size);"""
assert old in s
s = s.replace(old, """	cOAL_Buffer* pBuffer = mvBuffers[0];
#if SYS_ENDIANNESS
	if (wave_format.bitsPerSample == 16)
	{
		// OpenAL expects 16-bit samples in host byte order.
		ogg_int16_t* pSwapped = (ogg_int16_t*)malloc(size);
		if (pSwapped == NULL) return false;
		memcpy(pSwapped, base, size);
		for (size_t i = 0; i < size / 2; ++i) pSwapped[i] = oal_le16(pSwapped[i]);
		mbStatus = pBuffer->Feed((ALvoid*)pSwapped, size);
		free(pSwapped);
		return true;
	}
#endif
	mbStatus = pBuffer->Feed((ALvoid*)base, size);""")
p.write_text(s)
print("OAL_Types.h endianness and WAV loader patched")

# 4. The log name was built from $HOME, which is unset on the PS3, so it pointed
#    at "/OAL.log_N.log" on an unmounted root. Use the game's data folder.
p = root / "sources/OAL_LoggerObject.cpp"
s = p.read_text()
old = '\t\tconst char* pHome = getenv("HOME");'
if old in s:
    s = s.replace(old, '#if defined(HPL2_PS3)\n\t\tconst char* pHome = "/dev_hdd0/data/Amnesia";\n#else\n' + old + '\n#endif')
    p.write_text(s)
    print("OAL log path fixed")
else:
    assert 'dev_hdd0/data/Amnesia' in s, "OAL_LoggerObject HOME line changed"

# 4. Decode Ogg samples on the SPUs in the background. Loading a sample reads
#    the file, parses its headers on the PPU and starts an SPU job; the PCM is
#    uploaded the first time a source uses the sample (or when the destructor,
#    a reload or the job limit needs it). Any SPU failure decodes on the PPU.
p = root / "include/OALWrapper/OAL_OggSample.h"
s = p.read_text()
if "mpSpuTask" not in s:
    old = "private:\n\tbool LoadOgg(OggVorbis_File& ovFileHandle);\n};"
    assert old in s, "OAL_OggSample.h changed"
    s = s.replace(old, """private:
	bool LoadOgg(OggVorbis_File& ovFileHandle);
#if defined(HPL2_PS3)
public:
	cOAL_OggSample();
	~cOAL_OggSample();
	ALuint* GetOALBufferPointer();
	bool FinishSpuDecode();
private:
	bool LoadOggMemory(unsigned char* apData, size_t aSize);
	bool StartSpuDecode(OggVorbis_File& ovFileHandle, size_t alSize);
	struct ps3_spu_vorbis_task* mpSpuTask;
	unsigned char* mpOggData;
	size_t mlOggSize;
	char* mpPcm;
	size_t mlPcmCap;
#endif
};""")
    p.write_text(s)

p = root / "sources/OAL_Source.cpp"
s = p.read_text()
old = "\t\tRUN_AL_FUNC( alSourceQueueBuffers(mlObjectId, mpAudioData->GetBuffersUsed(), mpAudioData->GetOALBufferPointer()));\n"
if old in s:
    # The pointer call may finish a background decode, which sets the buffer
    # count, so it has to run before GetBuffersUsed.
    s = s.replace(old, "\t\t{\n\t\tALuint* pBufferIDs = mpAudioData->GetOALBufferPointer();\n"
                  "\t\tRUN_AL_FUNC( alSourceQueueBuffers(mlObjectId, mpAudioData->GetBuffersUsed(), pBufferIDs));\n\t\t}\n")
    p.write_text(s)
else:
    assert "pBufferIDs" in s, "OAL_Source.cpp buffer queue changed"

p = root / "sources/OAL_OggSample.cpp"
s = p.read_text()
if "ps3_spu_vorbis_start" not in s:
    a = s.index("bool cOAL_OggSample::CreateFromFile(")
    b = s.index("bool cOAL_OggSample::LoadOgg(")
    s = s[:a] + "#if !defined(HPL2_PS3)\n" + s[a:b] + "#endif\n\n" + s[b:]
    old = "\tpPCMBuffer = (char *) malloc (lSizeInBytes);\n"
    assert old in s
    s = s.replace(old, """#if defined(HPL2_PS3)
	if(StartSpuDecode(ovFileHandle, lSizeInBytes))
		return true;
#endif
""" + old)
    ps3 = r'''
#if defined(HPL2_PS3)
#include "ps3_spu_vorbis.h"
#include <list>
#include <cstdio>
#include <sys/mutex.h>

static sys_mutex_t gSpuMutex;
static bool gbSpuMutexInit = false;
static std::list<cOAL_OggSample*> glstSpuPending;
static const size_t kSpuMaxJobs = 4;
static unsigned int glSpuJobs = 0, glSpuFallbacks = 0;

namespace {
struct cSpuLock
{
	cSpuLock()
	{
		if(!gbSpuMutexInit)
		{
			sys_mutex_attr_t attr;
			sysMutexAttrInitialize(attr);
			attr.attr_recursive = SYS_MUTEX_ATTR_RECURSIVE;
			sysMutexCreate(&gSpuMutex, &attr);
			gbSpuMutexInit = true;
		}
		sysMutexLock(gSpuMutex, 0);
	}
	~cSpuLock() { sysMutexUnlock(gSpuMutex); }
};
}

cOAL_OggSample::cOAL_OggSample()
	: mpSpuTask(NULL), mpOggData(NULL), mlOggSize(0), mpPcm(NULL), mlPcmCap(0)
{
}

cOAL_OggSample::~cOAL_OggSample()
{
	FinishSpuDecode();
	free(mpOggData);
	mpOggData = NULL;
}

ALuint* cOAL_OggSample::GetOALBufferPointer()
{
	FinishSpuDecode();
	return cOAL_Sample::GetOALBufferPointer();
}

bool cOAL_OggSample::CreateFromFile(const wstring &asFilename)
{
	if(mbStatus==false)
		return false;
	FinishSpuDecode();
	Reset();
	msFilename = asFilename;

	FILE *fileHandle = OpenFileW(asFilename, L"rb");
	if(!fileHandle)
	{
		mbStatus = false;
		return false;
	}
	fseek(fileHandle, 0, SEEK_END);
	long lSize = ftell(fileHandle);
	fseek(fileHandle, 0, SEEK_SET);
	unsigned char* pData = lSize > 0 ? (unsigned char*)ps3_spu_vorbis_alloc((size_t)lSize) : NULL;
	if(pData == NULL || fread(pData, 1, (size_t)lSize, fileHandle) != (size_t)lSize)
	{
		free(pData);
		fclose(fileHandle);
		mbStatus = false;
		return false;
	}
	fclose(fileHandle);
	return LoadOggMemory(pData, (size_t)lSize);
}

bool cOAL_OggSample::CreateFromBuffer(const void* apBuffer, size_t aSize)
{
	if(mbStatus==false)
		return false;
	FinishSpuDecode();
	Reset();
	msFilename = L":buffer:";
	unsigned char* pData = (apBuffer && aSize) ? (unsigned char*)ps3_spu_vorbis_alloc(aSize) : NULL;
	if(pData == NULL)
	{
		mbStatus = false;
		return false;
	}
	memcpy(pData, apBuffer, aSize);
	return LoadOggMemory(pData, aSize);
}

bool cOAL_OggSample::LoadOggMemory(unsigned char* apData, size_t aSize)
{
	free(mpOggData);
	mpOggData = apData;
	mlOggSize = aSize;
	OAL_OggMemoryFile fakeFile = { apData, static_cast<ogg_int64_t>(aSize), 0 };
	OggVorbis_File ovFileHandle;
	bool bOk = false;
	if(ov_open_callbacks(&fakeFile, &ovFileHandle, NULL, 0, OAL_CALLBACKS_BUFFER) >= 0)
		bOk = LoadOgg(ovFileHandle);
	else
		mbStatus = false;
	if(mpSpuTask == NULL)
	{
		// Decoded on the PPU (or failed): the compressed copy is done with.
		free(mpOggData);
		mpOggData = NULL;
	}
	return bOk;
}

// Called from LoadOgg with the headers parsed. True if an SPU job now owns
// the decode; the sample then counts as loaded.
bool cOAL_OggSample::StartSpuDecode(OggVorbis_File& ovFileHandle, size_t alSize)
{
	if(mpOggData == NULL)
		return false;
	char* pPcm = (char*)ps3_spu_vorbis_alloc(alSize + 16);
	if(pPcm == NULL)
		return false;
	cSpuLock lock;
	while(glstSpuPending.size() >= kSpuMaxJobs)
		glstSpuPending.front()->FinishSpuDecode();
	mpSpuTask = ps3_spu_vorbis_start(mpOggData, mlOggSize, pPcm, alSize);
	if(mpSpuTask == NULL)
	{
		free(pPcm);
		return false;
	}
	++glSpuJobs;
	mpPcm = pPcm;
	mlPcmCap = alSize;
	glstSpuPending.push_back(this);
	ov_clear(&ovFileHandle);
	mbStatus = true;
	return true;
}

bool cOAL_OggSample::FinishSpuDecode()
{
	// Checked without the lock too: it is held for a whole decode, and most
	// calls are for samples that finished long ago.
	if(*(struct ps3_spu_vorbis_task* volatile*)&mpSpuTask == NULL)
		return mbStatus;
	cSpuLock lock;
	if(mpSpuTask == NULL)
		return mbStatus;
	size_t lBytes = 0;
	int lRc = ps3_spu_vorbis_wait(mpSpuTask, &lBytes);
	glstSpuPending.remove(this);
	if(lRc != 0 || lBytes == 0)
	{
		++glSpuFallbacks;
		lBytes = 0;
		OAL_OggMemoryFile fakeFile = { mpOggData, static_cast<ogg_int64_t>(mlOggSize), 0 };
		OggVorbis_File vf;
		if(ov_open_callbacks(&fakeFile, &vf, NULL, 0, OAL_CALLBACKS_BUFFER) >= 0)
		{
			int lSection;
			while(lBytes < mlPcmCap)
			{
				size_t lLeft = mlPcmCap - lBytes;
				long r = ov_read(&vf, mpPcm + lBytes, lLeft > STREAMING_BLOCK_SIZE ? STREAMING_BLOCK_SIZE : (int)lLeft,
								 SYS_ENDIANNESS, 2, 1, &lSection);
				if(r <= 0) break;
				lBytes += r;
			}
			ov_clear(&vf);
		}
	}
	mbStatus = lBytes > 0 && mvBuffers[0]->Feed((ALvoid*)mpPcm, static_cast<int>(lBytes));
	free(mpPcm);
	mpPcm = NULL;
	free(mpOggData);
	mpOggData = NULL;
	__sync_synchronize();
	mpSpuTask = NULL; // last: see the unlocked check above
	if(glSpuJobs % 100 == 0)
		printf("[ps3 spu] vorbis: %u samples decoded on SPUs, %u fell back to the PPU\n", glSpuJobs, glSpuFallbacks);
	return mbStatus;
}
'''
    s = s.replace("bool cOAL_OggSample::LoadOgg(", ps3 + "#endif\n\nbool cOAL_OggSample::LoadOgg(", 1)
    p.write_text(s)
print("ogg samples decode on the SPUs")

# 4. Big stdio buffers for sound files. newlib's default FILE buffer is 1 KiB
#    on the PS3, so ov_open's seeks through a stream (and every refill read)
#    turn into dozens of small HDD reads: opening a stream stalled the game
#    thread for 200-340 ms.
p = root / "sources/OAL_Helper.cpp"
s = p.read_text()
old = "\tFILE *fileHandle = fopen(sFileName.c_str(),sMode.c_str());\n    return fileHandle;"
assert old in s, "OpenFileW body changed"
s = s.replace(old, "\tFILE *fileHandle = fopen(sFileName.c_str(),sMode.c_str());\n#if defined(HPL2_PS3)\n\tif(fileHandle) setvbuf(fileHandle, NULL, _IOFBF, 64 * 1024);\n#endif\n    return fileHandle;")
p.write_text(s)
print("sound file stdio buffers: 64 KiB")

# 5. Streams are also opened on the engine's sound worker thread, so the
#    device's list of them needs a lock.
p = root / "sources/OAL_Device.cpp"
s = p.read_text()
assert s.count("mlstStreams.push_back(pStream);") == 3 and s.count("mlstStreams.remove(apStream);") == 1
s = s.replace("mlstStreams.push_back(pStream);",
              "{ pthread_mutex_lock(&gPS3StreamMutex); mlstStreams.push_back(pStream); pthread_mutex_unlock(&gPS3StreamMutex); }")
s = s.replace("mlstStreams.remove(apStream);",
              "pthread_mutex_lock(&gPS3StreamMutex); mlstStreams.remove(apStream); pthread_mutex_unlock(&gPS3StreamMutex);")
s = s.replace('#include "OALWrapper/OAL_Device.h"',
              '#include "OALWrapper/OAL_Device.h"\nextern "C" {\n#include <pthread.h>\n}\nstatic pthread_mutex_t gPS3StreamMutex = PTHREAD_MUTEX_INITIALIZER;', 1)
p.write_text(s)
print("stream list is locked")

# 6. The game thread must never wait for the updater thread, which holds a
#    source's lock while it reads the HDD and decodes (100+ ms).
def sub(path, pairs):
    f = root / path
    t = f.read_text()
    for old, new in pairs:
        assert t.count(old) == 1, (path, t.count(old), old)
        t = t.replace(old, new)
    f.write_text(t)

# Seeks happen on the updater thread, just before it refills the buffers.
sub("include/OALWrapper/OAL_Stream.h", [
    ("\tvirtual bool Stream(cOAL_Buffer* apDestBuffer)=0;\n",
     "\tvirtual bool Stream(cOAL_Buffer* apDestBuffer)=0;\n\tvirtual void ApplySeek() {}\n"),
])
sub("include/OALWrapper/OAL_OggStream.h", [
    ("\tbool Stream(cOAL_Buffer* apDestBuffer);\n",
     "\tbool Stream(cOAL_Buffer* apDestBuffer);\n\tvoid ApplySeek();\n"
     "\tfloat mfSeekTo;   // waiting seek, or -1\n\tbool mbAtStart;   // nothing decoded yet\n"),
])
sub("sources/OAL_Stream.cpp", [
    ("\t\tmlBuffersUsed=0;\n\t\tmfProcessedBuffersTime=GetTime();",
     "\t\tmlBuffersUsed=0;\n\t\tApplySeek();\n\t\tmfProcessedBuffersTime=GetTime();"),
])
sub("sources/OAL_OggStream.cpp", [
    ("cOAL_OggStream::cOAL_OggStream(): mbIsValidHandle(false)",
     "cOAL_OggStream::cOAL_OggStream(): mfSeekTo(-1), mbAtStart(true), mbIsValidHandle(false)"),
    ("\tlong lDataSize = 0;\n\n\t//hpl::Log(\"Streaming",
     "\tlong lDataSize = 0;\n\tmbAtStart = false;\n\n\t//hpl::Log(\"Streaming"),
    ("\tafWhere = afWhere*mlSamples;\n",
     "\tif(abForceRebuffer)\n\t{\n\t\tmfSeekTo = afWhere;\n\t\tmbNeedsRebuffering = true;\n\t\treturn;\n\t}\n"
     "\tafWhere = afWhere*mlSamples;\n"),
    ("\tif(abForceRebuffer)\n\t\tmbNeedsRebuffering = true;\n}",
     "}\n\nvoid cOAL_OggStream::ApplySeek()\n{\n\tif(mfSeekTo < 0) return;\n"
     "\tif(mfSeekTo > 0 || !mbAtStart)\n\t\tov_pcm_seek_page_lap(&movStreamHandle, (long int)(mfSeekTo*mlSamples));\n"
     "\tmfSeekTo = -1;\n}"),
])

# The list of streams is only locked to copy or change it, not during updates.
f = root / "sources/OAL_SourceManager.cpp"
t = f.read_text()
a = t.index("void cOAL_SourceManager::UpdateStreaming()")
b = t.index("//-----", a)
t = t[:a] + """void cOAL_SourceManager::UpdateStreaming()
{
	LockStreamList();
	mlstStreamingSources.unique();
	tSourceList lstSources = mlstStreamingSources;
	UnlockStreamList();

	for(tSourceListIt it = lstSources.begin(); it != lstSources.end(); ++it)
	{
		cOAL_Source* pSource = *it;
		pSource->Lock();
		const bool bStream = pSource->GetSourceType() == eOAL_AudioDataType_Stream;
		if(bStream) pSource->Update();
		pSource->Unlock();
		if(bStream) continue;

		// Look again with the list locked: the source may have got a new stream.
		LockStreamList();
		pSource->Lock();
		if(pSource->GetSourceType() != eOAL_AudioDataType_Stream)
			mlstStreamingSources.remove(pSource);
		pSource->Unlock();
		UnlockStreamList();
	}
}

""" + t[b:]
old = "\t\tif(apSource) mlstStreamingSources.push_back(apSource);"
assert t.count(old) == 1
t = t.replace(old, "\t\tif(apSource) { mlstStreamingSources.remove(apSource); mlstStreamingSources.push_back(apSource); }")
# SDL starts threads below every other one. The updater comes after the game
# thread (1001) but before the engine's sound worker.
old = "\tint lWaitTime = pSourceManager->GetThreadWaitTime();\n"
assert t.count(old) == 1
t = t.replace(old, old + "\tsys_ppu_thread_t self;\n\tsysThreadGetId(&self);\n\tsysThreadSetPriority(self, 1100);\n")
t = "#include <sys/thread.h>\n" + t
f.write_text(t)
sub("include/OALWrapper/OAL_SourceManager.h", [
    ("mlAvailableVoices -= alNum;", "__sync_fetch_and_sub(&mlAvailableVoices, alNum);"),
    ("mlAvailableVoices += alNum;", "__sync_fetch_and_add(&mlAvailableVoices, alNum);"),
])

# Non-blocking versions of the calls that were left.
sub("include/OALWrapper/OAL_Playback.h", [
    ("bool OAL_Source_TrySetLoop(int alSource, bool abLoop);\n",
     "bool OAL_Source_TrySetLoop(int alSource, bool abLoop);\n"
     "// All false when the source is busy, or no longer belongs to the handle.\n"
     "bool OAL_Source_TryStop(int alSource);\n"
     "bool OAL_Source_TrySetElapsedTime(int alSource, double afTime);\n"
     "bool OAL_Source_TryGetElapsedTime(int alSource, double& afTime);\n"),
])
sub("sources/OAL_Playback.cpp", [
    ("bool OAL_Source_TrySetLoop(int alSource, bool abLoop)\n", """bool OAL_Source_TryStop(int alSource)
{
	cOAL_Source* pSource = OAL_TryLockSourceForUpdate(alSource);
	if(pSource == NULL) return false;
	pSource->Stop();
	pSource->Unlock();
	return true;
}

bool OAL_Source_TrySetElapsedTime(int alSource, double afTime)
{
	cOAL_Source* pSource = OAL_TryLockSourceForUpdate(alSource);
	if(pSource == NULL) return false;
	pSource->SetElapsedTime(afTime);
	pSource->Unlock();
	return true;
}

bool OAL_Source_TryGetElapsedTime(int alSource, double& afTime)
{
	cOAL_Source* pSource = OAL_TryLockSourceForUpdate(alSource);
	if(pSource == NULL) return false;
	const bool bHasData = pSource->GetSourceType() != eOAL_AudioDataType_None;
	if(bHasData) afTime = pSource->GetElapsedTime();
	pSource->Unlock();
	return bHasData;
}

bool OAL_Source_TrySetLoop(int alSource, bool abLoop)
"""),
])

# Samples are loaded on the engine's sound worker too.
f = root / "sources/OAL_Device.cpp"
t = f.read_text()
assert t.count("\t\tmlstSamples.push_back(pSample);\n") == 2 and t.count("\tmlstSamples.remove(apSample);\n") == 1
t = t.replace("\t\tmlstSamples.push_back(pSample);\n",
              "\t{ pthread_mutex_lock(&gPS3StreamMutex); mlstSamples.push_back(pSample); pthread_mutex_unlock(&gPS3StreamMutex); }\n")
t = t.replace("\tmlstSamples.remove(apSample);\n",
              "\tpthread_mutex_lock(&gPS3StreamMutex); mlstSamples.remove(apSample); pthread_mutex_unlock(&gPS3StreamMutex);\n")
f.write_text(t)
f = root / "sources/OAL_Loaders.cpp"
t = f.read_text()
t += """
// Waits for a sample's background decode, so that playing it later is instant.
void OAL_Sample_FinishLoad(cOAL_Sample* apSample)
{
	if (apSample) apSample->GetOALBufferPointer();
}

double OAL_Stream_GetTotalTime(cOAL_Stream* apStream)
{
	return apStream ? apStream->GetTotalTime() : 0;
}
"""
f.write_text(t)
f = root / "include/OALWrapper/OAL_Loaders.h"
t = f.read_text()
i = t.rindex("#endif")
f.write_text(t[:i] + "void OAL_Sample_FinishLoad(cOAL_Sample* apSample);\ndouble OAL_Stream_GetTotalTime(cOAL_Stream* apStream);\n\n" + t[i:])
print("the game thread no longer waits for streams")
