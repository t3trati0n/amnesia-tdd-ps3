#include <angelscript.h>
#include "scriptstdstring/scriptstdstring.h"
#include <cstdio>
#include <cstring>
#include <string>
static std::string out;
static void Msg(const asSMessageInfo *m, void*) { printf("MSG %s (%d,%d): %s\n", m->section, m->row, m->col, m->message); }
static void print_s(const std::string &s) { out += s; out += "|"; }
static void print_i(int i) { char b[64]; snprintf(b,64,"%d",i); out += b; out += "|"; }
static void print_l(asINT64 i) { char b[64]; snprintf(b,64,"%lld",(long long)i); out += b; out += "|"; }
static void print_f(double d) { char b[64]; snprintf(b,64,"%g",d); out += b; out += "|"; }
static int add8(signed char a, short b, int c, unsigned char d) { return a + b + c + d; }
static double mix(int a, float b, double c, asINT64 d, float e, int f, double g, bool h, float i, int j, double k)
{ return a + b + c + (double)d + e + f + g + (h?1000:0) + i + j + k; }
static float many_f(float a,float b,float c,float d,float e,float f,float g,float h,float i,float j,float k,float l,float m,float n,float o,float p)
{ return a+2*b+3*c+4*d+5*e+6*f+7*g+8*h+9*i+10*j+11*k+12*l+13*m+14*n+15*o+16*p; }
static int many_i(int a,int b,int c,int d,int e,int f,int g,int h,int i,int j,int k,int l)
{ return a+2*b+3*c+4*d+5*e+6*f+7*g+8*h+9*i+10*j+11*k+12*l; }
static std::string retstr(int n, const std::string &s) { std::string r; for(int i=0;i<n;i++) r += s; return r; }
static bool isneg(int x) { return x < 0; }
static signed char retneg8() { return -5; }
static asINT64 ret64() { return 0x123456789LL; }
static float retf() { return 1.5f; }
struct Obj {
	int v; virtual ~Obj() {}
	Obj() : v(10) {}
	int get() const { return v; }
	virtual int vget(int a, float b) const { return v * a + (int)b; }
	std::string name(int k) const { return "obj" + std::to_string(v + k); }
	float half() const { return v / 2.0f; }
};
struct Obj2 : Obj { int vget(int a, float b) const override { return -(v * a + (int)b); } };
static Obj gObj; static Obj2 gObj2;
static int objlast(int a, Obj *o) { return a + o->v; }
static int objfirst(Obj *o, int a) { return o->v - a; }
int main()
{
	asIScriptEngine *e = asCreateScriptEngine();
	e->SetMessageCallback(asFUNCTION(Msg), 0, asCALL_CDECL);
	RegisterStdString(e);
	int r = 0;
#define C(x) if((r = (x)) < 0) { printf("reg fail %d line %d\n", r, __LINE__); return 1; }
	C(e->RegisterGlobalFunction("void print(const string &in)", asFUNCTION(print_s), asCALL_CDECL));
	C(e->RegisterGlobalFunction("void print(int)", asFUNCTION(print_i), asCALL_CDECL));
	C(e->RegisterGlobalFunction("void print(int64)", asFUNCTION(print_l), asCALL_CDECL));
	C(e->RegisterGlobalFunction("void print(double)", asFUNCTION(print_f), asCALL_CDECL));
	C(e->RegisterGlobalFunction("int add8(int8, int16, int, uint8)", asFUNCTION(add8), asCALL_CDECL));
	C(e->RegisterGlobalFunction("double mix(int, float, double, int64, float, int, double, bool, float, int, double)", asFUNCTION(mix), asCALL_CDECL));
	C(e->RegisterGlobalFunction("float many_f(float,float,float,float,float,float,float,float,float,float,float,float,float,float,float,float)", asFUNCTION(many_f), asCALL_CDECL));
	C(e->RegisterGlobalFunction("int many_i(int,int,int,int,int,int,int,int,int,int,int,int)", asFUNCTION(many_i), asCALL_CDECL));
	C(e->RegisterGlobalFunction("string retstr(int, const string &in)", asFUNCTION(retstr), asCALL_CDECL));
	C(e->RegisterGlobalFunction("bool isneg(int)", asFUNCTION(isneg), asCALL_CDECL));
	C(e->RegisterGlobalFunction("int8 retneg8()", asFUNCTION(retneg8), asCALL_CDECL));
	C(e->RegisterGlobalFunction("int64 ret64()", asFUNCTION(ret64), asCALL_CDECL));
	C(e->RegisterGlobalFunction("float retf()", asFUNCTION(retf), asCALL_CDECL));
	C(e->RegisterObjectType("Obj", 0, asOBJ_REF | asOBJ_NOCOUNT));
	C(e->RegisterObjectMethod("Obj", "int get() const", asMETHOD(Obj, get), asCALL_THISCALL));
	C(e->RegisterObjectMethod("Obj", "int vget(int, float) const", asMETHOD(Obj, vget), asCALL_THISCALL));
	C(e->RegisterObjectMethod("Obj", "string name(int) const", asMETHOD(Obj, name), asCALL_THISCALL));
	C(e->RegisterObjectMethod("Obj", "float half() const", asMETHOD(Obj, half), asCALL_THISCALL));
	C(e->RegisterObjectMethod("Obj", "int objlast(int)", asFUNCTION(objlast), asCALL_CDECL_OBJLAST));
	C(e->RegisterObjectMethod("Obj", "int objfirst(int)", asFUNCTION(objfirst), asCALL_CDECL_OBJFIRST));
	C(e->RegisterGlobalProperty("Obj o1", &gObj));
	C(e->RegisterGlobalProperty("Obj o2", (Obj*)&gObj2));
	const char *script =
		"void main() {\n"
		" print(add8(-3, -300, 70000, 200));\n"
		" print(mix(1, 2.5f, 3.25, 40, 5.5f, -6, 7.125, true, 8.5f, 9, 10.0625));\n"
		" print(many_f(1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16));\n"
		" print(many_i(1,2,3,4,5,6,7,8,9,10,11,-12));\n"
		" print(retstr(3, 'ab'));\n"
		" print(isneg(-1) ? 1 : 0); print(isneg(1) ? 1 : 0);\n"
		" print(int(retneg8())); print(ret64()); print(retf());\n"
		" print(o1.get()); print(o1.vget(3, 2.5f)); print(o2.vget(3, 2.5f));\n"
		" print(o1.name(5)); print(o1.half());\n"
		" print(o1.objlast(7)); print(o1.objfirst(4));\n"
		" string s = 'x'; s += 'yz'; print(s + s.length());\n"
		" print(s.substr(1, 1)); print(formatFloat(1.25, '', 0, 3));\n"
		"}\n";
	asIScriptModule *m = e->GetModule("m", asGM_ALWAYS_CREATE);
	m->AddScriptSection("s", script);
	C(m->Build());
	asIScriptContext *ctx = e->CreateContext();
	ctx->Prepare(m->GetFunctionByDecl("void main()"));
	r = ctx->Execute();
	if (r != asEXECUTION_FINISHED) printf("exec %d: %s\n", r, r == asEXECUTION_EXCEPTION ? ctx->GetExceptionString() : "");
	const char *expect = "69897|1080.94|1496|362|ababab|1|0|-5|4886718345|1.5|10|32|-32|obj15|5|17|6|xyz3|y|1.250|";
	printf("got:    %s\nexpect: %s\n%s\n", out.c_str(), expect, out == expect ? "PASS" : "FAIL");
	ctx->Release(); e->ShutDownAndRelease();
	return out == expect ? 0 : 1;
}
