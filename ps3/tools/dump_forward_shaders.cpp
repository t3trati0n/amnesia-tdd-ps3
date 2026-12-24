// Host tool: write every Vita forward Cg program to <outdir>/<program>_<stage>.cg
// and print "<file> <stage> <fnv1a64>" lines for the RSX shader catalog.
#include "impl/VitaGxmForwardShaderSources.h"
#include <cstdio>
using namespace hpl;
int main(int argc, char** argv)
{
	if(argc < 2) { fprintf(stderr, "usage: %s <outdir>\n", argv[0]); return 1; }
	for(int p = 0; p < eVitaGxmForwardProgram_Count; ++p)
	for(int s = 0; s < 2; ++s)
	{
		cVitaGxmForwardShaderSourceView v;
		if(!VitaGxmGetForwardShaderSource((eVitaGxmForwardProgram)p, (eVitaGxmForwardStage)s, v))
			continue;
		char name[64];
		snprintf(name, sizeof(name), "fwd%02d_%s", p, s ? "f" : "v");
		char path[512];
		snprintf(path, sizeof(path), "%s/%s.cg", argv[1], name);
		FILE* f = fopen(path, "wb");
		if(!f) { perror(path); return 1; }
		fwrite(v.mpSource, 1, v.mlSourceSize, f);
		fclose(f);
		printf("%s %c %016llx\n", name, s ? 'f' : 'v',
			(unsigned long long)VitaGxmForwardShaderSourceFnv1a64(v.mpSource, v.mlSourceSize));
	}
#if defined(HPL2_PS3)
	for(int l = 0; l < kPs3SolidVariantLights; ++l)
	for(int m = 0; m < 2; ++m)
	{
		const char* pSource = NULL; size_t lSize = 0;
		if(!VitaGxmGetPs3SolidVariantSource(l, m != 0, &pSource, &lSize))
		{ fprintf(stderr, "ps3 solid variant %d/%d failed\n", l, m); return 1; }
		char name[64];
		snprintf(name, sizeof(name), "ps3s%d%d_f", l, m);
		char path[512];
		snprintf(path, sizeof(path), "%s/%s.cg", argv[1], name);
		FILE* f = fopen(path, "wb");
		if(!f) { perror(path); return 1; }
		fwrite(pSource, 1, lSize, f);
		fclose(f);
		printf("%s f %016llx\n", name,
			(unsigned long long)VitaGxmForwardShaderSourceFnv1a64(pSource, lSize));
	}
	for(int l = 0; l < 5; ++l)
	for(int m = 0; m < 3; ++m)
	for(int s = 0; s < 5; ++s)
	for(int k = 0; k < 5; ++k)
	{
		// Without lights the maps and the cones do nothing.
		if((l == 0 && (m || s)) || (k == 3 && m)) continue;
		const char* pSource = NULL; size_t lSize = 0;
		if(!VitaGxmGetPs3FastSolidSource(l, m, s, k, &pSource, &lSize)) return 1;
		char name[64];
		snprintf(name, sizeof(name), "ps3q%d%d%d%d_f", l, m, s, k);
		char path[512];
		snprintf(path, sizeof(path), "%s/%s.cg", argv[1], name);
		FILE* f = fopen(path, "wb");
		if(!f) { perror(path); return 1; }
		fwrite(pSource, 1, lSize, f);
		fclose(f);
		printf("%s f %016llx\n", name,
			(unsigned long long)VitaGxmForwardShaderSourceFnv1a64(pSource, lSize));
	}
	for(int e = 0; e < ePs3FastEffect_Count; ++e)
	for(int v = 0; v < kPs3FastEffectVariants; ++v)
	{
		const char* pSource = NULL; size_t lSize = 0;
		if(!VitaGxmGetPs3FastEffectSource(e, v, &pSource, &lSize)) continue;
		char name[64];
		snprintf(name, sizeof(name), "ps3e%d_%d_f", e, v);
		char path[512];
		snprintf(path, sizeof(path), "%s/%s.cg", argv[1], name);
		FILE* f = fopen(path, "wb");
		if(!f) { perror(path); return 1; }
		fwrite(pSource, 1, lSize, f);
		fclose(f);
		printf("%s f %016llx\n", name,
			(unsigned long long)VitaGxmForwardShaderSourceFnv1a64(pSource, lSize));
	}
#endif
	return 0;
}
