// Modified by ReUnite (2026-10-23): PS2 float range (0x7FFFFFFF maximum, exponent 255 finite, flush below 2^-126) merged into the EE FPU / VU0 helpers from PS2Recomp eb8688b.
// Modified by ReUnite (2026-10-24): ps2VuMacroFmacFlags, the MAC/status flags of VU0 macro-mode FMAC instructions.
#ifndef PS2_RUNTIME_MACROS_H
#define PS2_RUNTIME_MACROS_H
#include <cstdint>
#include <cmath>
#include <cstring>
#include <bit>
#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(USE_SSE2NEON)
#include "sse2neon.h"
#else
#include <immintrin.h> // For SSE/AVX intrinsics
#endif

#include "ps2_runtime.h"

static PS2_FORCEINLINE int32_t Ps2ExtractEpi32(__m128i v, int index)
{
    switch (index & 3)
    {
    case 0:
        return _mm_extract_epi32(v, 0);
    case 1:
        return _mm_extract_epi32(v, 1);
    case 2:
        return _mm_extract_epi32(v, 2);
    default:
        return _mm_extract_epi32(v, 3);
    }
}

static PS2_FORCEINLINE int64_t Ps2ExtractEpi64(__m128i v, int index)
{
    if ((index & 1) == 0)
    {
        return _mm_cvtsi128_si64(v);
    }
    else
    {
        return _mm_extract_epi64(v, 1);
    }
}

static inline uint32_t ps2_clz32(uint32_t x)
{
    return static_cast<uint32_t>(std::countl_zero(x));
}

static PS2_FORCEINLINE uint64_t Ps2HiLoToU64(uint64_t hi, uint64_t lo)
{
    return ((hi & 0xFFFFFFFFull) << 32) | (lo & 0xFFFFFFFFull);
}

static PS2_FORCEINLINE uint64_t Ps2SignExt32ToU64(uint32_t v)
{
    return (uint64_t)(int64_t)(int32_t)v;
}

// PLZCW: Count leading bits that match the sign bit, minus 1.
// For positive values: count leading zeros minus 1 (excludes sign bit).
// For negative values: count leading ones minus 1 (excludes sign bit).
// Special cases: 0x00000000 -> 31, 0xFFFFFFFF -> 31.
static inline uint32_t ps2_plzcw32(uint32_t x)
{
    if (x == 0 || x == 0xFFFFFFFF)
        return 31;
    if (x & 0x80000000u)
        x = ~x; // If sign bit set, invert to count leading ones as zeros
    return static_cast<uint32_t>(std::countl_zero(x)) - 1;
}

#define PS2_BLENDV_PS(a, b, mask) _mm_blendv_ps((a), (b), (mask))
#define PS2_MIN_EPI32(a, b) _mm_min_epi32((a), (b))
#define PS2_MAX_EPI32(a, b) _mm_max_epi32((a), (b))
#define PS2_SHUFFLE_EPI8(v, mask) _mm_shuffle_epi8((v), (mask))

#define PS2_EXTRACT_EPI32(v, i) Ps2ExtractEpi32((v), (i))
#define PS2_EXTRACT_EPI64(v, i) Ps2ExtractEpi64((v), (i))

#define PS2_EXTRACT_EPI32_0(v) Ps2ExtractEpi32((v), 0)
#define PS2_EXTRACT_EPI32_1(v) Ps2ExtractEpi32((v), 1)
#define PS2_EXTRACT_EPI32_2(v) Ps2ExtractEpi32((v), 2)
#define PS2_EXTRACT_EPI32_3(v) Ps2ExtractEpi32((v), 3)

#define PS2_EXTRACT_EPI64_0(v) Ps2ExtractEpi64((v), 0)
#define PS2_EXTRACT_EPI64_1(v) Ps2ExtractEpi64((v), 1)

// Basic MIPS arithmetic operations
#define ADD32(a, b) ((uint32_t)((a) + (b)))
#define ADD32_OV(rs, rt, result32, overflow)              \
    do                                                    \
    {                                                     \
        int32_t _a = (int32_t)(rs);                       \
        int32_t _b = (int32_t)(rt);                       \
        int32_t _r = _a + _b;                             \
        overflow = (((_a ^ _b) >= 0) && ((_a ^ _r) < 0)); \
        result32 = (uint32_t)_r;                          \
    } while (0);
#define SUB32(a, b) ((uint32_t)((a) - (b)))
#define SUB32_OV(rs, rt, result32, overflow)             \
    do                                                   \
    {                                                    \
        int32_t _a = (int32_t)(rs);                      \
        int32_t _b = (int32_t)(rt);                      \
        int32_t _r = _a - _b;                            \
        overflow = (((_a ^ _b) < 0) && ((_a ^ _r) < 0)); \
        result32 = (uint32_t)_r;                         \
    } while (0);
#define MUL32(a, b) ((uint32_t)((a) * (b)))
#define DIV32(a, b) ((uint32_t)((a) / (b)))
#define AND32(a, b) ((uint32_t)((a) & (b)))
#define OR32(a, b) ((uint32_t)((a) | (b)))
#define XOR32(a, b) ((uint32_t)((a) ^ (b)))
#define NOR32(a, b) ((uint32_t)(~((a) | (b))))
#define SLL32(a, b) ((uint32_t)((a) << (b)))
#define SRL32(a, b) ((uint32_t)((a) >> (b)))
#define SRA32(a, b) ((uint32_t)((int32_t)(a) >> (b)))
#define SLT32(a, b) ((uint32_t)((int32_t)(a) < (int32_t)(b) ? 1 : 0))
#define SLTU32(a, b) ((uint32_t)((a) < (b) ? 1 : 0))

// PS2-specific 128-bit MMI operations
#define PS2_PEXTLW(a, b) _mm_unpacklo_epi32((__m128i)(b), (__m128i)(a))
#define PS2_PEXTUW(a, b) _mm_unpackhi_epi32((__m128i)(b), (__m128i)(a))
#define PS2_PEXTLH(a, b) _mm_unpacklo_epi16((__m128i)(b), (__m128i)(a))
#define PS2_PEXTUH(a, b) _mm_unpackhi_epi16((__m128i)(b), (__m128i)(a))
#define PS2_PEXTLB(a, b) _mm_unpacklo_epi8((__m128i)(b), (__m128i)(a))
#define PS2_PEXTUB(a, b) _mm_unpackhi_epi8((__m128i)(b), (__m128i)(a))
#define PS2_PADDW(a, b) _mm_add_epi32((__m128i)(a), (__m128i)(b))
#define PS2_PSUBW(a, b) _mm_sub_epi32((__m128i)(a), (__m128i)(b))
#define PS2_PMAXW(a, b) PS2_MAX_EPI32((__m128i)(a), (__m128i)(b))
#define PS2_PMINW(a, b) PS2_MIN_EPI32((__m128i)(a), (__m128i)(b))
#define PS2_PADDH(a, b) _mm_add_epi16((__m128i)(a), (__m128i)(b))
#define PS2_PSUBH(a, b) _mm_sub_epi16((__m128i)(a), (__m128i)(b))
#define PS2_PMAXH(a, b) _mm_max_epi16((__m128i)(a), (__m128i)(b))
#define PS2_PMINH(a, b) _mm_min_epi16((__m128i)(a), (__m128i)(b))
#define PS2_PADDB(a, b) _mm_add_epi8((__m128i)(a), (__m128i)(b))
#define PS2_PSUBB(a, b) _mm_sub_epi8((__m128i)(a), (__m128i)(b))
#define PS2_PAND(a, b) _mm_and_si128((__m128i)(a), (__m128i)(b))
#define PS2_POR(a, b) _mm_or_si128((__m128i)(a), (__m128i)(b))
#define PS2_PXOR(a, b) _mm_xor_si128((__m128i)(a), (__m128i)(b))
#define PS2_PNOR(a, b) _mm_xor_si128(_mm_or_si128((__m128i)(a), (__m128i)(b)), _mm_set1_epi32(0xFFFFFFFF))

// PS2 float semantics (EE FPU and VU0 macro mode). The PS2 float has no Inf, NaN or denormals:
//   - exponent 255 is an ordinary exponent, so 0x7F800000 is 2^128 and the largest value is 0x7FFFFFFF;
//   - exponent 0 is zero whatever the mantissa holds;
//   - a result of 2^129 or more saturates to +-0x7FFFFFFF, one below 2^-126 becomes +-0;
//   - x/0 gives +-0x7FFFFFFF.
// A host float cannot hold the exponent-255 values, so anything that touches them is computed in double. That path
// is rare and kept out of line; the inline part is the host operation plus one range check on the result.
// The range handling is ported from PS2Recomp eb8688b (#272, drakolord), which checked it against the hardware
// results in ps2autotests (tests/cpu/ee_fpu; the table is in ps2xTest/src/ps2_float_hw_vectors.inc). The FCR31 and
// VU status flags, the ADD.S/SUB.S operand alignment and the round-to-nearest divider and square root are the SotC
// fork's model (PS2Recomp 8b51cb9, 9bb389e, c419f26, after PCSX2's FPU.cpp and x86/iFPU.cpp) and stay.
// Left to the host: MUL.S and the vector operations do not look for an operand with exponent 0 and a non-zero
// mantissa, so it takes part with its tiny host value instead of as zero. The EE thread runs with DAZ (src/main.cpp),
// where such an operand cannot occur; ADD.S/SUB.S zero it in ps2FpuAlignOperands anyway.
#if defined(_MSC_VER)
#define PS2_FLOAT_NOINLINE __declspec(noinline)
#else
#define PS2_FLOAT_NOINLINE __attribute__((noinline))
#endif

constexpr uint32_t PS2_FLOAT_MAX_BITS = 0x7FFFFFFFu;
constexpr uint32_t PS2_FLOAT_EXP_MASK = 0x7F800000u;
constexpr uint32_t PS2_FLOAT_SIGN_MASK = 0x80000000u;

PS2_FORCEINLINE uint32_t ps2FloatBits(float value)
{
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

PS2_FORCEINLINE float ps2FloatFromBits(uint32_t bits)
{
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

// +-0x7FFFFFFF with the sign bit of signSource: the saturated result, and the result of x/0.
PS2_FORCEINLINE float ps2SignedFloatMax(uint32_t signSource)
{
    return ps2FloatFromBits((signSource & PS2_FLOAT_SIGN_MASK) | PS2_FLOAT_MAX_BITS);
}

// Exponent 0 is zero whatever the mantissa holds; this is also the divider's zero test.
PS2_FORCEINLINE bool ps2FloatIsZero(float value)
{
    return (ps2FloatBits(value) & PS2_FLOAT_EXP_MASK) == 0u;
}

// True when a host float operation cannot be trusted with value: exponent 255, or exponent 0 with a non-zero
// mantissa. +-0 and the normal numbers are not special, so a host result of +-0 stays on the fast path.
PS2_FORCEINLINE bool ps2FloatIsSpecial(float value)
{
    const uint32_t magnitude = ps2FloatBits(value) & 0x7FFFFFFFu;
    return magnitude != 0u && (magnitude - 0x00800000u) >= 0x7F000000u;
}

// The PS2 value of a bit pattern, exact in double: 2^128 * 1.m for exponent 255, +-0 for exponent 0.
inline double ps2FloatToDouble(float value)
{
    const uint32_t bits = ps2FloatBits(value);
    const uint32_t exponent = bits & PS2_FLOAT_EXP_MASK;
    if (exponent == 0u)
        return static_cast<double>(ps2FloatFromBits(bits & PS2_FLOAT_SIGN_MASK));
    if (exponent == PS2_FLOAT_EXP_MASK)
        return static_cast<double>(ps2FloatFromBits(bits - 0x00800000u)) * 2.0;
    return static_cast<double>(value);
}

// Back into the PS2 range: +-0x7FFFFFFF from 2^129 up, +-0 below 2^-126, exponent 255 for [2^128, 2^129).
inline float ps2FloatFromDouble(double value)
{
    const double magnitude = std::fabs(value);
    const uint32_t sign = std::signbit(value) ? PS2_FLOAT_SIGN_MASK : 0u;
    if (magnitude >= 0x1p129)
        return ps2FloatFromBits(sign | PS2_FLOAT_MAX_BITS);
    if (magnitude < 0x1p-126)
        return ps2FloatFromBits(sign);
    if (magnitude >= 0x1p128)
    {
        // Convert one exponent lower, then put the exponent back as 255.
        const uint32_t bits = ps2FloatBits(static_cast<float>(value * 0.5));
        if ((bits & PS2_FLOAT_EXP_MASK) == PS2_FLOAT_EXP_MASK)
            return ps2FloatFromBits(sign | PS2_FLOAT_MAX_BITS);
        return ps2FloatFromBits(bits + 0x00800000u);
    }
    // A value that rounds up to 2^128 comes out as the host's Inf pattern, which is 2^128 on the PS2.
    return static_cast<float>(value);
}

// The double paths. Each recomputes the host result first: the vector path calls them for every lane once one lane
// needs them, and a lane whose operands and result are ordinary must keep its host result bit for bit.
PS2_FLOAT_NOINLINE inline float ps2FloatAddSlow(float a, float b)
{
    const float result = a + b;
    if (!ps2FloatIsSpecial(a) && !ps2FloatIsSpecial(b) && !ps2FloatIsSpecial(result))
        return result;
    return ps2FloatFromDouble(ps2FloatToDouble(a) + ps2FloatToDouble(b));
}

PS2_FLOAT_NOINLINE inline float ps2FloatSubSlow(float a, float b)
{
    const float result = a - b;
    if (!ps2FloatIsSpecial(a) && !ps2FloatIsSpecial(b) && !ps2FloatIsSpecial(result))
        return result;
    return ps2FloatFromDouble(ps2FloatToDouble(a) - ps2FloatToDouble(b));
}

PS2_FLOAT_NOINLINE inline float ps2FloatMulSlow(float a, float b)
{
    const float result = a * b;
    if (!ps2FloatIsSpecial(a) && !ps2FloatIsSpecial(b) && !ps2FloatIsSpecial(result))
        return result;
    return ps2FloatFromDouble(ps2FloatToDouble(a) * ps2FloatToDouble(b));
}

// The callers have dealt with a zero divisor or radicand (exponent 0) before coming here.
PS2_FLOAT_NOINLINE inline float ps2FloatDivideSlow(float dividend, float divisor)
{
    return ps2FloatFromDouble(ps2FloatToDouble(dividend) / ps2FloatToDouble(divisor));
}

PS2_FLOAT_NOINLINE inline float ps2FloatSqrtSlow(float value)
{
    return ps2FloatFromDouble(std::sqrt(std::fabs(ps2FloatToDouble(value))));
}

// Range fix for a result whose operands were ordinary: exponent 255 saturates to +-0x7FFFFFFF, exponent 0 flushes to
// +-0. (Was +-0x7F7FFFFF, PCSX2's clamp to the host range; the hardware's maximum is 0x7FFFFFFF.)
PS2_FORCEINLINE float ps2FpuClamp(float value)
{
    uint32_t bits = ps2FloatBits(value);
    const uint32_t exponent = bits & PS2_FLOAT_EXP_MASK;
    if (exponent == PS2_FLOAT_EXP_MASK)
        bits |= PS2_FLOAT_MAX_BITS;
    else if (exponent == 0u)
        bits &= PS2_FLOAT_SIGN_MASK;
    return ps2FloatFromBits(bits);
}

// ps2FpuClamp lane by lane.
PS2_FORCEINLINE __m128 ps2VuClampVector(__m128 value)
{
    const __m128i bits = _mm_castps_si128(value);
    const __m128i exponentMask = _mm_set1_epi32(0x7F800000);
    const __m128i magnitudeMask = _mm_set1_epi32(0x7FFFFFFF);
    const __m128i exponent = _mm_and_si128(bits, exponentMask);
    const __m128i saturate = _mm_and_si128(_mm_cmpeq_epi32(exponent, exponentMask), magnitudeMask);
    const __m128i flush = _mm_and_si128(_mm_cmpeq_epi32(exponent, _mm_setzero_si128()), magnitudeMask);
    return _mm_castsi128_ps(_mm_andnot_si128(flush, _mm_or_si128(bits, saturate)));
}

// The EE adder aligns the smaller operand to the larger one with a single guard bit and drops what falls below
// (PCSX2 x86/iFPU.cpp FPU_ADD_SUB, "Coded by Nneeve"): an exponent difference of 25 or more leaves only its sign.
// Operands with exponent 0 are zero.
PS2_FORCEINLINE void ps2FpuAlignOperands(float &a, float &b)
{
    uint32_t ua = ps2FloatBits(a);
    uint32_t ub = ps2FloatBits(b);
    if ((ua & PS2_FLOAT_EXP_MASK) == 0u)
        ua &= PS2_FLOAT_SIGN_MASK;
    if ((ub & PS2_FLOAT_EXP_MASK) == 0u)
        ub &= PS2_FLOAT_SIGN_MASK;
    const int32_t diff = static_cast<int32_t>((ua >> 23) & 0xFFu) - static_cast<int32_t>((ub >> 23) & 0xFFu);
    if (diff >= 25)
        ub &= PS2_FLOAT_SIGN_MASK;
    else if (diff > 0)
        ub &= 0xFFFFFFFFu << (diff - 1);
    else if (diff <= -25)
        ua &= PS2_FLOAT_SIGN_MASK;
    else if (diff < 0)
        ua &= 0xFFFFFFFFu << (-diff - 1);
    a = ps2FloatFromBits(ua);
    b = ps2FloatFromBits(ub);
}

// An exponent-255 operand always leaves exponent 255 in the host result of an addition, subtraction or multiplication
// (Inf or NaN), so the result alone tells which operations need the double path.
PS2_FORCEINLINE float ps2FpuAdd(float a, float b)
{
    ps2FpuAlignOperands(a, b);
    const float result = a + b;
    return ps2FloatIsSpecial(result) ? ps2FloatAddSlow(a, b) : result;
}

PS2_FORCEINLINE float ps2FpuSub(float a, float b)
{
    ps2FpuAlignOperands(a, b);
    const float result = a - b;
    return ps2FloatIsSpecial(result) ? ps2FloatSubSlow(a, b) : result;
}

PS2_FORCEINLINE float ps2FpuMul(float a, float b)
{
    const float result = a * b;
    return ps2FloatIsSpecial(result) ? ps2FloatMulSlow(a, b) : result;
}

PS2_FORCEINLINE uint32_t ps2FpuCompareKey(float value)
{
    uint32_t bits = ps2FloatBits(value);
    if ((bits & 0x7F800000u) == 0u)
        bits = 0u;
    return (bits & 0x80000000u) != 0u ? ~bits : bits ^ 0x80000000u;
}

constexpr uint32_t PS2_FCR31_I = 0x00020000u;
constexpr uint32_t PS2_FCR31_D = 0x00010000u;
constexpr uint32_t PS2_FCR31_SI = 0x00000040u;
constexpr uint32_t PS2_FCR31_SD = 0x00000020u;

// The EE divider and square-root unit round to nearest whatever the thread's MXCSR says (round toward zero on the EE
// thread, src/main.cpp); the adder and multiplier take the thread's mode.
struct Ps2FpuRoundNearestScope
{
    uint32_t csr;
    PS2_FORCEINLINE Ps2FpuRoundNearestScope() : csr(_mm_getcsr()) { _mm_setcsr(csr & ~0x6000u); }
    PS2_FORCEINLINE ~Ps2FpuRoundNearestScope() { _mm_setcsr(csr); }
    Ps2FpuRoundNearestScope(const Ps2FpuRoundNearestScope &) = delete;
    Ps2FpuRoundNearestScope &operator=(const Ps2FpuRoundNearestScope &) = delete;
};

inline float ps2FpuDivideNearest(float dividend, float divisor)
{
    const uint32_t csr = _mm_getcsr();
    _mm_setcsr(csr & ~0x6000u);
    const float result = _mm_cvtss_f32(_mm_div_ss(_mm_set_ss(dividend), _mm_set_ss(divisor)));
    _mm_setcsr(csr);
    return result;
}

inline float ps2FpuSqrtNearest(float value)
{
    const uint32_t csr = _mm_getcsr();
    _mm_setcsr(csr & ~0x6000u);
    const float result = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(value)));
    _mm_setcsr(csr);
    return result;
}

// DIV.S without the flags (FPU_DIV_S): x/0 gives +-0x7FFFFFFF with the sign of fs xor ft, otherwise the quotient in
// the PS2 range.
inline float ps2FpuDivideValue(float dividend, float divisor)
{
    if (ps2FloatIsZero(divisor))
        return ps2SignedFloatMax(ps2FloatBits(dividend) ^ ps2FloatBits(divisor));
    const float result = ps2FpuDivideNearest(dividend, divisor);
    if (!ps2FloatIsSpecial(dividend) && !ps2FloatIsSpecial(divisor) && !ps2FloatIsSpecial(result))
        return result;
    Ps2FpuRoundNearestScope nearest;
    return ps2FloatDivideSlow(dividend, divisor);
}

// SQRT.S without the flags (FPU_SQRT_S): sqrt(|ft|), +0 for a zero ft of either sign (ps2autotests), never negative.
inline float ps2FpuSqrtValue(float value)
{
    const uint32_t exponent = ps2FloatBits(value) & PS2_FLOAT_EXP_MASK;
    if (exponent == 0u)
        return 0.0f;
    if (exponent != PS2_FLOAT_EXP_MASK)
        return ps2FpuSqrtNearest(std::fabs(value)); // the root of a normal number is normal
    Ps2FpuRoundNearestScope nearest;
    return ps2FloatSqrtSlow(value);
}

// RSQRT.S without the flags (FPU_RSQRT_S): fs / sqrt(|ft|), the root rounded to a float before the division as on the
// hardware. The sign of ft is ignored throughout, so a zero ft gives +-0x7FFFFFFF with the sign of fs alone
// (ps2autotests; PCSX2's microVU does the same for the VU).
inline float ps2FpuRsqrtValue(float numerator, float value)
{
    if (ps2FloatIsZero(value))
        return ps2SignedFloatMax(ps2FloatBits(numerator));
    return ps2FpuDivideValue(numerator, ps2FpuSqrtValue(value));
}

inline float ps2FpuDivide(uint32_t &fcr31, float dividend, float divisor)
{
    if (ps2FloatIsZero(divisor))
        fcr31 |= ps2FloatIsZero(dividend) ? (PS2_FCR31_I | PS2_FCR31_SI) : (PS2_FCR31_D | PS2_FCR31_SD);
    return ps2FpuDivideValue(dividend, divisor);
}

inline float ps2FpuSqrt(uint32_t &fcr31, float value)
{
    if ((ps2FloatBits(value) & PS2_FLOAT_SIGN_MASK) != 0u && !ps2FloatIsZero(value))
        fcr31 |= PS2_FCR31_I | PS2_FCR31_SI;
    return ps2FpuSqrtValue(value);
}

inline float ps2FpuRsqrt(uint32_t &fcr31, float numerator, float value)
{
    if (ps2FloatIsZero(value))
        fcr31 |= PS2_FCR31_D | PS2_FCR31_SD;
    else if ((ps2FloatBits(value) & PS2_FLOAT_SIGN_MASK) != 0u)
        fcr31 |= PS2_FCR31_I | PS2_FCR31_SI;
    return ps2FpuRsqrtValue(numerator, value);
}

inline int32_t ps2FpuConvertToWord(float value)
{
    const uint32_t bits = ps2FloatBits(value);
    if ((bits & 0x7F800000u) >= 0x4F000000u)
        return (bits & 0x80000000u) ? INT32_MIN : INT32_MAX;
    return static_cast<int32_t>(value);
}

constexpr uint16_t PS2_VU_STATUS_I = 0x0010u;
constexpr uint16_t PS2_VU_STATUS_D = 0x0020u;
constexpr uint16_t PS2_VU_STATUS_IS = 0x0400u;
constexpr uint16_t PS2_VU_STATUS_DS = 0x0800u;

// VU0 macro mode DIV/SQRT/RSQRT: the same range as the FPU, the VU status flags, and the thread's rounding mode.
inline float ps2VuDivide(uint16_t &status, float dividend, float divisor)
{
    status &= static_cast<uint16_t>(~(PS2_VU_STATUS_I | PS2_VU_STATUS_D));
    if (ps2FloatIsZero(divisor))
    {
        if (ps2FloatIsZero(dividend))
            status |= PS2_VU_STATUS_I | PS2_VU_STATUS_IS;
        else
            status |= PS2_VU_STATUS_D | PS2_VU_STATUS_DS;
        return ps2SignedFloatMax(ps2FloatBits(dividend) ^ ps2FloatBits(divisor));
    }
    const float result = dividend / divisor;
    if (!ps2FloatIsSpecial(dividend) && !ps2FloatIsSpecial(divisor) && !ps2FloatIsSpecial(result))
        return result;
    return ps2FloatDivideSlow(dividend, divisor);
}

inline float ps2VuSqrtValue(float value)
{
    const uint32_t exponent = ps2FloatBits(value) & PS2_FLOAT_EXP_MASK;
    if (exponent == 0u)
        return 0.0f;
    if (exponent != PS2_FLOAT_EXP_MASK)
        return std::sqrt(std::fabs(value));
    return ps2FloatSqrtSlow(value);
}

inline float ps2VuSqrt(uint16_t &status, float value)
{
    status &= static_cast<uint16_t>(~(PS2_VU_STATUS_I | PS2_VU_STATUS_D));
    if ((ps2FloatBits(value) & PS2_FLOAT_SIGN_MASK) != 0u && !ps2FloatIsZero(value))
        status |= PS2_VU_STATUS_I | PS2_VU_STATUS_IS;
    return ps2VuSqrtValue(value);
}

// A zero ft gives +-0x7FFFFFFF with the sign of fs alone (PCSX2 x86/microVU_Lower.inl mVU_RSQRT, and the EE FPU's
// hardware results), with I for a zero fs and D otherwise.
inline float ps2VuRsqrt(uint16_t &status, float numerator, float value)
{
    status &= static_cast<uint16_t>(~(PS2_VU_STATUS_I | PS2_VU_STATUS_D));
    if (ps2FloatIsZero(value))
    {
        if (ps2FloatIsZero(numerator))
            status |= PS2_VU_STATUS_I | PS2_VU_STATUS_IS;
        else
            status |= PS2_VU_STATUS_D | PS2_VU_STATUS_DS;
        return ps2SignedFloatMax(ps2FloatBits(numerator));
    }
    if ((ps2FloatBits(value) & PS2_FLOAT_SIGN_MASK) != 0u)
        status |= PS2_VU_STATUS_I | PS2_VU_STATUS_IS;
    const float root = ps2VuSqrtValue(value);
    const float result = numerator / root;
    if (!ps2FloatIsSpecial(numerator) && !ps2FloatIsSpecial(result))
        return result;
    return ps2FloatDivideSlow(numerator, root);
}

// VU0 macro mode vector arithmetic. The host result is tested once per vector: a lane with exponent 255 (an overflow,
// or an exponent-255 operand, which always leaves Inf or NaN in a sum, difference or product) sends the whole vector
// through the lane-by-lane double path; lanes with exponent 0 are flushed to +-0.
enum class Ps2VuVectorOp
{
    Add,
    Sub,
    Mul
};

PS2_FLOAT_NOINLINE inline __m128 ps2VuVectorSlow(__m128 a, __m128 b, Ps2VuVectorOp op)
{
    alignas(16) float la[4];
    alignas(16) float lb[4];
    alignas(16) float lr[4];
    _mm_store_ps(la, a);
    _mm_store_ps(lb, b);
    for (int i = 0; i < 4; ++i)
    {
        switch (op)
        {
        case Ps2VuVectorOp::Add:
            lr[i] = ps2FloatAddSlow(la[i], lb[i]);
            break;
        case Ps2VuVectorOp::Sub:
            lr[i] = ps2FloatSubSlow(la[i], lb[i]);
            break;
        default:
            lr[i] = ps2FloatMulSlow(la[i], lb[i]);
            break;
        }
    }
    return _mm_load_ps(lr);
}

PS2_FORCEINLINE __m128 ps2VuFinishVector(__m128 a, __m128 b, __m128 result, Ps2VuVectorOp op)
{
    const __m128i exponentMask = _mm_set1_epi32(0x7F800000);
    const __m128i exponent = _mm_and_si128(_mm_castps_si128(result), exponentMask);
    if (_mm_movemask_epi8(_mm_cmpeq_epi32(exponent, exponentMask)) != 0)
        return ps2VuVectorSlow(a, b, op);
    const __m128i flush = _mm_and_si128(_mm_cmpeq_epi32(exponent, _mm_setzero_si128()), _mm_set1_epi32(0x7FFFFFFF));
    return _mm_castsi128_ps(_mm_andnot_si128(flush, _mm_castps_si128(result)));
}

PS2_FORCEINLINE __m128 ps2VuAdd(__m128 a, __m128 b)
{
    return ps2VuFinishVector(a, b, _mm_add_ps(a, b), Ps2VuVectorOp::Add);
}

PS2_FORCEINLINE __m128 ps2VuSub(__m128 a, __m128 b)
{
    return ps2VuFinishVector(a, b, _mm_sub_ps(a, b), Ps2VuVectorOp::Sub);
}

PS2_FORCEINLINE __m128 ps2VuMul(__m128 a, __m128 b)
{
    return ps2VuFinishVector(a, b, _mm_mul_ps(a, b), Ps2VuVectorOp::Mul);
}

// PS2 VU (Vector Unit) operations
#define PS2_VADD(a, b) ps2VuAdd((__m128)(a), (__m128)(b))
#define PS2_VSUB(a, b) ps2VuSub((__m128)(a), (__m128)(b))
#define PS2_VMUL(a, b) ps2VuMul((__m128)(a), (__m128)(b))
#define PS2_VDIV(a, b) _mm_div_ps((__m128)(a), (__m128)(b))
#define PS2_VMULQ(a, q) ps2VuMul((__m128)(a), _mm_set1_ps(q))
#define PS2_VBLEND(a, b, mask) PS2_BLENDV_PS((__m128)(a), (__m128)(b), (__m128)(mask))

// MAC and status flags of a VU0 macro-mode FMAC result (VADD/VSUB/VMUL/VMADD/VMSUB/VOPMSUB and the ACC forms; MAX/MINI
// set none), as PCSX2's VU_MAC_UPDATE/VU_STAT_UPDATE (VUflags.cpp) and the VU1 interpreter here: per lane, in the
// MAC register, Z at bit (3 - lane) (x = bit 3 ... w = bit 0), S at +4, U at +8, O at +12; lanes outside the
// destination mask are cleared. The status register gets Z/S/U/O (bits 0-3) when any lane has them, and the same
// bits ORed into the sticky copies (bits 6-9); bits 4-5 (D/I, from DIV/SQRT/RSQRT) and 10-11 stay. The generated
// code calls this with the result before the register write, so the "vsub.xyzw vf0, vfa, vfb; cfc2 vi17" vector
// compare reads the right flags (the write to vf0 itself is discarded, vf0 being constant).
// vf0 is the constant (0, 0, 0, 1): the recompiler routes every write to it here instead (the game's vector compare is
// "vsub.xyzw vf0, vfa, vfb" for the flags; Nicktoons Unite's normalize then read vf0.w back as 0 and zeroed its camera).
PS2_FORCEINLINE void ps2VuDiscard(__m128) {}

PS2_FORCEINLINE void ps2VuMacroFmacFlags(uint32_t &macFlags, uint16_t &status, __m128 result, uint32_t destMask)
{
    alignas(16) uint32_t bits[4];
    _mm_store_si128(reinterpret_cast<__m128i *>(bits), _mm_castps_si128(result));
    uint32_t mac = macFlags;
    for (uint32_t component = 0; component < 4u; ++component)
    {
        const uint32_t shift = 3u - component; // x = 3 ... w = 0
        if ((destMask & (1u << shift)) == 0u)
        {
            mac &= ~(0x1111u << shift);
            continue;
        }
        const uint32_t v = bits[component];
        const uint32_t exponent = (v >> 23) & 0xFFu;
        mac = (v & 0x80000000u) ? (mac | (0x0010u << shift)) : (mac & ~(0x0010u << shift));
        if ((v & 0x7FFFFFFFu) == 0u)
            mac = (mac & ~(0x1100u << shift)) | (0x0001u << shift);
        else if (exponent == 0u)
            mac = (mac & ~(0x1000u << shift)) | (0x0101u << shift);
        else if (exponent == 0xFFu)
            mac = (mac & ~(0x0101u << shift)) | (0x1000u << shift);
        else
            mac &= ~(0x1101u << shift);
    }
    macFlags = mac;
    uint32_t current = 0u;
    if (mac & 0x000Fu)
        current |= 0x1u;
    if (mac & 0x00F0u)
        current |= 0x2u;
    if (mac & 0x0F00u)
        current |= 0x4u;
    if (mac & 0xF000u)
        current |= 0x8u;
    status = static_cast<uint16_t>((status & 0x0FF0u) | current | (current << 6));
}

// Memory access helpers - Hybrid Fast/Slow Path
// Fast path: Direct RDRAM access (masked).
// Slow path: Full runtime->Load/Store

static PS2_FORCEINLINE bool Ps2FastRangeIsContiguous(uint32_t offset, uint32_t bytes)
{
    return offset <= (PS2_RAM_SIZE - bytes);
}

static PS2_FORCEINLINE uint8_t Ps2FastRead8(const uint8_t *rdram, uint32_t addr)
{
    return rdram[addr & PS2_RAM_MASK];
}

static PS2_FORCEINLINE uint16_t Ps2FastRead16(const uint8_t *rdram, uint32_t addr)
{
    const uint32_t offset = addr & PS2_RAM_MASK;
    if (!Ps2FastRangeIsContiguous(offset, sizeof(uint16_t)))
    {
        uint8_t wrapped[sizeof(uint16_t)];
        for (uint32_t i = 0; i < sizeof(uint16_t); ++i)
        {
            wrapped[i] = rdram[(offset + i) & PS2_RAM_MASK];
        }
        uint16_t value;
        std::memcpy(&value, wrapped, sizeof(value));
        return value;
    }

    uint16_t value;
    std::memcpy(&value, rdram + offset, sizeof(value));
    return value;
}

static PS2_FORCEINLINE uint32_t Ps2FastRead32(const uint8_t *rdram, uint32_t addr)
{
    const uint32_t offset = addr & PS2_RAM_MASK;
    if (!Ps2FastRangeIsContiguous(offset, sizeof(uint32_t)))
    {
        uint8_t wrapped[sizeof(uint32_t)];
        for (uint32_t i = 0; i < sizeof(uint32_t); ++i)
        {
            wrapped[i] = rdram[(offset + i) & PS2_RAM_MASK];
        }
        uint32_t value;
        std::memcpy(&value, wrapped, sizeof(value));
        return value;
    }

    uint32_t value;
    std::memcpy(&value, rdram + offset, sizeof(value));
    return value;
}

static PS2_FORCEINLINE uint64_t Ps2FastRead64(const uint8_t *rdram, uint32_t addr)
{
    const uint32_t offset = addr & PS2_RAM_MASK;
    if (!Ps2FastRangeIsContiguous(offset, sizeof(uint64_t)))
    {
        uint8_t wrapped[sizeof(uint64_t)];
        for (uint32_t i = 0; i < sizeof(uint64_t); ++i)
        {
            wrapped[i] = rdram[(offset + i) & PS2_RAM_MASK];
        }
        uint64_t value;
        std::memcpy(&value, wrapped, sizeof(value));
        return value;
    }

    uint64_t value;
    std::memcpy(&value, rdram + offset, sizeof(value));
    return value;
}

static PS2_FORCEINLINE __m128i Ps2FastRead128(const uint8_t *rdram, uint32_t addr)
{
    const uint32_t offset = addr & PS2_RAM_MASK & ~0xFu;
    if (!Ps2FastRangeIsContiguous(offset, sizeof(__m128i)))
    {
        alignas(16) uint8_t wrapped[sizeof(__m128i)];
        for (uint32_t i = 0; i < sizeof(__m128i); ++i)
        {
            wrapped[i] = rdram[(offset + i) & PS2_RAM_MASK];
        }
        __m128i value;
        std::memcpy(&value, wrapped, sizeof(value));
        return value;
    }

    __m128i value;
    std::memcpy(&value, rdram + offset, sizeof(value));
    return value;
}

static PS2_FORCEINLINE void Ps2FastWrite8(uint8_t *rdram, uint32_t addr, uint8_t value)
{
    rdram[addr & PS2_RAM_MASK] = value;
}

static PS2_FORCEINLINE void Ps2FastWrite16(uint8_t *rdram, uint32_t addr, uint16_t value)
{
    const uint32_t offset = addr & PS2_RAM_MASK;
    if (!Ps2FastRangeIsContiguous(offset, sizeof(uint16_t)))
    {
        uint8_t wrapped[sizeof(uint16_t)];
        std::memcpy(wrapped, &value, sizeof(value));
        for (uint32_t i = 0; i < sizeof(uint16_t); ++i)
        {
            rdram[(offset + i) & PS2_RAM_MASK] = wrapped[i];
        }
        return;
    }
    std::memcpy(rdram + offset, &value, sizeof(value));
}

static PS2_FORCEINLINE void Ps2FastWrite32(uint8_t *rdram, uint32_t addr, uint32_t value)
{
    const uint32_t offset = addr & PS2_RAM_MASK;
    if (!Ps2FastRangeIsContiguous(offset, sizeof(uint32_t)))
    {
        uint8_t wrapped[sizeof(uint32_t)];
        std::memcpy(wrapped, &value, sizeof(value));
        for (uint32_t i = 0; i < sizeof(uint32_t); ++i)
        {
            rdram[(offset + i) & PS2_RAM_MASK] = wrapped[i];
        }
        return;
    }
    std::memcpy(rdram + offset, &value, sizeof(value));
}

static PS2_FORCEINLINE void Ps2FastWrite64(uint8_t *rdram, uint32_t addr, uint64_t value)
{
    const uint32_t offset = addr & PS2_RAM_MASK;
    if (!Ps2FastRangeIsContiguous(offset, sizeof(uint64_t)))
    {
        uint8_t wrapped[sizeof(uint64_t)];
        std::memcpy(wrapped, &value, sizeof(value));
        for (uint32_t i = 0; i < sizeof(uint64_t); ++i)
        {
            rdram[(offset + i) & PS2_RAM_MASK] = wrapped[i];
        }
        return;
    }
    std::memcpy(rdram + offset, &value, sizeof(value));
}

static PS2_FORCEINLINE void Ps2FastWrite128(uint8_t *rdram, uint32_t addr, __m128i value)
{
    const uint32_t offset = addr & PS2_RAM_MASK & ~0xFu;
    if (!Ps2FastRangeIsContiguous(offset, sizeof(__m128i)))
    {
        alignas(16) uint8_t wrapped[sizeof(__m128i)];
        std::memcpy(wrapped, &value, sizeof(value));
        for (uint32_t i = 0; i < sizeof(__m128i); ++i)
        {
            rdram[(offset + i) & PS2_RAM_MASK] = wrapped[i];
        }
        return;
    }
    std::memcpy(rdram + offset, &value, sizeof(value));
}

#define FAST_READ8(addr) Ps2FastRead8(rdram, (uint32_t)(addr))
#define FAST_READ16(addr) Ps2FastRead16(rdram, (uint32_t)(addr))
#define FAST_READ32(addr) Ps2FastRead32(rdram, (uint32_t)(addr))
#define FAST_READ64(addr) Ps2FastRead64(rdram, (uint32_t)(addr))
#define FAST_READ128(addr) Ps2FastRead128(rdram, (uint32_t)(addr))

#define FAST_WRITE8(addr, val) Ps2FastWrite8(rdram, (uint32_t)(addr), (uint8_t)(val))
#define FAST_WRITE16(addr, val) Ps2FastWrite16(rdram, (uint32_t)(addr), (uint16_t)(val))
#define FAST_WRITE32(addr, val) Ps2FastWrite32(rdram, (uint32_t)(addr), (uint32_t)(val))
#define FAST_WRITE64(addr, val) Ps2FastWrite64(rdram, (uint32_t)(addr), (uint64_t)(val))
#define FAST_WRITE128(addr, val) Ps2FastWrite128(rdram, (uint32_t)(addr), (val))

#define READ8(addr) ([&]() -> uint8_t {                       \
    uint32_t _addr = (uint32_t)(addr);                        \
    return PS2Runtime::isSpecialAddress(_addr)                \
        ? runtime->Load8(rdram, ctx, _addr)                   \
        : FAST_READ8(_addr); }())

#define READ16(addr) ([&]() -> uint16_t {                     \
    uint32_t _addr = (uint32_t)(addr);                        \
    return PS2Runtime::isSpecialAddress(_addr)                \
        ? runtime->Load16(rdram, ctx, _addr)                  \
        : FAST_READ16(_addr); }())

#define READ32(addr) ([&]() -> uint32_t {                     \
    uint32_t _addr = (uint32_t)(addr);                        \
    return PS2Runtime::isSpecialAddress(_addr)                \
        ? runtime->Load32(rdram, ctx, _addr)                  \
        : FAST_READ32(_addr); }())

#define READ64(addr) ([&]() -> uint64_t {                     \
    uint32_t _addr = (uint32_t)(addr);                        \
    return PS2Runtime::isSpecialAddress(_addr)                \
        ? runtime->Load64(rdram, ctx, _addr)                  \
        : FAST_READ64(_addr); }())

#define READ128(addr) ([&]() -> __m128i {                     \
    uint32_t _addr = (uint32_t)(addr) & ~0xFu;                \
    return PS2Runtime::isSpecialAddress(_addr)                \
        ? runtime->Load128(rdram, ctx, _addr)                 \
        : FAST_READ128(_addr); }())

#define WRITE8(addr, val)                                                            \
    do                                                                               \
    {                                                                                \
        uint32_t _addr = (addr);                                                     \
        if (PS2Runtime::isSpecialAddress(_addr))                                     \
            runtime->Store8(rdram, ctx, _addr, (val));                               \
        else                                                                         \
        {                                                                            \
            ps2TraceGuestWrite(rdram, _addr, 1u, (uint8_t)(val), 0u, "WRITE8", ctx); \
            FAST_WRITE8(_addr, (val));                                               \
        }                                                                            \
    } while (0)

#define WRITE16(addr, val)                                                             \
    do                                                                                 \
    {                                                                                  \
        uint32_t _addr = (addr);                                                       \
        if (PS2Runtime::isSpecialAddress(_addr))                                       \
            runtime->Store16(rdram, ctx, _addr, (val));                                \
        else                                                                           \
        {                                                                              \
            ps2TraceGuestWrite(rdram, _addr, 2u, (uint16_t)(val), 0u, "WRITE16", ctx); \
            FAST_WRITE16(_addr, (val));                                                \
        }                                                                              \
    } while (0)

#define WRITE32(addr, val)                                                             \
    do                                                                                 \
    {                                                                                  \
        uint32_t _addr = (addr);                                                       \
        if (PS2Runtime::isSpecialAddress(_addr))                                       \
            runtime->Store32(rdram, ctx, _addr, (val));                                \
        else                                                                           \
        {                                                                              \
            ps2TraceGuestWrite(rdram, _addr, 4u, (uint32_t)(val), 0u, "WRITE32", ctx); \
            FAST_WRITE32(_addr, (val));                                                \
        }                                                                              \
    } while (0)

#define WRITE64(addr, val)                                                             \
    do                                                                                 \
    {                                                                                  \
        uint32_t _addr = (addr);                                                       \
        if (PS2Runtime::isSpecialAddress(_addr))                                       \
            runtime->Store64(rdram, ctx, _addr, (val));                                \
        else                                                                           \
        {                                                                              \
            ps2TraceGuestWrite(rdram, _addr, 8u, (uint64_t)(val), 0u, "WRITE64", ctx); \
            FAST_WRITE64(_addr, (val));                                                \
        }                                                                              \
    } while (0)

#define WRITE128(addr, val)                                                          \
    do                                                                               \
    {                                                                                \
        uint32_t _addr = (uint32_t)(addr) & ~0xFu;                                   \
        __m128i _value = (val);                                                      \
        if (PS2Runtime::isSpecialAddress(_addr))                                     \
            runtime->Store128(rdram, ctx, _addr, _value);                            \
        else                                                                         \
        {                                                                            \
            const uint64_t _lo = static_cast<uint64_t>(PS2_EXTRACT_EPI64_0(_value)); \
            const uint64_t _hi = static_cast<uint64_t>(PS2_EXTRACT_EPI64_1(_value)); \
            ps2TraceGuestWrite(rdram, _addr, 16u, _lo, _hi, "WRITE128", ctx);        \
            FAST_WRITE128(_addr, _value);                                            \
        }                                                                            \
    } while (0)

// Packed Compare Greater Than (PCGT)
#define PS2_PCGTW(a, b) _mm_cmpgt_epi32((__m128i)(a), (__m128i)(b))
#define PS2_PCGTH(a, b) _mm_cmpgt_epi16((__m128i)(a), (__m128i)(b))
#define PS2_PCGTB(a, b) _mm_cmpgt_epi8((__m128i)(a), (__m128i)(b))

// Packed Add with Signed Saturation Word (PADDSW)
inline __m128i ps2_paddsw(__m128i a, __m128i b)
{

    __m128i sum = _mm_add_epi32(a, b);
    // Check for over/underflow. Clamp to either INT32_MIN/INT32_MAX.
    __m128i overflow = _mm_and_si128(_mm_xor_si128(a, sum),
                                     _mm_xor_si128(b, sum));
    // Extract input sign.
    overflow = _mm_srai_epi32(overflow, 31);
    __m128i input_sign = _mm_srai_epi32(a, 31);
    // Select saturation value based on overflow sign.
    #if defined(__SSE4_1__)
    __m128i sat = _mm_blendv_epi8(
        _mm_set1_epi32(INT32_MAX),
        _mm_set1_epi32(INT32_MIN),
        input_sign);
    return _mm_blendv_epi8(sum, sat, overflow);
    #else
    __m128i sat = _mm_or_si128(_mm_and_si128(input_sign, _mm_set1_epi32(INT32_MIN)),
                               _mm_andnot_si128(input_sign, _mm_set1_epi32(INT32_MAX)));
    return _mm_or_si128(_mm_and_si128(overflow, sat),
                        _mm_andnot_si128(overflow, sum));
    #endif
}
#define PS2_PADDSW(a, b) ps2_paddsw((__m128i)(a), (__m128i)(b))

// Packed Subtract with Signed Saturation Word (PSUBSW)
inline __m128i ps2_psubsw(__m128i a, __m128i b)
{
    __m128i diff = _mm_sub_epi32(a, b);
    // Check for over/underflow. Clamp to either INT32_MIN/INT32_MAX.
    __m128i overflow = _mm_and_si128(_mm_xor_si128(a, b),
                                     _mm_xor_si128(a, diff));
    // Extract input sign.
    overflow = _mm_srai_epi32(overflow, 31);
    __m128i input_sign = _mm_srai_epi32(a, 31);
    // Select saturation value based on overflow sign.
    #if defined(__SSE4_1__)
    __m128i sat = _mm_blendv_epi8(
        _mm_set1_epi32(INT32_MAX),
        _mm_set1_epi32(INT32_MIN),
        input_sign);
    return _mm_blendv_epi8(diff, sat, overflow);
    #else
    __m128i sat = _mm_or_si128(_mm_and_si128(input_sign, _mm_set1_epi32(INT32_MIN)),
                               _mm_andnot_si128(input_sign, _mm_set1_epi32(INT32_MAX)));
    return _mm_or_si128(_mm_and_si128(overflow, sat),
                        _mm_andnot_si128(overflow, diff));
    #endif

}
#define PS2_PSUBSW(a, b) ps2_psubsw((__m128i)(a), (__m128i)(b))

// Packed Compare Equal (PCEQ)
#define PS2_PCEQW(a, b) _mm_cmpeq_epi32((__m128i)(a), (__m128i)(b))
#define PS2_PCEQH(a, b) _mm_cmpeq_epi16((__m128i)(a), (__m128i)(b))
#define PS2_PCEQB(a, b) _mm_cmpeq_epi8((__m128i)(a), (__m128i)(b))

// Packed Absolute (PABS)
#define PS2_PABSW(a) _mm_abs_epi32((__m128i)(a))
#define PS2_PABSH(a) _mm_abs_epi16((__m128i)(a))
#define PS2_PABSB(a) _mm_abs_epi8((__m128i)(a))

// Packed Pack (PPAC) - Packs larger elements into smaller ones
inline __m128i ps2_paddu32(__m128i a, __m128i b)
{
    __m128i sum = _mm_add_epi32(a, b);
    __m128i overflow = _mm_cmpgt_epi32(_mm_xor_si128(a, _mm_set1_epi32(INT32_MIN)),
                                       _mm_xor_si128(sum, _mm_set1_epi32(INT32_MIN)));
    return _mm_or_si128(sum, overflow); // overflow lanes become all-1s
}
inline __m128i ps2_psubu32(__m128i a, __m128i b)
{
    __m128i diff = _mm_sub_epi32(a, b);
    // Underflow if a < b (unsigned). Clamp to 0.
    __m128i underflow = _mm_cmpgt_epi32(_mm_xor_si128(b, _mm_set1_epi32(INT32_MIN)),
                                        _mm_xor_si128(a, _mm_set1_epi32(INT32_MIN)));
    return _mm_andnot_si128(underflow, diff); // underflow lanes become 0
}

inline __m128i ps2_ppacw(__m128i rs, __m128i rt)
{
    // rs = [rs3 rs2 rs1 rs0], rt = [rt3 rt2 rt1 rt0]
    return _mm_castps_si128(_mm_shuffle_ps(_mm_castsi128_ps(rt), _mm_castsi128_ps(rs), _MM_SHUFFLE(2, 0, 2, 0)));
}
#define PS2_PPACW(a, b) ps2_ppacw((__m128i)(a), (__m128i)(b))

inline __m128i ps2_ppach(__m128i rs, __m128i rt)
{
    const __m128i mask = _mm_setr_epi8(
        0, 1, 4, 5, 8, 9, 12, 13,  // from rt: halfwords 0,2,4,6
        0, 1, 4, 5, 8, 9, 12, 13); // from rs: halfwords 0,2,4,6
    __m128i lo = _mm_shuffle_epi8(rt, mask);
    __m128i hi = _mm_shuffle_epi8(rs, mask);
    return _mm_unpacklo_epi64(lo, hi);
}
#define PS2_PPACH(a, b) ps2_ppach((__m128i)(a), (__m128i)(b))

inline __m128i ps2_ppacb(__m128i rs, __m128i rt)
{
    const __m128i mask = _mm_setr_epi8(
        0, 2, 4, 6, 8, 10, 12, 14,  // from rt: bytes 0,2,4,6,8,10,12,14
        0, 2, 4, 6, 8, 10, 12, 14); // from rs
    __m128i lo = _mm_shuffle_epi8(rt, mask);
    __m128i hi = _mm_shuffle_epi8(rs, mask);
    return _mm_unpacklo_epi64(lo, hi);
}
#define PS2_PPACB(a, b) ps2_ppacb((__m128i)(a), (__m128i)(b))

// Packed Interleave (PINT)
#define PS2_PINTH(a, b) _mm_unpacklo_epi16(_mm_shuffle_epi32((__m128i)(b), _MM_SHUFFLE(3, 2, 1, 0)), _mm_shuffle_epi32((__m128i)(a), _MM_SHUFFLE(3, 2, 1, 0)))
#define PS2_PINTEH(a, b) _mm_unpackhi_epi16(_mm_shuffle_epi32((__m128i)(b), _MM_SHUFFLE(3, 2, 1, 0)), _mm_shuffle_epi32((__m128i)(a), _MM_SHUFFLE(3, 2, 1, 0)))

// Packed Multiply-Add (PMADD)
#define PS2_PMADDW(a, b) _mm_add_epi32(_mm_mullo_epi32(_mm_shuffle_epi32((__m128i)(a), _MM_SHUFFLE(1, 0, 3, 2)), _mm_shuffle_epi32((__m128i)(b), _MM_SHUFFLE(1, 0, 3, 2))), _mm_mullo_epi32(_mm_shuffle_epi32((__m128i)(a), _MM_SHUFFLE(3, 2, 1, 0)), _mm_shuffle_epi32((__m128i)(b), _MM_SHUFFLE(3, 2, 1, 0))))

// Packed Variable Shifts
#define PS2_PSLLVW(a, b) _mm_custom_sllv_epi32((__m128i)(a), (__m128i)(b))
#define PS2_PSRLVW(a, b) _mm_custom_srlv_epi32((__m128i)(a), (__m128i)(b))
#define PS2_PSRAVW(a, b) _mm_custom_srav_epi32((__m128i)(a), (__m128i)(b))

inline __m128i _mm_custom_sllv_epi32(__m128i a, __m128i count)
{
    alignas(16) int32_t a_arr[4];
    alignas(16) int32_t count_arr[4];
    alignas(16) int32_t result[4];

    std::memcpy(a_arr, &a, sizeof(a));
    std::memcpy(count_arr, &count, sizeof(count));

    for (int i = 0; i < 4; i++)
    {
        result[i] = a_arr[i] << (count_arr[i] & 0x1F);
    }

    __m128i out;
    std::memcpy(&out, result, sizeof(out));
    return out;
}

inline __m128i _mm_custom_srlv_epi32(__m128i a, __m128i count)
{
    int32_t a_arr[4], count_arr[4], result[4];
    _mm_storeu_si128((__m128i *)a_arr, a);
    _mm_storeu_si128((__m128i *)count_arr, count);
    for (int i = 0; i < 4; i++)
    {
        result[i] = (uint32_t)a_arr[i] >> (count_arr[i] & 0x1F);
    }
    return _mm_loadu_si128((__m128i *)result);
}

inline __m128i _mm_custom_srav_epi32(__m128i a, __m128i count)
{
    int32_t a_arr[4], count_arr[4], result[4];
    _mm_storeu_si128((__m128i *)a_arr, a);
    _mm_storeu_si128((__m128i *)count_arr, count);
    for (int i = 0; i < 4; i++)
    {
        result[i] = a_arr[i] >> (count_arr[i] & 0x1F);
    }
    return _mm_loadu_si128((__m128i *)result);
}

// PMFHL function implementations
inline __m128i ps2_u64_to_epi64_pair(uint64_t value)
{
    return _mm_set1_epi64x(static_cast<long long>(value));
}

#define PS2_PMFHL_LW(hi, lo) _mm_unpacklo_epi64(ps2_u64_to_epi64_pair(lo), ps2_u64_to_epi64_pair(hi))
#define PS2_PMFHL_UW(hi, lo) _mm_unpackhi_epi64(ps2_u64_to_epi64_pair(lo), ps2_u64_to_epi64_pair(hi))
#define PS2_PMFHL_SLW(hi, lo) _mm_packs_epi32(ps2_u64_to_epi64_pair(lo), ps2_u64_to_epi64_pair(hi))
#define PS2_PMFHL_LH(hi, lo) _mm_shuffle_epi32(_mm_packs_epi32(ps2_u64_to_epi64_pair(lo), ps2_u64_to_epi64_pair(hi)), _MM_SHUFFLE(3, 1, 2, 0))
#define PS2_PMFHL_SH(hi, lo) _mm_shufflehi_epi16(_mm_shufflelo_epi16(_mm_packs_epi32(ps2_u64_to_epi64_pair(lo), ps2_u64_to_epi64_pair(hi)), _MM_SHUFFLE(3, 1, 2, 0)), _MM_SHUFFLE(3, 1, 2, 0))

// FPU (COP1) operations
#define FPU_SET_ACC(ctx, res) (ctx->f_acc = res)
// The translator emits FPU_ADD_S/SUB_S/MUL_S and, for the flag-setting instructions, ps2FpuDivide/ps2FpuSqrt/ps2FpuRsqrt
// (fpu_translator.cpp); FPU_DIV_S/SQRT_S/RSQRT_S are the same arithmetic without FCR31.
#define FPU_ADD_S(a, b) ps2FpuAdd((float)(a), (float)(b))
#define FPU_SUB_S(a, b) ps2FpuSub((float)(a), (float)(b))
#define FPU_MUL_S(a, b) ps2FpuMul((float)(a), (float)(b))
#define FPU_DIV_S(a, b) ps2FpuDivideValue((float)(a), (float)(b))
#define FPU_RSQRT_S(a, b) ps2FpuRsqrtValue((float)(a), (float)(b))
#define FPU_SQRT_S(a) ps2FpuSqrtValue((float)(a))
#define FPU_ABS_S(a) fabsf((float)(a))
#define FPU_MOV_S(a) ((float)(a))
#define FPU_NEG_S(a) (-(float)(a))
#define FPU_ROUND_L_S(a) ((int64_t)roundf((float)(a)))
#define FPU_TRUNC_L_S(a) ((int64_t)(float)(a))
#define FPU_CEIL_L_S(a) ((int64_t)ceilf((float)(a)))
#define FPU_FLOOR_L_S(a) ((int64_t)floorf((float)(a)))
#define FPU_ROUND_W_S(a) ((int32_t)nearbyintf((float)(a)))
#define FPU_TRUNC_W_S(a) ((int32_t)(float)(a))
#define FPU_CEIL_W_S(a) ((int32_t)ceilf((float)(a)))
#define FPU_FLOOR_W_S(a) ((int32_t)floorf((float)(a)))
#define FPU_CVT_S_W(a) ((float)(int32_t)(a))
#define FPU_CVT_S_L(a) ((float)(int64_t)(a))
#define FPU_CVT_W_S(a) ps2FpuConvertToWord((float)(a))
#define FPU_CVT_L_S(a) ((int64_t)(float)(a))
#define FPU_C_F_S(a, b) (0)
#define FPU_C_UN_S(a, b) (0)
#define FPU_C_EQ_S(a, b) (ps2FpuCompareKey((float)(a)) == ps2FpuCompareKey((float)(b)))
#define FPU_C_UEQ_S(a, b) FPU_C_EQ_S(a, b)
#define FPU_C_OLT_S(a, b) (ps2FpuCompareKey((float)(a)) < ps2FpuCompareKey((float)(b)))
#define FPU_C_ULT_S(a, b) FPU_C_OLT_S(a, b)
#define FPU_C_OLE_S(a, b) (ps2FpuCompareKey((float)(a)) <= ps2FpuCompareKey((float)(b)))
#define FPU_C_ULE_S(a, b) FPU_C_OLE_S(a, b)
#define FPU_C_SF_S(a, b) (0)
#define FPU_C_NGLE_S(a, b) (0)
#define FPU_C_SEQ_S(a, b) FPU_C_EQ_S(a, b)
#define FPU_C_NGL_S(a, b) FPU_C_EQ_S(a, b)
#define FPU_C_LT_S(a, b) FPU_C_OLT_S(a, b)
#define FPU_C_NGE_S(a, b) FPU_C_OLT_S(a, b)
#define FPU_C_LE_S(a, b) FPU_C_OLE_S(a, b)
#define FPU_C_NGT_S(a, b) FPU_C_OLE_S(a, b)

// QFSRV: Quadword Funnel Shift Right Variable
// Concatenates rs || rt (256 bits) and right-shifts by SA bits, taking lower 128 bits.
inline __m128i ps2_qfsrv(__m128i rs, __m128i rt, uint32_t sa)
{
    if (sa == 0)
        return rt;
    if (sa >= 128)
    {
        if (sa >= 256)
            return _mm_setzero_si128();
        uint32_t shift = sa - 128;
        if (shift == 0)
            return rs;
        // Shift rs right by (sa-128) bits
        uint32_t byteShift = shift / 8;
        uint32_t bitShift = shift % 8;
        // Byte shift rs right
        alignas(16) uint8_t buf[16] = {};
        alignas(16) uint8_t src[16];
        _mm_store_si128((__m128i *)src, rs);
        for (uint32_t i = 0; i + byteShift < 16; i++)
            buf[i] = src[i + byteShift];
        __m128i result = _mm_load_si128((__m128i *)buf);
        if (bitShift > 0)
            result = _mm_or_si128(_mm_srli_epi64(result, bitShift),
                                  _mm_slli_epi64(_mm_bsrli_si128(result, 8), 64 - bitShift));
        return result;
    }
    // sa is 1..127: result = (rs || rt) >> sa, lower 128 bits
    uint32_t byteShift = sa / 8;
    uint32_t bitShift = sa % 8;
    alignas(16) uint8_t combined[32];
    _mm_store_si128((__m128i *)(combined), rt);      // low 128 bits
    _mm_store_si128((__m128i *)(combined + 16), rs); // high 128 bits
    // Shift right by byteShift bytes
    alignas(16) uint8_t shifted[16];
    for (uint32_t i = 0; i < 16; i++)
        shifted[i] = (i + byteShift < 32) ? combined[i + byteShift] : 0;
    __m128i result = _mm_load_si128((__m128i *)shifted);
    if (bitShift > 0)
    {
        uint8_t extra = (byteShift + 16 < 32) ? combined[byteShift + 16] : 0;
        __m128i hi_byte = _mm_insert_epi8(_mm_setzero_si128(), extra, 15);
        alignas(16) uint8_t src32[32];
        for (uint32_t i = 0; i < 32; i++)
            src32[i] = combined[i];
        uint64_t lo0, lo1, hi0, hi1;
        std::memcpy(&lo0, src32, 8);
        std::memcpy(&lo1, src32 + 8, 8);
        std::memcpy(&hi0, src32 + 16, 8);
        std::memcpy(&hi1, src32 + 24, 8);
        // 256-bit right shift by sa bits
        uint64_t r0, r1;
        if (sa < 64)
        {
            r0 = (lo0 >> sa) | (lo1 << (64 - sa));
            r1 = (lo1 >> sa) | (hi0 << (64 - sa));
        }
        else if (sa < 128)
        {
            uint32_t s = sa - 64;
            if (s == 0)
            {
                r0 = lo1;
                r1 = hi0;
            }
            else
            {
                r0 = (lo1 >> s) | (hi0 << (64 - s));
                r1 = (hi0 >> s) | (hi1 << (64 - s));
            }
        }
        else
        {
            r0 = 0;
            r1 = 0; // handled above
        }
        result = _mm_set_epi64x((long long)r1, (long long)r0);
    }
    return result;
}
#define PS2_QFSRV(rs, rt, sa) ps2_qfsrv((__m128i)(rs), (__m128i)(rt), (uint32_t)(sa))
#define PS2_PCPYLD(rs, rt) _mm_unpacklo_epi64(rt, rs)
// EE Core manual / PCSX2 MMI.cpp: PEXEH h0<->h2 in each doubleword; PEXEW w0<->w2; PROT3W rotates w0..w2 left (w3 kept).
#define PS2_PEXEH(rs) _mm_shufflelo_epi16(_mm_shufflehi_epi16(rs, _MM_SHUFFLE(3, 0, 1, 2)), _MM_SHUFFLE(3, 0, 1, 2))
#define PS2_PEXEW(rs) _mm_shuffle_epi32(rs, _MM_SHUFFLE(3, 0, 1, 2))
#define PS2_PROT3W(rs) _mm_shuffle_epi32(rs, _MM_SHUFFLE(3, 0, 2, 1))

// Additional VU0 operations
#define PS2_VSQRT(x) sqrtf(x)
#define PS2_VRSQRT(x) (1.0f / sqrtf(x))

#define GPR_U32(ctx_ptr, reg_idx) ((reg_idx == 0) ? 0U : static_cast<uint32_t>(PS2_EXTRACT_EPI32_0(ctx_ptr->r[reg_idx])))
#define GPR_S32(ctx_ptr, reg_idx) ((reg_idx == 0) ? 0 : PS2_EXTRACT_EPI32_0(ctx_ptr->r[reg_idx]))
#define GPR_U64(ctx_ptr, reg_idx) ((reg_idx == 0) ? 0ULL : static_cast<uint64_t>(PS2_EXTRACT_EPI64_0(ctx_ptr->r[reg_idx])))
#define GPR_S64(ctx_ptr, reg_idx) ((reg_idx == 0) ? 0LL : PS2_EXTRACT_EPI64_0(ctx_ptr->r[reg_idx]))
#define GPR_VEC(ctx_ptr, reg_idx) ((reg_idx == 0) ? _mm_setzero_si128() : ctx_ptr->r[reg_idx])

static PS2_FORCEINLINE void Ps2SetGprScalar64(R5900Context *ctx, int reg, int64_t value)
{
    if (reg != 0)
    {
        std::memcpy(&ctx->r[reg], &value, sizeof(value));
    }
}

static PS2_FORCEINLINE void Ps2SetGprLow64(R5900Context *ctx, int reg, __m128i new_low)
{
    if (reg != 0)
    {
        ctx->r[reg] = _mm_castpd_si128(_mm_move_sd(_mm_castsi128_pd(ctx->r[reg]), _mm_castsi128_pd(new_low)));
    }
}

#define SET_GPR_U32(ctx_ptr, reg_idx, val)                                \
    do                                                                    \
    {                                                                     \
        if ((reg_idx) != 0)                                               \
        {                                                                 \
            Ps2SetGprScalar64(ctx_ptr, reg_idx, (int64_t)(int32_t)(val)); \
        }                                                                 \
    } while (0)


#define SET_GPR_ZE32(ctx_ptr, reg_idx, val)                               \
    do                                                                    \
    {                                                                     \
        if ((reg_idx) != 0)                                               \
        {                                                                 \
            Ps2SetGprScalar64(ctx_ptr, reg_idx, (int64_t)(uint32_t)(val)); \
        }                                                                 \
    } while (0)

#define SET_GPR_S32(ctx_ptr, reg_idx, val)                                \
    do                                                                    \
    {                                                                     \
        if ((reg_idx) != 0)                                               \
        {                                                                 \
            Ps2SetGprScalar64(ctx_ptr, reg_idx, (int64_t)(int32_t)(val)); \
        }                                                                 \
    } while (0)

#define SET_GPR_U64(ctx_ptr, reg_idx, val)                       \
    do                                                           \
    {                                                            \
        if ((reg_idx) != 0)                                      \
        {                                                        \
            Ps2SetGprScalar64(ctx_ptr, reg_idx, (int64_t)(val)); \
        }                                                        \
    } while (0)

#define SET_GPR_S64(ctx_ptr, reg_idx, val) SET_GPR_U64(ctx_ptr, reg_idx, val)

#define SET_GPR_VEC(ctx_ptr, reg_idx, val) \
    do                                     \
    {                                      \
        if (reg_idx != 0)                  \
            ctx_ptr->r[reg_idx] = (val);   \
    } while (0)

#endif // PS2_RUNTIME_MACROS_H
