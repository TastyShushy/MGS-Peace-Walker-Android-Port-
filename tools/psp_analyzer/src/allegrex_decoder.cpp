#include "allegrex_decoder.h"

#include <cstdio>
#include <sstream>

namespace pw::analyzer {

namespace {

std::string hex32(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08X", v);
    return buf;
}

std::string hex16(uint16_t v) {
    char buf[12];
    std::snprintf(buf, sizeof(buf), "0x%04X", v);
    return buf;
}

} // namespace

const char* mipsRegName(uint8_t reg) {
    static constexpr const char* kNames[32] = {
        "$zero", "$at", "$v0", "$v1", "$a0", "$a1", "$a2", "$a3",
        "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7",
        "$s0", "$s1", "$s2", "$s3", "$s4", "$s5", "$s6", "$s7",
        "$t8", "$t9", "$k0", "$k1", "$gp", "$sp", "$fp", "$ra"
    };
    return kNames[reg & 31u];
}

const char* instructionCategoryToString(InstructionCategory cat) {
    switch (cat) {
        case InstructionCategory::kMipsInteger: return "MIPS_INTEGER";
        case InstructionCategory::kAllegrexExt: return "ALLEGREX_EXT";
        case InstructionCategory::kBranchOrJump: return "BRANCH_JUMP";
        case InstructionCategory::kFpuCop1: return "FPU_COP1";
        case InstructionCategory::kVfpu: return "VFPU";
        case InstructionCategory::kSystem: return "SYSTEM";
        case InstructionCategory::kUnsupported:
        default: return "UNSUPPORTED";
    }
}

DecodedInstruction decodeAllegrexInstruction(uint32_t pc, uint32_t word) {
    DecodedInstruction ins{};
    ins.pc = pc;
    ins.rawWord = word;

    const uint8_t op = static_cast<uint8_t>((word >> 26) & 0x3Fu);
    const uint8_t rs = static_cast<uint8_t>((word >> 21) & 0x1Fu);
    const uint8_t rt = static_cast<uint8_t>((word >> 16) & 0x1Fu);
    const uint8_t rd = static_cast<uint8_t>((word >> 11) & 0x1Fu);
    const uint8_t sa = static_cast<uint8_t>((word >> 6) & 0x1Fu);
    const uint8_t funct = static_cast<uint8_t>(word & 0x3Fu);
    const uint16_t imm = static_cast<uint16_t>(word & 0xFFFFu);
    const int16_t simm = static_cast<int16_t>(imm);
    const uint32_t target26 = ((pc + 4u) & 0xF0000000u) | ((word & 0x03FFFFFFu) << 2);
    const uint32_t branchRel = pc + 4u + (static_cast<uint32_t>(static_cast<int32_t>(simm)) << 2);

    ins.rs = rs;
    ins.rt = rt;
    ins.rd = rd;
    ins.immSigned = simm;

    if (word == 0u) {
        ins.mnemonic = "nop";
        ins.category = InstructionCategory::kMipsInteger;
        ins.support = InstructionSupport::kSupported;
        return ins;
    }

    // SPECIAL (op == 0)
    if (op == 0x00u) {
        switch (funct) {
            case 0x00u:
                ins.mnemonic = "sll";
                ins.operands = std::string(mipsRegName(rd)) + ", " + mipsRegName(rt) + ", " + std::to_string(sa);
                ins.category = InstructionCategory::kMipsInteger;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x02u:
                ins.mnemonic = (rs == 1u) ? "rotr" : "srl";
                ins.operands = std::string(mipsRegName(rd)) + ", " + mipsRegName(rt) + ", " + std::to_string(sa);
                ins.category = (rs == 1u) ? InstructionCategory::kAllegrexExt : InstructionCategory::kMipsInteger;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x03u:
                ins.mnemonic = "sra";
                ins.operands = std::string(mipsRegName(rd)) + ", " + mipsRegName(rt) + ", " + std::to_string(sa);
                ins.category = InstructionCategory::kMipsInteger;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x04u: case 0x06u: case 0x07u:
                ins.mnemonic = (funct == 0x04u) ? "sllv" : ((funct == 0x06u) ? (sa == 1u ? "rotrv" : "srlv") : "srav");
                ins.operands = std::string(mipsRegName(rd)) + ", " + mipsRegName(rt) + ", " + mipsRegName(rs);
                ins.category = (funct == 0x06u && sa == 1u) ? InstructionCategory::kAllegrexExt : InstructionCategory::kMipsInteger;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x08u: // jr
                ins.mnemonic = "jr";
                ins.operands = mipsRegName(rs);
                ins.category = InstructionCategory::kBranchOrJump;
                ins.support = InstructionSupport::kSupported;
                ins.hasDelaySlot = true;
                ins.jumpReg = rs;
                if (rs == 31u) {
                    ins.isReturn = true;
                } else {
                    ins.isIndirectJump = true;
                }
                return ins;
            case 0x09u: // jalr
                ins.mnemonic = "jalr";
                ins.operands = std::string(mipsRegName(rd)) + ", " + mipsRegName(rs);
                ins.category = InstructionCategory::kBranchOrJump;
                ins.support = InstructionSupport::kSupported;
                ins.hasDelaySlot = true;
                ins.isIndirectCall = true;
                ins.jumpReg = rs;
                return ins;
            case 0x0Au: case 0x0Bu:
                ins.mnemonic = (funct == 0x0Au) ? "movz" : "movn";
                ins.operands = std::string(mipsRegName(rd)) + ", " + mipsRegName(rs) + ", " + mipsRegName(rt);
                ins.category = InstructionCategory::kMipsInteger;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x0Cu:
                ins.mnemonic = "syscall";
                ins.operands = hex32((word >> 6) & 0xFFFFFu);
                ins.category = InstructionCategory::kSystem;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x0Du:
                ins.mnemonic = "break";
                ins.category = InstructionCategory::kSystem;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x0Fu:
                ins.mnemonic = "sync";
                ins.category = InstructionCategory::kSystem;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x10u: case 0x12u:
                ins.mnemonic = (funct == 0x10u) ? "mfhi" : "mflo";
                ins.operands = mipsRegName(rd);
                ins.category = InstructionCategory::kMipsInteger;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x11u: case 0x13u:
                ins.mnemonic = (funct == 0x11u) ? "mthi" : "mtlo";
                ins.operands = mipsRegName(rs);
                ins.category = InstructionCategory::kMipsInteger;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x16u: case 0x17u: // Allegrex clz / clo
                ins.mnemonic = (funct == 0x16u) ? "clz" : "clo";
                ins.operands = std::string(mipsRegName(rd)) + ", " + mipsRegName(rs);
                ins.category = InstructionCategory::kAllegrexExt;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x18u: case 0x19u: case 0x1Au: case 0x1Bu:
                ins.mnemonic = (funct == 0x18u) ? "mult" : (funct == 0x19u ? "multu" : (funct == 0x1Au ? "div" : "divu"));
                ins.operands = std::string(mipsRegName(rs)) + ", " + mipsRegName(rt);
                ins.category = InstructionCategory::kMipsInteger;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x1Cu: case 0x1Du: case 0x2Eu: case 0x2Fu: // Allegrex madd/maddu/msub/msubu
                ins.mnemonic = (funct == 0x1Cu) ? "madd" : (funct == 0x1Du ? "maddu" : (funct == 0x2Eu ? "msub" : "msubu"));
                ins.operands = std::string(mipsRegName(rs)) + ", " + mipsRegName(rt);
                ins.category = InstructionCategory::kAllegrexExt;
                ins.support = InstructionSupport::kSupported;
                return ins;
            case 0x20u: case 0x21u: case 0x22u: case 0x23u:
            case 0x24u: case 0x25u: case 0x26u: case 0x27u:
            case 0x2Au: case 0x2Bu: {
                const char* m = "addu";
                if (funct == 0x20u) m = "add";
                else if (funct == 0x21u) m = "addu";
                else if (funct == 0x22u) m = "sub";
                else if (funct == 0x23u) m = "subu";
                else if (funct == 0x24u) m = "and";
                else if (funct == 0x25u) m = "or";
                else if (funct == 0x26u) m = "xor";
                else if (funct == 0x27u) m = "nor";
                else if (funct == 0x2Au) m = "slt";
                else if (funct == 0x2Bu) m = "sltu";
                ins.mnemonic = m;
                ins.operands = std::string(mipsRegName(rd)) + ", " + mipsRegName(rs) + ", " + mipsRegName(rt);
                ins.category = InstructionCategory::kMipsInteger;
                ins.support = InstructionSupport::kSupported;
                return ins;
            }
            case 0x2Cu: case 0x2Du: // Allegrex max / min
                ins.mnemonic = (funct == 0x2Cu) ? "max" : "min";
                ins.operands = std::string(mipsRegName(rd)) + ", " + mipsRegName(rs) + ", " + mipsRegName(rt);
                ins.category = InstructionCategory::kAllegrexExt;
                ins.support = InstructionSupport::kSupported;
                return ins;
            default:
                ins.mnemonic = "special_unknown_" + hex16(funct);
                ins.category = InstructionCategory::kUnsupported;
                ins.support = InstructionSupport::kUnsupported;
                return ins;
        }
    }

    // REGIMM (op == 1)
    if (op == 0x01u) {
        switch (rt) {
            case 0x00u: ins.mnemonic = "bltz"; break;
            case 0x01u: ins.mnemonic = "bgez"; break;
            case 0x02u: ins.mnemonic = "bltzl"; break;
            case 0x03u: ins.mnemonic = "bgezl"; break;
            case 0x10u: ins.mnemonic = "bltzal"; break;
            case 0x11u: ins.mnemonic = "bgezal"; break;
            default:
                ins.mnemonic = "regimm_unknown";
                ins.category = InstructionCategory::kUnsupported;
                ins.support = InstructionSupport::kUnsupported;
                return ins;
        }
        ins.operands = std::string(mipsRegName(rs)) + ", " + hex32(branchRel);
        ins.category = InstructionCategory::kBranchOrJump;
        ins.support = InstructionSupport::kSupported;
        ins.hasDelaySlot = true;
        ins.isConditionalBranch = true;
        ins.branchTarget = branchRel;
        return ins;
    }

    // SPECIAL3 (op == 0x1F) — Allegrex ext, ins, bitrev, wsbh, wsbw, seb, seh
    if (op == 0x1Fu) {
        if (funct == 0x00u) {
            ins.mnemonic = "ext";
            ins.operands = std::string(mipsRegName(rt)) + ", " + mipsRegName(rs) + ", " + std::to_string(sa) + ", " + std::to_string(rd + 1);
            ins.category = InstructionCategory::kAllegrexExt;
            ins.support = InstructionSupport::kSupported;
            return ins;
        }
        if (funct == 0x04u) {
            ins.mnemonic = "ins";
            ins.operands = std::string(mipsRegName(rt)) + ", " + mipsRegName(rs) + ", " + std::to_string(sa) + ", " + std::to_string(rd - sa + 1);
            ins.category = InstructionCategory::kAllegrexExt;
            ins.support = InstructionSupport::kSupported;
            return ins;
        }
        if (funct == 0x20u) {
            if (sa == 0x02u) ins.mnemonic = "wsbh";
            else if (sa == 0x03u) ins.mnemonic = "wsbw";
            else if (sa == 0x10u) ins.mnemonic = "seb";
            else if (sa == 0x14u) ins.mnemonic = "bitrev";
            else if (sa == 0x18u) ins.mnemonic = "seh";
            else {
                ins.mnemonic = "bshfl_unknown";
                ins.category = InstructionCategory::kUnsupported;
                ins.support = InstructionSupport::kUnsupported;
                return ins;
            }
            ins.operands = std::string(mipsRegName(rd)) + ", " + mipsRegName(rt);
            ins.category = InstructionCategory::kAllegrexExt;
            ins.support = InstructionSupport::kSupported;
            return ins;
        }
        ins.mnemonic = "special3_unknown";
        ins.category = InstructionCategory::kUnsupported;
        ins.support = InstructionSupport::kUnsupported;
        return ins;
    }

    // Standard primary opcodes
    switch (op) {
        case 0x02u: // j
            ins.mnemonic = "j";
            ins.operands = hex32(target26);
            ins.category = InstructionCategory::kBranchOrJump;
            ins.support = InstructionSupport::kSupported;
            ins.hasDelaySlot = true;
            ins.isDirectJump = true;
            ins.branchTarget = target26;
            return ins;
        case 0x03u: // jal
            ins.mnemonic = "jal";
            ins.operands = hex32(target26);
            ins.category = InstructionCategory::kBranchOrJump;
            ins.support = InstructionSupport::kSupported;
            ins.hasDelaySlot = true;
            ins.branchTarget = target26;
            if (target26 == pc + 8u) {
                ins.isGetPcIdiom = true;
            } else {
                ins.isDirectCall = true;
            }
            return ins;
        case 0x04u: case 0x05u: case 0x14u: case 0x15u:
            ins.mnemonic = (op == 0x04u) ? "beq" : (op == 0x05u ? "bne" : (op == 0x14u ? "beql" : "bnel"));
            ins.operands = std::string(mipsRegName(rs)) + ", " + mipsRegName(rt) + ", " + hex32(branchRel);
            ins.category = InstructionCategory::kBranchOrJump;
            ins.support = InstructionSupport::kSupported;
            ins.hasDelaySlot = true;
            ins.isConditionalBranch = true;
            ins.branchTarget = branchRel;
            return ins;
        case 0x06u: case 0x07u: case 0x16u: case 0x17u:
            ins.mnemonic = (op == 0x06u) ? "blez" : (op == 0x07u ? "bgtz" : (op == 0x16u ? "blezl" : "bgtzl"));
            ins.operands = std::string(mipsRegName(rs)) + ", " + hex32(branchRel);
            ins.category = InstructionCategory::kBranchOrJump;
            ins.support = InstructionSupport::kSupported;
            ins.hasDelaySlot = true;
            ins.isConditionalBranch = true;
            ins.branchTarget = branchRel;
            return ins;
        case 0x08u: case 0x09u: case 0x0Au: case 0x0Bu:
        case 0x0Cu: case 0x0Du: case 0x0Eu: {
            const char* m = "addiu";
            if (op == 0x08u) m = "addi";
            else if (op == 0x09u) m = "addiu";
            else if (op == 0x0Au) m = "slti";
            else if (op == 0x0Bu) m = "sltiu";
            else if (op == 0x0Cu) m = "andi";
            else if (op == 0x0Du) m = "ori";
            else if (op == 0x0Eu) m = "xori";
            ins.mnemonic = m;
            ins.operands = std::string(mipsRegName(rt)) + ", " + mipsRegName(rs) + ", " +
                           ((op >= 0x0Cu) ? hex16(imm) : std::to_string(simm));
            ins.category = InstructionCategory::kMipsInteger;
            ins.support = InstructionSupport::kSupported;
            return ins;
        }
        case 0x0Fu:
            ins.mnemonic = "lui";
            ins.operands = std::string(mipsRegName(rt)) + ", " + hex16(imm);
            ins.category = InstructionCategory::kMipsInteger;
            ins.support = InstructionSupport::kSupported;
            return ins;
        case 0x11u: { // COP1 FPU
            ins.category = InstructionCategory::kFpuCop1;
            ins.support = InstructionSupport::kSupported;
            if (rs == 0x00u) { ins.mnemonic = "mfc1"; ins.operands = std::string(mipsRegName(rt)) + ", $f" + std::to_string(rd); }
            else if (rs == 0x04u) { ins.mnemonic = "mtc1"; ins.operands = std::string(mipsRegName(rt)) + ", $f" + std::to_string(rd); }
            else if (rs == 0x08u) {
                ins.mnemonic = (rt & 1u) ? "bc1t" : "bc1f";
                ins.operands = hex32(branchRel);
                ins.category = InstructionCategory::kBranchOrJump;
                ins.hasDelaySlot = true;
                ins.isConditionalBranch = true;
                ins.branchTarget = branchRel;
            } else if (rs == 0x10u || rs == 0x14u) {
                switch (funct) {
                    case 0x00u: ins.mnemonic = "add.s"; break;
                    case 0x01u: ins.mnemonic = "sub.s"; break;
                    case 0x02u: ins.mnemonic = "mul.s"; break;
                    case 0x03u: ins.mnemonic = "div.s"; break;
                    case 0x04u: ins.mnemonic = "sqrt.s"; break;
                    case 0x06u: ins.mnemonic = "mov.s"; break;
                    case 0x07u: ins.mnemonic = "neg.s"; break;
                    case 0x20u: ins.mnemonic = "cvt.s.w"; break;
                    case 0x24u: ins.mnemonic = "cvt.w.s"; break;
                    default: ins.mnemonic = "cop1.op_" + hex16(funct); ins.support = InstructionSupport::kPartial; break;
                }
                ins.operands = "$f" + std::to_string(sa) + ", $f" + std::to_string(rd) + ", $f" + std::to_string(rt);
            } else {
                ins.mnemonic = "cop1_other";
                ins.support = InstructionSupport::kPartial;
            }
            return ins;
        }
        case 0x20u: case 0x21u: case 0x22u: case 0x23u:
        case 0x24u: case 0x25u: case 0x26u:
        case 0x28u: case 0x29u: case 0x2Au: case 0x2Bu: case 0x2Eu: {
            const char* m = "lw";
            switch (op) {
                case 0x20u: m = "lb"; break;
                case 0x21u: m = "lh"; break;
                case 0x22u: m = "lwl"; break;
                case 0x23u: m = "lw"; break;
                case 0x24u: m = "lbu"; break;
                case 0x25u: m = "lhu"; break;
                case 0x26u: m = "lwr"; break;
                case 0x28u: m = "sb"; break;
                case 0x29u: m = "sh"; break;
                case 0x2Au: m = "swl"; break;
                case 0x2Bu: m = "sw"; break;
                case 0x2Eu: m = "swr"; break;
                default: break;
            }
            ins.mnemonic = m;
            ins.operands = std::string(mipsRegName(rt)) + ", " + std::to_string(simm) + "(" + mipsRegName(rs) + ")";
            ins.category = InstructionCategory::kMipsInteger;
            ins.support = InstructionSupport::kSupported;
            return ins;
        }
        case 0x2Fu:
            ins.mnemonic = "cache";
            ins.operands = std::to_string(rt) + ", " + std::to_string(simm) + "(" + mipsRegName(rs) + ")";
            ins.category = InstructionCategory::kSystem;
            ins.support = InstructionSupport::kSupported;
            return ins;
        case 0x31u: case 0x39u:
            ins.mnemonic = (op == 0x31u) ? "lwc1" : "swc1";
            ins.operands = "$f" + std::to_string(rt) + ", " + std::to_string(simm) + "(" + mipsRegName(rs) + ")";
            ins.category = InstructionCategory::kFpuCop1;
            ins.support = InstructionSupport::kSupported;
            return ins;
        // Allegrex VFPU opcodes (0x18..0x1B, 0x32 lv.s, 0x34 lv.q, 0x36 sv.q, 0x3A sv.s, 0x3C..0x3E)
        case 0x18u: // VFPU0 (vadd, vsub, vsbn, vdiv)
            ins.category = InstructionCategory::kVfpu;
            ins.support = InstructionSupport::kPartial;
            switch ((word >> 23) & 0x7u) {
                case 0: ins.mnemonic = "vadd"; break;
                case 1: ins.mnemonic = "vsub"; break;
                case 2: ins.mnemonic = "vsbn"; break;
                case 7: ins.mnemonic = "vdiv"; break;
                default: ins.mnemonic = "vfpu0_op"; break;
            }
            ins.operands = hex32(word);
            return ins;
        case 0x19u: // VFPU1 (vmul, vdot, vscmp, vsge, vslt)
            ins.category = InstructionCategory::kVfpu;
            ins.support = InstructionSupport::kPartial;
            switch ((word >> 23) & 0x7u) {
                case 0: ins.mnemonic = "vmul"; break;
                case 1: ins.mnemonic = "vdot"; break;
                case 2: ins.mnemonic = "vscl"; break;
                case 4: ins.mnemonic = "vhdp"; break;
                case 5: ins.mnemonic = "vcrs"; break;
                case 6: ins.mnemonic = "vdet"; break;
                default: ins.mnemonic = "vfpu1_op"; break;
            }
            ins.operands = hex32(word);
            return ins;
        case 0x1Au: case 0x1Bu: // VFPU2/3
            ins.category = InstructionCategory::kVfpu;
            ins.support = InstructionSupport::kPartial;
            ins.mnemonic = (op == 0x1Au) ? "vfpu2_op" : "vfpu3_op";
            ins.operands = hex32(word);
            return ins;
        case 0x32u:
            ins.category = InstructionCategory::kVfpu;
            ins.support = InstructionSupport::kPartial;
            ins.mnemonic = "lv.s";
            ins.operands = std::to_string(simm & ~3) + "(" + mipsRegName(rs) + ")";
            return ins;
        case 0x34u:
            ins.category = InstructionCategory::kVfpu;
            ins.support = InstructionSupport::kPartial;
            ins.mnemonic = "lv.q";
            ins.operands = std::to_string(simm & ~3) + "(" + mipsRegName(rs) + ")";
            return ins;
        case 0x36u:
            ins.category = InstructionCategory::kVfpu;
            ins.support = InstructionSupport::kPartial;
            ins.mnemonic = "sv.q";
            ins.operands = std::to_string(simm & ~3) + "(" + mipsRegName(rs) + ")";
            return ins;
        case 0x3Au:
            ins.category = InstructionCategory::kVfpu;
            ins.support = InstructionSupport::kPartial;
            ins.mnemonic = "sv.s";
            ins.operands = std::to_string(simm & ~3) + "(" + mipsRegName(rs) + ")";
            return ins;
        case 0x3Cu: // VFPU4 (vmov, vabs, vneg, vi2f, vf2i*, vcmp)
            ins.category = InstructionCategory::kVfpu;
            ins.support = InstructionSupport::kPartial;
            ins.mnemonic = "vfpu4_op";
            ins.operands = hex32(word);
            return ins;
        case 0x3Du: // VFPU5 (vpfxs, vpfxt, vpfxd, viim, vfim)
            ins.category = InstructionCategory::kVfpu;
            ins.support = InstructionSupport::kPartial;
            switch ((word >> 24) & 0x3u) {
                case 0: ins.mnemonic = "vpfxs"; break;
                case 1: ins.mnemonic = "vpfxt"; break;
                case 2: ins.mnemonic = "vpfxd"; break;
                default: ins.mnemonic = "viim/vfim"; break;
            }
            ins.operands = hex32(word);
            return ins;
        case 0x3Eu: // VFPU6 (vmmul, vtfm, vhtfm, vmscl, vmmov)
            ins.category = InstructionCategory::kVfpu;
            ins.support = InstructionSupport::kPartial;
            ins.mnemonic = "vfpu6_matrix";
            ins.operands = hex32(word);
            return ins;
        default:
            ins.mnemonic = "unsupported_op_" + hex16(op);
            ins.operands = hex32(word);
            ins.category = InstructionCategory::kUnsupported;
            ins.support = InstructionSupport::kUnsupported;
            return ins;
    }
}

} // namespace pw::analyzer
