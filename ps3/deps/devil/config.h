#ifndef __CONFIG_H__
#define __CONFIG_H__
/* Hand-written DevIL config for PS3 (PSL1GHT, big-endian PPC64). */
#define WORDS_BIGENDIAN 1
#define POSIX_MEMALIGN 1
/* Keep: BMP, DDS, TGA, PNG, JPG and the simple formats. Drop formats needing extra libs. */
#define IL_NO_EXR 1
#define IL_NO_JP2 1
#define IL_NO_LCMS 1
#define IL_NO_MNG 1
#define IL_NO_TIF 1
#define IL_NO_WDP 1
#define IL_NO_UTX 1
#define IL_NO_GAMES 1
#define IL_NO_DICOM 1
#define IL_NO_FITS 1
#define IL_NO_MP3 1
#define IL_NO_PCD 1
#define IL_NO_PSP 1
#define IL_NO_PXR 1
#define IL_NO_SUN 1
#define IL_NO_VTF 1
#define IL_NO_XPM 1
#define IL_NO_ICNS 1
#endif
