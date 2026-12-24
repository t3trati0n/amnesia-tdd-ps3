/*
 * Copyright © 2026 HPL2-handyman contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The Cg compatibility prefix is adapted from vitaGL
 * (Rinnegatamante/vitaGL commit 3dddc43eff782a7ae7cc4b26498aba58fcf875c2)
 * and includes this project's extension-free compatibility changes. The
 * shader tails are generated translations of the GPL-licensed forward
	 * shader bodies in RendererVitaForward.cpp. The first six programs derive
	 * from a local capture-manifest v2, with explicit Cg sampler semantics added
	 * where the GXM contract reserves non-dense texture units. The bounded static
	 * spotlight-gobo permutation derives from the shadow receiver body and adds
	 * one compile-time feature define. The skybox and renderer-owned scene post
	 * programs are small, directly authored Cg. The catalog contains no compiled
	 * GXP data.
 */

#include "impl/VitaGxmForwardShaderSources.h"

#include <cstring>
#include <cstdio>
#include <string>

namespace hpl
{
	namespace
	{
		static const char gVertexStageLeader[] =
			"#define VGL_IS_VERTEX_SHADER\n";
		static const char gFragmentStageLeader[] =
			"varying in float4 gl_FragCoord : WPOS;\n";
		static const char gStaticGoboFragmentStageLeader[] =
			"varying in float4 gl_FragCoord : WPOS;\n"
			"#define HPL_VITA_FORWARD_STATIC_GOBO 1\n";

		/* Shared, exact vitaGL GLSL-to-Cg compatibility preamble. */
		static const char gCompatibilityPrefix[] =
R"HPLCG(#define GL_ES 1
#define VITAGL
// HPL2 extension-free build: GL_FIXED attributes are rejected at the API boundary.
inline float4x4 vglMul(float4x4 M1, float4x4 M2) { return mul(M2, M1); }
inline float3x3 vglMul(float3x3 M1, float3x3 M2) { return mul(M2, M1); }
inline float2x2 vglMul(float2x2 M1, float2x2 M2) { return mul(M2, M1); }
inline float4x4 vglMul(float4x4 M, float v) { return v * M; }
inline float3x3 vglMul(float3x3 M, float v) { return v * M; }
inline float2x2 vglMul(float2x2 M, float v) { return v * M; }
inline float4x4 vglMul(float v, float4x4 M) { return M * v; }
inline float3x3 vglMul(float v, float3x3 M) { return M * v; }
inline float2x2 vglMul(float v, float2x2 M) { return M * v; }
inline float4 vglMul(float4x4 M, float4 v) { return mul(v, M); }
inline float3 vglMul(float3x3 M, float3 v) { return mul(v, M); }
inline float2 vglMul(float2x2 M, float2 v) { return mul(v, M); }
inline float4 vglMul(float4 v, float4x4 M) { return mul(M, v); }
inline float3 vglMul(float3 v, float3x3 M) { return mul(M, v); }
inline float2 vglMul(float2 v, float2x2 M) { return mul(M, v); }
inline float4 vglMul(float v1, float4 v2) { return v1 * v2; }
inline float3 vglMul(float v1, float3 v2) { return v1 * v2; }
inline float2 vglMul(float v1, float2 v2) { return v1 * v2; }
inline float vglMul(float v1, float v2) { return v1 * v2; }
inline float4 vglMul(float4 v1, float4 v2) { return v1 * v2; }
inline float3 vglMul(float3 v1, float3 v2) { return v1 * v2; }
inline float2 vglMul(float2 v1, float2 v2) { return v1 * v2; }
inline float4 vglMul(float4 v1, float v2) { return v1 * v2; }
inline float3 vglMul(float3 v1, float v2) { return v1 * v2; }
inline float2 vglMul(float2 v1, float v2) { return v1 * v2; }
inline int4 vglMul(int4 v1, int4 v2) { return v1 * v2; }
inline int3 vglMul(int3 v1, int3 v2) { return v1 * v2; }
inline int2 vglMul(int2 v1, int2 v2) { return v1 * v2; }
inline int4 vglMul(int v1, int4 v2) { return v1 * v2; }
inline int3 vglMul(int v1, int3 v2) { return v1 * v2; }
inline int2 vglMul(int v1, int2 v2) { return v1 * v2; }
inline int vglMul(int v1, int v2) { return v1 * v2; }
inline int4 vglMul(int4 v1, int v2) { return v1 * v2; }
inline int3 vglMul(int3 v1, int v2) { return v1 * v2; }
inline int2 vglMul(int2 v1, int v2) { return v1 * v2; }
inline int greaterThanEqual(int a, int b) { return (a >= b ? 1 : 0); }
inline int2 greaterThanEqual(int2 a, int2 b) { return int2(a.x >= b.x ? 1 : 0, a.y >= b.y ? 1 : 0); }
inline int3 greaterThanEqual(int3 a, int3 b) { return int3(a.x >= b.x ? 1 : 0, a.y >= b.y ? 1 : 0, a.z >= b.z ? 1 : 0); }
inline int4 greaterThanEqual(int4 a, int4 b) { return int4(a.x >= b.x ? 1 : 0, a.y >= b.y ? 1 : 0, a.z >= b.z ? 1 : 0, a.w >= b.w ? 1 : 0); }
inline int greaterThanEqual(float a, float b) { return (a >= b ? 1 : 0); }
inline int2 greaterThanEqual(float2 a, float2 b) { return int2(a.x >= b.x ? 1 : 0, a.y >= b.y ? 1 : 0); }
inline int3 greaterThanEqual(float3 a, float3 b) { return int3(a.x >= b.x ? 1 : 0, a.y >= b.y ? 1 : 0, a.z >= b.z ? 1 : 0); }
inline int4 greaterThanEqual(float4 a, float4 b) { return int4(a.x >= b.x ? 1 : 0, a.y >= b.y ? 1 : 0, a.z >= b.z ? 1 : 0, a.w >= b.w ? 1 : 0); }
inline int greaterThan(int a, int b) { return (a >= b ? 1 : 0); }
inline int2 greaterThan(int2 a, int2 b) { return int2(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0); }
inline int3 greaterThan(int3 a, int3 b) { return int3(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0, a.z > b.z ? 1 : 0); }
inline int4 greaterThan(int4 a, int4 b) { return int4(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0, a.z > b.z ? 1 : 0, a.w > b.w ? 1 : 0); }
inline int greaterThan(float a, float b) { return (a > b ? 1 : 0); }
inline int2 greaterThan(float2 a, float2 b) { return int2(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0); }
inline int3 greaterThan(float3 a, float3 b) { return int3(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0, a.z > b.z ? 1 : 0); }
inline int4 greaterThan(float4 a, float4 b) { return int4(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0, a.z > b.z ? 1 : 0, a.w > b.w ? 1 : 0); }
#define lessThan(x, y) greaterThanEqual(y, x)
#define lessThanEqual(x, y) greaterThan(y, x)
inline int equal(int a, int b) { return (a == b ? 1 : 0); }
inline int2 equal(int2 a, int2 b) { return int2(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0); }
inline int3 equal(int3 a, int3 b) { return int3(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0, a.z == b.z ? 1 : 0); }
inline int4 equal(int4 a, int4 b) { return int4(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0, a.z == b.z ? 1 : 0, a.w == b.w ? 1 : 0); }
inline int equal(float a, float b) { return (a == b ? 1 : 0); }
inline int2 equal(float2 a, float2 b) { return int2(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0); }
inline int3 equal(float3 a, float3 b) { return int3(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0, a.z == b.z ? 1 : 0); }
inline int4 equal(float4 a, float4 b) { return int4(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0, a.z == b.z ? 1 : 0, a.w == b.w ? 1 : 0); }
inline int notEqual(int a, int b) { return (a != b ? 1 : 0); }
inline int2 notEqual(int2 a, int2 b) { return int2(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0); }
inline int3 notEqual(int3 a, int3 b) { return int3(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0, a.z != b.z ? 1 : 0); }
inline int4 notEqual(int4 a, int4 b) { return int4(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0, a.z != b.z ? 1 : 0, a.w != b.w ? 1 : 0); }
inline int notEqual(float a, float b) { return (a != b ? 1 : 0); }
inline int2 notEqual(float2 a, float2 b) { return int2(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0); }
inline int3 notEqual(float3 a, float3 b) { return int3(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0, a.z != b.z ? 1 : 0); }
inline int4 notEqual(float4 a, float4 b) { return int4(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0, a.z != b.z ? 1 : 0, a.w != b.w ? 1 : 0); }
inline float4 texture2DProj(sampler2D s, float3 c) { return tex2Dproj(s, c); }
inline float4 texture2DProj(sampler2D s, float4 c) { return tex2Dproj(s, c.xyw); }
inline float4 texture2DProj(sampler2D s, float4 c, float b) { return tex2Dbias(s, float4(c.xy / c.w, 1, b)); }
inline float4 texture2DProj(sampler2D s, float3 c, float b) { return tex2Dbias(s, float4(c.xy / c.z, 1, b)); }
#define inversesqrt rsqrt
#define samplerCube samplerCUBE
inline float4 glslTexture2D(sampler2D x, float2 s) { return tex2D(x,s); }
inline float4 glslTexture2D(sampler2D x, float3 s) { return tex2D(x,s); }
inline float4 glslTexture2D(sampler2D x, float2 s, float b) { return tex2Dbias(x,float4(s,1,b)); }
inline float4 textureCube(samplerCUBE x, float3 s) { return texCUBE(x,s); }
inline float4 textureCube(samplerCUBE x, float4 s) { return texCUBE(x,s); }
inline float4 textureCube(samplerCUBE x, float3 s, float b) { return texCUBEbias(x,float4(s,b)); }
inline float4 texture2DLod(sampler2D x, float2 coord, float lod) { return tex2Dlod(x, float4(coord, 0.0f, lod)); }
#define dFdx(a) ddx(a)
#define dFdy(a) ddy(a)
#define s x
#define t y
#define st xy
#define ts yx
#define ss xx
#define tt yy
#define texture2D glslTexture2D
#define lowp
#define mediump
#define highp
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define mix(a,b,c) lerp(a,b,c)
inline float vgl_atan(float x, float y) { return atan2(x, y); }
inline float2 vgl_atan(float2 x, float2 y) { return atan2(x, y); }
inline float3 vgl_atan(float3 x, float3 y) { return atan2(x, y); }
inline float4 vgl_atan(float4 x, float4 y) { return atan2(x, y); }
inline float vgl_atan(float x) { return atan(x); }
inline float2 vgl_atan(float2 x) { return atan(x); }
inline float3 vgl_atan(float3 x) { return atan(x); }
inline float4 vgl_atan(float4 x) { return atan(x); }
#define atan vgl_atan
#define ivec2 int2
#define ivec3 int3
#define ivec4 int4
#define bvec2 bool2
#define bvec3 bool3
#define bvec4 bool4
#define fract(x) frac(x)
#define mod(x,y) fmod(x,y)
#define mat2 float2x2
#define mat3 float3x3
#define mat4 float4x4
#define matrix _matrix
#define Matrix _Matrix
#define sampler _sampler
#define vgl varying
#define POUT(x, y) \
	varying out x : CLP##y
#define FOUT(x, y) \
	varying out x : FOGC
#define COUT(x, y) \
	varying out x : COLOR##y
#define VOUT(x, y) \
	varying out x : TEXCOORD##y
#define FIN(x, y) \
	varying in x : FOGC
#define CIN(x, y) \
	varying in x : COLOR##y
#define VIN(x, y) \
	varying in x : TEXCOORD##y
#ifdef VGL_IS_VERTEX_SHADER
varying out float4 gl_Position : POSITION;
#else
varying out float4 gl_FragColor : COLOR;
#endif
)HPLCG";

		static const char gSolidVertexTail[] =
R"HPLCG(#define VGL_HAS_MVP
#define VGL_HAS_MV
#define VGL_HAS_NM
#ifdef VGL_HAS_MVP
uniform float4x4 gl_ModelViewProjectionMatrix;
#endif
#ifdef VGL_HAS_MV
uniform float4x4 gl_ModelViewMatrix;
#endif
#ifdef VGL_HAS_NM
uniform float3x3 gl_NormalMatrix;
#endif
vgl in    vec4 aPosition;
vgl in    vec3 aNormal;
vgl in    vec4 aColor;
vgl in    vec3 aTexCoord0;
vgl in    vec4 aTangent;
VOUT(vec2 vUv,0);
VOUT(vec3 vViewPosition,1);
VOUT(vec3 vViewNormal,2);
VOUT(vec3 vViewTangent,3);
VOUT(vec3 vViewBinormal,4);
VOUT(vec4 vVertexColor,5);
uniform mat4 uUvMatrix;
void main()
{
vec4 viewPosition= vglMul(gl_ModelViewMatrix,aPosition);
vec3 normal=normalize( vglMul(gl_NormalMatrix,aNormal));
vec3 tangent=normalize( vglMul(gl_NormalMatrix,aTangent.xyz));
vec3 binormal=normalize( vglMul(cross(normal,tangent),aTangent.w));
gl_Position= vglMul(gl_ModelViewProjectionMatrix,aPosition);
vUv=( vglMul(uUvMatrix,vec4(aTexCoord0,1.0))).xy;
vViewPosition=viewPosition.xyz;
vViewNormal=normal;
vViewTangent=tangent;
vViewBinormal=binormal;
vVertexColor=aColor;
}
)HPLCG";

		static const char gSolidFragmentTail[] =
R"HPLCG(#ifdef VGL_HAS_MVP
uniform float4x4 gl_ModelViewProjectionMatrix;
#endif
#ifdef VGL_HAS_MV
uniform float4x4 gl_ModelViewMatrix;
#endif
#ifdef VGL_HAS_NM
uniform float3x3 gl_NormalMatrix;
#endif
VIN(vec2 vUv, 0);
VIN(vec3 vViewPosition, 1);
VIN(vec3 vViewNormal, 2);
VIN(vec3 vViewTangent, 3);
VIN(vec3 vViewBinormal, 4);
VIN(vec4 vVertexColor, 5);
uniform sampler2D uDiffuseMap;
uniform sampler2D uNormalMap;
uniform sampler2D uSpecularMap;
uniform sampler2D uAuxMap;
uniform float uHasDiffuse;
uniform float uHasNormal;
uniform float uHasSpecular;
uniform float uAuxMode;
uniform float uIlluminationAmount;
uniform float uCoverage;
uniform float uEmissionOnly;
uniform vec3 uBoxAmbient;
uniform vec4 uLightPositionRadius0;
uniform vec4 uLightPositionRadius1;
uniform vec4 uLightPositionRadius2;
uniform vec4 uLightPositionRadius3;
uniform vec4 uLightColor0;
uniform vec4 uLightColor1;
uniform vec4 uLightColor2;
uniform vec4 uLightColor3;
uniform vec4 uLightDirectionCone0;
uniform vec4 uLightDirectionCone1;
uniform vec4 uLightDirectionCone2;
uniform vec4 uLightDirectionCone3;
uniform vec4 uLightFalloffModes;
uniform float uActiveLightCount;
uniform float uFogEnabled;
uniform vec2 uFogStartLength;
uniform vec4 uFogColor;
uniform float uFogFalloff;
uniform float uInverseGamma;
float EvaluateFalloff(float coordinate,float mode)
{
float start=0.0549019608;
float end=1.0039215686;
float scale=1.0;
if(mode>1.5)
{
start=0.9607843137;
end=0.9921568627;
scale=0.9882352941;
}
else if(mode>0.5)
{
start=0.7568627451;
end=0.9921568627;
}
float position=clamp((coordinate-start)/(end-start),0.0,1.0);
float envelope=1.0-position+ vglMul( vglMul( vglMul(0.5,position),
(1.0-position)),(1.0- vglMul(2.0,position)));
return  vglMul(scale,envelope);
}
vec3 EvaluateLight(vec4 positionRadius,vec4 lightColor,
vec4 directionCone,float packedFalloffMode,vec3 normal,vec3 eyeDirection,
vec3 diffuseColor,float specularAmount,float specularPower)
{
vec3 delta=positionRadius.xyz-vViewPosition;
float distanceToLight=length(delta);
vec3 lightDirection=delta/max(distanceToLight,0.0001);
vec3 scaledDelta= vglMul(delta,positionRadius.w);
float spotMode=floor(packedFalloffMode/3.0);
float radialMode=packedFalloffMode- vglMul(spotMode,3.0);
float attenuation=EvaluateFalloff(dot(scaledDelta,scaledDelta),radialMode);
if(directionCone.w>=0.0)
{
float coneLength=max(1.0-directionCone.w,0.0001);
float cone=clamp((dot(lightDirection,
normalize(directionCone.xyz))-directionCone.w)/coneLength,
0.0,1.0);
attenuation*=EvaluateFalloff(1.0-cone,spotMode);
}
vec3 lightingNormal=directionCone.w<-1.5
?normalize(vViewNormal):normal;
float diffuseAmount=max(dot(lightingNormal,lightDirection),0.0);
vec3 result= vglMul( vglMul( vglMul(diffuseColor,lightColor.rgb),diffuseAmount),attenuation);
if(specularAmount>0.0&&lightColor.a>0.0&&diffuseAmount>0.0)
{
vec3 halfDirection=normalize(lightDirection+eyeDirection);
float highlight=pow(max(dot(lightingNormal,halfDirection),0.0),
specularPower);
result+= vglMul( vglMul( vglMul( vglMul(lightColor.rgb,lightColor.a),specularAmount),
highlight),attenuation);
}
return result;
}
float EvaluateFogCurve(float linearFog)
{
if(linearFog<=0.0||linearFog>=1.0)return linearFog;
if(abs(uFogFalloff-1.0)<0.0001)return linearFog;
if(abs(uFogFalloff-0.5)<0.0001)return sqrt(linearFog);
return pow(linearFog,max(uFogFalloff,0.0001));
}
float FogAmount()
{
if(uFogEnabled<0.5)return 0.0;
float linearFog=clamp((-vViewPosition.z-uFogStartLength.x)/
max(uFogStartLength.y,0.0001),0.0,1.0);
return  vglMul(EvaluateFogCurve(linearFog),uFogColor.a);
}
void main()
{
vec4 diffuseSample=uHasDiffuse>0.5
?texture2D(uDiffuseMap,vUv):vec4(1.0);
diffuseSample*=vVertexColor;
if(uAuxMode>0.5&&uAuxMode<1.5&&
texture2D(uAuxMap,vUv).a<0.5)
discard;
if(uCoverage<0.999)
{
float dither=fract( vglMul(gl_FragCoord.x,0.754877666)+ vglMul(
gl_FragCoord.y,0.569840296));
if(dither>uCoverage)discard;
}
vec3 emission=vec3(0.0);
if(uAuxMode>1.5)
emission= vglMul(texture2D(uAuxMap,vUv).rgb,uIlluminationAmount);
float fog=FogAmount();
if(uEmissionOnly>0.5)
{
gl_FragColor=vec4( vglMul(emission,(1.0-fog)),1.0);
return;
}
vec3 normal=normalize(vViewNormal);
if(uHasNormal>0.5)
{
vec3 tangentNormal= vglMul(texture2D(uNormalMap,vUv).xyz,2.0)-1.0;
normal=normalize( vglMul(tangentNormal.x,vViewTangent)+ vglMul(
tangentNormal.y,vViewBinormal)+ vglMul(
tangentNormal.z,vViewNormal));
}
float specularAmount=0.0;
float specularPower=1.0;
if(uHasSpecular>0.5)
{
vec2 specular=texture2D(uSpecularMap,vUv).rg;
specularAmount=specular.r;
specularPower=exp2( vglMul(specular.g,10.0))+1.0;
}
vec3 surfaceDiffuse=diffuseSample.rgb;
vec3 eyeDirection=normalize(-vViewPosition);
vec3 light0=vec3(0.0);
if(uActiveLightCount>0.5)light0=EvaluateLight(uLightPositionRadius0,uLightColor0,
uLightDirectionCone0,uLightFalloffModes.x,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 light1=vec3(0.0);
if(uActiveLightCount>1.5)light1=EvaluateLight(uLightPositionRadius1,uLightColor1,
uLightDirectionCone1,uLightFalloffModes.y,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 light2=vec3(0.0);
if(uActiveLightCount>2.5)light2=EvaluateLight(uLightPositionRadius2,uLightColor2,
uLightDirectionCone2,uLightFalloffModes.z,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 light3=vec3(0.0);
if(uActiveLightCount>3.5)light3=EvaluateLight(uLightPositionRadius3,uLightColor3,
uLightDirectionCone3,uLightFalloffModes.w,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 litColor= vglMul(surfaceDiffuse,uBoxAmbient);
litColor+=light0+light1+light2+light3;
litColor+=emission;
litColor=mix(litColor,uFogColor.rgb,fog);
litColor=max(litColor,vec3(0.0));
if(abs(uInverseGamma-1.0)>0.0001)
litColor=pow(litColor,vec3(uInverseGamma));
gl_FragColor=vec4(litColor,diffuseSample.a);
}
)HPLCG";

		static const char gSolidShadowVertexTail[] =
R"HPLCG(#define VGL_HAS_MVP
#define VGL_HAS_MV
#define VGL_HAS_NM
#ifdef VGL_HAS_MVP
uniform float4x4 gl_ModelViewProjectionMatrix;
#endif
#ifdef VGL_HAS_MV
uniform float4x4 gl_ModelViewMatrix;
#endif
#ifdef VGL_HAS_NM
uniform float3x3 gl_NormalMatrix;
#endif
vgl in    vec4 aPosition;
vgl in    vec3 aNormal;
vgl in    vec4 aColor;
vgl in    vec3 aTexCoord0;
vgl in    vec4 aTangent;
VOUT(vec2 vUv,0);
VOUT(vec3 vViewPosition,1);
VOUT(vec3 vViewNormal,2);
VOUT(vec3 vViewTangent,3);
VOUT(vec3 vViewBinormal,4);
VOUT(vec4 vVertexColor,5);
VOUT(vec4 vShadowCoord,6);
uniform mat4 uShadowViewProjection;
uniform mat4 uUvMatrix;
void main()
{
vec4 viewPosition= vglMul(gl_ModelViewMatrix,aPosition);
vec3 normal=normalize( vglMul(gl_NormalMatrix,aNormal));
vec3 tangent=normalize( vglMul(gl_NormalMatrix,aTangent.xyz));
vec3 binormal=normalize( vglMul(cross(normal,tangent),aTangent.w));
gl_Position= vglMul(gl_ModelViewProjectionMatrix,aPosition);
vUv=( vglMul(uUvMatrix,vec4(aTexCoord0,1.0))).xy;
vViewPosition=viewPosition.xyz;
vViewNormal=normal;
vViewTangent=tangent;
vViewBinormal=binormal;
vVertexColor=aColor;
vShadowCoord= vglMul(uShadowViewProjection,viewPosition);
}
)HPLCG";

		static const char gSolidShadowFragmentTail[] =
R"HPLCG(#ifdef VGL_HAS_MVP
uniform float4x4 gl_ModelViewProjectionMatrix;
#endif
#ifdef VGL_HAS_MV
uniform float4x4 gl_ModelViewMatrix;
#endif
#ifdef VGL_HAS_NM
uniform float3x3 gl_NormalMatrix;
#endif
VIN(vec2 vUv, 0);
VIN(vec3 vViewPosition, 1);
VIN(vec3 vViewNormal, 2);
VIN(vec3 vViewTangent, 3);
VIN(vec3 vViewBinormal, 4);
VIN(vec4 vVertexColor, 5);
uniform sampler2D uDiffuseMap;
uniform sampler2D uNormalMap;
uniform sampler2D uSpecularMap;
uniform sampler2D uAuxMap;
VIN(vec4 vShadowCoord, 6);
uniform sampler2D uShadowMap : TEXUNIT4;
#if defined(HPL_VITA_FORWARD_STATIC_GOBO)
uniform sampler2D uGoboMap : TEXUNIT7;
#endif
uniform float uShadowActive;
uniform float uShadowLightIndex;
uniform float uHasDiffuse;
uniform float uHasNormal;
uniform float uHasSpecular;
uniform float uAuxMode;
uniform float uIlluminationAmount;
uniform float uCoverage;
uniform float uEmissionOnly;
uniform vec3 uBoxAmbient;
uniform vec4 uLightPositionRadius0;
uniform vec4 uLightPositionRadius1;
uniform vec4 uLightPositionRadius2;
uniform vec4 uLightPositionRadius3;
uniform vec4 uLightColor0;
uniform vec4 uLightColor1;
uniform vec4 uLightColor2;
uniform vec4 uLightColor3;
uniform vec4 uLightDirectionCone0;
uniform vec4 uLightDirectionCone1;
uniform vec4 uLightDirectionCone2;
uniform vec4 uLightDirectionCone3;
uniform vec4 uLightFalloffModes;
uniform float uActiveLightCount;
uniform float uFogEnabled;
uniform vec2 uFogStartLength;
uniform vec4 uFogColor;
uniform float uFogFalloff;
uniform float uInverseGamma;
float EvaluateFalloff(float coordinate,float mode)
{
float start=0.0549019608;
float end=1.0039215686;
float scale=1.0;
if(mode>1.5)
{
start=0.9607843137;
end=0.9921568627;
scale=0.9882352941;
}
else if(mode>0.5)
{
start=0.7568627451;
end=0.9921568627;
}
float position=clamp((coordinate-start)/(end-start),0.0,1.0);
float envelope=1.0-position+ vglMul( vglMul( vglMul(0.5,position),
(1.0-position)),(1.0- vglMul(2.0,position)));
return  vglMul(scale,envelope);
}
vec3 EvaluateLight(vec4 positionRadius,vec4 lightColor,
vec4 directionCone,float packedFalloffMode,vec3 normal,vec3 eyeDirection,
vec3 diffuseColor,float specularAmount,float specularPower)
{
vec3 delta=positionRadius.xyz-vViewPosition;
float distanceToLight=length(delta);
vec3 lightDirection=delta/max(distanceToLight,0.0001);
vec3 scaledDelta= vglMul(delta,positionRadius.w);
float spotMode=floor(packedFalloffMode/3.0);
float radialMode=packedFalloffMode- vglMul(spotMode,3.0);
float attenuation=EvaluateFalloff(dot(scaledDelta,scaledDelta),radialMode);
if(directionCone.w>=0.0)
{
float coneLength=max(1.0-directionCone.w,0.0001);
float cone=clamp((dot(lightDirection,
normalize(directionCone.xyz))-directionCone.w)/coneLength,
0.0,1.0);
attenuation*=EvaluateFalloff(1.0-cone,spotMode);
}
vec3 lightingNormal=directionCone.w<-1.5
?normalize(vViewNormal):normal;
float diffuseAmount=max(dot(lightingNormal,lightDirection),0.0);
vec3 result= vglMul( vglMul( vglMul(diffuseColor,lightColor.rgb),diffuseAmount),attenuation);
if(specularAmount>0.0&&lightColor.a>0.0&&diffuseAmount>0.0)
{
vec3 halfDirection=normalize(lightDirection+eyeDirection);
float highlight=pow(max(dot(lightingNormal,halfDirection),0.0),
specularPower);
result+= vglMul( vglMul( vglMul( vglMul(lightColor.rgb,lightColor.a),specularAmount),
highlight),attenuation);
}
return result;
}
float EvaluateFogCurve(float linearFog)
{
if(linearFog<=0.0||linearFog>=1.0)return linearFog;
if(abs(uFogFalloff-1.0)<0.0001)return linearFog;
if(abs(uFogFalloff-0.5)<0.0001)return sqrt(linearFog);
return pow(linearFog,max(uFogFalloff,0.0001));
}
float FogAmount()
{
if(uFogEnabled<0.5)return 0.0;
float linearFog=clamp((-vViewPosition.z-uFogStartLength.x)/
max(uFogStartLength.y,0.0001),0.0,1.0);
return  vglMul(EvaluateFogCurve(linearFog),uFogColor.a);
}
float DecodeShadowDepth(vec2 encodedDepth)
{
return dot(encodedDepth,vec2(1.0,1.0/255.0));
}
float CompareShadowDepth(vec2 uv,float receiverDepth)
{
float storedDepth=DecodeShadowDepth(texture2D(uShadowMap,uv).rg);
return receiverDepth<=storedDepth+0.00005?1.0:0.0;
}
float ShadowVisibility()
{
if(uShadowActive<=0.0||vShadowCoord.w<=0.0)return 1.0;
vec3 projected=vShadowCoord.xyz/vShadowCoord.w;
if(projected.x<=0.0||projected.x>=1.0||
projected.y<=0.0||projected.y>=1.0||
projected.z<=0.0||projected.z>=1.0)
return 1.0;
float visibility=0.0;
visibility+=CompareShadowDepth(projected.xy+vec2(-0.001953125,-0.001953125),projected.z);
visibility+=CompareShadowDepth(projected.xy+vec2(0.001953125,-0.001953125),projected.z);
visibility+=CompareShadowDepth(projected.xy+vec2(-0.001953125,0.001953125),projected.z);
visibility+=CompareShadowDepth(projected.xy+vec2(0.001953125,0.001953125),projected.z);
visibility*=0.25;
return 1.0- vglMul(uShadowActive,1.0-visibility);
}
#if defined(HPL_VITA_FORWARD_STATIC_GOBO)
vec3 GoboProjectionColor()
{
if(vShadowCoord.w<=0.0)return vec3(0.0);
vec3 projected=vShadowCoord.xyz/vShadowCoord.w;
if(projected.x<=0.0||projected.x>=1.0||
projected.y<=0.0||projected.y>=1.0||
projected.z<=0.0||projected.z>=1.0)
return vec3(0.0);
return texture2DProj(uGoboMap,vShadowCoord).rgb;
}
#endif
void main()
{
vec4 diffuseSample=uHasDiffuse>0.5
?texture2D(uDiffuseMap,vUv):vec4(1.0);
diffuseSample*=vVertexColor;
if(uAuxMode>0.5&&uAuxMode<1.5&&
texture2D(uAuxMap,vUv).a<0.5)
discard;
if(uCoverage<0.999)
{
float dither=fract( vglMul(gl_FragCoord.x,0.754877666)+ vglMul(
gl_FragCoord.y,0.569840296));
if(dither>uCoverage)discard;
}
vec3 emission=vec3(0.0);
if(uAuxMode>1.5)
emission= vglMul(texture2D(uAuxMap,vUv).rgb,uIlluminationAmount);
float fog=FogAmount();
if(uEmissionOnly>0.5)
{
gl_FragColor=vec4( vglMul(emission,(1.0-fog)),1.0);
return;
}
vec3 normal=normalize(vViewNormal);
if(uHasNormal>0.5)
{
vec3 tangentNormal= vglMul(texture2D(uNormalMap,vUv).xyz,2.0)-1.0;
normal=normalize( vglMul(tangentNormal.x,vViewTangent)+ vglMul(
tangentNormal.y,vViewBinormal)+ vglMul(
tangentNormal.z,vViewNormal));
}
float specularAmount=0.0;
float specularPower=1.0;
if(uHasSpecular>0.5)
{
vec2 specular=texture2D(uSpecularMap,vUv).rg;
specularAmount=specular.r;
specularPower=exp2( vglMul(specular.g,10.0))+1.0;
}
vec3 surfaceDiffuse=diffuseSample.rgb;
vec3 eyeDirection=normalize(-vViewPosition);
vec3 light0=vec3(0.0);
if(uActiveLightCount>0.5)light0=EvaluateLight(uLightPositionRadius0,uLightColor0,
uLightDirectionCone0,uLightFalloffModes.x,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 light1=vec3(0.0);
if(uActiveLightCount>1.5)light1=EvaluateLight(uLightPositionRadius1,uLightColor1,
uLightDirectionCone1,uLightFalloffModes.y,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 light2=vec3(0.0);
if(uActiveLightCount>2.5)light2=EvaluateLight(uLightPositionRadius2,uLightColor2,
uLightDirectionCone2,uLightFalloffModes.z,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 light3=vec3(0.0);
if(uActiveLightCount>3.5)light3=EvaluateLight(uLightPositionRadius3,uLightColor3,
uLightDirectionCone3,uLightFalloffModes.w,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
float shadow=ShadowVisibility();
vec3 selectedLightModulation=vec3(shadow);
#if defined(HPL_VITA_FORWARD_STATIC_GOBO)
selectedLightModulation*=GoboProjectionColor();
#endif
if(uShadowLightIndex<0.5)light0*=selectedLightModulation;
else if(uShadowLightIndex<1.5)light1*=selectedLightModulation;
else if(uShadowLightIndex<2.5)light2*=selectedLightModulation;
else light3*=selectedLightModulation;
vec3 litColor= vglMul(surfaceDiffuse,uBoxAmbient);
litColor+=light0+light1+light2+light3;
litColor+=emission;
litColor=mix(litColor,uFogColor.rgb,fog);
litColor=max(litColor,vec3(0.0));
if(abs(uInverseGamma-1.0)>0.0001)
litColor=pow(litColor,vec3(uInverseGamma));
gl_FragColor=vec4(litColor,diffuseSample.a);
}
)HPLCG";

		static const char gShadowCasterVertexTail[] =
R"HPLCG(#define VGL_HAS_MVP
#ifdef VGL_HAS_MVP
uniform float4x4 gl_ModelViewProjectionMatrix;
#endif
#ifdef VGL_HAS_MV
uniform float4x4 gl_ModelViewMatrix;
#endif
#ifdef VGL_HAS_NM
uniform float3x3 gl_NormalMatrix;
#endif
vgl in    vec4 aPosition;
vgl in    vec3 aTexCoord0;
VOUT(vec2 vUv,0);
uniform mat4 uUvMatrix;
void main()
{
gl_Position= vglMul(gl_ModelViewProjectionMatrix,aPosition);
vUv=( vglMul(uUvMatrix,vec4(aTexCoord0,1.0))).xy;
}
)HPLCG";

		static const char gShadowCasterFragmentTail[] =
R"HPLCG(#ifdef VGL_HAS_MVP
uniform float4x4 gl_ModelViewProjectionMatrix;
#endif
#ifdef VGL_HAS_MV
uniform float4x4 gl_ModelViewMatrix;
#endif
#ifdef VGL_HAS_NM
uniform float3x3 gl_NormalMatrix;
#endif
VIN(vec2 vUv, 0);
uniform sampler2D uAlphaMap;
uniform float uHasAlpha;
uniform float uCoverage;
vec2 EncodeShadowDepth(float depth)
{
vec2 encoded=fract( vglMul(vec2(1.0,255.0),depth));
encoded.x-=encoded.y/255.0;
return encoded;
}
void main()
{
if(uHasAlpha>0.5&&texture2D(uAlphaMap,vUv).a<0.5)
discard;
if(uCoverage<0.999)
{
float dither=fract( vglMul(gl_FragCoord.x,0.754877666)+ vglMul(
gl_FragCoord.y,0.569840296));
if(dither>uCoverage)discard;
}
gl_FragColor=vec4(EncodeShadowDepth(
min(gl_FragCoord.z,0.999999)),0.0,1.0);
}
)HPLCG";

		static const char gSolidCubeFragmentTail[] =
R"HPLCG(#ifdef VGL_HAS_MVP
uniform float4x4 gl_ModelViewProjectionMatrix;
#endif
#ifdef VGL_HAS_MV
uniform float4x4 gl_ModelViewMatrix;
#endif
#ifdef VGL_HAS_NM
uniform float3x3 gl_NormalMatrix;
#endif
VIN(vec2 vUv, 0);
VIN(vec3 vViewPosition, 1);
VIN(vec3 vViewNormal, 2);
VIN(vec3 vViewTangent, 3);
VIN(vec3 vViewBinormal, 4);
VIN(vec4 vVertexColor, 5);
uniform sampler2D uDiffuseMap;
uniform sampler2D uNormalMap;
uniform sampler2D uSpecularMap;
uniform sampler2D uAuxMap;
uniform samplerCube uCubeMap : TEXUNIT5;
uniform float uHasCubeMap;
uniform float uHasCubeMapAlpha;
uniform vec2 uFresnelBiasPower;
uniform mat4 uInverseViewRotation;
uniform float uHasDiffuse;
uniform float uHasNormal;
uniform float uHasSpecular;
uniform float uAuxMode;
uniform float uIlluminationAmount;
uniform float uCoverage;
uniform float uEmissionOnly;
uniform vec3 uBoxAmbient;
uniform vec4 uLightPositionRadius0;
uniform vec4 uLightPositionRadius1;
uniform vec4 uLightPositionRadius2;
uniform vec4 uLightPositionRadius3;
uniform vec4 uLightColor0;
uniform vec4 uLightColor1;
uniform vec4 uLightColor2;
uniform vec4 uLightColor3;
uniform vec4 uLightDirectionCone0;
uniform vec4 uLightDirectionCone1;
uniform vec4 uLightDirectionCone2;
uniform vec4 uLightDirectionCone3;
uniform vec4 uLightFalloffModes;
uniform float uActiveLightCount;
uniform float uFogEnabled;
uniform vec2 uFogStartLength;
uniform vec4 uFogColor;
uniform float uFogFalloff;
uniform float uInverseGamma;
float EvaluateFalloff(float coordinate,float mode)
{
float start=0.0549019608;
float end=1.0039215686;
float scale=1.0;
if(mode>1.5)
{
start=0.9607843137;
end=0.9921568627;
scale=0.9882352941;
}
else if(mode>0.5)
{
start=0.7568627451;
end=0.9921568627;
}
float position=clamp((coordinate-start)/(end-start),0.0,1.0);
float envelope=1.0-position+ vglMul( vglMul( vglMul(0.5,position),
(1.0-position)),(1.0- vglMul(2.0,position)));
return  vglMul(scale,envelope);
}
vec3 EvaluateLight(vec4 positionRadius,vec4 lightColor,
vec4 directionCone,float packedFalloffMode,vec3 normal,vec3 eyeDirection,
vec3 diffuseColor,float specularAmount,float specularPower)
{
vec3 delta=positionRadius.xyz-vViewPosition;
float distanceToLight=length(delta);
vec3 lightDirection=delta/max(distanceToLight,0.0001);
vec3 scaledDelta= vglMul(delta,positionRadius.w);
float spotMode=floor(packedFalloffMode/3.0);
float radialMode=packedFalloffMode- vglMul(spotMode,3.0);
float attenuation=EvaluateFalloff(dot(scaledDelta,scaledDelta),radialMode);
if(directionCone.w>=0.0)
{
float coneLength=max(1.0-directionCone.w,0.0001);
float cone=clamp((dot(lightDirection,
normalize(directionCone.xyz))-directionCone.w)/coneLength,
0.0,1.0);
attenuation*=EvaluateFalloff(1.0-cone,spotMode);
}
vec3 lightingNormal=directionCone.w<-1.5
?normalize(vViewNormal):normal;
float diffuseAmount=max(dot(lightingNormal,lightDirection),0.0);
vec3 result= vglMul( vglMul( vglMul(diffuseColor,lightColor.rgb),diffuseAmount),attenuation);
if(specularAmount>0.0&&lightColor.a>0.0&&diffuseAmount>0.0)
{
vec3 halfDirection=normalize(lightDirection+eyeDirection);
float highlight=pow(max(dot(lightingNormal,halfDirection),0.0),
specularPower);
result+= vglMul( vglMul( vglMul( vglMul(lightColor.rgb,lightColor.a),specularAmount),
highlight),attenuation);
}
return result;
}
float EvaluateFogCurve(float linearFog)
{
if(linearFog<=0.0||linearFog>=1.0)return linearFog;
if(abs(uFogFalloff-1.0)<0.0001)return linearFog;
if(abs(uFogFalloff-0.5)<0.0001)return sqrt(linearFog);
return pow(linearFog,max(uFogFalloff,0.0001));
}
float FogAmount()
{
if(uFogEnabled<0.5)return 0.0;
float linearFog=clamp((-vViewPosition.z-uFogStartLength.x)/
max(uFogStartLength.y,0.0001),0.0,1.0);
return  vglMul(EvaluateFogCurve(linearFog),uFogColor.a);
}
void main()
{
vec4 diffuseSample=uHasDiffuse>0.5
?texture2D(uDiffuseMap,vUv):vec4(1.0);
diffuseSample*=vVertexColor;
if(uAuxMode>0.5&&uAuxMode<1.5&&
texture2D(uAuxMap,vUv).a<0.5)
discard;
if(uCoverage<0.999)
{
float dither=fract( vglMul(gl_FragCoord.x,0.754877666)+ vglMul(
gl_FragCoord.y,0.569840296));
if(dither>uCoverage)discard;
}
vec3 emission=vec3(0.0);
if(uAuxMode>1.5)
emission= vglMul(texture2D(uAuxMap,vUv).rgb,uIlluminationAmount);
float fog=FogAmount();
if(uEmissionOnly>0.5)
{
gl_FragColor=vec4( vglMul(emission,(1.0-fog)),1.0);
return;
}
vec3 normal=normalize(vViewNormal);
if(uHasNormal>0.5)
{
vec3 tangentNormal= vglMul(texture2D(uNormalMap,vUv).xyz,2.0)-1.0;
normal=normalize( vglMul(tangentNormal.x,vViewTangent)+ vglMul(
tangentNormal.y,vViewBinormal)+ vglMul(
tangentNormal.z,vViewNormal));
}
float specularAmount=0.0;
float specularPower=1.0;
if(uHasSpecular>0.5)
{
vec2 specular=texture2D(uSpecularMap,vUv).rg;
specularAmount=specular.r;
specularPower=exp2( vglMul(specular.g,10.0))+1.0;
}
vec3 surfaceDiffuse=diffuseSample.rgb;
vec3 eyeDirection=normalize(-vViewPosition);
if(uHasCubeMap>0.5)
{
vec3 cameraSpaceEye=normalize(vViewPosition);
vec3 envUv=reflect(cameraSpaceEye,normal);
envUv=( vglMul(uInverseViewRotation,vec4(envUv,1.0))).xyz;
vec3 reflectionColor=textureCube(uCubeMap,envUv).rgb;
if(uHasCubeMapAlpha>0.5)
reflectionColor*=texture2D(uAuxMap,vUv).a;
float eyeDotNormal=max(dot(-cameraSpaceEye,normal),0.0);
float facing=1.0-eyeDotNormal;
float fresnel=max(uFresnelBiasPower.x+ vglMul(
(1.0-uFresnelBiasPower.x),pow(facing,
max(uFresnelBiasPower.y,0.0001))),0.0);
surfaceDiffuse+= vglMul(reflectionColor,fresnel);
}
vec3 light0=vec3(0.0);
if(uActiveLightCount>0.5)light0=EvaluateLight(uLightPositionRadius0,uLightColor0,
uLightDirectionCone0,uLightFalloffModes.x,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 light1=vec3(0.0);
if(uActiveLightCount>1.5)light1=EvaluateLight(uLightPositionRadius1,uLightColor1,
uLightDirectionCone1,uLightFalloffModes.y,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 light2=vec3(0.0);
if(uActiveLightCount>2.5)light2=EvaluateLight(uLightPositionRadius2,uLightColor2,
uLightDirectionCone2,uLightFalloffModes.z,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 light3=vec3(0.0);
if(uActiveLightCount>3.5)light3=EvaluateLight(uLightPositionRadius3,uLightColor3,
uLightDirectionCone3,uLightFalloffModes.w,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 litColor= vglMul(surfaceDiffuse,uBoxAmbient);
litColor+=light0+light1+light2+light3;
litColor+=emission;
litColor=mix(litColor,uFogColor.rgb,fog);
litColor=max(litColor,vec3(0.0));
if(abs(uInverseGamma-1.0)>0.0001)
litColor=pow(litColor,vec3(uInverseGamma));
gl_FragColor=vec4(litColor,diffuseSample.a);
}
)HPLCG";

		static const char gSolidShadowCubeFragmentTail[] =
R"HPLCG(#ifdef VGL_HAS_MVP
uniform float4x4 gl_ModelViewProjectionMatrix;
#endif
#ifdef VGL_HAS_MV
uniform float4x4 gl_ModelViewMatrix;
#endif
#ifdef VGL_HAS_NM
uniform float3x3 gl_NormalMatrix;
#endif
VIN(vec2 vUv, 0);
VIN(vec3 vViewPosition, 1);
VIN(vec3 vViewNormal, 2);
VIN(vec3 vViewTangent, 3);
VIN(vec3 vViewBinormal, 4);
VIN(vec4 vVertexColor, 5);
uniform sampler2D uDiffuseMap;
uniform sampler2D uNormalMap;
uniform sampler2D uSpecularMap;
uniform sampler2D uAuxMap;
uniform samplerCube uCubeMap : TEXUNIT5;
uniform float uHasCubeMap;
uniform float uHasCubeMapAlpha;
uniform vec2 uFresnelBiasPower;
uniform mat4 uInverseViewRotation;
VIN(vec4 vShadowCoord, 6);
uniform sampler2D uShadowMap : TEXUNIT4;
uniform float uShadowActive;
uniform float uShadowLightIndex;
uniform float uHasDiffuse;
uniform float uHasNormal;
uniform float uHasSpecular;
uniform float uAuxMode;
uniform float uIlluminationAmount;
uniform float uCoverage;
uniform float uEmissionOnly;
uniform vec3 uBoxAmbient;
uniform vec4 uLightPositionRadius0;
uniform vec4 uLightPositionRadius1;
uniform vec4 uLightPositionRadius2;
uniform vec4 uLightPositionRadius3;
uniform vec4 uLightColor0;
uniform vec4 uLightColor1;
uniform vec4 uLightColor2;
uniform vec4 uLightColor3;
uniform vec4 uLightDirectionCone0;
uniform vec4 uLightDirectionCone1;
uniform vec4 uLightDirectionCone2;
uniform vec4 uLightDirectionCone3;
uniform vec4 uLightFalloffModes;
uniform float uActiveLightCount;
uniform float uFogEnabled;
uniform vec2 uFogStartLength;
uniform vec4 uFogColor;
uniform float uFogFalloff;
uniform float uInverseGamma;
float EvaluateFalloff(float coordinate,float mode)
{
float start=0.0549019608;
float end=1.0039215686;
float scale=1.0;
if(mode>1.5)
{
start=0.9607843137;
end=0.9921568627;
scale=0.9882352941;
}
else if(mode>0.5)
{
start=0.7568627451;
end=0.9921568627;
}
float position=clamp((coordinate-start)/(end-start),0.0,1.0);
float envelope=1.0-position+ vglMul( vglMul( vglMul(0.5,position),
(1.0-position)),(1.0- vglMul(2.0,position)));
return  vglMul(scale,envelope);
}
vec3 EvaluateLight(vec4 positionRadius,vec4 lightColor,
vec4 directionCone,float packedFalloffMode,vec3 normal,vec3 eyeDirection,
vec3 diffuseColor,float specularAmount,float specularPower)
{
vec3 delta=positionRadius.xyz-vViewPosition;
float distanceToLight=length(delta);
vec3 lightDirection=delta/max(distanceToLight,0.0001);
vec3 scaledDelta= vglMul(delta,positionRadius.w);
float spotMode=floor(packedFalloffMode/3.0);
float radialMode=packedFalloffMode- vglMul(spotMode,3.0);
float attenuation=EvaluateFalloff(dot(scaledDelta,scaledDelta),radialMode);
if(directionCone.w>=0.0)
{
float coneLength=max(1.0-directionCone.w,0.0001);
float cone=clamp((dot(lightDirection,
normalize(directionCone.xyz))-directionCone.w)/coneLength,
0.0,1.0);
attenuation*=EvaluateFalloff(1.0-cone,spotMode);
}
vec3 lightingNormal=directionCone.w<-1.5
?normalize(vViewNormal):normal;
float diffuseAmount=max(dot(lightingNormal,lightDirection),0.0);
vec3 result= vglMul( vglMul( vglMul(diffuseColor,lightColor.rgb),diffuseAmount),attenuation);
if(specularAmount>0.0&&lightColor.a>0.0&&diffuseAmount>0.0)
{
vec3 halfDirection=normalize(lightDirection+eyeDirection);
float highlight=pow(max(dot(lightingNormal,halfDirection),0.0),
specularPower);
result+= vglMul( vglMul( vglMul( vglMul(lightColor.rgb,lightColor.a),specularAmount),
highlight),attenuation);
}
return result;
}
float EvaluateFogCurve(float linearFog)
{
if(linearFog<=0.0||linearFog>=1.0)return linearFog;
if(abs(uFogFalloff-1.0)<0.0001)return linearFog;
if(abs(uFogFalloff-0.5)<0.0001)return sqrt(linearFog);
return pow(linearFog,max(uFogFalloff,0.0001));
}
float FogAmount()
{
if(uFogEnabled<0.5)return 0.0;
float linearFog=clamp((-vViewPosition.z-uFogStartLength.x)/
max(uFogStartLength.y,0.0001),0.0,1.0);
return  vglMul(EvaluateFogCurve(linearFog),uFogColor.a);
}
float DecodeShadowDepth(vec2 encodedDepth)
{
return dot(encodedDepth,vec2(1.0,1.0/255.0));
}
float CompareShadowDepth(vec2 uv,float receiverDepth)
{
float storedDepth=DecodeShadowDepth(texture2D(uShadowMap,uv).rg);
return receiverDepth<=storedDepth+0.00005?1.0:0.0;
}
float ShadowVisibility()
{
if(uShadowActive<=0.0||vShadowCoord.w<=0.0)return 1.0;
vec3 projected=vShadowCoord.xyz/vShadowCoord.w;
if(projected.x<=0.0||projected.x>=1.0||
projected.y<=0.0||projected.y>=1.0||
projected.z<=0.0||projected.z>=1.0)
return 1.0;
float visibility=0.0;
visibility+=CompareShadowDepth(projected.xy+vec2(-0.001953125,-0.001953125),projected.z);
visibility+=CompareShadowDepth(projected.xy+vec2(0.001953125,-0.001953125),projected.z);
visibility+=CompareShadowDepth(projected.xy+vec2(-0.001953125,0.001953125),projected.z);
visibility+=CompareShadowDepth(projected.xy+vec2(0.001953125,0.001953125),projected.z);
visibility*=0.25;
return 1.0- vglMul(uShadowActive,1.0-visibility);
}
void main()
{
vec4 diffuseSample=uHasDiffuse>0.5
?texture2D(uDiffuseMap,vUv):vec4(1.0);
diffuseSample*=vVertexColor;
if(uAuxMode>0.5&&uAuxMode<1.5&&
texture2D(uAuxMap,vUv).a<0.5)
discard;
if(uCoverage<0.999)
{
float dither=fract( vglMul(gl_FragCoord.x,0.754877666)+ vglMul(
gl_FragCoord.y,0.569840296));
if(dither>uCoverage)discard;
}
vec3 emission=vec3(0.0);
if(uAuxMode>1.5)
emission= vglMul(texture2D(uAuxMap,vUv).rgb,uIlluminationAmount);
float fog=FogAmount();
if(uEmissionOnly>0.5)
{
gl_FragColor=vec4( vglMul(emission,(1.0-fog)),1.0);
return;
}
vec3 normal=normalize(vViewNormal);
if(uHasNormal>0.5)
{
vec3 tangentNormal= vglMul(texture2D(uNormalMap,vUv).xyz,2.0)-1.0;
normal=normalize( vglMul(tangentNormal.x,vViewTangent)+ vglMul(
tangentNormal.y,vViewBinormal)+ vglMul(
tangentNormal.z,vViewNormal));
}
float specularAmount=0.0;
float specularPower=1.0;
if(uHasSpecular>0.5)
{
vec2 specular=texture2D(uSpecularMap,vUv).rg;
specularAmount=specular.r;
specularPower=exp2( vglMul(specular.g,10.0))+1.0;
}
vec3 surfaceDiffuse=diffuseSample.rgb;
vec3 eyeDirection=normalize(-vViewPosition);
if(uHasCubeMap>0.5)
{
vec3 cameraSpaceEye=normalize(vViewPosition);
vec3 envUv=reflect(cameraSpaceEye,normal);
envUv=( vglMul(uInverseViewRotation,vec4(envUv,1.0))).xyz;
vec3 reflectionColor=textureCube(uCubeMap,envUv).rgb;
if(uHasCubeMapAlpha>0.5)
reflectionColor*=texture2D(uAuxMap,vUv).a;
float eyeDotNormal=max(dot(-cameraSpaceEye,normal),0.0);
float facing=1.0-eyeDotNormal;
float fresnel=max(uFresnelBiasPower.x+ vglMul(
(1.0-uFresnelBiasPower.x),pow(facing,
max(uFresnelBiasPower.y,0.0001))),0.0);
surfaceDiffuse+= vglMul(reflectionColor,fresnel);
}
vec3 light0=vec3(0.0);
if(uActiveLightCount>0.5)light0=EvaluateLight(uLightPositionRadius0,uLightColor0,
uLightDirectionCone0,uLightFalloffModes.x,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 light1=vec3(0.0);
if(uActiveLightCount>1.5)light1=EvaluateLight(uLightPositionRadius1,uLightColor1,
uLightDirectionCone1,uLightFalloffModes.y,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 light2=vec3(0.0);
if(uActiveLightCount>2.5)light2=EvaluateLight(uLightPositionRadius2,uLightColor2,
uLightDirectionCone2,uLightFalloffModes.z,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
vec3 light3=vec3(0.0);
if(uActiveLightCount>3.5)light3=EvaluateLight(uLightPositionRadius3,uLightColor3,
uLightDirectionCone3,uLightFalloffModes.w,normal,eyeDirection,surfaceDiffuse,
specularAmount,specularPower);
float shadow=ShadowVisibility();
if(uShadowLightIndex<0.5)light0*=shadow;
else if(uShadowLightIndex<1.5)light1*=shadow;
else if(uShadowLightIndex<2.5)light2*=shadow;
else light3*=shadow;
vec3 litColor= vglMul(surfaceDiffuse,uBoxAmbient);
litColor+=light0+light1+light2+light3;
litColor+=emission;
litColor=mix(litColor,uFogColor.rgb,fog);
litColor=max(litColor,vec3(0.0));
if(abs(uInverseGamma-1.0)>0.0001)
litColor=pow(litColor,vec3(uInverseGamma));
gl_FragColor=vec4(litColor,diffuseSample.a);
}
)HPLCG";

		static const char gTranslucentVertexTail[] =
R"HPLCG(#define VGL_HAS_MVP
#define VGL_HAS_MV
#ifdef VGL_HAS_MVP
uniform float4x4 gl_ModelViewProjectionMatrix;
#endif
#ifdef VGL_HAS_MV
uniform float4x4 gl_ModelViewMatrix;
#endif
#ifdef VGL_HAS_NM
uniform float3x3 gl_NormalMatrix;
#endif
vgl in    vec4 aPosition;
vgl in    vec4 aColor;
vgl in    vec3 aTexCoord0;
VOUT(vec2 vUv,0);
VOUT(vec3 vViewPosition,1);
VOUT(vec4 vVertexColor,2);
void main()
{
vec4 viewPosition= vglMul(gl_ModelViewMatrix,aPosition);
gl_Position= vglMul(gl_ModelViewProjectionMatrix,aPosition);
vUv=aTexCoord0.xy;
vViewPosition=viewPosition.xyz;
vVertexColor=aColor;
}
)HPLCG";

		static const char gTranslucentFragmentTail[] =
R"HPLCG(#ifdef VGL_HAS_MVP
uniform float4x4 gl_ModelViewProjectionMatrix;
#endif
#ifdef VGL_HAS_MV
uniform float4x4 gl_ModelViewMatrix;
#endif
#ifdef VGL_HAS_NM
uniform float3x3 gl_NormalMatrix;
#endif
VIN(vec2 vUv, 0);
VIN(vec3 vViewPosition, 1);
VIN(vec4 vVertexColor, 2);
uniform sampler2D uDiffuseMap;
uniform float uHasDiffuse;
uniform float uAlpha;
uniform float uBlendMode;
uniform float uCoverage;
uniform float uFogEnabled;
uniform vec2 uFogStartLength;
uniform vec4 uFogColor;
uniform float uFogFalloff;
uniform float uInverseGamma;
float EvaluateFogCurve(float linearFog)
{
if(linearFog<=0.0||linearFog>=1.0)return linearFog;
if(abs(uFogFalloff-1.0)<0.0001)return linearFog;
if(abs(uFogFalloff-0.5)<0.0001)return sqrt(linearFog);
return pow(linearFog,max(uFogFalloff,0.0001));
}
void main()
{
vec4 color=uHasDiffuse>0.5
?texture2D(uDiffuseMap,vUv):vec4(1.0);
color*=vVertexColor;
color.rgb=max(color.rgb,vec3(0.0));
if(abs(uInverseGamma-1.0)>0.0001)
color.rgb=pow(color.rgb,vec3(uInverseGamma));
if(uCoverage<0.999)
{
float dither=fract( vglMul(gl_FragCoord.x,0.754877666)+ vglMul(
gl_FragCoord.y,0.569840296));
if(dither>uCoverage)discard;
}
float visibility=1.0;
if(uFogEnabled>0.5)
{
float linearFog=clamp((-vViewPosition.z-uFogStartLength.x)/
max(uFogStartLength.y,0.0001),0.0,1.0);
float fog= vglMul(EvaluateFogCurve(linearFog),
uFogColor.a);
visibility=1.0-fog;
}
float finalAlpha= vglMul(uAlpha,visibility);
if(uBlendMode<1.5)
{
color.rgb*=finalAlpha;
}
else if(uBlendMode<2.5)
{
color.rgb+= vglMul((vec3(1.0)-color.rgb),(1.0-finalAlpha));
}
else if(uBlendMode<3.5)
{
color.rgb= vglMul(color.rgb,finalAlpha)+ vglMul(
vec3(0.5),(1.0-finalAlpha));
}
else if(uBlendMode<4.5)
{
color.a*=finalAlpha;
}
else
{
color*=finalAlpha;
}
gl_FragColor=color;
}
)HPLCG";

		/*
		 * Unlike the six translated forward permutations, this compact shader is
		 * authored directly in Cg and therefore needs no vitaGL compatibility
		 * prefix. Explicit input semantics keep its strict GXM reflection stable.
		 */
		static const char gSkyBoxVertexSource[] =
R"HPLSKY(void main(
float4 aPosition : POSITION,
float3 aTexCoord0 : TEXCOORD0,
uniform float4x4 gl_ModelViewProjectionMatrix,
out float4 gl_Position : POSITION,
out float3 vCubeDirection : TEXCOORD0)
{
gl_Position=mul(aPosition,gl_ModelViewProjectionMatrix);
vCubeDirection=aTexCoord0;
}
)HPLSKY";

		static const char gSkyBoxFragmentSource[] =
R"HPLSKY(float4 main(
float3 vCubeDirection : TEXCOORD0,
uniform samplerCUBE uSkyBoxMap,
uniform float4 uSkyBoxColor,
uniform float uInverseGamma) : COLOR
{
float4 color=texCUBE(uSkyBoxMap,normalize(vCubeDirection));
color*=uSkyBoxColor;
color.rgb=max(color.rgb,float3(0.0f));
if(abs(uInverseGamma-1.0f)>0.0001f)
color.rgb=pow(color.rgb,float3(uInverseGamma));
return color;
}
)HPLSKY";

		/* Shared full-screen transform for all renderer-owned post passes. */
		static const char gPostVertexSource[] =
R"HPLPOST(void main(
float4 aPosition : POSITION,
float3 aTexCoord0 : TEXCOORD0,
uniform float4x4 gl_ModelViewProjectionMatrix,
out float4 gl_Position : POSITION,
out float2 vTexCoord : TEXCOORD0)
{
gl_Position=mul(aPosition,gl_ModelViewProjectionMatrix);
vTexCoord=aTexCoord0.xy;
}
)HPLPOST";

		/*
		 * Keep the historical program name for cache/catalog compatibility, but do
		 * not high-pass the image. With bilinear sampling, taps one source texel
		 * from the quarter-resolution pixel centre cover the complete 4x4 source
		 * footprint and avoid a square threshold edge around small light sources.
		 */
		static const char gBloomThresholdFragmentSource[] =
R"HPLPOST(uniform sampler2D uSceneMap : TEXUNIT0;
uniform float2 uSourceTexel;
float4 main(float2 vTexCoord : TEXCOORD0) : COLOR
{
float2 sampleOffset=uSourceTexel;
float4 color=(tex2D(uSceneMap,vTexCoord+float2(-sampleOffset.x,-sampleOffset.y))+
tex2D(uSceneMap,vTexCoord+float2(sampleOffset.x,-sampleOffset.y))+
tex2D(uSceneMap,vTexCoord+float2(-sampleOffset.x,sampleOffset.y))+
tex2D(uSceneMap,vTexCoord+float2(sampleOffset.x,sampleOffset.y)))*0.25f;
return float4(color.rgb,1.0f);
}
)HPLPOST";

		/* One horizontal/vertical pair of the retail/Android bloom kernel. */
		static const char gBloomBlurFragmentSource[] =
R"HPLPOST(uniform sampler2D uBlurMap : TEXUNIT0;
uniform float2 uTexelStep;
float4 main(float2 vTexCoord : TEXCOORD0) : COLOR
{
float3 color=tex2D(uBlurMap,vTexCoord-uTexelStep*2.5f).rgb*0.25f;
color+=tex2D(uBlurMap,vTexCoord-uTexelStep*0.75f).rgb*0.3f;
color+=tex2D(uBlurMap,vTexCoord).rgb*0.5f;
color+=tex2D(uBlurMap,vTexCoord+uTexelStep*0.75f).rgb*0.3f;
color+=tex2D(uBlurMap,vTexCoord+uTexelStep*2.5f).rgb*0.25f;
return float4(color/1.6f,1.0f);
}
)HPLPOST";

static const char gSceneCompositeFragmentSource[] =
R"HPLPOST(uniform sampler2D uSceneMap : TEXUNIT0;
uniform float uInverseGamma;
float3 ApplyFastGamma(float3 linearColor)
{
/* The final pass covers all 960x544 pixels. A general three-channel pow is
 * disproportionately expensive on SGX543; interpolate between exact cheap
 * anchor exponents over the complete 0.3..2.0 authored gamma-slider range. */
float exponent=clamp(uInverseGamma,0.5f,4.0f);
if(abs(exponent-1.0f)<=0.0001f)return linearColor;
if(exponent<=1.0f)
return lerp(sqrt(linearColor),linearColor,exponent*2.0f-1.0f);
float3 squared=linearColor*linearColor;
if(exponent<=2.0f)
return lerp(linearColor,squared,exponent-1.0f);
float3 cubed=squared*linearColor;
if(exponent<=3.0f)
return lerp(squared,cubed,exponent-2.0f);
return lerp(cubed,squared*squared,exponent-3.0f);
}
float4 main(float2 vTexCoord : TEXCOORD0) : COLOR
{
float4 scene=tex2D(uSceneMap,vTexCoord);
float3 linearColor=max(scene.rgb,float3(0.0f));
float3 outputColor=ApplyFastGamma(linearColor);
return float4(outputColor,scene.a);
}
)HPLPOST";

		/*
		 * Gameplay screen effects are fused into a single display composite.  The
		 * authored insanity maps retain the desktop deformation character. Radial
		 * blur pairs the authored five-tap kernel into a normalized three-sample
		 * bilinear approximation, and the authored 256x1 sepia lookup is sampled
		 * through an equivalent height-one 2D GXM texture.
		 */
		static const char gSceneEffectsCompositeFragmentSource[] =
R"HPLPOST(uniform sampler2D uSceneMap : TEXUNIT0;
uniform sampler2D uAmpMap0 : TEXUNIT1;
uniform sampler2D uAmpMap1 : TEXUNIT2;
uniform sampler2D uZoomMap : TEXUNIT3;
uniform sampler2D uSepiaMap : TEXUNIT4;
uniform float uInverseGamma;
uniform float2 uSceneTexel;
uniform float2 uDistortionTimeBlend;
uniform float2 uDistortionAlpha;
uniform float2 uRadialBlur;
uniform float uSepiaAmount;
float3 ApplyFastGamma(float3 linearColor)
{
/* Match the inexpensive bounded transfer in the ordinary composite. */
float exponent=clamp(uInverseGamma,0.5f,4.0f);
if(abs(exponent-1.0f)<=0.0001f)return linearColor;
if(exponent<=1.0f)
return lerp(sqrt(linearColor),linearColor,exponent*2.0f-1.0f);
float3 squared=linearColor*linearColor;
if(exponent<=2.0f)
return lerp(linearColor,squared,exponent-1.0f);
float3 cubed=squared*linearColor;
if(exponent<=3.0f)
return lerp(squared,cubed,exponent-2.0f);
return lerp(cubed,squared*squared,exponent-3.0f);
}
float3 SampleScene(float2 uv)
{
return max(tex2D(uSceneMap,uv).rgb,float3(0.0f));
}
float2 ResolveSceneUv(float2 sourceUv,float2 safeMin,float2 safeMax)
{
sourceUv=clamp(sourceUv,safeMin,safeMax);
float2 uv=sourceUv;
if(uDistortionAlpha.x>0.0001f||uDistortionAlpha.y>0.0001f)
{
float3 amp=tex2D(uAmpMap0,sourceUv).rgb*(1.0f-uDistortionTimeBlend.y)+
tex2D(uAmpMap1,sourceUv).rgb*uDistortionTimeBlend.y;
amp*=uDistortionAlpha.x*0.04f;
float3 zoom=tex2D(uZoomMap,sourceUv).rgb;
float aspectScale=uSceneTexel.x/uSceneTexel.y;
uv+=(zoom.xy-float2(0.5f))*2.0f*0.6f*zoom.z*uDistortionAlpha.y*
float2(aspectScale,1.0f);
float2 sinUv=float2(uv.x/aspectScale,uv.y)*0.6f;
uv.x+=sin(uDistortionTimeBlend.x+sinUv.y)*amp.x*aspectScale;
uv.y+=sin(uDistortionTimeBlend.x+sinUv.x*1.83f)*amp.y;
}
return clamp(uv,safeMin,safeMax);
}
float4 main(float2 vTexCoord : TEXCOORD0) : COLOR
{
float2 safeMin=uSceneTexel*0.5f;
float2 safeMax=float2(1.0f)-safeMin;
float2 centerUv=ResolveSceneUv(vTexCoord,safeMin,safeMax);
float3 linearColor;
if(uRadialBlur.x>0.0001f)
{
float2 pixelDelta=(float2(0.5f)-vTexCoord)/uSceneTexel;
float pixelDistance=max(length(pixelDelta),0.0001f);
float distanceFromCenter=max(0.0f,pixelDistance*2.0f*uSceneTexel.x-
uRadialBlur.y);
float2 blurStep=(pixelDelta/pixelDistance)*distanceFromCenter*
uRadialBlur.x/uSceneTexel.x*uSceneTexel;
/* Pair each side's authored 0.1 outer and 0.2 inner taps into one
 * bilinear sample at two thirds of the radius. The normalized 5:3:3
 * weights preserve total energy and the original kernel's first moment. */
float2 pairedStep=blurStep*0.6666666667f;
linearColor=SampleScene(clamp(centerUv-pairedStep,safeMin,safeMax))*
0.2727272727f;
linearColor+=SampleScene(centerUv)*0.4545454545f;
linearColor+=SampleScene(clamp(centerUv+pairedStep,safeMin,safeMax))*
0.2727272727f;
}
else
{
linearColor=SampleScene(centerUv);
}
if(uSepiaAmount>0.0001f)
{
float3 sepia=float3(tex2D(uSepiaMap,float2(saturate(linearColor.x),0.5f)).x,
tex2D(uSepiaMap,float2(saturate(linearColor.y),0.5f)).y,
tex2D(uSepiaMap,float2(saturate(linearColor.z),0.5f)).z);
linearColor=linearColor*(1.0f-uSepiaAmount)+sepia*uSepiaAmount;
}
float3 outputColor=ApplyFastGamma(max(linearColor,float3(0.0f)));
return float4(outputColor,1.0f);
}
)HPLPOST";

		/*
		 * Accumulate the authored insanity result into persistent linear
		 * history. Source alpha drives fixed-function alpha blending, reproducing
		 * the desktop recurrence without sampling the render target being written.
		 * Radial blur, sepia and gamma remain in the later display composite.
		 */
		static const char gImageTrailAccumFragmentSource[] =
R"HPLPOST(uniform sampler2D uSceneMap : TEXUNIT0;
uniform sampler2D uAmpMap0 : TEXUNIT1;
uniform sampler2D uAmpMap1 : TEXUNIT2;
uniform sampler2D uZoomMap : TEXUNIT3;
uniform float2 uSceneTexel;
uniform float2 uDistortionTimeBlend;
uniform float2 uDistortionAlpha;
uniform float uSourceAlpha;
float4 main(float2 vTexCoord : TEXCOORD0) : COLOR
{
float2 safeMin=uSceneTexel*0.5f;
float2 safeMax=float2(1.0f)-safeMin;
float2 uv=vTexCoord;
if(uDistortionAlpha.x>0.0001f||uDistortionAlpha.y>0.0001f)
{
float3 amp=tex2D(uAmpMap0,vTexCoord).rgb*(1.0f-uDistortionTimeBlend.y)+
tex2D(uAmpMap1,vTexCoord).rgb*uDistortionTimeBlend.y;
amp*=uDistortionAlpha.x*0.04f;
float3 zoom=tex2D(uZoomMap,vTexCoord).rgb;
float aspectScale=uSceneTexel.x/uSceneTexel.y;
uv+=(zoom.xy-float2(0.5f))*2.0f*0.6f*zoom.z*uDistortionAlpha.y*
float2(aspectScale,1.0f);
float2 sinUv=float2(uv.x/aspectScale,uv.y)*0.6f;
uv.x+=sin(uDistortionTimeBlend.x+sinUv.y)*amp.x*aspectScale;
uv.y+=sin(uDistortionTimeBlend.x+sinUv.x*1.83f)*amp.y;
}
uv=clamp(uv,safeMin,safeMax);
float3 scene=tex2D(uSceneMap,uv).rgb;
float3 linearColor=max(scene,float3(0.0f));
return float4(linearColor,saturate(uSourceAlpha));
}
)HPLPOST";

		enum eUniqueSource
		{
			eUniqueSource_FixedSolidVertex,
			eUniqueSource_FixedSolidFragment,
			eUniqueSource_FixedSolidFastLightMathFragment,
			eUniqueSource_FixedSharedDiffuseAlphaFragment,
			eUniqueSource_FixedLitDecalFragment,
			eUniqueSource_SolidVertex,
			eUniqueSource_SolidFragment,
			eUniqueSource_SolidShadowVertex,
			eUniqueSource_SolidShadowFragment,
			eUniqueSource_ShadowCasterVertex,
			eUniqueSource_ShadowCasterFragment,
			eUniqueSource_SolidCubeFragment,
			eUniqueSource_SolidShadowCubeFragment,
			eUniqueSource_TranslucentVertex,
			eUniqueSource_TranslucentFragment,
			eUniqueSource_TranslucentAddFragment,
			eUniqueSource_SkyBoxVertex,
			eUniqueSource_SkyBoxFragment,
			eUniqueSource_PostVertex,
			eUniqueSource_BloomThresholdFragment,
			eUniqueSource_BloomBlurFragment,
			eUniqueSource_SceneCompositeFragment,
			eUniqueSource_SolidShadowGoboFragment,
			eUniqueSource_SceneEffectsCompositeFragment,
			eUniqueSource_ImageTrailAccumFragment,
			eUniqueSource_LitDecalShadowFragment,
			eUniqueSource_LitDecalShadowGoboFragment,
			eUniqueSource_Count
		};

		struct cSourcePieces
		{
			const char *mpStageLeader;
			const char *mpTail;
			bool mbUseCompatibilityPrefix;
		};

		static const cSourcePieces gvSourcePieces[eUniqueSource_Count] = {
			{ gVertexStageLeader, gSolidVertexTail, true },
			{ gFragmentStageLeader, gSolidFragmentTail, true },
			{ gFragmentStageLeader, gSolidFragmentTail, true },
			{ gFragmentStageLeader, gSolidFragmentTail, true },
			{ gFragmentStageLeader, gSolidFragmentTail, true },
			{ gVertexStageLeader, gSolidVertexTail, true },
			{ gFragmentStageLeader, gSolidFragmentTail, true },
			{ gVertexStageLeader, gSolidShadowVertexTail, true },
			{ gFragmentStageLeader, gSolidShadowFragmentTail, true },
			{ gVertexStageLeader, gShadowCasterVertexTail, true },
			{ gFragmentStageLeader, gShadowCasterFragmentTail, true },
			{ gFragmentStageLeader, gSolidCubeFragmentTail, true },
			{ gFragmentStageLeader, gSolidShadowCubeFragmentTail, true },
			{ gVertexStageLeader, gTranslucentVertexTail, true },
			{ gFragmentStageLeader, gTranslucentFragmentTail, true },
			{ gFragmentStageLeader, gTranslucentFragmentTail, true },
			{ NULL, gSkyBoxVertexSource, false },
			{ NULL, gSkyBoxFragmentSource, false },
			{ NULL, gPostVertexSource, false },
			{ NULL, gBloomThresholdFragmentSource, false },
			{ NULL, gBloomBlurFragmentSource, false },
			{ NULL, gSceneCompositeFragmentSource, false },
			{ gStaticGoboFragmentStageLeader, gSolidShadowFragmentTail, true },
			{ NULL, gSceneEffectsCompositeFragmentSource, false },
			{ NULL, gImageTrailAccumFragmentSource, false },
			{ gFragmentStageLeader, gSolidShadowFragmentTail, true },
			{ gStaticGoboFragmentStageLeader, gSolidShadowFragmentTail, true },
		};

		static const eUniqueSource
			gvProgramSourceSlots[eVitaGxmForwardProgram_Count][2] = {
			{ eUniqueSource_FixedSolidVertex,
				eUniqueSource_FixedSolidFragment },
			{ eUniqueSource_SolidShadowVertex, eUniqueSource_SolidShadowFragment },
			{ eUniqueSource_ShadowCasterVertex, eUniqueSource_ShadowCasterFragment },
			{ eUniqueSource_SolidVertex, eUniqueSource_SolidCubeFragment },
			{ eUniqueSource_SolidShadowVertex, eUniqueSource_SolidShadowCubeFragment },
			{ eUniqueSource_TranslucentVertex, eUniqueSource_TranslucentFragment },
			{ eUniqueSource_SkyBoxVertex, eUniqueSource_SkyBoxFragment },
			{ eUniqueSource_PostVertex,
				eUniqueSource_BloomThresholdFragment },
			{ eUniqueSource_PostVertex, eUniqueSource_BloomBlurFragment },
			{ eUniqueSource_PostVertex,
				eUniqueSource_SceneCompositeFragment },
			{ eUniqueSource_SolidShadowVertex,
				eUniqueSource_SolidShadowGoboFragment },
			{ eUniqueSource_PostVertex,
				eUniqueSource_SceneEffectsCompositeFragment },
			{ eUniqueSource_PostVertex,
				eUniqueSource_ImageTrailAccumFragment },
			{ eUniqueSource_FixedSolidVertex,
				eUniqueSource_FixedLitDecalFragment },
			{ eUniqueSource_SolidShadowVertex,
				eUniqueSource_LitDecalShadowFragment },
			{ eUniqueSource_SolidShadowVertex,
				eUniqueSource_LitDecalShadowGoboFragment },
			{ eUniqueSource_FixedSolidVertex,
				eUniqueSource_FixedSharedDiffuseAlphaFragment },
			{ eUniqueSource_TranslucentVertex,
				eUniqueSource_TranslucentAddFragment },
			{ eUniqueSource_FixedSolidVertex,
				eUniqueSource_FixedSolidFastLightMathFragment },
		};

		static const cVitaGxmForwardShaderSourceIdentity
			gvExpectedIdentities[eVitaGxmForwardProgram_Count][2] = {
			{ { 9151u, UINT64_C(0xa6101d7ef247a1c1) },
			  { 12108u, UINT64_C(0x506ab9a2752d6f8a) } },
			{ { 9529u, UINT64_C(0xf2a140f1bddcc767) },
			  { 16128u, UINT64_C(0x0189d7acc864d24a) } },
			{ { 8798u, UINT64_C(0x533657a0f4aadf1f) },
			  { 9098u, UINT64_C(0xf21244a9f276da4c) } },
			{ { 9408u, UINT64_C(0x5a1254b86658551c) },
			  { 14919u, UINT64_C(0x90caa813b40e3a8d) } },
			{ { 9529u, UINT64_C(0xf2a140f1bddcc767) },
			  { 16207u, UINT64_C(0x75201d240340355b) } },
			{ { 8950u, UINT64_C(0x8a141fc03593ffe8) },
			  { 10129u, UINT64_C(0xd06b81036da55395) } },
			{ { 280u, UINT64_C(0x42eb10507178fca0) },
			  { 368u, UINT64_C(0x535512771fea8c99) } },
			{ { 273u, UINT64_C(0x02e45c8f700c7e56) },
			  { 477u, UINT64_C(0xb33be309f521ec1c) } },
			{ { 273u, UINT64_C(0x02e45c8f700c7e56) },
			  { 441u, UINT64_C(0x704c30eed36980b0) } },
			{ { 273u, UINT64_C(0x02e45c8f700c7e56) },
			  { 1004u, UINT64_C(0x53a2936876620a54) } },
			{ { 9529u, UINT64_C(0xf2a140f1bddcc767) },
			  { 16378u, UINT64_C(0xaa9012b598e1fc2d) } },
			{ { 273u, UINT64_C(0x02e45c8f700c7e56) },
			  { 3176u, UINT64_C(0x81d06619dc065403) } },
			{ { 273u, UINT64_C(0x02e45c8f700c7e56) },
			  { 1156u, UINT64_C(0x2fa60e0aa3e34ddb) } },
			{ { 9151u, UINT64_C(0xa6101d7ef247a1c1) },
			  { 12141u, UINT64_C(0x1a55f903ef5ff365) } },
			{ { 9529u, UINT64_C(0xf2a140f1bddcc767) },
			  { 16161u, UINT64_C(0xe8d4b2b3cb11c075) } },
			{ { 9529u, UINT64_C(0xf2a140f1bddcc767) },
			  { 16411u, UINT64_C(0xf701a28396fe21f8) } },
			{ { 9151u, UINT64_C(0xa6101d7ef247a1c1) },
			  { 11760u, UINT64_C(0x17465628e35555df) } },
			{ { 8950u, UINT64_C(0x8a141fc03593ffe8) },
			  { 9809u, UINT64_C(0xe2cba49a074ef2a6) } },
			{ { 9151u, UINT64_C(0xa6101d7ef247a1c1) },
			  { 12200u, UINT64_C(0xfe87ef940a3a3f0a) } },
		};

		bool ReplaceSingleSourceText(std::string& asSource,
			const char *apNeedle, const char *apReplacement)
		{
			const std::string::size_type position = asSource.find(apNeedle);
			if(position == std::string::npos) return false;
			if(asSource.find(apNeedle, position + 1) != std::string::npos)
				return false;
			asSource.replace(position, std::strlen(apNeedle), apReplacement);
			return true;
		}

		bool SpecializeFixedOneLightVertex(std::string& asSource)
		{
			/* The retail Vita policy never enables normal/specular maps. Avoid
			 * fetching or transforming a tangent, and carry only the four values
			 * consumed by the matching fixed fragment program. Dormant shadow and
			 * cubemap permutations retain the complete captured vertex ABI. */
			return ReplaceSingleSourceText(asSource,
				"vgl in    vec4 aTangent;\n", "") &&
				ReplaceSingleSourceText(asSource,
					"VOUT(vec3 vViewTangent,3);\n"
					"VOUT(vec3 vViewBinormal,4);\n"
					"VOUT(vec4 vVertexColor,5);",
					"VOUT(vec4 vVertexColor,3);") &&
				ReplaceSingleSourceText(asSource,
					"vec3 tangent=normalize( vglMul(gl_NormalMatrix,aTangent.xyz));\n",
					"") &&
				ReplaceSingleSourceText(asSource,
					"vec3 binormal=normalize( vglMul(cross(normal,tangent),aTangent.w));\n",
					"") &&
				ReplaceSingleSourceText(asSource,
					"vViewTangent=tangent;\n", "") &&
				ReplaceSingleSourceText(asSource,
					"vViewBinormal=binormal;\n", "");
		}

		bool SpecializeFixedOneLightFragment(std::string& asSource)
		{
			/* One direct light, vertex normals, and diffuse/aux material maps are
			 * immutable Vita policy. Remove the dead tangent basis, normal/specular
			 * samplers, specular eye vector/pow path, and light slots one through
			 * three. Alpha test, coverage, illumination, fog, gamma, authored
			 * falloff, point/spot cones, and the zero-light ambient path stay exact. */
			return ReplaceSingleSourceText(asSource,
				"VIN(vec3 vViewTangent, 3);\n"
				"VIN(vec3 vViewBinormal, 4);\n"
				"VIN(vec4 vVertexColor, 5);",
				"VIN(vec4 vVertexColor, 3);") &&
				ReplaceSingleSourceText(asSource,
					"uniform sampler2D uNormalMap;\n"
					"uniform sampler2D uSpecularMap;\n"
					"uniform sampler2D uAuxMap;",
					"uniform sampler2D uAuxMap : TEXUNIT3;") &&
				ReplaceSingleSourceText(asSource,
					"uniform float uHasNormal;\n"
					"uniform float uHasSpecular;\n", "") &&
				ReplaceSingleSourceText(asSource,
					"uniform vec4 uLightPositionRadius0;\n"
					"uniform vec4 uLightPositionRadius1;\n"
					"uniform vec4 uLightPositionRadius2;\n"
					"uniform vec4 uLightPositionRadius3;\n"
					"uniform vec4 uLightColor0;\n"
					"uniform vec4 uLightColor1;\n"
					"uniform vec4 uLightColor2;\n"
					"uniform vec4 uLightColor3;\n"
					"uniform vec4 uLightDirectionCone0;\n"
					"uniform vec4 uLightDirectionCone1;\n"
					"uniform vec4 uLightDirectionCone2;\n"
					"uniform vec4 uLightDirectionCone3;",
					"uniform vec4 uLightPositionRadius0;\n"
					"uniform vec4 uLightColor0;\n"
					"uniform vec4 uLightDirectionCone0;") &&
				ReplaceSingleSourceText(asSource,
					"vec4 directionCone,float packedFalloffMode,vec3 normal,vec3 eyeDirection,\n"
					"vec3 diffuseColor,float specularAmount,float specularPower)",
					"vec4 directionCone,float packedFalloffMode,vec3 diffuseColor)") &&
				ReplaceSingleSourceText(asSource,
					"vec3 lightingNormal=directionCone.w<-1.5\n"
					"?normalize(vViewNormal):normal;",
					"vec3 lightingNormal=normalize(vViewNormal);") &&
				ReplaceSingleSourceText(asSource,
					"if(specularAmount>0.0&&lightColor.a>0.0&&diffuseAmount>0.0)\n"
					"{\n"
					"vec3 halfDirection=normalize(lightDirection+eyeDirection);\n"
					"float highlight=pow(max(dot(lightingNormal,halfDirection),0.0),\n"
					"specularPower);\n"
					"result+= vglMul( vglMul( vglMul( vglMul(lightColor.rgb,lightColor.a),specularAmount),\n"
					"highlight),attenuation);\n"
					"}\n", "") &&
				ReplaceSingleSourceText(asSource,
					"vec3 normal=normalize(vViewNormal);\n"
					"if(uHasNormal>0.5)\n"
					"{\n"
					"vec3 tangentNormal= vglMul(texture2D(uNormalMap,vUv).xyz,2.0)-1.0;\n"
					"normal=normalize( vglMul(tangentNormal.x,vViewTangent)+ vglMul(\n"
					"tangentNormal.y,vViewBinormal)+ vglMul(\n"
					"tangentNormal.z,vViewNormal));\n"
					"}\n"
					"float specularAmount=0.0;\n"
					"float specularPower=1.0;\n"
					"if(uHasSpecular>0.5)\n"
					"{\n"
					"vec2 specular=texture2D(uSpecularMap,vUv).rg;\n"
					"specularAmount=specular.r;\n"
					"specularPower=exp2( vglMul(specular.g,10.0))+1.0;\n"
					"}\n"
					"vec3 surfaceDiffuse=diffuseSample.rgb;\n"
					"vec3 eyeDirection=normalize(-vViewPosition);\n"
					"vec3 light0=vec3(0.0);\n"
					"if(uActiveLightCount>0.5)light0=EvaluateLight(uLightPositionRadius0,uLightColor0,\n"
					"uLightDirectionCone0,uLightFalloffModes.x,normal,eyeDirection,surfaceDiffuse,\n"
					"specularAmount,specularPower);\n"
					"vec3 light1=vec3(0.0);\n"
					"if(uActiveLightCount>1.5)light1=EvaluateLight(uLightPositionRadius1,uLightColor1,\n"
					"uLightDirectionCone1,uLightFalloffModes.y,normal,eyeDirection,surfaceDiffuse,\n"
					"specularAmount,specularPower);\n"
					"vec3 light2=vec3(0.0);\n"
					"if(uActiveLightCount>2.5)light2=EvaluateLight(uLightPositionRadius2,uLightColor2,\n"
					"uLightDirectionCone2,uLightFalloffModes.z,normal,eyeDirection,surfaceDiffuse,\n"
					"specularAmount,specularPower);\n"
					"vec3 light3=vec3(0.0);\n"
					"if(uActiveLightCount>3.5)light3=EvaluateLight(uLightPositionRadius3,uLightColor3,\n"
					"uLightDirectionCone3,uLightFalloffModes.w,normal,eyeDirection,surfaceDiffuse,\n"
					"specularAmount,specularPower);\n"
					"vec3 litColor= vglMul(surfaceDiffuse,uBoxAmbient);\n"
					"litColor+=light0+light1+light2+light3;",
					"vec3 surfaceDiffuse=diffuseSample.rgb;\n"
					"vec3 light0=vec3(0.0);\n"
					"if(uActiveLightCount>0.5)light0=EvaluateLight(uLightPositionRadius0,uLightColor0,\n"
					"uLightDirectionCone0,uLightFalloffModes.x,surfaceDiffuse);\n"
					"vec3 litColor= vglMul(surfaceDiffuse,uBoxAmbient);\n"
					"litColor+=light0;");
		}

		bool SpecializeFastOneLightMathFragment(std::string& asSource)
		{
			/* Preserve the fixed one-light equation while sharing one squared-distance
			 * dot product between vector normalization and radial attenuation. The
			 * original emits length (dot + square root), a guarded vector divide, and
			 * another dot after scaling delta by inverse radius. This form replaces
			 * those with one dot, one reciprocal square root, and scalar multiplies.
			 * max(distanceSquared, 1e-8) exactly matches the original 1e-4 distance
			 * floor before squaring, including a zero delta. */
			return ReplaceSingleSourceText(asSource,
				"vec3 delta=positionRadius.xyz-vViewPosition;\n"
				"float distanceToLight=length(delta);\n"
				"vec3 lightDirection=delta/max(distanceToLight,0.0001);\n"
				"vec3 scaledDelta= vglMul(delta,positionRadius.w);\n"
				"float spotMode=floor(packedFalloffMode/3.0);\n"
				"float radialMode=packedFalloffMode- vglMul(spotMode,3.0);\n"
				"float attenuation=EvaluateFalloff(dot(scaledDelta,scaledDelta),radialMode);",
				"vec3 delta=positionRadius.xyz-vViewPosition;\n"
				"float distanceSquared=dot(delta,delta);\n"
				"float inverseDistance=inversesqrt(max(distanceSquared,0.00000001));\n"
				"vec3 lightDirection= vglMul(delta,inverseDistance);\n"
				"float spotMode=floor(packedFalloffMode/3.0);\n"
				"float radialMode=packedFalloffMode- vglMul(spotMode,3.0);\n"
				"float radiusSquared= vglMul(positionRadius.w,positionRadius.w);\n"
				"float attenuation=EvaluateFalloff( vglMul(distanceSquared,radiusSquared),radialMode);");
		}

		bool SpecializeSharedDiffuseAlphaFragment(std::string& asSource)
		{
			/* This permutation is selected only when the exact same texture object
			 * supplies both diffuse color and the alpha-test mask. Preserve the raw
			 * texture alpha before vertex-color modulation, matching the original
			 * independent auxiliary sample exactly, and statically remove every aux
			 * and emission reference so the compiler cannot retain a second texture
			 * fetch behind a dynamic uniform branch. */
			return ReplaceSingleSourceText(asSource,
				"uniform sampler2D uAuxMap : TEXUNIT3;\n", "") &&
				ReplaceSingleSourceText(asSource,
					"uniform float uAuxMode;\n"
					"uniform float uIlluminationAmount;\n", "") &&
				ReplaceSingleSourceText(asSource,
					"uniform float uEmissionOnly;\n", "") &&
				ReplaceSingleSourceText(asSource,
					"diffuseSample*=vVertexColor;\n"
					"if(uAuxMode>0.5&&uAuxMode<1.5&&\n"
					"texture2D(uAuxMap,vUv).a<0.5)\n"
					"discard;",
					"float sharedAlpha=diffuseSample.a;\n"
					"diffuseSample*=vVertexColor;\n"
					"if(sharedAlpha<0.5)discard;") &&
				ReplaceSingleSourceText(asSource,
					"vec3 emission=vec3(0.0);\n"
					"if(uAuxMode>1.5)\n"
					"emission= vglMul(texture2D(uAuxMap,vUv).rgb,uIlluminationAmount);\n",
					"") &&
				ReplaceSingleSourceText(asSource,
					"if(uEmissionOnly>0.5)\n"
					"{\n"
					"gl_FragColor=vec4( vglMul(emission,(1.0-fog)),1.0);\n"
					"return;\n"
					"}\n", "") &&
				ReplaceSingleSourceText(asSource,
					"litColor+=emission;\n", "");
		}

		bool SpecializeTranslucentAddFragment(std::string& asSource)
		{
			/* Additive blending always follows the first authored branch. Statically
			 * remove the selector and the other four paths while retaining the exact
			 * texture, gamma, coverage, fog and final-alpha calculations. */
			return ReplaceSingleSourceText(asSource,
				"uniform float uBlendMode;\n", "") &&
				ReplaceSingleSourceText(asSource,
					"if(uBlendMode<1.5)\n"
					"{\n"
					"color.rgb*=finalAlpha;\n"
					"}\n"
					"else if(uBlendMode<2.5)\n"
					"{\n"
					"color.rgb+= vglMul((vec3(1.0)-color.rgb),(1.0-finalAlpha));\n"
					"}\n"
					"else if(uBlendMode<3.5)\n"
					"{\n"
					"color.rgb= vglMul(color.rgb,finalAlpha)+ vglMul(\n"
					"vec3(0.5),(1.0-finalAlpha));\n"
					"}\n"
					"else if(uBlendMode<4.5)\n"
					"{\n"
					"color.a*=finalAlpha;\n"
					"}\n"
					"else\n"
					"{\n"
					"color*=finalAlpha;\n"
					"}",
					"color.rgb*=finalAlpha;");
		}

		bool SpecializeStaticGoboConePolicy(std::string& asSource)
		{
			/* Desktop projected gobos replace spotlight cone/falloff attenuation.
			 * Specialize only this assembled permutation so every pre-existing
			 * non-gobo source remains byte-for-byte and cache-key identical. Radial
			 * attenuation stays inside EvaluateLight for all four slots. */
			return ReplaceSingleSourceText(asSource,
				"vec3 diffuseColor,float specularAmount,float specularPower)\n{",
				"vec3 diffuseColor,float specularAmount,float specularPower,\n"
				"float skipCone)\n{") &&
				ReplaceSingleSourceText(asSource,
					"if(directionCone.w>=0.0)\n{",
					"if(directionCone.w>=0.0&&skipCone<0.5)\n{") &&
				ReplaceSingleSourceText(asSource,
					"uLightDirectionCone0,uLightFalloffModes.x,normal,eyeDirection,surfaceDiffuse,\n"
					"specularAmount,specularPower);",
					"uLightDirectionCone0,uLightFalloffModes.x,normal,eyeDirection,surfaceDiffuse,\n"
					"specularAmount,specularPower,\n"
					"(uShadowLightIndex<0.5)?1.0:0.0);") &&
				ReplaceSingleSourceText(asSource,
					"uLightDirectionCone1,uLightFalloffModes.y,normal,eyeDirection,surfaceDiffuse,\n"
					"specularAmount,specularPower);",
					"uLightDirectionCone1,uLightFalloffModes.y,normal,eyeDirection,surfaceDiffuse,\n"
					"specularAmount,specularPower,\n"
					"(uShadowLightIndex>=0.5&&uShadowLightIndex<1.5)?1.0:0.0);") &&
				ReplaceSingleSourceText(asSource,
					"uLightDirectionCone2,uLightFalloffModes.z,normal,eyeDirection,surfaceDiffuse,\n"
					"specularAmount,specularPower);",
					"uLightDirectionCone2,uLightFalloffModes.z,normal,eyeDirection,surfaceDiffuse,\n"
					"specularAmount,specularPower,\n"
					"(uShadowLightIndex>=1.5&&uShadowLightIndex<2.5)?1.0:0.0);") &&
				ReplaceSingleSourceText(asSource,
					"uLightDirectionCone3,uLightFalloffModes.w,normal,eyeDirection,surfaceDiffuse,\n"
					"specularAmount,specularPower);",
					"uLightDirectionCone3,uLightFalloffModes.w,normal,eyeDirection,surfaceDiffuse,\n"
					"specularAmount,specularPower,\n"
					"(uShadowLightIndex>=2.5)?1.0:0.0);");
		}

		bool SpecializeLitDecalAlphaCutoff(std::string& asSource)
		{
			/* RendererDeferred applies the same fixed 0.01 cutoff to alpha-blended
			 * decals. Keep it inside dedicated permutations so ordinary solids stay
			 * byte-for-byte/cache-key identical, and reject transparent texels before
			 * fog, normal reconstruction, shadow taps, or per-light evaluation. */
			return ReplaceSingleSourceText(asSource,
				"diffuseSample*=vVertexColor;\n",
				"diffuseSample*=vVertexColor;\n"
				"if(diffuseSample.a<0.01)discard;\n");
		}

		bool GetIndices(eVitaGxmForwardProgram aProgram,
			eVitaGxmForwardStage aStage, size_t& alProgramIndex,
			size_t& alStageIndex)
		{
			const int programIndex = static_cast<int>(aProgram);
			if(programIndex < 0 ||
				programIndex >= eVitaGxmForwardProgram_Count)
				return false;
			if(aStage == eVitaGxmForwardStage_Vertex)
				alStageIndex = 0;
			else if(aStage == eVitaGxmForwardStage_Fragment)
				alStageIndex = 1;
			else
				return false;
			alProgramIndex = static_cast<size_t>(programIndex);
			return true;
		}

		class cForwardShaderSourceCatalog
		{
		public:
			cForwardShaderSourceCatalog()
			{
				for(size_t i = 0; i < eUniqueSource_Count; ++i)
				{
					const bool usePrefix =
						gvSourcePieces[i].mbUseCompatibilityPrefix;
					const size_t leaderSize = usePrefix
						? std::strlen(gvSourcePieces[i].mpStageLeader) : 0;
					const size_t prefixSize = usePrefix
						? sizeof(gCompatibilityPrefix) - 1 : 0;
					mvSources[i].reserve(leaderSize + prefixSize +
						std::strlen(gvSourcePieces[i].mpTail));
					if(usePrefix)
					{
						mvSources[i].append(gvSourcePieces[i].mpStageLeader);
						mvSources[i].append(gCompatibilityPrefix);
					}
					mvSources[i].append(gvSourcePieces[i].mpTail);
				}

#if defined(HPL2_PS3)
				/* PS3 selects up to four direct lights per object and enables
				 * normal and specular maps. The Vita one-light specialization
				 * would silently drop lights two to four and both maps, so the
				 * "fixed" solid and lit-decal programs keep the full source. */
				const bool bFixedOneLight = false;
#else
				const bool bFixedOneLight = true;
#endif
				if(bFixedOneLight && !SpecializeFixedOneLightVertex(
					mvSources[eUniqueSource_FixedSolidVertex]))
				{
					mvSources[eUniqueSource_FixedSolidVertex].clear();
				}
				if(bFixedOneLight && !SpecializeFixedOneLightFragment(
					mvSources[eUniqueSource_FixedSolidFragment]))
				{
					mvSources[eUniqueSource_FixedSolidFragment].clear();
				}
				if(!SpecializeFixedOneLightFragment(
						mvSources[eUniqueSource_FixedSolidFastLightMathFragment]) ||
					!SpecializeFastOneLightMathFragment(
						mvSources[eUniqueSource_FixedSolidFastLightMathFragment]))
				{
					mvSources[eUniqueSource_FixedSolidFastLightMathFragment].clear();
				}
				if(!SpecializeTranslucentAddFragment(
					mvSources[eUniqueSource_TranslucentAddFragment]))
				{
					mvSources[eUniqueSource_TranslucentAddFragment].clear();
				}
				if(!SpecializeFixedOneLightFragment(
						mvSources[eUniqueSource_FixedSharedDiffuseAlphaFragment]) ||
					!SpecializeSharedDiffuseAlphaFragment(
						mvSources[eUniqueSource_FixedSharedDiffuseAlphaFragment]))
				{
					mvSources[eUniqueSource_FixedSharedDiffuseAlphaFragment].clear();
				}
				if((bFixedOneLight && !SpecializeFixedOneLightFragment(
						mvSources[eUniqueSource_FixedLitDecalFragment])) ||
					!SpecializeLitDecalAlphaCutoff(
						mvSources[eUniqueSource_FixedLitDecalFragment]))
				{
					mvSources[eUniqueSource_FixedLitDecalFragment].clear();
				}

				if(!SpecializeStaticGoboConePolicy(
					mvSources[eUniqueSource_SolidShadowGoboFragment]))
				{
					mvSources[eUniqueSource_SolidShadowGoboFragment].clear();
				}
				if(!SpecializeLitDecalAlphaCutoff(
					mvSources[eUniqueSource_LitDecalShadowFragment]))
				{
					mvSources[eUniqueSource_LitDecalShadowFragment].clear();
				}
				if(!SpecializeStaticGoboConePolicy(
					mvSources[eUniqueSource_LitDecalShadowGoboFragment]) ||
					!SpecializeLitDecalAlphaCutoff(
						mvSources[eUniqueSource_LitDecalShadowGoboFragment]))
				{
					mvSources[eUniqueSource_LitDecalShadowGoboFragment].clear();
				}

				for(size_t program = 0;
					program < eVitaGxmForwardProgram_Count; ++program)
				{
					for(size_t stage = 0; stage < 2; ++stage)
					{
						const std::string& source =
							mvSources[gvProgramSourceSlots[program][stage]];
						const cVitaGxmForwardShaderSourceIdentity& identity =
							gvExpectedIdentities[program][stage];
#if defined(HPL2_PS3)
						/* PS3 compiles this exact text offline and keys its
						 * catalog by the text's own hash, so the Vita GXM
						 * cache identities do not apply. */
						(void)identity;
						mbValid[program][stage] = !source.empty();
#else
						mbValid[program][stage] =
							source.size() == identity.mlSourceSize &&
							VitaGxmForwardShaderSourceFnv1a64(source.data(),
								source.size()) == identity.mlFnv1a64;
#endif
					}
				}
			}

			const std::string& Get(size_t alProgramIndex,
				size_t alStageIndex) const
			{
				return mvSources[
					gvProgramSourceSlots[alProgramIndex][alStageIndex]];
			}

			bool IsValid(size_t alProgramIndex, size_t alStageIndex) const
			{
				return mbValid[alProgramIndex][alStageIndex];
			}

		private:
			std::string mvSources[eUniqueSource_Count];
			bool mbValid[eVitaGxmForwardProgram_Count][2];
		};

		const cForwardShaderSourceCatalog& GetCatalog()
		{
			static const cForwardShaderSourceCatalog catalog;
			return catalog;
		}
	}

	uint64_t VitaGxmForwardShaderSourceFnv1a64(
		const char *apSource, size_t alSourceSize)
	{
		if(apSource == NULL && alSourceSize != 0) return 0;
		uint64_t hash = UINT64_C(14695981039346656037);
		for(size_t i = 0; i < alSourceSize; ++i)
		{
			hash ^= static_cast<unsigned char>(apSource[i]);
			hash *= UINT64_C(1099511628211);
		}
		return hash;
	}

	const cVitaGxmForwardShaderSourceIdentity *
		VitaGxmGetForwardShaderSourceIdentity(
			eVitaGxmForwardProgram aProgram, eVitaGxmForwardStage aStage)
	{
		size_t programIndex = 0;
		size_t stageIndex = 0;
		if(!GetIndices(aProgram, aStage, programIndex, stageIndex))
			return NULL;
		return &gvExpectedIdentities[programIndex][stageIndex];
	}

	bool VitaGxmGetForwardShaderSource(
		eVitaGxmForwardProgram aProgram, eVitaGxmForwardStage aStage,
		cVitaGxmForwardShaderSourceView& aView)
	{
		aView = cVitaGxmForwardShaderSourceView();
		size_t programIndex = 0;
		size_t stageIndex = 0;
		if(!GetIndices(aProgram, aStage, programIndex, stageIndex))
			return false;

		const cForwardShaderSourceCatalog& catalog = GetCatalog();
		if(!catalog.IsValid(programIndex, stageIndex)) return false;
		const std::string& source = catalog.Get(programIndex, stageIndex);
		const cVitaGxmForwardShaderSourceIdentity& identity =
			gvExpectedIdentities[programIndex][stageIndex];
		aView.mpSource = source.c_str();
		aView.mlSourceSize = source.size();
#if defined(HPL2_PS3)
		(void)identity;
		aView.mlExpectedFnv1a64 = VitaGxmForwardShaderSourceFnv1a64(
			source.data(), source.size());
#else
		aView.mlExpectedFnv1a64 = identity.mlFnv1a64;
#endif
		return true;
	}

#if defined(HPL2_PS3)
	namespace
	{
		bool RemoveBlock(std::string& asSource, const char *apHead)
		{
			/* Remove "<head>\n{ ... }\n" where the body holds no nested braces. */
			const std::string::size_type start = asSource.find(apHead);
			if(start == std::string::npos) return false;
			const std::string::size_type open = asSource.find('{', start);
			const std::string::size_type close = asSource.find('}', open);
			if(open == std::string::npos || close == std::string::npos) return false;
			if(asSource.find('{', open + 1) < close) return false;
			std::string::size_type end = close + 1;
			if(end < asSource.size() && asSource[end] == '\n') ++end;
			asSource.erase(start, end - start);
			return true;
		}

		bool BuildPs3SolidVariant(std::string& asSource, int alLights,
			bool abMaps)
		{
			if(!abMaps)
			{
				if(!RemoveBlock(asSource, "if(uHasNormal>0.5)\n{")) return false;
				if(!RemoveBlock(asSource, "if(uHasSpecular>0.5)\n{")) return false;
			}
			for(int i = 0; i < 4; ++i)
			{
				char sGate[64];
				snprintf(sGate, sizeof(sGate),
					"if(uActiveLightCount>%d.5)light%d=", i, i);
				const std::string::size_type at = asSource.find(sGate);
				if(at == std::string::npos) return false;
				if(i < alLights)
				{
					/* Always evaluated: drop only the gate. */
					char sKeep[32];
					snprintf(sKeep, sizeof(sKeep), "light%d=", i);
					asSource.replace(at, std::strlen(sGate), sKeep);
				}
				else
				{
					const std::string::size_type end = asSource.find(';', at);
					if(end == std::string::npos) return false;
					asSource.erase(at, end + 1 - at);
				}
			}
			return true;
		}

		struct cPs3SolidVariants
		{
			std::string mvSources[kPs3SolidVariantLights][2];
			cPs3SolidVariants()
			{
				cVitaGxmForwardShaderSourceView base;
				if(!VitaGxmGetForwardShaderSource(eVitaGxmForwardProgram_Solid,
					eVitaGxmForwardStage_Fragment, base)) return;
				for(int l = 0; l < kPs3SolidVariantLights; ++l)
					for(int m = 0; m < 2; ++m)
					{
						std::string source(base.mpSource, base.mlSourceSize);
						if(BuildPs3SolidVariant(source, l, m != 0))
							mvSources[l][m] = source;
					}
			}
		};
	}

	/* No pow() here: cgcomp expands it with a temporary register that can land on
	 * a live half register (ps3/tools/check_fp_registers.py looks for that). */
	static const char *gsPs3FastSolidSource = R"CG(
void main(float4 pixel : WPOS,
	
	float2 uv : TEXCOORD0,
	float3 vp : TEXCOORD1,
	float3 vn : TEXCOORD2,
	float3 vt : TEXCOORD3,
	float3 vb : TEXCOORD4,
	half4 vc : TEXCOORD5,
	uniform sampler2D uDiffuseMap : TEXUNIT0,
	uniform sampler2D uNormalMap : TEXUNIT1,
	uniform sampler2D uSpecularMap : TEXUNIT2,
	uniform sampler2D uAuxMap : TEXUNIT3,
	uniform float uHasNormal,
	uniform float uIlluminationAmount,
	uniform float3 uBoxAmbient,
	uniform float2 uFogStartLength,
	uniform float4 uFogColor,
	uniform float uFogFalloff,
	uniform float4 uLightPositionRadius0,
	uniform float4 uLightPositionRadius1,
	uniform float4 uLightPositionRadius2,
	uniform float4 uLightPositionRadius3,
	uniform float4 uLightColor0,
	uniform float4 uLightColor1,
	uniform float4 uLightColor2,
	uniform float4 uLightColor3,
	uniform float4 uLightDirectionCone0,
	uniform float4 uLightDirectionCone1,
	uniform float4 uLightDirectionCone2,
	uniform float4 uLightDirectionCone3,
	uniform float4 uPs3FalloffScale,
	uniform float4 uPs3FalloffBias,
	uniform float4 uPs3SpecularAlpha,
	uniform float uPs3Lantern,
	uniform sampler2D uGoboMap : TEXUNIT4,
	uniform float4 uPs3GoboX,
	uniform float4 uPs3GoboY,
	uniform float4 uPs3GoboW,
	uniform sampler2D uShadowMap : TEXUNIT5,
	uniform float4 uPs3GoboZ,
	uniform sampler2D uAlphaMap : TEXUNIT6,
	out half4 color : COLOR)
{
	/* KIND 1: holes, 2: glow, 3: decal, 4: holes and glow. */
#if KIND == 4
	if(tex2D(uAlphaMap, uv).a < 0.5) discard;
#endif
#if KIND == 1
	if(tex2D(uAuxMap, uv).a < 0.5) discard;
#endif
	half4 diffuse = tex2D(uDiffuseMap, uv) * vc;
#if KIND == 3
	if(diffuse.a < 0.01) discard;
#endif
	half3 light = uBoxAmbient;
#if LIGHTS > 0
	half3 n = normalize((half3)vn);
#if MAPS > 0
	half3 vertexNormal = n;
	half3 t = tex2D(uNormalMap, uv).xyz * 2 - 1;
#if MAPS > 1
	t = lerp(half3(0, 0, 1), t, uHasNormal);
#endif
	n = normalize((half3)(t.x * vt + t.y * vb + t.z * vn));
	half3 n0 = lerp(n, vertexNormal, uPs3Lantern);
#else
	half3 n0 = n;
#endif
	float4 dd = 1;
	half4 ndl = 0;
	half4 cone = 0;
#if MAPS > 1
	half3 eye = normalize((half3)-vp);
	/* In full precision, and safe when the light is right behind the surface:
	 * the power goes up to 1025, which turns the rounding of half vectors
	 * into highlights that jump between nothing and white. */
	float4 ndh = 0;
#define SPECULAR(c, nn) { float3 hv = (float3)l + (float3)eye; float3 nf = nn; \
	ndh.c = saturate(dot(nf, hv) * rsqrt(max(dot(hv, hv) * dot(nf, nf), 0.0001))); }
#else
#define SPECULAR(c, nn)
#endif
#if SPOT
#define DIRECTION(c) float3 l = d * rsqrt(dd.c);
#define CONE(i, c) cone.c = saturate(dot(float4(l, 1), uLightDirectionCone##i));
#else
#define DIRECTION(c) half3 l = normalize((half3)d);
#define CONE(i, c)
#endif
#define LIGHT(i, c, nn) { \
	float3 d = uLightPositionRadius##i.xyz - vp; \
	dd.c = dot(d, d); \
	DIRECTION(c) \
	ndl.c = saturate(dot(nn, l)); \
	CONE(i, c) \
	SPECULAR(c, nn) }
	LIGHT(0, x, n0)
#if LIGHTS > 1
	LIGHT(1, y, n)
#endif
#if LIGHTS > 2
	LIGHT(2, z, n)
#endif
#if LIGHTS > 3
	LIGHT(3, w, n)
#endif
	half4 p = saturate(dd * uPs3FalloffScale + uPs3FalloffBias);
	half4 att = ((p - 1.5) * p - 0.5) * p + 1;
#if SPOT
	att *= ((cone - 1.5) * cone - 0.5) * cone + 1;
#endif
	half4 w = ndl * att;
	half3 color0 = uLightColor0.rgb;
	half3 color1 = uLightColor1.rgb;
	half3 color2 = uLightColor2.rgb;
	half3 color3 = uLightColor3.rgb;
#if SPOT >= 2
	/* The last light shines through a picture (2, 4) or casts shadows (3, 4). */
	float4 vp1 = float4(vp, 1);
	float goboW = dot(uPs3GoboW, vp1);
	float2 goboXy = float2(dot(uPs3GoboX, vp1), dot(uPs3GoboY, vp1));
#if SPOT == 3
	half3 gobo = 1;
#else
	float2 goboUv = goboXy / goboW;
	half2 inside = (half2)(abs(goboUv - 0.5) < 0.5);
	half3 gobo = tex2D(uGoboMap, goboUv).rgb * (inside.x * inside.y * (half)(goboW > 0));
#endif
#if SPOT >= 3
	/* The top row of a rendered picture comes first. */
	gobo *= (half)tex2Dproj(uShadowMap, float4(goboXy.x, goboW - goboXy.y, dot(uPs3GoboZ, vp1), goboW)).x;
#endif
#if LIGHTS == 1
	color0 *= gobo;
#elif LIGHTS == 2
	color1 *= gobo;
#elif LIGHTS == 3
	color2 *= gobo;
#else
	color3 *= gobo;
#endif
#endif
	light += color0 * w.x;
#if LIGHTS > 1
	light += color1 * w.y;
#endif
#if LIGHTS > 2
	light += color2 * w.z;
#endif
#if LIGHTS > 3
	light += color3 * w.w;
#endif
#endif
	half3 c = diffuse.rgb * light;
#if LIGHTS > 0 && MAPS > 1
	half2 s = tex2D(uSpecularMap, uv).rg;
	float power = exp2(s.g * 10) + 1;
	half4 h = (half4)exp2(log2(max(ndh, 0.0001)) * power) * att * uPs3SpecularAlpha * (half4)(ndl > 0);
	half3 highlight = color0 * h.x;
#if LIGHTS > 1
	highlight += color1 * h.y;
#endif
#if LIGHTS > 2
	highlight += color2 * h.z;
#endif
#if LIGHTS > 3
	highlight += color3 * h.w;
#endif
	c += highlight * s.r;
#endif
#if KIND == 2 || KIND == 4
	c += (half3)tex2D(uAuxMap, uv).rgb * uIlluminationAmount;
#endif
	float fog = exp2(log2(saturate(vp.z * uFogStartLength.x + uFogStartLength.y)) * uFogFalloff);
	/* Less than one step of the target, in a fixed pattern: without it the
	 * darkest steps show as bands after the gamma curve. */
	half grain = (half)((frac(dot(pixel.xy, float2(0.5, 0.25))) - 0.5) * 0.0039);
	color.rgb = lerp(c, uFogColor.rgb, (half)fog * uFogColor.a) + grain;
	color.a = diffuse.a;
}
)CG";

	static const char *gsPs3FastEffectSource = R"CG(
#if PROGRAM == 0
/* Translucent and unlit decals. VARIANT: blend mode 1-5, +8 with fog,
 * +16 for smoke that fades out where it meets something solid. */
void main(float2 uv : TEXCOORD0,
#if VARIANT >= 8
	float3 vp : TEXCOORD1,
#endif
#if VARIANT & 16
	uniform sampler2D uDepthMap : TEXUNIT1,
	uniform float4 uAoDepth,	/* one over the distance = dot(bytes, xyz) + w */
	uniform float4 uProjection,
#endif
#if VARIANT & 8
	uniform float2 uFogStartLength,
	uniform float uFogFalloff,
	uniform float uFogDensity,
#endif
	half4 vc : TEXCOORD2,
	uniform sampler2D uDiffuseMap : TEXUNIT0,
	uniform float uAlpha,
	out half4 color : COLOR)
{
	half4 c = tex2D(uDiffuseMap, uv) * vc;
	half a = uAlpha;
#if VARIANT & 16
	float2 screen = vp.xy / vp.z * uProjection.xy + uProjection.zw;
	float solid = 1 / (dot(floor(tex2D(uDepthMap, screen).arg * 255 + 0.5), uAoDepth.xyz * (1.0 / 255)) + uAoDepth.w);
	a *= (half)saturate((solid + vp.z) * 4);
#endif
#if VARIANT & 8
	/* x is the scale and y the bias of the linear fog. */
	a *= 1 - (half)pow(saturate(vp.z * uFogStartLength.x + uFogStartLength.y), uFogFalloff) * uFogDensity;
#endif
#if (VARIANT & 7) == 1
	c.rgb *= a;
#elif (VARIANT & 7) == 2
	c.rgb = lerp(half3(1, 1, 1), c.rgb, a);
#elif (VARIANT & 7) == 3
	c.rgb = lerp(half3(0.5, 0.5, 0.5), c.rgb, a);
#elif (VARIANT & 7) == 4
	c.a *= a;
#else
	c *= a;
#endif
	color = c;
}
#elif PROGRAM == 1
/* Upscale to the display with gamma. VARIANT: 0 none, 1 exponent up to 1,
 * 2 up to 2, 3 up to 3, 4 up to 4; uBlend goes between the two curves. */
half4 main(float2 uv : TEXCOORD0,
	uniform sampler2D uSceneMap : TEXUNIT0,
	uniform float uBlend) : COLOR
{
	half4 c = tex2D(uSceneMap, uv);
#if VARIANT == 1
	c.rgb = lerp(sqrt(c.rgb), c.rgb, (half)uBlend);
#elif VARIANT == 2
	c.rgb = lerp(c.rgb, c.rgb * c.rgb, (half)uBlend);
#elif VARIANT == 3
	half3 s = c.rgb * c.rgb;
	c.rgb = lerp(s, s * c.rgb, (half)uBlend);
#elif VARIANT == 4
	half3 s = c.rgb * c.rgb;
	c.rgb = lerp(s * c.rgb, s * s, (half)uBlend);
#endif
	return c;
}
#elif PROGRAM == 4
/* Water, after the game's own water_surface_frag.glsl. What lies behind it is
 * read from a copy of the scene. VARIANT bits: 1 fog, 2 reflection. The game
 * renders the world again for its reflection; here it is looked up in the
 * same copy, where a ray of fixed length ends. */
void main(float2 uv : TEXCOORD0,
	float3 vp : TEXCOORD1,
	uniform sampler2D uDiffuseMap : TEXUNIT0,
	uniform sampler2D uNormalMap : TEXUNIT1,
	uniform sampler2D uBehindMap : TEXUNIT2,
	uniform float4 uWaves,
	uniform float4 uProjection,
	uniform float2 uBehindMax,
#if VARIANT & 1
	uniform float2 uFogStartLength,
	uniform float uFogFalloff,
	uniform float4 uFogColor,
#endif
#if VARIANT & 2
	uniform float3 uUp,
	uniform float4 uFresnel,
#endif
	out half4 color : COLOR)
{
	/* uWaves: time, amplitude, frequency, refraction scale */
	float2 uv1 = uv + uWaves.x * 0.01;
	uv1.x += sin(uWaves.x * 0.8 + uv1.y * uWaves.z) * uWaves.y;
	uv1.y += sin(uWaves.x * 0.8 + uv1.x * uWaves.z) * uWaves.y;
	float2 uv2 = uv - uWaves.x * 0.012;
	uv2.x += sin(uWaves.x * -2.6 + uv2.y * uWaves.z * 1.2) * uWaves.y * 0.75;
	uv2.y += sin(uWaves.x * -2.6 + uv2.x * uWaves.z * 1.2) * uWaves.y * 0.75;
	float3 n = normalize((tex2D(uNormalMap, uv1).xyz - 0.5) * 0.7 +
		(tex2D(uNormalMap, uv2).xyz - 0.5) * 0.3);
	half3 surface = tex2D(uDiffuseMap, uv1).rgb;

	float invZ = 1 / vp.z;
	float2 ripple = n.xy * uProjection.zw * (2 * uWaves.w * max(invZ, -2.0));
	float2 behind = vp.xy * invZ * uProjection.xy + uProjection.zw + ripple;
	half3 c = tex2D(uBehindMap, clamp(behind, 0, uBehindMax)).rgb * surface;
#if VARIANT & 2
	/* uFresnel: bias, power, fade over distance (scale, bias) */
	float3 eye = normalize(vp);
	float facing = dot(eye, uUp);
	float3 hit = vp + (eye - uUp * (2 * facing)) * 3;
	float2 mirror = hit.xy / min(hit.z, -0.05) * uProjection.xy + uProjection.zw + ripple;
	float fresnel = uFresnel.x + (1 - uFresnel.x) *
		exp2(uFresnel.y * log2(saturate(1 - abs(facing)) + 0.0001));
	fresnel *= saturate(vp.z * uFresnel.z + uFresnel.w);
	/* Nothing is known past the edges of the picture. */
	float2 edge = saturate((1 - abs(mirror / uProjection.zw - 1)) * 5);
	fresnel *= edge.x * edge.y * saturate(-hit.z * 2);
	c += tex2D(uBehindMap, clamp(mirror, 0, uBehindMax)).rgb * (half)fresnel;
#else
	half light = saturate(dot(n, float3(0.57735, 0.57735, 0.57735)));
	half shine = light * light;
	shine *= shine;
	shine *= shine;
	c = c * (light * 0.5h + 0.5h) + shine * shine;
#endif
#if VARIANT & 1
	float fog = exp2(log2(saturate(vp.z * uFogStartLength.x + uFogStartLength.y)) * uFogFalloff);
	c = lerp(c, uFogColor.rgb, (half)fog * uFogColor.a);
#endif
	color = half4(c, 1);
}
#else
float2 Distort(float2 source, sampler2D amp0, sampler2D amp1, sampler2D zoomMap,
	float2 texel, float2 timeBlend, float2 alpha)
{
	float2 uv = source;
	half3 amp = lerp((half3)tex2D(amp0, source).rgb, (half3)tex2D(amp1, source).rgb, (half)timeBlend.y);
	half3 zoom = tex2D(zoomMap, source).rgb;
	float aspect = texel.x / texel.y;
	uv += (zoom.xy - 0.5) * (1.2 * zoom.z * alpha.y) * float2(aspect, 1);
	float2 sinUv = float2(uv.x / aspect, uv.y) * 0.6;
	uv.x += sin(timeBlend.x + sinUv.y) * amp.x * (alpha.x * 0.04 * aspect);
	uv.y += sin(timeBlend.x + sinUv.x * 1.83) * amp.y * (alpha.x * 0.04);
	return uv;
}
#if PROGRAM == 5
#if VARIANT == 2
/* The depth as it is, for the SPUs. */
half4 main(float2 uv : TEXCOORD0, uniform sampler2D uSceneMap : TEXUNIT0) : COLOR
{
	return tex2D(uSceneMap, uv);
}
#elif VARIANT == 0
/* Finds corners and creases from depth alone. One over the distance is linear
 * across any flat surface on the screen, so where the middle of two opposite
 * points is nearer than the point between them, there is a corner. */
float Near(sampler2D aMap, float2 aUv, float4 aDepth)
{
	/* The RSX returns bytes with small errors: back to whole numbers first,
	 * or there are lines wherever the highest byte changes. */
	return dot(floor(tex2D(aMap, aUv).arg * 255 + 0.5), aDepth.xyz * (1.0 / 255)) + aDepth.w;
}
float Corner(sampler2D aMap, float2 aUv, float2 aStep, float4 aTexel, float4 aDepth,
	float aNear, float aScale)
{
	float2 offset = floor(aStep + 0.5) * aTexel.xy;
	float bend = (Near(aMap, aUv + offset, aDepth) + Near(aMap, aUv - offset, aDepth)) * 0.5 - aNear;
	/* In sizes of the radius. Far more means something in front instead. */
	bend = bend * aScale;
	return saturate(bend * 3 - 0.06) * saturate(2 - bend * 2);
}
half4 main(float2 uv : TEXCOORD0,
	uniform sampler2D uSceneMap : TEXUNIT0,
	uniform float4 uAoTexel,	/* texel, size */
	uniform float4 uAoDepth,	/* one over the distance = dot(bytes, xyz) + w */
	uniform float4 uAoRadius	/* radius in pixels at 1 m, 1 / radius, fade scale, fade bias */
	) : COLOR
{
	float2 pixel = floor(uv * uAoTexel.zw);
	float2 middle = (pixel + 0.5) * uAoTexel.xy;
	float close = Near(uSceneMap, middle, uAoDepth);
	float away = 1 / close;
	float angle = frac(dot(floor(pixel * 0.5), float2(0.25, 0.4375))) * 3.14159;
	float2 turn;
	sincos(angle, turn.y, turn.x);
	turn *= clamp(uAoRadius.x * close, 4, 90);
	float2 side = float2(-turn.y, turn.x);
	/* Bends are measured away from the surface, not along the view, or walls
	 * seen from the side would darken for the smallest dent. */
	float2 slope = float2(ddx(close), ddy(close)) * (uAoRadius.x * uAoRadius.y * 360 * uAoTexel.y);
	float scale = away * uAoRadius.y * rsqrt(dot(slope, slope) + close * close);
	float sum = Corner(uSceneMap, middle, turn, uAoTexel, uAoDepth, close, scale) +
		Corner(uSceneMap, middle, side * 0.7, uAoTexel, uAoDepth, close, scale) +
		Corner(uSceneMap, middle, (turn + side) * 0.3, uAoTexel, uAoDepth, close, scale) +
		Corner(uSceneMap, middle, (turn - side) * 0.6, uAoTexel, uAoDepth, close, scale);
	return 1 - sum * 0.25 * saturate(away * uAoRadius.z + uAoRadius.w);
}
#else
half4 main(float4 pixel : WPOS,
	float2 uv : TEXCOORD0,
	uniform sampler2D uSceneMap : TEXUNIT0,
	uniform float4 uAoTexel,
	uniform float4 uAoRadius	/* x: strength */
	) : COLOR
{
	half open = (tex2D(uSceneMap, uv + uAoTexel.xy).x + tex2D(uSceneMap, uv - uAoTexel.xy).x +
		tex2D(uSceneMap, uv + uAoTexel.xy * float2(1, -1)).x +
		tex2D(uSceneMap, uv + uAoTexel.xy * float2(-1, 1)).x) * 0.25;
	half dark = (1 - open) * (half)uAoRadius.x;
	/* Fine noise below one step of the target: near black, the few steps
	 * left would show as streaks after the gamma curve. */
	half grain = (half)(frac(dot(pixel.xy, float2(0.25, 0.5))) * 0.0029) * saturate(dark * 6);
	return half4(grain.xxx, dark);
}
#endif
#elif PROGRAM == 2
#if VARIANT & 32
/* Smooths along edges, after FXAA by Timothy Lottes. Brightness is judged as
 * the eye does after the gamma curve, as most of the game is dark. */
half3 SmoothEdges(sampler2D aMap, float2 aUv, float2 aTexel)
{
	const half3 weights = half3(0.3, 0.59, 0.11);
	float4 corner;
	corner.x = dot(tex2D(aMap, aUv + aTexel * float2(-0.75, -0.75)).rgb, weights);
	corner.y = dot(tex2D(aMap, aUv + aTexel * float2(0.75, -0.75)).rgb, weights);
	corner.z = dot(tex2D(aMap, aUv + aTexel * float2(-0.75, 0.75)).rgb, weights);
	corner.w = dot(tex2D(aMap, aUv + aTexel * float2(0.75, 0.75)).rgb, weights);
	half3 plain = tex2D(aMap, aUv).rgb;
	float middle = dot(plain, weights);
	float darkest = min(middle, min(min(corner.x, corner.y), min(corner.z, corner.w)));
	float brightest = max(middle, max(max(corner.x, corner.y), max(corner.z, corner.w)));
	float2 dir;
	dir.x = (corner.z + corner.w) - (corner.x + corner.y);
	dir.y = (corner.x + corner.z) - (corner.y + corner.w);
	float least = min(abs(dir.x), abs(dir.y)) + dot(corner, 0.03) + 0.001;
	dir = clamp(dir / least, -8, 8) * aTexel;
	half3 close = (tex2D(aMap, aUv - dir * 0.166667).rgb + tex2D(aMap, aUv + dir * 0.166667).rgb) * 0.5;
	half3 wide = close * 0.5 + (tex2D(aMap, aUv - dir * 0.5).rgb + tex2D(aMap, aUv + dir * 0.5).rgb) * 0.25;
	float level = dot(wide, weights);
	half3 result = (level < darkest || level > brightest) ? close : wide;
	return (brightest - darkest) * 8 > brightest + 0.02 ? result : plain;
}
#endif
/* Screen effects on the scene buffer. VARIANT bits: 1 distortion, 2 radial
 * blur, 4 sepia, 8 the gamma curve for exponents up to 1, 16 bloom, as in the
 * game's own posteffect_bloom_add_frag.glsl, 32 smooth edges. The edge clamps come
 * from the texture wrap mode. */
half4 main(float2 uv : TEXCOORD0,
	uniform sampler2D uSceneMap : TEXUNIT0,
	uniform sampler2D uAmpMap0 : TEXUNIT1,
	uniform sampler2D uAmpMap1 : TEXUNIT2,
	uniform sampler2D uZoomMap : TEXUNIT3,
	uniform sampler2D uSepiaMap : TEXUNIT4,
	uniform sampler2D uBloomMap : TEXUNIT5,
	uniform float2 uSceneTexel,
	uniform float2 uDistortionTimeBlend,
	uniform float2 uDistortionAlpha,
	uniform float2 uSceneSize,
	uniform float2 uRadial,
	uniform float uBlend,
	uniform float uSepiaAmount) : COLOR
{
	float2 center = uv;
#if VARIANT & 1
	center = Distort(uv, uAmpMap0, uAmpMap1, uZoomMap, uSceneTexel, uDistortionTimeBlend, uDistortionAlpha);
#endif
#if VARIANT & 32
	half3 c = SmoothEdges(uSceneMap, center, uSceneTexel);
#else
	half3 c = tex2D(uSceneMap, center).rgb;
#endif
#if VARIANT & 16
	half3 bloom = tex2D(uBloomMap, center).rgb;
	c += bloom * bloom * dot(bloom, half3(0.3, 0.58, 0.12));
#endif
#if VARIANT & 2
	/* step = direction to the middle * max(0, distance - start) * size */
	float2 toMiddle = 0.5 - uv;
	float2 pixels = toMiddle * uSceneSize;
	float2 blur = toMiddle * max(0, uRadial.x - uRadial.y * rsqrt(max(dot(pixels, pixels), 0.0001)));
	c = c * 0.4545454545 + ((half3)tex2D(uSceneMap, center - blur).rgb +
		(half3)tex2D(uSceneMap, center + blur).rgb) * 0.2727272727;
#endif
#if VARIANT & 4
	half3 sepia = half3(tex2D(uSepiaMap, float2(c.x, 0.5)).x, tex2D(uSepiaMap, float2(c.y, 0.5)).y,
		tex2D(uSepiaMap, float2(c.z, 0.5)).z);
	c = lerp(c, sepia, (half)uSepiaAmount);
#endif
#if VARIANT & 8
	c = lerp(sqrt(c), c, (half)uBlend);
#endif
	return half4(c, 1);
}
#else
/* Image trail accumulation. VARIANT 1: with distortion. */
half4 main(float2 uv : TEXCOORD0,
	uniform sampler2D uSceneMap : TEXUNIT0,
	uniform sampler2D uAmpMap0 : TEXUNIT1,
	uniform sampler2D uAmpMap1 : TEXUNIT2,
	uniform sampler2D uZoomMap : TEXUNIT3,
	uniform float2 uSceneTexel,
	uniform float2 uDistortionTimeBlend,
	uniform float2 uDistortionAlpha,
	uniform float uSourceAlpha) : COLOR
{
	float2 center = uv;
#if VARIANT & 1
	center = Distort(uv, uAmpMap0, uAmpMap1, uZoomMap, uSceneTexel, uDistortionTimeBlend, uDistortionAlpha);
#endif
	return half4(tex2D(uSceneMap, center).rgb, uSourceAlpha);
}
#endif
#endif
)CG";

	bool VitaGxmGetPs3FastEffectSource(int alEffect, int alVariant,
		const char **appSource, size_t *aplSize)
	{
		static const int vVariants[ePs3FastEffect_Count] = { 30, 5, 64, 2, 4, 3 };
		if(alEffect < 0 || alEffect >= ePs3FastEffect_Count || alVariant < 0 ||
			alVariant >= vVariants[alEffect]) return false;
		if(alEffect == ePs3FastEffect_Translucent &&
			((alVariant & 7) < 1 || (alVariant & 7) > 5)) return false;
		static std::string vSources[ePs3FastEffect_Count][kPs3FastEffectVariants];
		std::string& source = vSources[alEffect][alVariant];
		if(source.empty())
		{
			char sDefines[64];
			snprintf(sDefines, sizeof(sDefines),
				"#define PROGRAM %d\n#define VARIANT %d\n", alEffect, alVariant);
			source = std::string(sDefines) + gsPs3FastEffectSource;
		}
		*appSource = source.c_str();
		*aplSize = source.size();
		return true;
	}

	bool VitaGxmGetPs3FastSolidSource(int alLights, int alMaps, int alSpot,
		int alKind, const char **appSource, size_t *aplSize)
	{
		if(alLights < 0 || alLights > 4 || alMaps < 0 || alMaps > 2 ||
			alSpot < 0 || alSpot > 4 || alKind < 0 || alKind > 4) return false;
		static std::string vSources[5][3][5][5];
		std::string& source = vSources[alLights][alMaps][alSpot][alKind];
		if(source.empty())
		{
			char sDefines[96];
			snprintf(sDefines, sizeof(sDefines),
				"#define LIGHTS %d\n#define MAPS %d\n#define SPOT %d\n#define KIND %d\n",
				alLights, alMaps, alSpot, alKind);
			source = std::string(sDefines) + gsPs3FastSolidSource;
		}
		*appSource = source.c_str();
		*aplSize = source.size();
		return true;
	}

	bool VitaGxmGetPs3SolidVariantSource(int alLights, bool abMaps,
		const char **appSource, size_t *aplSize)
	{
		static const cPs3SolidVariants variants;
		if(alLights < 0 || alLights >= kPs3SolidVariantLights) return false;
		const std::string& source = variants.mvSources[alLights][abMaps ? 1 : 0];
		if(source.empty()) return false;
		*appSource = source.c_str();
		*aplSize = source.size();
		return true;
	}
#endif
}
