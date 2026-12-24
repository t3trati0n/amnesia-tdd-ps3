/*
   AngelScript native calling convention for 64-bit PowerPC, ELFv1 ABI,
   big-endian, 64-bit pointers. This is the ABI of PSL1GHT (PS3 homebrew)
   and of big-endian Linux ppc64. Sony's PS3 SDK uses 32-bit pointers and
   is handled by as_callfunc_ppc_64.cpp instead.

   Written for the HPL2 PS3 port. Same zlib licence as AngelScript.

   ABI summary (64-bit PowerPC ELF ABI supplement 1.9):
   - Every argument occupies one or more doublewords of the parameter save
     area, which starts 48 bytes above the caller's stack pointer.
   - The first 8 doublewords are passed in r3..r10.
   - float and double arguments also go in the next free FPR, f1..f13,
     while still using up their doubleword (and GPR) position.
   - Integers are sign or zero extended to 64 bits. A float stored in a
     doubleword sits in its second word.
   - Aggregates are passed as a memory image in consecutive doublewords and
     are always returned through a hidden pointer passed in r3.
   - A function pointer points at a 3-doubleword descriptor:
     entry address, TOC pointer, environment pointer.
*/

#include "as_config.h"

#ifndef AS_MAX_PORTABILITY
#if defined(AS_PPC_64) && defined(AS_PPC64_ELFV1)

#include "as_callfunc.h"
#include "as_scriptengine.h"
#include "as_texts.h"
#include "as_tokendef.h"
#include "as_context.h"

#include <string.h>

BEGIN_AS_NAMESPACE

#define PPC64_MAX_SLOTS 64
#define PPC64_NUM_GPR_ARGS 8
#define PPC64_NUM_FPR_ARGS 13

// as_ppc64_call(slots, numSlots, fprs, descriptor, &fpResult) -> r3
extern "C" asQWORD as_ppc64_call(const asQWORD *slots, asQWORD numSlots, const double *fprs, const void *funcDesc, double *fpResult);

asm(
	"	.section \".opd\",\"aw\"\n"
	"	.align 3\n"
	"	.globl as_ppc64_call\n"
	"as_ppc64_call:\n"
	"	.quad .L.as_ppc64_call,.TOC.@tocbase,0\n"
	"	.previous\n"
	"	.type as_ppc64_call, @function\n"
	".L.as_ppc64_call:\n"
	"	.cfi_startproc\n"          // unwind info, so C++ exceptions can pass through
	"	mflr 0\n"
	"	std 0,16(1)\n"
	"	.cfi_offset 65,16\n"
	"	std 31,-8(1)\n"
	"	.cfi_offset 31,-8\n"
	"	stdu 1,-576(1)\n"          // 48 linkage + 64*8 parameter area + 16 save
	"	.cfi_def_cfa_offset 576\n"
	"	mr 31,7\n"                 // keep fpResult across the call
	"	mr 12,6\n"                 // function descriptor
	"	cmpdi 4,0\n"
	"	beq 2f\n"
	"	mtctr 4\n"                 // copy all slots to the parameter save area
	"	addi 9,3,-8\n"
	"	addi 10,1,40\n"
	"1:	ldu 0,8(9)\n"
	"	stdu 0,8(10)\n"
	"	bdnz 1b\n"
	"2:	lfd 1,0(5)\n"
	"	lfd 2,8(5)\n"
	"	lfd 3,16(5)\n"
	"	lfd 4,24(5)\n"
	"	lfd 5,32(5)\n"
	"	lfd 6,40(5)\n"
	"	lfd 7,48(5)\n"
	"	lfd 8,56(5)\n"
	"	lfd 9,64(5)\n"
	"	lfd 10,72(5)\n"
	"	lfd 11,80(5)\n"
	"	lfd 12,88(5)\n"
	"	lfd 13,96(5)\n"
	"	mr 9,3\n"
	"	ld 3,0(9)\n"
	"	ld 4,8(9)\n"
	"	ld 5,16(9)\n"
	"	ld 6,24(9)\n"
	"	ld 7,32(9)\n"
	"	ld 8,40(9)\n"
	"	ld 10,56(9)\n"
	"	ld 9,48(9)\n"
	"	std 2,40(1)\n"             // save our TOC
	"	ld 0,0(12)\n"
	"	ld 2,8(12)\n"
	"	ld 11,16(12)\n"
	"	mtctr 0\n"
	"	bctrl\n"
	"	ld 2,40(1)\n"
	"	stfd 1,0(31)\n"
	"	addi 1,1,576\n"
	"	.cfi_def_cfa_offset 0\n"
	"	ld 0,16(1)\n"
	"	mtlr 0\n"
	"	.cfi_restore 65\n"
	"	ld 31,-8(1)\n"
	"	.cfi_restore 31\n"
	"	blr\n"
	"	.cfi_endproc\n"
	"	.size as_ppc64_call,.-.L.as_ppc64_call\n"
);

namespace
{
	struct ArgBuilder
	{
		asQWORD slots[PPC64_MAX_SLOTS];
		double  fprs[PPC64_NUM_FPR_ARGS];
		int     numSlots;
		int     numFprs;
		bool    overflow;

		ArgBuilder() : numSlots(0), numFprs(0), overflow(false)
		{
			memset(slots, 0, sizeof(slots));
			memset(fprs, 0, sizeof(fprs));
		}

		void Int(asQWORD v)
		{
			if( numSlots >= PPC64_MAX_SLOTS ) { overflow = true; return; }
			slots[numSlots++] = v;
		}
		void Float(float f)
		{
			if( numFprs < PPC64_NUM_FPR_ARGS ) fprs[numFprs++] = f;
			if( numSlots >= PPC64_MAX_SLOTS ) { overflow = true; return; }
			asDWORD bits; memcpy(&bits, &f, 4);
			slots[numSlots++] = bits; // second word of the doubleword
		}
		void Double(double d)
		{
			if( numFprs < PPC64_NUM_FPR_ARGS ) fprs[numFprs++] = d;
			if( numSlots >= PPC64_MAX_SLOTS ) { overflow = true; return; }
			memcpy(&slots[numSlots++], &d, 8);
		}
		// Aggregate passed by value: memory image in whole doublewords.
		// Aggregates smaller than a doubleword are right-justified.
		void Memory(const void *p, int bytes)
		{
			int n = (bytes + 7) / 8;
			if( numSlots + n > PPC64_MAX_SLOTS ) { overflow = true; return; }
			asBYTE *dst = (asBYTE*)&slots[numSlots];
			if( bytes < 8 )
				memcpy(dst + 8 - bytes, p, bytes);
			else
				memcpy(dst, p, bytes);
			numSlots += n;
		}
	};

	inline bool IsVariableArgument(const asCDataType &type)
	{
		return type.GetTokenType() == ttQuestion;
	}

	// Read a primitive of 1, 2 or 4 bytes that AngelScript keeps in one stack
	// DWORD and widen it to 64 bits. Values smaller than a DWORD sit at the
	// DWORD's lowest address.
	asQWORD ReadSmallInt(const asDWORD *p, int bytes, bool isSigned)
	{
		switch( bytes )
		{
		case 1: { asBYTE v = *(const asBYTE*)p; return isSigned ? (asQWORD)(asINT64)(signed char)v : (asQWORD)v; }
		case 2: { asWORD v = *(const asWORD*)p; return isSigned ? (asQWORD)(asINT64)(short)v : (asQWORD)v; }
		default: { asDWORD v = *p; return isSigned ? (asQWORD)(asINT64)(int)v : (asQWORD)v; }
		}
	}
}

asQWORD CallSystemFunctionNative(asCContext *context, asCScriptFunction *descr, void *obj, asDWORD *args, void *retPointer, asQWORD &/*retQW2*/, void *secondObject)
{
	asCScriptEngine            *engine   = context->m_engine;
	asSSystemFunctionInterface *sysFunc  = descr->sysFuncIntf;
	int                         callConv = sysFunc->callConv;
	void                       *func     = (void*)sysFunc->func;

	if( sysFunc->hostReturnInMemory )
		callConv++;

	// Virtual methods: the Itanium C++ ABI stores 1 + the vtable offset in
	// the method pointer. On ELFv1 each vtable entry is a pointer to a
	// function descriptor, so it is used exactly like a function pointer.
	switch( callConv )
	{
	case ICC_VIRTUAL_THISCALL:
	case ICC_VIRTUAL_THISCALL_RETURNINMEM:
	case ICC_VIRTUAL_THISCALL_OBJFIRST:
	case ICC_VIRTUAL_THISCALL_OBJFIRST_RETURNINMEM:
	case ICC_VIRTUAL_THISCALL_OBJLAST:
	case ICC_VIRTUAL_THISCALL_OBJLAST_RETURNINMEM:
		if( obj )
		{
			void **vftable = *(void***)obj;
			func = vftable[((asPWORD)func) >> 3];
		}
		break;
	default:
		break;
	}

	ArgBuilder ab;
	void *postObj = 0;

	// Hidden and object arguments that come before the declared parameters.
	// GCC passes the hidden return pointer before 'this'.
	switch( callConv )
	{
	case ICC_CDECL:
	case ICC_STDCALL:
		break;
	case ICC_CDECL_RETURNINMEM:
	case ICC_STDCALL_RETURNINMEM:
		ab.Int((asPWORD)retPointer);
		break;
	case ICC_THISCALL:
	case ICC_VIRTUAL_THISCALL:
	case ICC_CDECL_OBJFIRST:
		ab.Int((asPWORD)obj);
		break;
	case ICC_THISCALL_RETURNINMEM:
	case ICC_VIRTUAL_THISCALL_RETURNINMEM:
	case ICC_CDECL_OBJFIRST_RETURNINMEM:
		ab.Int((asPWORD)retPointer);
		ab.Int((asPWORD)obj);
		break;
	case ICC_THISCALL_OBJFIRST:
	case ICC_VIRTUAL_THISCALL_OBJFIRST:
		ab.Int((asPWORD)obj);
		ab.Int((asPWORD)secondObject);
		break;
	case ICC_THISCALL_OBJFIRST_RETURNINMEM:
	case ICC_VIRTUAL_THISCALL_OBJFIRST_RETURNINMEM:
		ab.Int((asPWORD)retPointer);
		ab.Int((asPWORD)obj);
		ab.Int((asPWORD)secondObject);
		break;
	case ICC_THISCALL_OBJLAST:
	case ICC_VIRTUAL_THISCALL_OBJLAST:
		ab.Int((asPWORD)obj);
		postObj = secondObject;
		break;
	case ICC_THISCALL_OBJLAST_RETURNINMEM:
	case ICC_VIRTUAL_THISCALL_OBJLAST_RETURNINMEM:
		ab.Int((asPWORD)retPointer);
		ab.Int((asPWORD)obj);
		postObj = secondObject;
		break;
	case ICC_CDECL_OBJLAST:
		postObj = obj;
		break;
	case ICC_CDECL_OBJLAST_RETURNINMEM:
		ab.Int((asPWORD)retPointer);
		postObj = obj;
		break;
	default:
		context->SetInternalException(TXT_INVALID_CALLING_CONVENTION);
		return 0;
	}

	const asDWORD *sp = args;
	for( asUINT n = 0; n < descr->parameterTypes.GetLength(); n++ )
	{
		const asCDataType &t = descr->parameterTypes[n];

		if( IsVariableArgument(t) )
		{
			// A pointer followed by a type id
			ab.Int(*(const asPWORD*)sp);
			ab.Int(ReadSmallInt(sp + AS_PTR_SIZE, 4, true));
			sp += AS_PTR_SIZE + 1;
		}
		else if( t.IsReference() || t.IsObjectHandle() )
		{
			ab.Int(*(const asPWORD*)sp);
			sp += AS_PTR_SIZE;
		}
		else if( t.IsObject() && !(t.GetTypeInfo()->flags & asOBJ_APP_ARRAY) )
		{
			// Object passed by value. AngelScript gives us a pointer to a copy.
			void *copy = *(void**)sp;
			if( t.GetTypeInfo()->flags & COMPLEX_MASK )
			{
				// Non-trivial C++ types are passed by invisible reference;
				// the engine frees the copy after the call.
				ab.Int((asPWORD)copy);
			}
			else
			{
				ab.Memory(copy, t.GetSizeInMemoryBytes());
				engine->CallFree(copy);
			}
			sp += AS_PTR_SIZE;
		}
		else if( t.IsFloatType() )
		{
			float f; memcpy(&f, sp, 4);
			ab.Float(f);
			sp += 1;
		}
		else if( t.IsDoubleType() )
		{
			double d; memcpy(&d, sp, 8);
			ab.Double(d);
			sp += 2;
		}
		else if( t.GetSizeOnStackDWords() == 2 )
		{
			// 64-bit integer (or a funcdef/pointer-sized primitive)
			asQWORD v; memcpy(&v, sp, 8);
			ab.Int(v);
			sp += 2;
		}
		else
		{
			bool isSigned = t.IsIntegerType() || t.IsEnumType(); // int8/16/32 and enums are signed
			ab.Int(ReadSmallInt(sp, t.GetSizeInMemoryBytes(), isSigned));
			sp += 1;
		}
	}

	if( callConv == ICC_CDECL_OBJLAST || callConv == ICC_CDECL_OBJLAST_RETURNINMEM ||
	    callConv == ICC_THISCALL_OBJLAST || callConv == ICC_THISCALL_OBJLAST_RETURNINMEM ||
	    callConv == ICC_VIRTUAL_THISCALL_OBJLAST || callConv == ICC_VIRTUAL_THISCALL_OBJLAST_RETURNINMEM )
		ab.Int((asPWORD)postObj);

	if( ab.overflow )
	{
		context->SetInternalException(TXT_INVALID_CALLING_CONVENTION);
		return 0;
	}

	double fpResult = 0;
	asQWORD retQW = as_ppc64_call(ab.slots, (asQWORD)ab.numSlots, ab.fprs, func, &fpResult);

	// as_callfunc.cpp reads a one-DWORD primitive result from the high word
	// of retQW on big-endian hosts, but a one-DWORD value object (for
	// example asOBJ_APP_PRIMITIVE) from the low word.
	bool valueObject = (descr->returnType.IsObject() || descr->returnType.IsFuncdef()) &&
	                   !descr->returnType.IsReference() && !descr->returnType.IsObjectHandle();
	int  shift       = (sysFunc->hostReturnSize == 1 && !valueObject) ? 32 : 0;

	if( sysFunc->hostReturnFloat )
	{
		if( sysFunc->hostReturnSize == 1 )
		{
			float f = (float)fpResult;
			asDWORD bits; memcpy(&bits, &f, 4);
			retQW = (asQWORD)bits << shift;
		}
		else
			memcpy(&retQW, &fpResult, 8);
	}
	else if( sysFunc->hostReturnSize == 1 )
	{
		retQW = (retQW & 0xFFFFFFFFULL) << shift;
	}

	return retQW;
}

END_AS_NAMESPACE

#endif // AS_PPC_64 && AS_PPC64_ELFV1
#endif // AS_MAX_PORTABILITY
