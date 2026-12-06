#pragma once

#include <cstdint>
#include <string>

namespace pw::analyzer {

enum class InstructionCategory {
    kMipsInteger,
    kAllegrexExt,
    kBranchOrJump,
    kFpuCop1,
    kVfpu,
    kSystem,
    kUnsupported
};

enum class InstructionSupport {
    kSupported,
    kPartial,
    kUnsupported
};

struct DecodedInstruction {
    uint32_t pc = 0;
    uint32_t rawWord = 0;
    std::string mnemonic;
    std::string operands;
    InstructionCategory category = InstructionCategory::kUnsupported;
    InstructionSupport support = InstructionSupport::kUnsupported;

    bool hasDelaySlot = false;
    bool isDirectCall = false;
    bool isGetPcIdiom = false;     // jal .+8
    bool isDirectJump = false;
    bool isConditionalBranch = false;
    bool isIndirectJump = false;   // jr <non-$ra>
    bool isIndirectCall = false;   // jalr
    bool isReturn = false;         // jr $ra
    uint32_t branchTarget = 0;
    uint8_t jumpReg = 0;
    uint8_t rs = 0;
    uint8_t rt = 0;
    uint8_t rd = 0;
    int16_t immSigned = 0;
};

const char* mipsRegName(uint8_t reg);
const char* instructionCategoryToString(InstructionCategory cat);
DecodedInstruction decodeAllegrexInstruction(uint32_t pc, uint32_t word);

} // namespace pw::analyzer
