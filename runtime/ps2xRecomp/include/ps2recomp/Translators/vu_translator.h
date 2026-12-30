#ifndef PS2RECOMP_VU_TRANSLATOR_H
#define PS2RECOMP_VU_TRANSLATOR_H

#include <string>

namespace ps2recomp
{
    struct Instruction;
    class CodeGenerator;

    class VuTranslator
    {
    public:
        explicit VuTranslator(CodeGenerator &codeGenerator);
        // The emitted code of a COP2 (VU0 macro mode) instruction, with the MAC/status flag update of the FMAC
        // instructions and every write to the constant vf0 discarded (ReUnite).
        std::string translate(const Instruction &inst);

    private:
        std::string translateRaw(const Instruction &inst);
        // FMAC instructions whose result sets the MAC and status flags (add/sub/mul/madd/msub/opmsub and the ACC
        // forms; MAX/MINI, ABS, moves and conversions set none).
        static bool setsFmacFlags(const Instruction &inst);
        CodeGenerator &m_codeGenerator;
    };
}

#endif // PS2RECOMP_VU_TRANSLATOR_H
