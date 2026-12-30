// Modified by ReUnite (2026-10-24): test of the VU0 macro FMAC flags (ps2VuMacroFmacFlags).
// Ported into ReUnite (2026-10-23) from PS2Recomp commit eb8688b (#272, "Emulate PS2 float semantics for EE FPU results
// and DIV.S/RSQRT.S", by drakolord; ran-j/PS2Recomp, GPL-3.0),
// ps2xTest/src/ps2_float_semantics_tests.cpp. Adapted to ReUnite's runtime: DIV.S, SQRT.S
// and RSQRT.S translate to the flag-setting ps2FpuDivide/ps2FpuSqrt/ps2FpuRsqrt (SQRT.S reads ft), the hardware table
// also runs under the EE thread's MXCSR (round toward zero, FTZ, DAZ), and the SotC-fork behaviours the merge keeps
// (ADD.S/SUB.S operand alignment, FCR31 and VU status flags, round-to-nearest division and square root) have checks of
// their own, the alignment and rounding ones taken from the SotC fork's ps2_vu_tests.cpp.
#include "ps2_runtime_macros.h" // first: ps2_runtime.h must come before anything that could pull in <windows.h>
#include "MiniTest.h"
#include "ps2recomp/code_generator.h"
#include "ps2recomp/instructions.h"
#include "ps2recomp/types.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

using namespace ps2recomp;

namespace
{
    constexpr uint32_t kPlusMax = 0x7FFFFFFFu;
    constexpr uint32_t kMinusMax = 0xFFFFFFFFu;
    // 2^128: the host's +Inf pattern, an ordinary number on the PS2.
    constexpr uint32_t kTwoPow128 = 0x7F800000u;

    uint32_t bitsOf(float f)
    {
        uint32_t b;
        std::memcpy(&b, &f, sizeof(b));
        return b;
    }

    float floatOf(uint32_t b)
    {
        float f;
        std::memcpy(&f, &b, sizeof(f));
        return f;
    }

    // The EE thread's MXCSR (src/main.cpp applyEeFloatingPointMode): round toward zero, flush to zero, denormals are zero.
    // The tests otherwise run in the host's default mode (round to nearest, no FTZ/DAZ), which is what the hardware table
    // was first checked against upstream.
    struct EeFloatMode
    {
        uint32_t saved;
        EeFloatMode() : saved(_mm_getcsr()) { _mm_setcsr(saved | 0x6000u | 0x8000u | 0x0040u); }
        ~EeFloatMode() { _mm_setcsr(saved); }
    };

    // Round toward zero alone, as the SotC fork's tests set it.
    struct RoundTowardZero
    {
        uint32_t saved;
        RoundTowardZero() : saved(_mm_getcsr()) { _mm_setcsr(saved | 0x6000u); }
        ~RoundTowardZero() { _mm_setcsr(saved); }
    };

    Instruction makeCop1S(uint32_t function, uint32_t fd, uint32_t fs, uint32_t ft)
    {
        Instruction inst{};
        inst.opcode = OPCODE_COP1;
        inst.rs = COP1_S;
        inst.rt = ft;
        inst.rd = fs;
        inst.sa = fd;
        inst.function = function;
        return inst;
    }

    uint32_t laneBits(__m128 v, int lane)
    {
        float lanes[4];
        _mm_storeu_ps(lanes, v);
        return bitsOf(lanes[lane]);
    }

    struct HardwareVector
    {
        const char *op;
        uint32_t fs;
        uint32_t ft;
        uint32_t result;
        // 0: must match exactly.
        // 1: the hardware does not round to nearest (ADD.S and MUL.S drop the low bits, the divide unit has its
        //    own rule); rounding is not emulated, so the row differs in the last mantissa bit.
        // 2: an ADD.S/SUB.S/MUL.S operand has exponent 0 and a non-zero mantissa. The hardware reads it as
        //    zero; the fast path does not look for it. Not checked in the host's default mode; exact under DAZ.
        int known;
    };

    const HardwareVector kHardwareVectors[] = {
#include "ps2_float_hw_vectors.inc"
    };

    // What the translated code runs: FPU_ADD_S/SUB_S/MUL_S and the flag-setting helpers (fpu_translator.cpp).
    uint32_t runHardwareOp(const HardwareVector &v)
    {
        const float fs = floatOf(v.fs);
        const float ft = floatOf(v.ft);
        uint32_t fcr31 = 0u;
        const std::string op = v.op;
        if (op == "add")
            return bitsOf(FPU_ADD_S(fs, ft));
        if (op == "sub")
            return bitsOf(FPU_SUB_S(fs, ft));
        if (op == "mul")
            return bitsOf(FPU_MUL_S(fs, ft));
        if (op == "div")
            return bitsOf(ps2FpuDivide(fcr31, fs, ft));
        if (op == "sqrt")
            return bitsOf(ps2FpuSqrt(fcr31, fs));
        return bitsOf(ps2FpuRsqrt(fcr31, fs, ft));
    }

    // The flag-less macros upstream's test exercises; they must agree with the helpers above.
    uint32_t runHardwareOpMacro(const HardwareVector &v)
    {
        const float fs = floatOf(v.fs);
        const float ft = floatOf(v.ft);
        const std::string op = v.op;
        if (op == "add")
            return bitsOf(FPU_ADD_S(fs, ft));
        if (op == "sub")
            return bitsOf(FPU_SUB_S(fs, ft));
        if (op == "mul")
            return bitsOf(FPU_MUL_S(fs, ft));
        if (op == "div")
            return bitsOf(FPU_DIV_S(fs, ft));
        if (op == "sqrt")
            return bitsOf(FPU_SQRT_S(fs));
        return bitsOf(FPU_RSQRT_S(fs, ft));
    }

    std::string describe(const HardwareVector &v, uint32_t got)
    {
        char text[160];
        std::snprintf(text, sizeof(text), "%s %08x, %08x: PS2 gives %08x, got %08x", v.op, v.fs, v.ft, v.result, got);
        return text;
    }

    uint32_t distance(uint32_t a, uint32_t b)
    {
        return a > b ? a - b : b - a;
    }
}

void register_ps2_float_semantics_tests()
{
    MiniTest::Case("PS2FloatSemantics", [](TestCase &tc)
    {
        tc.Run("FPU results match the PS2 hardware results from ps2autotests", [](TestCase &t)
        {
            for (const HardwareVector &v : kHardwareVectors)
            {
                if (v.known == 2)
                    continue;
                const uint32_t got = runHardwareOp(v);
                if (v.known == 1)
                    t.IsTrue(distance(got, v.result) == 1u, describe(v, got));
                else
                    t.Equals(got, v.result, describe(v, got));
            }
        });

        tc.Run("the same under the EE thread's MXCSR (round toward zero, FTZ, DAZ)", [](TestCase &t)
        {
            // Round toward zero gives the hardware's truncated ADD.S results exactly, so a known-1 row may now match;
            // DAZ makes the known-2 row (a denormal MUL.S operand) exact.
            EeFloatMode eeMode;
            for (const HardwareVector &v : kHardwareVectors)
            {
                const uint32_t got = runHardwareOp(v);
                if (v.known == 1)
                    t.IsTrue(distance(got, v.result) <= 1u, describe(v, got));
                else
                    t.Equals(got, v.result, describe(v, got));
            }
        });

        tc.Run("FPU_DIV_S/SQRT_S/RSQRT_S give the same values as the flag-setting helpers", [](TestCase &t)
        {
            for (const HardwareVector &v : kHardwareVectors)
            {
                if (v.known == 2)
                    continue;
                t.Equals(runHardwareOpMacro(v), runHardwareOp(v), std::string("macro and helper differ for ") + describe(v, runHardwareOpMacro(v)));
            }
        });

        tc.Run("exponent 255 is an ordinary exponent, not Inf or NaN", [](TestCase &t)
        {
            const float twoPow128 = floatOf(kTwoPow128);
            uint32_t fcr31 = 0u;
            t.Equals(bitsOf(FPU_ADD_S(twoPow128, 0.0f)), kTwoPow128, "2^128 + 0 should stay 2^128");
            t.Equals(bitsOf(FPU_MUL_S(twoPow128, 0.5f)), 0x7F000000u, "2^128 * 0.5 should be 2^127");
            t.Equals(bitsOf(FPU_MUL_S(floatOf(0x7F000000u), 2.0f)), kTwoPow128, "2^127 * 2 should be 2^128, not saturated");
            t.Equals(bitsOf(FPU_ADD_S(floatOf(0x7F000000u), floatOf(0x7F000000u))), kTwoPow128, "2^127 + 2^127 should be 2^128");
            t.Equals(bitsOf(FPU_SUB_S(floatOf(0x7FC00000u), twoPow128)), 0x7F000000u, "1.5*2^128 - 2^128 should be 2^127");
            t.Equals(bitsOf(ps2FpuDivide(fcr31, floatOf(0x7FC00000u), 3.0f)), 0x7F000000u, "1.5*2^128 / 3 should be 2^127");
            t.Equals(bitsOf(ps2FpuSqrt(fcr31, twoPow128)), 0x5F800000u, "sqrt(2^128) should be 2^64");
            t.Equals(fcr31, 0u, "ordinary operands should set no FCR31 flag");
        });

        tc.Run("FPU results saturate at 0x7FFFFFFF and flush below 2^-126", [](TestCase &t)
        {
            const float maxf = floatOf(kPlusMax);
            const float minf = floatOf(kMinusMax);
            uint32_t fcr31 = 0u;
            t.Equals(bitsOf(FPU_ADD_S(maxf, maxf)), kPlusMax, "max + max should saturate to +max");
            t.Equals(bitsOf(FPU_ADD_S(minf, minf)), kMinusMax, "-max + -max should saturate to -max");
            t.Equals(bitsOf(FPU_SUB_S(maxf, minf)), kPlusMax, "max - (-max) should saturate to +max");
            t.Equals(bitsOf(FPU_MUL_S(maxf, 2.0f)), kPlusMax, "max * 2 should saturate to +max");
            t.Equals(bitsOf(FPU_MUL_S(maxf, -2.0f)), kMinusMax, "max * -2 should saturate to -max");
            t.Equals(bitsOf(ps2FpuDivide(fcr31, maxf, 0.5f)), kPlusMax, "max / 0.5 should saturate to +max");
            t.Equals(bitsOf(FPU_MUL_S(floatOf(0x00800000u), 0.5f)), 0x00000000u, "2^-126 * 0.5 should flush to +0");
            t.Equals(bitsOf(FPU_MUL_S(floatOf(0x80800000u), 0.5f)), 0x80000000u, "-2^-126 * 0.5 should flush to -0");
            t.Equals(bitsOf(FPU_MUL_S(floatOf(0x00000001u), 1.0f)), 0x00000000u, "a result with exponent 0 should flush to +0");
            t.Equals(bitsOf(ps2FpuDivide(fcr31, 1.0f, minf)), 0x80000000u, "1 / -max should flush to -0");
            t.Equals(bitsOf(FPU_ADD_S(1.0f, 2.0f)), bitsOf(3.0f), "ordinary addition should be unchanged");
            t.Equals(bitsOf(FPU_MUL_S(1.5f, 4.0f)), bitsOf(6.0f), "ordinary multiplication should be unchanged");
            t.Equals(bitsOf(FPU_SUB_S(2.0f, 2.0f)), 0x00000000u, "x - x should be +0");
            t.Equals(bitsOf(FPU_MUL_S(-3.0f, 0.0f)), 0x80000000u, "-x * 0 should be -0");
            t.Equals(fcr31, 0u, "no FCR31 flag for an overflow or an underflow");
        });

        tc.Run("FPU DIV.S by zero gives +-max with the sign of fs xor ft, and the FCR31 flags", [](TestCase &t)
        {
            uint32_t fcr31 = 0u;
            t.Equals(bitsOf(ps2FpuDivide(fcr31, 1.0f, 0.0f)), kPlusMax, "1/+0 should be +max");
            t.Equals(fcr31, PS2_FCR31_D | PS2_FCR31_SD, "x/0 should raise D and SD");
            fcr31 = 0u;
            t.Equals(bitsOf(ps2FpuDivide(fcr31, -1.0f, 0.0f)), kMinusMax, "-1/+0 should be -max");
            t.Equals(bitsOf(ps2FpuDivide(fcr31, 1.0f, -0.0f)), kMinusMax, "1/-0 should be -max");
            t.Equals(bitsOf(ps2FpuDivide(fcr31, -1.0f, -0.0f)), kPlusMax, "-1/-0 should be +max");
            fcr31 = 0u;
            t.Equals(bitsOf(ps2FpuDivide(fcr31, 0.0f, 0.0f)), kPlusMax, "0/0 should be +max");
            t.Equals(fcr31, PS2_FCR31_I | PS2_FCR31_SI, "0/0 should raise I and SI");
            fcr31 = 0u;
            t.Equals(bitsOf(ps2FpuDivide(fcr31, 1.0f, floatOf(0x00000001u))), kPlusMax, "an exponent-0 divisor should count as zero");
            t.Equals(fcr31, PS2_FCR31_D | PS2_FCR31_SD, "an exponent-0 divisor should raise D and SD");
            fcr31 = 0u;
            t.Equals(bitsOf(ps2FpuDivide(fcr31, 6.0f, 3.0f)), bitsOf(2.0f), "ordinary division should be unchanged");
            t.Equals(fcr31, 0u, "ordinary division should set no flag");
            t.Equals(bitsOf(FPU_DIV_S(1.0f, -0.0f)), kMinusMax, "FPU_DIV_S: 1/-0 should be -max");
        });

        tc.Run("FPU RSQRT.S computes fs / sqrt(|ft|) and takes the sign of fs alone on a zero ft", [](TestCase &t)
        {
            uint32_t fcr31 = 0u;
            t.Equals(bitsOf(ps2FpuRsqrt(fcr31, 4.0f, 16.0f)), bitsOf(1.0f), "4 / sqrt(16) should be 1");
            t.Equals(bitsOf(ps2FpuRsqrt(fcr31, 1.0f, 4.0f)), bitsOf(0.5f), "1 / sqrt(4) should be 0.5");
            t.Equals(fcr31, 0u, "a positive ft should set no flag");
            t.Equals(bitsOf(ps2FpuRsqrt(fcr31, 1.0f, -4.0f)), bitsOf(0.5f), "the sign of the radicand should be ignored");
            t.Equals(fcr31, PS2_FCR31_I | PS2_FCR31_SI, "a negative ft should raise I and SI");
            fcr31 = 0u;
            t.Equals(bitsOf(ps2FpuRsqrt(fcr31, 2.0f, 0.0f)), kPlusMax, "x / sqrt(+0) should be +max");
            t.Equals(fcr31, PS2_FCR31_D | PS2_FCR31_SD, "a zero ft should raise D and SD");
            t.Equals(bitsOf(ps2FpuRsqrt(fcr31, 2.0f, -0.0f)), kPlusMax, "x / sqrt(-0) should be +max: the sign of ft is ignored");
            t.Equals(bitsOf(ps2FpuRsqrt(fcr31, -2.0f, 0.0f)), kMinusMax, "-x / sqrt(+0) should be -max");
            t.Equals(bitsOf(ps2FpuRsqrt(fcr31, -2.0f, -0.0f)), kMinusMax, "-x / sqrt(-0) should be -max");
            t.Equals(bitsOf(FPU_RSQRT_S(2.0f, -0.0f)), kPlusMax, "FPU_RSQRT_S: x / sqrt(-0) should be +max");
        });

        tc.Run("FPU SQRT.S takes the square root of the magnitude", [](TestCase &t)
        {
            uint32_t fcr31 = 0u;
            t.Equals(bitsOf(ps2FpuSqrt(fcr31, 16.0f)), bitsOf(4.0f), "sqrt(16) should be 4");
            t.Equals(fcr31, 0u, "a positive ft should set no flag");
            t.Equals(bitsOf(ps2FpuSqrt(fcr31, -16.0f)), bitsOf(4.0f), "sqrt(-16) should be 4");
            t.Equals(fcr31, PS2_FCR31_I | PS2_FCR31_SI, "a negative ft should raise I and SI");
            fcr31 = 0u;
            t.Equals(bitsOf(ps2FpuSqrt(fcr31, -0.0f)), bitsOf(0.0f), "sqrt(-0) should be +0");
            t.Equals(fcr31, 0u, "-0 is not a negative radicand");
            t.Equals(bitsOf(ps2FpuSqrt(fcr31, floatOf(0x00001337u))), 0x00000000u, "an exponent-0 radicand is zero");
            t.Equals(bitsOf(FPU_SQRT_S(-16.0f)), bitsOf(4.0f), "FPU_SQRT_S: sqrt(-16) should be 4");
        });

        tc.Run("EE FPU add/sub drops operand bits shifted out of the aligned mantissa", [](TestCase &t)
        {
            // The SotC fork's cases (PCSX2 x86/iFPU.cpp FPU_ADD_SUB), under round toward zero as that test ran them,
            // plus one where the alignment changes the rounding: 2 - 0x3F7FFFFF loses the low bit of the smaller
            // operand first, so the difference is exactly 1 + 2^-23 instead of the host's 1 + 2^-24 (which rounds to 1).
            RoundTowardZero chop;
            const float oneMinusTiny = FPU_SUB_S(1.0f, 4.6e-9f);
            const float oneMinusSmall = FPU_SUB_S(1.0f, floatOf(0x339DD4C2u));
            const float tinyPlusOne = FPU_ADD_S(floatOf(0xB39DD4C2u), 1.0f);
            const float sameExponent = FPU_ADD_S(1.5f, 1.25f);
            const float withZero = FPU_ADD_S(0.0f, -2.0f);
            const float twoMinusAlmostOne = FPU_SUB_S(2.0f, floatOf(0x3F7FFFFFu));
            // The largest denormal plus 2^-126 is exactly 0x00FFFFFF on the host; the PS2 reads the denormal as zero.
            const float denormalOperand = FPU_ADD_S(floatOf(0x007FFFFFu), floatOf(0x00800000u));
            t.Equals(bitsOf(oneMinusTiny), 0x3F800000u, "exponent difference >= 25 leaves the larger operand unchanged");
            t.Equals(bitsOf(oneMinusSmall), 0x3F7FFFFFu, "difference 24 truncates the smaller operand to its leading bit before subtracting");
            t.Equals(bitsOf(tinyPlusOne), 0x3F7FFFFFu, "the smaller operand may be either source");
            t.Equals(bitsOf(sameExponent), bitsOf(2.75f), "equal exponents add normally");
            t.Equals(bitsOf(withZero), bitsOf(-2.0f), "zero operands are harmless");
            t.Equals(bitsOf(twoMinusAlmostOne), 0x3F800001u, "the dropped bit changes the result of 2 - 0x3F7FFFFF");
            t.Equals(bitsOf(denormalOperand), 0x00800000u, "an exponent-0 operand is zero, not a denormal");
        });

        tc.Run("EE FPU div/sqrt round to nearest under a round-toward-zero MXCSR", [](TestCase &t)
        {
            uint32_t fcr31 = 0u;
            uint32_t csrAfter;
            float third, root5, chopped, bigRoot, bigQuotient;
            {
                RoundTowardZero chop;
                third = ps2FpuDivide(fcr31, 1.0f, 3.0f);
                root5 = ps2FpuSqrt(fcr31, 5.0f);
                volatile float three = 3.0f;
                chopped = _mm_cvtss_f32(_mm_div_ss(_mm_set_ss(1.0f), _mm_set_ss(three)));
                // The double path keeps the rounding of the unit too: sqrt(0x7FFFFFFF) lies between 0x5FB504F2 and
                // 0x5FB504F3 and nearer the latter, which truncation would miss.
                bigRoot = ps2FpuSqrt(fcr31, floatOf(kPlusMax));
                bigQuotient = ps2FpuDivide(fcr31, 1.0f, floatOf(0x3FFFFFFFu));
                csrAfter = _mm_getcsr();
            }
            t.Equals(bitsOf(third), 0x3EAAAAABu, "DIV.S rounds to nearest");
            t.Equals(bitsOf(root5), 0x400F1BBDu, "SQRT.S rounds to nearest");
            t.Equals(bitsOf(chopped), 0x3EAAAAAAu, "other operations keep round toward zero");
            t.Equals(bitsOf(bigRoot), 0x5FB504F3u, "the exponent-255 path of SQRT.S rounds to nearest");
            t.Equals(bitsOf(bigQuotient), 0x3F000001u, "1 / 0x3FFFFFFF rounds up, as the hardware does");
            t.Equals(csrAfter & 0x6000u, 0x6000u, "the rounding mode is restored");
            t.Equals(fcr31, 0u, "no flag was raised");
        });

        tc.Run("VU0 macro DIV/SQRT/RSQRT follow the same range and set the status flags", [](TestCase &t)
        {
            uint16_t status = 0u;
            t.Equals(bitsOf(ps2VuDivide(status, 1.0f, 0.0f)), kPlusMax, "VDIV 1/+0 should be +max");
            t.Equals(status, static_cast<uint16_t>(PS2_VU_STATUS_D | PS2_VU_STATUS_DS), "VDIV x/0 should raise D and DS");
            t.Equals(bitsOf(ps2VuDivide(status, -1.0f, 0.0f)), kMinusMax, "VDIV -1/+0 should be -max");
            t.Equals(bitsOf(ps2VuDivide(status, 0.0f, 0.0f)), kPlusMax, "VDIV 0/0 should be +max");
            t.Equals(status, static_cast<uint16_t>(PS2_VU_STATUS_I | PS2_VU_STATUS_IS | PS2_VU_STATUS_DS), "VDIV 0/0 should raise I and IS, keeping the sticky DS");
            t.Equals(bitsOf(ps2VuDivide(status, floatOf(kPlusMax), floatOf(kPlusMax))), bitsOf(1.0f), "VDIV max/max should be 1");
            t.Equals(bitsOf(ps2VuDivide(status, floatOf(kPlusMax), 0.5f)), kPlusMax, "VDIV max/0.5 should saturate to +max");
            t.Equals(bitsOf(ps2VuDivide(status, 1.0f, floatOf(kMinusMax))), 0x80000000u, "VDIV 1/-max should flush to -0");
            t.Equals(bitsOf(ps2VuSqrt(status, floatOf(kTwoPow128))), 0x5F800000u, "VSQRT of 2^128 should be 2^64");
            t.Equals(bitsOf(ps2VuSqrt(status, -0.0f)), 0x00000000u, "VSQRT of -0 should be +0");
            t.Equals(bitsOf(ps2VuSqrt(status, -16.0f)), bitsOf(4.0f), "VSQRT of -16 should be 4");
            t.Equals(status & (PS2_VU_STATUS_I | PS2_VU_STATUS_IS), static_cast<int>(PS2_VU_STATUS_I | PS2_VU_STATUS_IS), "VSQRT of a negative should raise I and IS");
            t.Equals(bitsOf(ps2VuRsqrt(status, 4.0f, 16.0f)), bitsOf(1.0f), "VRSQRT 4/sqrt(16) should be 1");
            t.Equals(bitsOf(ps2VuRsqrt(status, 2.0f, -0.0f)), kPlusMax, "VRSQRT x/sqrt(-0) should be +max: the sign of fs alone");
            t.Equals(bitsOf(ps2VuRsqrt(status, -2.0f, 0.0f)), kMinusMax, "VRSQRT -x/sqrt(+0) should be -max");
            t.Equals(status & (PS2_VU_STATUS_I | PS2_VU_STATUS_D), static_cast<int>(PS2_VU_STATUS_D), "VRSQRT x/sqrt(0) should raise D");
            t.Equals(bitsOf(ps2VuRsqrt(status, floatOf(kTwoPow128), floatOf(kTwoPow128))), 0x5F800000u, "VRSQRT 2^128/sqrt(2^128) should be 2^64");
        });

        tc.Run("VU0 macro FMAC flags: MAC per lane, status current and sticky, lanes outside the mask cleared", [](TestCase &t)
        {
            // ReUnite: the layout of PCSX2's VU_MAC_UPDATE / VU_STAT_UPDATE.
            uint32_t mac = 0xFFFFu;
            uint16_t status = 0x0030u; // D and I set by an earlier DIV stay
            // _mm_set_ps lists lanes w, z, y, x
            ps2VuMacroFmacFlags(mac, status, _mm_set_ps(-0.0f, 2.0f, -3.0f, 0.0f), 0xFu);
            t.Equals(mac, 0x0009u | 0x0050u, "x = 0 -> Z(x) bit 3; w = -0 -> Z(w) bit 0 and S(w) bit 4; y = -3 -> S(y) bit 6");
            t.Equals(static_cast<uint32_t>(status), 0x0030u | 0x3u | (0x3u << 6), "status: Z and S current (bits 0-1) and sticky (bits 6-7), D/I kept");
            ps2VuMacroFmacFlags(mac, status, _mm_set_ps(1.0f, 1.0f, 1.0f, 1.0f), 0x8u);
            t.Equals(mac, 0u, "a normal x with the mask x only: every flag cleared (the other lanes are cleared too)");
            t.Equals(static_cast<uint32_t>(status), 0x0030u | (0x3u << 6), "no current flags, the sticky ones stay");
            ps2VuMacroFmacFlags(mac, status, _mm_set_ps(floatOf(0x7F800000u), 0.0f, 0.0f, floatOf(0x00400000u)), 0xFu);
            t.Equals(mac, 0x1000u >> 0 | 0x0001u << 3 | 0x0100u << 3 | 0x0001u << 2 | 0x0001u << 1,
                     "exponent 255 in w -> O(w); a denormal x -> Z(x) and U(x); zero y, z -> Z");
            t.Equals(static_cast<uint32_t>(status) & 0xFu, 0xDu, "status current: Z, U and O");
        });

        tc.Run("VU vector ADD/SUB/MUL follow the same rules in every lane", [](TestCase &t)
        {
            // _mm_set_ps lists lanes 3..0
            const __m128 a = _mm_set_ps(1.0f, floatOf(kTwoPow128), floatOf(kMinusMax), floatOf(kPlusMax));
            const __m128 b = _mm_set_ps(2.0f, 1.0f, floatOf(kMinusMax), floatOf(kPlusMax));

            const __m128 sum = PS2_VADD(a, b);
            t.Equals(laneBits(sum, 0), kPlusMax, "lane 0: max + max should saturate to +max");
            t.Equals(laneBits(sum, 1), kMinusMax, "lane 1: -max + -max should saturate to -max");
            t.Equals(laneBits(sum, 2), kTwoPow128, "lane 2: 2^128 + 1 should stay 2^128");
            t.Equals(laneBits(sum, 3), bitsOf(3.0f), "lane 3: 1 + 2 should be 3");

            const __m128 diff = PS2_VSUB(a, b);
            t.Equals(laneBits(diff, 0), bitsOf(0.0f), "lane 0: max - max should be 0");
            t.Equals(laneBits(diff, 2), kTwoPow128, "lane 2: 2^128 - 1 should stay 2^128");
            t.Equals(laneBits(diff, 3), bitsOf(-1.0f), "lane 3: 1 - 2 should be -1");

            const __m128 prod = PS2_VMUL(a, b);
            t.Equals(laneBits(prod, 0), kPlusMax, "lane 0: max * max should saturate to +max");
            t.Equals(laneBits(prod, 1), kPlusMax, "lane 1: -max * -max should saturate to +max");
            t.Equals(laneBits(prod, 2), kTwoPow128, "lane 2: 2^128 * 1 should stay 2^128");
            t.Equals(laneBits(prod, 3), bitsOf(2.0f), "lane 3: 1 * 2 should be 2");

            const __m128 tiny = _mm_set_ps(1.0f, floatOf(0x80800000u), floatOf(0x00800000u), 3.0f);
            const __m128 half = _mm_set1_ps(0.5f);
            const __m128 flushed = PS2_VMUL(tiny, half);
            t.Equals(laneBits(flushed, 0), bitsOf(1.5f), "lane 0: 3 * 0.5 should be 1.5");
            t.Equals(laneBits(flushed, 1), 0x00000000u, "lane 1: 2^-126 * 0.5 should flush to +0");
            t.Equals(laneBits(flushed, 2), 0x80000000u, "lane 2: -2^-126 * 0.5 should flush to -0");
            t.Equals(laneBits(flushed, 3), bitsOf(0.5f), "lane 3: 1 * 0.5 should be 0.5");

            const __m128 byQ = PS2_VMULQ(tiny, 0.5f);
            t.Equals(laneBits(byQ, 0), bitsOf(1.5f), "VMULQ lane 0: 3 * 0.5 should be 1.5");
            t.Equals(laneBits(byQ, 1), 0x00000000u, "VMULQ lane 1: 2^-126 * 0.5 should flush to +0");

            const __m128 clamped = ps2VuClampVector(_mm_set_ps(1.0f, floatOf(0x80000001u), floatOf(0xFF800000u), floatOf(kTwoPow128)));
            t.Equals(laneBits(clamped, 0), kPlusMax, "ps2VuClampVector: exponent 255 saturates to +max");
            t.Equals(laneBits(clamped, 1), kMinusMax, "ps2VuClampVector: -2^128 saturates to -max");
            t.Equals(laneBits(clamped, 2), 0x80000000u, "ps2VuClampVector: a denormal flushes to -0");
            t.Equals(laneBits(clamped, 3), bitsOf(1.0f), "ps2VuClampVector: ordinary lanes are unchanged");
        });

        tc.Run("DIV.S, SQRT.S and RSQRT.S translate to the flag-setting PS2 semantics helpers", [](TestCase &t)
        {
            CodeGenerator gen({}, {});

            // fd = f2, fs = f3, ft = f4 (all distinct so a wrong operand shows up)
            const std::string div = gen.translateInstruction(makeCop1S(COP1_S_DIV, 2, 3, 4));
            t.IsTrue(div.find("ctx->f[2] = ps2FpuDivide(ctx->fcr31, ctx->f[3], ctx->f[4])") != std::string::npos,
                     "DIV.S should write fs / ft to fd with the FCR31 flags but got: " + div);
            t.IsTrue(div.find("INFINITY") == std::string::npos, "DIV.S must not produce IEEE infinity but got: " + div);

            const std::string sqrt = gen.translateInstruction(makeCop1S(COP1_S_SQRT, 2, 3, 4));
            t.IsTrue(sqrt.find("ctx->f[2] = ps2FpuSqrt(ctx->fcr31, ctx->f[4])") != std::string::npos,
                     "SQRT.S should compute sqrt(ft) but got: " + sqrt);

            const std::string rsqrt = gen.translateInstruction(makeCop1S(COP1_S_RSQRT, 2, 3, 4));
            t.IsTrue(rsqrt.find("ctx->f[2] = ps2FpuRsqrt(ctx->fcr31, ctx->f[3], ctx->f[4])") != std::string::npos,
                     "RSQRT.S should compute fs / sqrt(ft) but got: " + rsqrt);
        });
    });
}
