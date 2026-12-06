#include "analyzer.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>

namespace pw::analyzer {

namespace {

std::string hex32(uint32_t value, bool redact) {
    if (redact) {
        return "0xREDACTED";
    }
    std::ostringstream oss;
    oss << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
    return oss.str();
}

std::string hex32Raw(uint32_t value) {
    std::ostringstream oss;
    oss << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
    return oss.str();
}

std::string escapeJson(const std::string& s) {
    std::ostringstream oss;
    for (char c : s) {
        switch (c) {
            case '"': oss << "\\\""; break;
            case '\\': oss << "\\\\"; break;
            case '\n': oss << "\\n"; break;
            case '\r': oss << "\\r"; break;
            case '\t': oss << "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    oss << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                        << static_cast<int>(static_cast<unsigned char>(c)) << std::dec;
                } else {
                    oss << c;
                }
                break;
        }
    }
    return oss.str();
}

uint32_t readU32Le(const std::vector<uint8_t>& buf, size_t off) {
    return static_cast<uint32_t>(buf[off]) |
           (static_cast<uint32_t>(buf[off + 1]) << 8U) |
           (static_cast<uint32_t>(buf[off + 2]) << 16U) |
           (static_cast<uint32_t>(buf[off + 3]) << 24U);
}

void writeU16Le(std::vector<uint8_t>& buf, size_t off, uint16_t v) {
    buf[off] = static_cast<uint8_t>(v & 0xFFU);
    buf[off + 1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
}

void writeU32Le(std::vector<uint8_t>& buf, size_t off, uint32_t v) {
    buf[off] = static_cast<uint8_t>(v & 0xFFU);
    buf[off + 1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    buf[off + 2] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    buf[off + 3] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

bool extractJsonString(const std::string& text, const std::string& key, std::string& out) {
    const std::string needle = "\"" + key + "\"";
    const size_t pos = text.find(needle);
    if (pos == std::string::npos) return false;
    const size_t colon = text.find(':', pos + needle.size());
    if (colon == std::string::npos) return false;
    const size_t q1 = text.find('"', colon + 1);
    if (q1 == std::string::npos) return false;
    const size_t q2 = text.find('"', q1 + 1);
    if (q2 == std::string::npos) return false;
    out = text.substr(q1 + 1, q2 - q1 - 1);
    return true;
}

bool extractJsonBool(const std::string& text, const std::string& key, bool& out) {
    const std::string needle = "\"" + key + "\"";
    const size_t pos = text.find(needle);
    if (pos == std::string::npos) return false;
    const size_t colon = text.find(':', pos + needle.size());
    if (colon == std::string::npos) return false;
    size_t p = colon + 1;
    while (p < text.size() && std::isspace(static_cast<unsigned char>(text[p]))) ++p;
    if (text.compare(p, 4, "true") == 0) {
        out = true;
        return true;
    }
    if (text.compare(p, 5, "false") == 0) {
        out = false;
        return true;
    }
    return false;
}

std::vector<std::string> extractJsonStringArray(const std::string& text, const std::string& key) {
    std::vector<std::string> result;
    const std::string needle = "\"" + key + "\"";
    const size_t pos = text.find(needle);
    if (pos == std::string::npos) return result;
    const size_t lbracket = text.find('[', pos + needle.size());
    if (lbracket == std::string::npos) return result;
    const size_t rbracket = text.find(']', lbracket + 1);
    if (rbracket == std::string::npos) return result;

    size_t cursor = lbracket + 1;
    while (cursor < rbracket) {
        const size_t q1 = text.find('"', cursor);
        if (q1 == std::string::npos || q1 >= rbracket) break;
        const size_t q2 = text.find('"', q1 + 1);
        if (q2 == std::string::npos || q2 >= rbracket) break;
        result.push_back(text.substr(q1 + 1, q2 - q1 - 1));
        cursor = q2 + 1;
    }
    return result;
}

std::vector<ManualHint> extractManualHints(const std::string& text) {
    std::vector<ManualHint> hints;
    const std::string needle = "\"manual_hints\"";
    const size_t pos = text.find(needle);
    if (pos == std::string::npos) return hints;
    const size_t lbracket = text.find('[', pos + needle.size());
    if (lbracket == std::string::npos) return hints;
    const size_t rbracket = text.find(']', lbracket + 1);
    if (rbracket == std::string::npos) return hints;

    size_t cursor = lbracket + 1;
    while (cursor < rbracket) {
        const size_t lbrace = text.find('{', cursor);
        if (lbrace == std::string::npos || lbrace >= rbracket) break;
        const size_t rbrace = text.find('}', lbrace + 1);
        if (rbrace == std::string::npos || rbrace > rbracket) break;
        const std::string obj = text.substr(lbrace, rbrace - lbrace + 1);
        ManualHint hint;
        std::string addrStr;
        if (extractJsonString(obj, "address", addrStr)) {
            try {
                hint.address = static_cast<uint32_t>(std::stoul(addrStr, nullptr, 0));
            } catch (...) {
                hint.address = 0;
            }
        }
        extractJsonString(obj, "name", hint.name);
        extractJsonString(obj, "category", hint.category);
        extractJsonString(obj, "reason", hint.reason);
        if (hint.address != 0 && !hint.name.empty()) {
            hints.push_back(std::move(hint));
        }
        cursor = rbrace + 1;
    }
    return hints;
}

bool isStackFramePrologue(const DecodedInstruction& ins) {
    // addiu $sp, $sp, -N
    return ins.mnemonic == "addiu" && ins.rs == 29 && ins.rt == 29 && ins.immSigned < 0;
}

bool isWithinAnyExecRegion(const ElfImage& image, uint32_t vaddr) {
    for (const auto& reg : image.executableRegions) {
        if (vaddr >= reg.vaddr && vaddr < reg.vaddr + reg.size) {
            return true;
        }
    }
    return false;
}

bool writesRegister(const DecodedInstruction& ins, uint8_t reg) {
    if (reg == 0) return false;
    const uint32_t op = (ins.rawWord >> 26U) & 0x3FU;
    if (op == 0U) {
        const uint32_t funct = ins.rawWord & 0x3FU;
        // R-type writing rd (excludes jr, syscall, break, mult/div, stores)
        if (funct == 0x08U || funct == 0x0CU || funct == 0x0DU || funct == 0x0FU ||
            funct == 0x18U || funct == 0x19U || funct == 0x1AU || funct == 0x1BU ||
            funct == 0x11U || funct == 0x13U) {
            return false;
        }
        return ins.rd == reg;
    }
    // Load/immediate ALU writing rt (excludes branches and stores)
    if ((op >= 0x08U && op <= 0x0FU) || (op >= 0x20U && op <= 0x26U)) {
        return ins.rt == reg;
    }
    return false;
}

bool detectJumpTableWindow(const std::vector<DecodedInstruction>& decoded, size_t jrIndex) {
    // Recognize canonical MIPS jump-table pattern within 8 instructions before `jr $r`:
    // bounds check (sltiu/sltu) + index shift (sll by 2) + table load (lw) + jr.
    const size_t start = (jrIndex >= 8) ? (jrIndex - 8) : 0;
    bool sawBoundsCheck = false;
    bool sawShiftBy2 = false;
    bool sawLoadWord = false;
    for (size_t i = start; i < jrIndex; ++i) {
        const auto& ins = decoded[i];
        if (ins.mnemonic == "sltiu" || ins.mnemonic == "sltu") {
            sawBoundsCheck = true;
        } else if (ins.mnemonic == "sll") {
            const uint32_t sa = (ins.rawWord >> 6U) & 0x1FU;
            if (sa == 2U) {
                sawShiftBy2 = true;
            }
        } else if (ins.mnemonic == "lw") {
            sawLoadWord = true;
        }
    }
    return sawShiftBy2 && sawLoadWord && (sawBoundsCheck || jrIndex >= 3);
}

} // namespace

AnalysisProfile loadAnalysisProfile(const std::string& jsonPath, std::string& errorOut) {
    AnalysisProfile profile;
    std::ifstream ifs(jsonPath);
    if (!ifs.is_open()) {
        errorOut = "Unable to open analysis profile: " + jsonPath;
        return profile;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    const std::string content = ss.str();

    extractJsonString(content, "profile_id", profile.profileId);
    extractJsonString(content, "target_game_id", profile.targetGameId);
    extractJsonString(content, "target_region", profile.targetRegion);
    extractJsonString(content, "schema_version", profile.schemaVersion);

    extractJsonBool(content, "discover_from_entry_point", profile.discoverFromEntryPoint);
    extractJsonBool(content, "discover_from_direct_calls", profile.discoverFromDirectCalls);
    extractJsonBool(content, "discover_from_stack_prologues", profile.discoverFromStackPrologues);
    extractJsonBool(content, "discover_from_import_stubs", profile.discoverFromImportStubs);
    extractJsonBool(content, "ignore_get_pc_jal_idiom", profile.ignoreGetPcJalIdiom);
    extractJsonBool(content, "detect_jump_table_idioms", profile.detectJumpTableIdioms);
    extractJsonBool(content, "flag_delay_slot_hazards", profile.flagDelaySlotHazards);
    extractJsonBool(content, "track_vfpu_instructions", profile.trackVfpuInstructions);

    const auto dynLibs = extractJsonStringArray(content, "dynamic_module_libraries");
    if (!dynLibs.empty()) {
        profile.dynamicModuleLibraries = dynLibs;
    }
    profile.notes = extractJsonStringArray(content, "notes");
    profile.manualHints = extractManualHints(content);
    return profile;
}

AnalysisReport analyzeElfImage(const ElfImage& image,
                               const AnalysisProfile& profile,
                               const AnalyzeOptions& options) {
    AnalysisReport report;
    report.profileId = profile.profileId;
    report.targetGameId = profile.targetGameId;
    report.addressesRedacted = options.redactAddresses;
    report.image = image;
    report.recommendedExitCode = image.exitCode;

    if (!image.isAnalyzableElf()) {
        return report;
    }

    // Track unresolved and dynamic-module imports.
    for (const auto& imp : image.imports) {
        if (!imp.resolved) {
            report.unresolvedImports.push_back(imp);
        }
        bool isWatchedDynLib = imp.isDynamicModuleLoader;
        if (!isWatchedDynLib) {
            for (const auto& watched : profile.dynamicModuleLibraries) {
                if (imp.libraryName == watched) {
                    isWatchedDynLib = true;
                    break;
                }
            }
        }
        if (isWatchedDynLib) {
            report.dynamicModuleImports.push_back(imp);
        }
    }

    // Map of function start vaddr -> (name, source).
    std::map<uint32_t, std::pair<std::string, std::string>> discoveredStarts;
    if (profile.discoverFromEntryPoint && image.entryPoint != 0 &&
        isWithinAnyExecRegion(image, image.entryPoint)) {
        discoveredStarts[image.entryPoint] = {"_start", "entry_point"};
    }
    if (profile.discoverFromImportStubs) {
        for (const auto& imp : image.imports) {
            if (imp.stubVaddr != 0 && isWithinAnyExecRegion(image, imp.stubVaddr)) {
                const std::string stubName = imp.resolved
                    ? ("stub_" + imp.resolvedName)
                    : ("stub_" + imp.libraryName + "_" + hex32Raw(imp.nid));
                discoveredStarts.emplace(imp.stubVaddr, std::make_pair(stubName, "import_stub"));
            }
        }
    }
    for (const auto& hint : profile.manualHints) {
        if (hint.category == "function" && isWithinAnyExecRegion(image, hint.address)) {
            discoveredStarts[hint.address] = {hint.name, "manual_hint"};
        }
    }

    // Decode all executable regions.
    struct RegionDecoded {
        const ExecutableRegion* region = nullptr;
        std::vector<DecodedInstruction> instructions;
    };
    std::vector<RegionDecoded> decodedRegions;
    decodedRegions.reserve(image.executableRegions.size());

    for (const auto& region : image.executableRegions) {
        RegionDecoded rd;
        rd.region = &region;
        const size_t insCount = region.bytes.size() / 4U;
        rd.instructions.reserve(insCount);

        bool prevHadDelaySlot = false;
        uint32_t prevBranchPc = 0;
        bool prevWasIndirect = false;
        uint8_t prevJumpReg = 0;

        for (size_t i = 0; i < insCount; ++i) {
            const uint32_t pc = region.vaddr + static_cast<uint32_t>(i * 4U);
            const uint32_t word = readU32Le(region.bytes, i * 4U);
            const DecodedInstruction ins = decodeAllegrexInstruction(pc, word);
            rd.instructions.push_back(ins);

            ++report.totalInstructions;
            ++report.categoryCounts[instructionCategoryToString(ins.category)];

            switch (ins.support) {
                case InstructionSupport::kSupported:
                    ++report.supportedInstructions;
                    break;
                case InstructionSupport::kPartial:
                    ++report.partialInstructions;
                    break;
                case InstructionSupport::kUnsupported:
                    ++report.unsupportedInstructionCount;
                    report.unsupportedInstructions.push_back(
                        UnsupportedInstructionRecord{pc, word, ins.mnemonic});
                    break;
            }

            if (profile.trackVfpuInstructions && ins.category == InstructionCategory::kVfpu) {
                ++report.totalVfpuInstructions;
                ++report.vfpuMnemonicCounts[ins.mnemonic];
            }

            if (report.disassemblySample.size() < options.disassemblySampleLimit) {
                const std::string lineText = ins.operands.empty()
                    ? ins.mnemonic
                    : (ins.mnemonic + " " + ins.operands);
                report.disassemblySample.push_back(
                    DisassemblyLine{pc, word, lineText, prevHadDelaySlot});
            }

            // Delay-slot checks.
            if (prevHadDelaySlot) {
                ++report.totalDelaySlotInstructions;
                if (profile.flagDelaySlotHazards) {
                    if (ins.hasDelaySlot) {
                        report.delaySlotHazards.push_back(DelaySlotHazard{
                            prevBranchPc,
                            pc,
                            "Branch or jump instruction placed inside another branch delay slot"
                        });
                    }
                    if (prevWasIndirect && writesRegister(ins, prevJumpReg)) {
                        report.delaySlotHazards.push_back(DelaySlotHazard{
                            prevBranchPc,
                            pc,
                            std::string("Delay slot writes jump target register ") +
                                mipsRegName(prevJumpReg) + " (architecturally uses pre-delay-slot value)"
                        });
                    }
                }
            }

            if (ins.hasDelaySlot) {
                ++report.totalBranchInstructions;
                if (ins.isGetPcIdiom) {
                    ++report.totalGetPcIdioms;
                } else if (profile.discoverFromDirectCalls && ins.isDirectCall) {
                    if (isWithinAnyExecRegion(image, ins.branchTarget)) {
                        discoveredStarts.emplace(
                            ins.branchTarget,
                            std::make_pair("fn_" + hex32Raw(ins.branchTarget), "direct_call"));
                    } else if (profile.flagDelaySlotHazards) {
                        report.delaySlotHazards.push_back(DelaySlotHazard{
                            pc,
                            pc + 4U,
                            "Direct call target " + hex32(ins.branchTarget, options.redactAddresses) +
                                " lies outside executable regions"
                        });
                    }
                }
            }

            if (profile.discoverFromStackPrologues && !prevHadDelaySlot && isStackFramePrologue(ins)) {
                discoveredStarts.emplace(
                    pc, std::make_pair("fn_" + hex32Raw(pc), "stack_prologue"));
            }

            prevHadDelaySlot = ins.hasDelaySlot;
            prevBranchPc = pc;
            prevWasIndirect = (ins.isIndirectJump || ins.isIndirectCall);
            prevJumpReg = ins.jumpReg;
        }

        // Secondary pass per region for indirect control flow classification.
        for (size_t i = 0; i < rd.instructions.size(); ++i) {
            const auto& ins = rd.instructions[i];
            if (ins.isIndirectJump || ins.isIndirectCall) {
                const bool isJt = ins.isIndirectJump && profile.detectJumpTableIdioms &&
                                  detectJumpTableWindow(rd.instructions, i);
                IndirectControlFlowRecord rec;
                rec.pc = ins.pc;
                rec.mnemonic = ins.mnemonic;
                rec.jumpReg = ins.jumpReg;
                rec.isJumpTableCandidate = isJt;
                rec.isIndirectCall = ins.isIndirectCall;
                if (isJt) {
                    rec.detail = "Jump-table candidate (shift-by-2 + word-load idiom prior to jr)";
                } else if (ins.isIndirectCall) {
                    rec.detail = "Unresolved indirect call via " + std::string(mipsRegName(ins.jumpReg)) +
                                 " (requires runtime dispatch table or manual hint)";
                } else {
                    rec.detail = "Unresolved indirect jump via " + std::string(mipsRegName(ins.jumpReg)) +
                                 " (requires jump-table extraction or manual hint)";
                }
                report.indirectControlFlow.push_back(std::move(rec));
            }
        }

        decodedRegions.push_back(std::move(rd));
    }

    // Build function table from sorted start addresses per region.
    for (const auto& rd : decodedRegions) {
        if (rd.instructions.empty()) continue;
        const uint32_t regStart = rd.region->vaddr;
        const uint32_t regEnd = regStart + static_cast<uint32_t>(rd.instructions.size() * 4U);

        std::vector<uint32_t> regionStarts;
        for (const auto& kv : discoveredStarts) {
            if (kv.first >= regStart && kv.first < regEnd) {
                regionStarts.push_back(kv.first);
            }
        }
        std::sort(regionStarts.begin(), regionStarts.end());

        for (size_t sIdx = 0; sIdx < regionStarts.size(); ++sIdx) {
            const uint32_t fnStart = regionStarts[sIdx];
            const uint32_t nextLimit = (sIdx + 1 < regionStarts.size()) ? regionStarts[sIdx + 1] : regEnd;
            const auto& meta = discoveredStarts[fnStart];

            DiscoveredFunction fn;
            fn.startVaddr = fnStart;
            fn.endVaddr = nextLimit;
            fn.name = options.redactAddresses && meta.second != "entry_point" && meta.second != "import_stub"
                ? ("fn_redacted_" + std::to_string(report.functions.size()))
                : meta.first;
            fn.discoverySource = meta.second;

            const size_t firstIns = (fnStart - regStart) / 4U;
            const size_t limitIns = (nextLimit - regStart) / 4U;
            for (size_t i = firstIns; i < limitIns && i < rd.instructions.size(); ++i) {
                const auto& ins = rd.instructions[i];
                ++fn.instructionCount;
                if (ins.category == InstructionCategory::kVfpu) {
                    fn.usesVfpu = true;
                }
                if (ins.isReturn) {
                    fn.hasReturn = true;
                    // Include delay slot in function span when terminating at jr $ra.
                    if (i + 1 < limitIns) {
                        ++fn.instructionCount;
                        fn.endVaddr = ins.pc + 8U;
                    } else {
                        fn.endVaddr = ins.pc + 4U;
                    }
                    break;
                }
            }
            report.functions.push_back(std::move(fn));
        }
    }

    if (report.unsupportedInstructionCount > 0) {
        report.warnings.push_back(
            "Detected " + std::to_string(report.unsupportedInstructionCount) +
            " unsupported Allegrex/MIPS instruction(s).");
    }
    if (!report.unresolvedImports.empty()) {
        report.warnings.push_back(
            "Detected " + std::to_string(report.unresolvedImports.size()) +
            " unresolved PSP NID import(s).");
    }
    if (!report.indirectControlFlow.empty()) {
        report.warnings.push_back(
            "Detected " + std::to_string(report.indirectControlFlow.size()) +
            " indirect control-flow site(s) requiring jump-table recovery or runtime dispatch.");
    }
    if (!report.dynamicModuleImports.empty()) {
        report.warnings.push_back(
            "Binary imports " + std::to_string(report.dynamicModuleImports.size()) +
            " dynamic module loader function(s) (PRX overlays may be loaded at runtime).");
    }
    if (!report.delaySlotHazards.empty()) {
        report.warnings.push_back(
            "Detected " + std::to_string(report.delaySlotHazards.size()) +
            " branch/delay-slot hazard(s).");
    }

    if (options.strictMode && (!report.warnings.empty())) {
        report.recommendedExitCode = CliExitCode::kStrictAnalysisWarnings;
    } else {
        report.recommendedExitCode = CliExitCode::kOk;
    }

    return report;
}

std::string formatReportAsJson(const AnalysisReport& r) {
    const bool redact = r.addressesRedacted;
    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"profile_id\": \"" << escapeJson(r.profileId) << "\",\n";
    oss << "  \"target_game_id\": \"" << escapeJson(r.targetGameId) << "\",\n";
    oss << "  \"addresses_redacted\": " << (redact ? "true" : "false") << ",\n";
    oss << "  \"exit_code\": " << static_cast<int>(r.recommendedExitCode) << ",\n";
    oss << "  \"input\": {\n";
    oss << "    \"path\": \"" << escapeJson(r.image.inputPath) << "\",\n";
    oss << "    \"format\": \"" << inputFormatToString(r.image.format) << "\",\n";
    oss << "    \"file_size_bytes\": " << r.image.fileSizeBytes << ",\n";
    oss << "    \"elf_architecture\": \"" << elfMachineToString(r.image.elfMachine) << "\",\n";
    oss << "    \"elf_type\": " << r.image.elfType << ",\n";
    oss << "    \"entry_point\": \"" << hex32(r.image.entryPoint, redact) << "\",\n";
    oss << "    \"program_header_count\": " << r.image.programHeaders.size() << ",\n";
    oss << "    \"section_count\": " << r.image.sections.size() << ",\n";
    oss << "    \"executable_region_count\": " << r.image.executableRegions.size() << ",\n";
    oss << "    \"error\": \"" << escapeJson(r.image.errorMessage) << "\"\n";
    oss << "  },\n";

    const double coveragePct = (r.totalInstructions == 0)
        ? 0.0
        : (100.0 * static_cast<double>(r.supportedInstructions + r.partialInstructions) /
           static_cast<double>(r.totalInstructions));

    oss << "  \"instruction_coverage\": {\n";
    oss << "    \"total_instructions\": " << r.totalInstructions << ",\n";
    oss << "    \"supported\": " << r.supportedInstructions << ",\n";
    oss << "    \"partial\": " << r.partialInstructions << ",\n";
    oss << "    \"unsupported\": " << r.unsupportedInstructionCount << ",\n";
    oss << "    \"decoded_coverage_percent\": " << std::fixed << std::setprecision(2) << coveragePct << ",\n";
    oss << "    \"total_branches\": " << r.totalBranchInstructions << ",\n";
    oss << "    \"total_delay_slots\": " << r.totalDelaySlotInstructions << ",\n";
    oss << "    \"get_pc_jal_idioms\": " << r.totalGetPcIdioms << ",\n";
    oss << "    \"vfpu_total\": " << r.totalVfpuInstructions << ",\n";
    oss << "    \"by_category\": {";
    bool firstCat = true;
    for (const auto& kv : r.categoryCounts) {
        if (!firstCat) oss << ",";
        firstCat = false;
        oss << "\n      \"" << escapeJson(kv.first) << "\": " << kv.second;
    }
    oss << (firstCat ? "}\n" : "\n    }\n");
    oss << "  },\n";

    oss << "  \"vfpu_mnemonics\": {";
    bool firstVfpu = true;
    for (const auto& kv : r.vfpuMnemonicCounts) {
        if (!firstVfpu) oss << ",";
        firstVfpu = false;
        oss << "\n    \"" << escapeJson(kv.first) << "\": " << kv.second;
    }
    oss << (firstVfpu ? "},\n" : "\n  },\n");

    oss << "  \"functions\": [";
    for (size_t i = 0; i < r.functions.size(); ++i) {
        const auto& fn = r.functions[i];
        if (i > 0) oss << ",";
        oss << "\n    {\"name\": \"" << escapeJson(fn.name) << "\", "
            << "\"start\": \"" << hex32(fn.startVaddr, redact) << "\", "
            << "\"end\": \"" << hex32(fn.endVaddr, redact) << "\", "
            << "\"source\": \"" << escapeJson(fn.discoverySource) << "\", "
            << "\"instructions\": " << fn.instructionCount << ", "
            << "\"has_return\": " << (fn.hasReturn ? "true" : "false") << ", "
            << "\"uses_vfpu\": " << (fn.usesVfpu ? "true" : "false") << "}";
    }
    oss << (r.functions.empty() ? "],\n" : "\n  ],\n");

    oss << "  \"imports\": {\n";
    oss << "    \"total\": " << r.image.imports.size() << ",\n";
    oss << "    \"unresolved_count\": " << r.unresolvedImports.size() << ",\n";
    oss << "    \"dynamic_module_loader_count\": " << r.dynamicModuleImports.size() << ",\n";
    oss << "    \"unresolved\": [";
    for (size_t i = 0; i < r.unresolvedImports.size(); ++i) {
        const auto& imp = r.unresolvedImports[i];
        if (i > 0) oss << ",";
        oss << "\n      {\"library\": \"" << escapeJson(imp.libraryName) << "\", "
            << "\"nid\": \"" << hex32Raw(imp.nid) << "\", "
            << "\"stub\": \"" << hex32(imp.stubVaddr, redact) << "\"}";
    }
    oss << (r.unresolvedImports.empty() ? "]\n" : "\n    ]\n");
    oss << "  },\n";

    oss << "  \"relocations\": [";
    for (size_t i = 0; i < r.image.relocations.size(); ++i) {
        const auto& rel = r.image.relocations[i];
        if (i > 0) oss << ",";
        oss << "\n    {\"section\": \"" << escapeJson(rel.sectionName) << "\", "
            << "\"type\": \"" << hex32Raw(rel.sectionType) << "\", "
            << "\"entries\": " << rel.entryCount << "}";
    }
    oss << (r.image.relocations.empty() ? "],\n" : "\n  ],\n");

    oss << "  \"indirect_control_flow\": [";
    for (size_t i = 0; i < r.indirectControlFlow.size(); ++i) {
        const auto& icf = r.indirectControlFlow[i];
        if (i > 0) oss << ",";
        oss << "\n    {\"pc\": \"" << hex32(icf.pc, redact) << "\", "
            << "\"mnemonic\": \"" << escapeJson(icf.mnemonic) << "\", "
            << "\"register\": \"" << mipsRegName(icf.jumpReg) << "\", "
            << "\"jump_table_candidate\": " << (icf.isJumpTableCandidate ? "true" : "false") << ", "
            << "\"indirect_call\": " << (icf.isIndirectCall ? "true" : "false") << ", "
            << "\"detail\": \"" << escapeJson(icf.detail) << "\"}";
    }
    oss << (r.indirectControlFlow.empty() ? "],\n" : "\n  ],\n");

    oss << "  \"delay_slot_hazards\": [";
    for (size_t i = 0; i < r.delaySlotHazards.size(); ++i) {
        const auto& h = r.delaySlotHazards[i];
        if (i > 0) oss << ",";
        oss << "\n    {\"branch_pc\": \"" << hex32(h.branchPc, redact) << "\", "
            << "\"delay_slot_pc\": \"" << hex32(h.delaySlotPc, redact) << "\", "
            << "\"reason\": \"" << escapeJson(h.reason) << "\"}";
    }
    oss << (r.delaySlotHazards.empty() ? "],\n" : "\n  ],\n");

    oss << "  \"unsupported_instructions\": [";
    for (size_t i = 0; i < r.unsupportedInstructions.size(); ++i) {
        const auto& u = r.unsupportedInstructions[i];
        if (i > 0) oss << ",";
        oss << "\n    {\"pc\": \"" << hex32(u.pc, redact) << "\", "
            << "\"word\": \"" << hex32Raw(u.rawWord) << "\", "
            << "\"mnemonic\": \"" << escapeJson(u.mnemonic) << "\"}";
    }
    oss << (r.unsupportedInstructions.empty() ? "],\n" : "\n  ],\n");

    oss << "  \"limitations\": [";
    for (size_t i = 0; i < r.image.limitations.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "\n    \"" << escapeJson(r.image.limitations[i]) << "\"";
    }
    oss << (r.image.limitations.empty() ? "],\n" : "\n  ],\n");

    oss << "  \"warnings\": [";
    for (size_t i = 0; i < r.warnings.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "\n    \"" << escapeJson(r.warnings[i]) << "\"";
    }
    oss << (r.warnings.empty() ? "]\n" : "\n  ]\n");
    oss << "}\n";
    return oss.str();
}

std::string formatReportAsMarkdown(const AnalysisReport& r) {
    const bool redact = r.addressesRedacted;
    std::ostringstream oss;
    oss << "# PSP Executable Analysis Report\n\n";
    oss << "- **Profile:** `" << r.profileId << "` (Target: `" << r.targetGameId << "`)\n";
    oss << "- **Input:** `" << r.image.inputPath << "` (" << r.image.fileSizeBytes << " bytes)\n";
    oss << "- **Format:** `" << inputFormatToString(r.image.format) << "`\n";
    oss << "- **ELF Architecture:** `" << elfMachineToString(r.image.elfMachine) << "`\n";
    oss << "- **Entry Point:** `" << hex32(r.image.entryPoint, redact) << "`\n";
    oss << "- **Exit Code:** `" << static_cast<int>(r.recommendedExitCode) << "`\n\n";

    if (!r.image.errorMessage.empty()) {
        oss << "## Error / Blocker\n\n" << r.image.errorMessage << "\n\n";
    }

    oss << "## Program Headers & Sections\n\n";
    oss << "- Program headers: " << r.image.programHeaders.size() << "\n";
    oss << "- Section headers: " << r.image.sections.size() << "\n";
    oss << "- Executable regions: " << r.image.executableRegions.size() << "\n";
    for (const auto& reg : r.image.executableRegions) {
        oss << "  - `" << reg.name << "` @ `" << hex32(reg.vaddr, redact) << "` ("
            << reg.size << " bytes)\n";
    }
    oss << "\n";

    const double coveragePct = (r.totalInstructions == 0)
        ? 0.0
        : (100.0 * static_cast<double>(r.supportedInstructions + r.partialInstructions) /
           static_cast<double>(r.totalInstructions));

    oss << "## Instruction & VFPU Coverage\n\n";
    oss << "| Metric | Count |\n|---|---:|\n";
    oss << "| Total Instructions | " << r.totalInstructions << " |\n";
    oss << "| Supported | " << r.supportedInstructions << " |\n";
    oss << "| Partial (VFPU / Coprocessor) | " << r.partialInstructions << " |\n";
    oss << "| Unsupported | " << r.unsupportedInstructionCount << " |\n";
    oss << "| Decoded Coverage | " << std::fixed << std::setprecision(2) << coveragePct << "% |\n";
    oss << "| Branches / Jumps | " << r.totalBranchInstructions << " |\n";
    oss << "| Delay Slots | " << r.totalDelaySlotInstructions << " |\n";
    oss << "| PIC `jal .+8` Idioms | " << r.totalGetPcIdioms << " |\n";
    oss << "| VFPU Instructions | " << r.totalVfpuInstructions << " |\n\n";

    oss << "## Discovered Functions (" << r.functions.size() << ")\n\n";
    if (!r.functions.empty()) {
        oss << "| Name | Start | End | Source | Insns | Return | VFPU |\n";
        oss << "|---|---|---|---|---:|---|---|\n";
        for (const auto& fn : r.functions) {
            oss << "| `" << fn.name << "` | `" << hex32(fn.startVaddr, redact) << "` | `"
                << hex32(fn.endVaddr, redact) << "` | `" << fn.discoverySource << "` | "
                << fn.instructionCount << " | " << (fn.hasReturn ? "yes" : "no") << " | "
                << (fn.usesVfpu ? "yes" : "no") << " |\n";
        }
        oss << "\n";
    }

    oss << "## Imports & Relocations\n\n";
    oss << "- Total imports: " << r.image.imports.size() << "\n";
    oss << "- Unresolved NIDs: " << r.unresolvedImports.size() << "\n";
    oss << "- Dynamic module loader imports: " << r.dynamicModuleImports.size() << "\n";
    oss << "- Relocation sections: " << r.image.relocations.size() << "\n\n";

    if (!r.indirectControlFlow.empty()) {
        oss << "## Indirect Control Flow (" << r.indirectControlFlow.size() << ")\n\n";
        for (const auto& icf : r.indirectControlFlow) {
            oss << "- `" << hex32(icf.pc, redact) << "` `" << icf.mnemonic << " "
                << mipsRegName(icf.jumpReg) << "` — " << icf.detail << "\n";
        }
        oss << "\n";
    }

    if (!r.unsupportedInstructions.empty()) {
        oss << "## Unsupported Instructions (" << r.unsupportedInstructions.size() << ")\n\n";
        for (const auto& u : r.unsupportedInstructions) {
            oss << "- `" << hex32(u.pc, redact) << "` word `" << hex32Raw(u.rawWord)
                << "` (`" << u.mnemonic << "`)\n";
        }
        oss << "\n";
    }

    if (!r.disassemblySample.empty()) {
        oss << "## Disassembly Sample\n\n```asm\n";
        for (const auto& line : r.disassemblySample) {
            oss << hex32(line.pc, redact) << ": " << hex32Raw(line.rawWord)
                << (line.inDelaySlot ? "  [ds] " : "       ") << line.text << "\n";
        }
        oss << "```\n\n";
    }

    if (!r.image.limitations.empty() || !r.warnings.empty()) {
        oss << "## Limitations & Warnings\n\n";
        for (const auto& l : r.image.limitations) {
            oss << "- Limitation: " << l << "\n";
        }
        for (const auto& w : r.warnings) {
            oss << "- Warning: " << w << "\n";
        }
    }
    return oss.str();
}

namespace {

std::vector<uint8_t> buildSyntheticFixtureCommon(uint16_t elfType, bool includePrxReloc) {
    // 100% synthetic, clean-room MIPS32/Allegrex ELF32 test image.
    // Layout:
    //   0x0000..0x0034: Elf32_Ehdr (52 bytes)
    //   0x0034..0x0054: 1x Elf32_Phdr (32 bytes, PT_LOAD PF_R|PF_X)
    //   0x0100..0x01AC: .text (vaddr 0x08804000)
    //   0x0200..0x0240: .rodata (library names + NID table, vaddr 0x08804100)
    //   0x0240..0x0268: .lib.stub (2x 20-byte PSP SceLibraryStubTable entries, vaddr 0x08804140)
    //   0x0280..0x0290: .rel.sceStub (optional SHT_PRXRELOC 2 entries, 16 bytes)
    //   0x0300..0x0360: .shstrtab
    //   0x0380..      : Section headers

    constexpr uint32_t kTextOff = 0x0100;
    constexpr uint32_t kTextVaddr = 0x08804000;
    constexpr uint32_t kRodataOff = 0x0200;
    constexpr uint32_t kRodataVaddr = 0x08804100;
    constexpr uint32_t kLibStubOff = 0x0240;
    constexpr uint32_t kLibStubVaddr = 0x08804140;
    constexpr uint32_t kRelocOff = 0x0280;
    constexpr uint32_t kShstrOff = 0x0300;
    constexpr uint32_t kShdrOff = 0x0380;

    // Encode helper lambdas
    auto encR = [](uint32_t rs, uint32_t rt, uint32_t rd, uint32_t sa, uint32_t funct) -> uint32_t {
        return (rs << 21U) | (rt << 16U) | (rd << 11U) | (sa << 6U) | funct;
    };
    auto encI = [](uint32_t op, uint32_t rs, uint32_t rt, int16_t imm) -> uint32_t {
        return (op << 26U) | (rs << 21U) | (rt << 16U) | (static_cast<uint32_t>(imm) & 0xFFFFU);
    };
    auto encJ = [](uint32_t op, uint32_t targetVaddr) -> uint32_t {
        return (op << 26U) | ((targetVaddr >> 2U) & 0x03FFFFFFU);
    };

    std::vector<uint32_t> code;
    // _start @ 0x08804000:
    code.push_back(encI(0x09U, 29, 29, -16));            // +0x00: addiu $sp, $sp, -16
    code.push_back(encI(0x2BU, 29, 31, 12));             // +0x04: sw $ra, 12($sp)
    code.push_back(encJ(0x03U, kTextVaddr + 0x08 + 8));  // +0x08: jal .+8 (PIC get-PC idiom!)
    code.push_back(0x00000000U);                         // +0x0C: nop (delay slot)
    code.push_back(encJ(0x03U, kTextVaddr + 0x24));      // +0x10: jal fn_vfpu_demo (0x08804024)
    code.push_back(encI(0x09U, 0, 4, 7));                // +0x14: addiu $a0, $zero, 7 (delay slot)
    code.push_back(encI(0x23U, 29, 31, 12));             // +0x18: lw $ra, 12($sp)
    code.push_back(encR(31, 0, 0, 0, 0x08U));            // +0x1C: jr $ra
    code.push_back(encI(0x09U, 29, 29, 16));             // +0x20: addiu $sp, $sp, 16 (delay slot)

    // fn_vfpu_demo @ 0x08804024: exercises Allegrex max/bitrev + VFPU vadd.q/vdot.q + jump table
    code.push_back(encI(0x09U, 29, 29, -16));            // +0x24: addiu $sp, $sp, -16
    code.push_back(encR(4, 5, 2, 0, 0x2CU));             // +0x28: max $v0, $a0, $a1 (Allegrex)
    code.push_back((0x1FU << 26U) | (2U << 16U) | (3U << 11U) | (0x14U << 6U) | 0x20U); // +0x2C: bitrev $v1, $v0
    code.push_back(0x60008080U);                         // +0x30: vadd.q (VFPU op 0x18)
    code.push_back(0x64808080U);                         // +0x34: vdot.q (VFPU op 0x19)
    // Jump-table idiom: sltiu + sll 2 + lw + jr $t0
    code.push_back(encI(0x0BU, 4, 8, 4));                // +0x38: sltiu $t0, $a0, 4
    code.push_back(encR(0, 4, 8, 2, 0x00U));             // +0x3C: sll $t0, $a0, 2
    code.push_back(encI(0x23U, 8, 8, 0));                // +0x40: lw $t0, 0($t0)
    code.push_back(encR(8, 0, 0, 0, 0x08U));             // +0x44: jr $t0 (jump table candidate)
    code.push_back(0x00000000U);                         // +0x48: nop (delay slot)
    // Unresolved indirect call + unsupported opcode test
    code.push_back(encR(9, 0, 31, 0, 0x09U));            // +0x4C: jalr $ra, $t1 (unresolved indirect call)
    code.push_back(0x00000000U);                         // +0x50: nop
    code.push_back(0xFC000000U);                         // +0x54: unsupported opcode (0x3F)
    code.push_back(encR(31, 0, 0, 0, 0x08U));            // +0x58: jr $ra
    code.push_back(encI(0x09U, 29, 29, 16));             // +0x5C: addiu $sp, $sp, 16

    // Import stubs @ 0x08804060 (3 stubs x 8 bytes = 24 bytes: jr $ra; syscall 0x2000)
    const uint32_t kStubBaseVaddr = kTextVaddr + static_cast<uint32_t>(code.size() * 4U);
    for (int i = 0; i < 3; ++i) {
        code.push_back(encR(31, 0, 0, 0, 0x08U));        // jr $ra
        code.push_back(0x0008000CU);                     // syscall 0x2000
    }

    const uint32_t textSize = static_cast<uint32_t>(code.size() * 4U);

    // Build .rodata: library names + NID tables.
    std::vector<uint8_t> rodata(0x40, 0);
    // +0x00: "ThreadManForUser\0" (17 bytes)
    const std::string lib1 = "ThreadManForUser";
    std::copy(lib1.begin(), lib1.end(), rodata.begin() + 0x00);
    // +0x14: "ModuleMgrForUser\0" (17 bytes)
    const std::string lib2 = "ModuleMgrForUser";
    std::copy(lib2.begin(), lib2.end(), rodata.begin() + 0x14);
    // +0x28: NIDs for lib1 (2 entries: known sceKernelCreateThread + unknown 0xDEADBEEF)
    writeU32Le(rodata, 0x28, 0x446D8DE6U);
    writeU32Le(rodata, 0x2C, 0xDEADBEEFU);
    // +0x30: NID for lib2 (1 entry: sceKernelLoadModule 0x977DE386)
    writeU32Le(rodata, 0x30, 0x977DE386U);

    // Build .lib.stub: 2x 20-byte PSP stub table headers
    std::vector<uint8_t> libStub(40, 0);
    // Entry 0: ThreadManForUser, 2 funcs
    writeU32Le(libStub, 0, kRodataVaddr + 0x00); // namePtr
    writeU16Le(libStub, 4, 0x0001);              // version
    writeU16Le(libStub, 6, 0x4001);              // flags
    libStub[8] = 5;                              // len (5 words = 20 bytes)
    libStub[9] = 0;                              // vStubCount
    writeU16Le(libStub, 10, 2);                  // fStubCount
    writeU32Le(libStub, 12, kRodataVaddr + 0x28);// nidTablePtr
    writeU32Le(libStub, 16, kStubBaseVaddr);     // stubTablePtr

    // Entry 1: ModuleMgrForUser, 1 func
    writeU32Le(libStub, 20, kRodataVaddr + 0x14);
    writeU16Le(libStub, 24, 0x0001);
    writeU16Le(libStub, 26, 0x4001);
    libStub[28] = 5;
    libStub[29] = 0;
    writeU16Le(libStub, 30, 1);
    writeU32Le(libStub, 32, kRodataVaddr + 0x30);
    writeU32Le(libStub, 36, kStubBaseVaddr + 16U);

    // Build .shstrtab
    std::string shstrtab;
    shstrtab.push_back('\0');
    const uint32_t nameText = static_cast<uint32_t>(shstrtab.size());
    shstrtab += ".text"; shstrtab.push_back('\0');
    const uint32_t nameRodata = static_cast<uint32_t>(shstrtab.size());
    shstrtab += ".rodata"; shstrtab.push_back('\0');
    const uint32_t nameLibStub = static_cast<uint32_t>(shstrtab.size());
    shstrtab += ".lib.stub"; shstrtab.push_back('\0');
    const uint32_t nameReloc = static_cast<uint32_t>(shstrtab.size());
    shstrtab += ".rel.sceStub"; shstrtab.push_back('\0');
    const uint32_t nameShstr = static_cast<uint32_t>(shstrtab.size());
    shstrtab += ".shstrtab"; shstrtab.push_back('\0');

    const uint16_t shCount = includePrxReloc ? 6 : 5;
    const uint16_t shstrIdx = includePrxReloc ? 5 : 4;
    const size_t totalSize = kShdrOff + static_cast<size_t>(shCount) * 40U;
    std::vector<uint8_t> elf(totalSize, 0);

    // ELF32 Header (little-endian MIPS)
    elf[0] = 0x7F; elf[1] = 'E'; elf[2] = 'L'; elf[3] = 'F';
    elf[4] = 1; // ELFCLASS32
    elf[5] = 1; // ELFDATA2LSB
    elf[6] = 1; // EV_CURRENT
    writeU16Le(elf, 16, elfType);
    writeU16Le(elf, 18, 8);            // EM_MIPS
    writeU32Le(elf, 20, 1);            // EV_CURRENT
    writeU32Le(elf, 24, kTextVaddr);   // e_entry
    writeU32Le(elf, 28, 52);           // e_phoff
    writeU32Le(elf, 32, kShdrOff);     // e_shoff
    writeU32Le(elf, 36, 0x10A23001U);  // Allegrex EABI flags
    writeU16Le(elf, 40, 52);           // e_ehsize
    writeU16Le(elf, 42, 32);           // e_phentsize
    writeU16Le(elf, 44, 1);            // e_phnum
    writeU16Le(elf, 46, 40);           // e_shentsize
    writeU16Le(elf, 48, shCount);      // e_shnum
    writeU16Le(elf, 50, shstrIdx);     // e_shstrndx

    // Program Header 0: PT_LOAD covering .text + .rodata + .lib.stub
    writeU32Le(elf, 52 + 0, 1);        // PT_LOAD
    writeU32Le(elf, 52 + 4, kTextOff);
    writeU32Le(elf, 52 + 8, kTextVaddr);
    writeU32Le(elf, 52 + 12, kTextVaddr);
    writeU32Le(elf, 52 + 16, (kLibStubOff + static_cast<uint32_t>(libStub.size())) - kTextOff);
    writeU32Le(elf, 52 + 20, (kLibStubOff + static_cast<uint32_t>(libStub.size())) - kTextOff);
    writeU32Le(elf, 52 + 24, 5);       // PF_R | PF_X
    writeU32Le(elf, 52 + 28, 0x10);

    // Copy .text
    for (size_t i = 0; i < code.size(); ++i) {
        writeU32Le(elf, kTextOff + i * 4U, code[i]);
    }
    std::copy(rodata.begin(), rodata.end(), elf.begin() + kRodataOff);
    std::copy(libStub.begin(), libStub.end(), elf.begin() + kLibStubOff);
    std::copy(shstrtab.begin(), shstrtab.end(), elf.begin() + kShstrOff);

    auto writeShdr = [&](uint16_t idx, uint32_t nameOff, uint32_t type, uint32_t flags,
                         uint32_t addr, uint32_t off, uint32_t sz, uint32_t entsz) {
        const size_t base = kShdrOff + static_cast<size_t>(idx) * 40U;
        writeU32Le(elf, base + 0, nameOff);
        writeU32Le(elf, base + 4, type);
        writeU32Le(elf, base + 8, flags);
        writeU32Le(elf, base + 12, addr);
        writeU32Le(elf, base + 16, off);
        writeU32Le(elf, base + 20, sz);
        writeU32Le(elf, base + 36, entsz);
    };

    // Section 0: NULL (zero-initialized)
    // Section 1: .text (SHT_PROGBITS = 1, SHF_ALLOC|SHF_EXECINSTR = 6)
    writeShdr(1, nameText, 1, 6, kTextVaddr, kTextOff, textSize, 0);
    // Section 2: .rodata (SHT_PROGBITS = 1, SHF_ALLOC = 2)
    writeShdr(2, nameRodata, 1, 2, kRodataVaddr, kRodataOff, static_cast<uint32_t>(rodata.size()), 0);
    // Section 3: .lib.stub (SHT_PROGBITS = 1, SHF_ALLOC = 2)
    writeShdr(3, nameLibStub, 1, 2, kLibStubVaddr, kLibStubOff, static_cast<uint32_t>(libStub.size()), 0);
    if (includePrxReloc) {
        // Section 4: .rel.sceStub (SHT_PRXRELOC = 0x700000A0, 2x 8-byte entries)
        writeShdr(4, nameReloc, 0x700000A0U, 0, 0, kRelocOff, 16, 8);
        // Section 5: .shstrtab (SHT_STRTAB = 3)
        writeShdr(5, nameShstr, 3, 0, 0, kShstrOff, static_cast<uint32_t>(shstrtab.size()), 0);
    } else {
        // Section 4: .shstrtab
        writeShdr(4, nameShstr, 3, 0, 0, kShstrOff, static_cast<uint32_t>(shstrtab.size()), 0);
    }

    return elf;
}

} // namespace

std::vector<uint8_t> buildSyntheticMipsElfFixture() {
    return buildSyntheticFixtureCommon(/*ET_EXEC*/ 2U, false);
}

std::vector<uint8_t> buildSyntheticPspPrxFixture() {
    return buildSyntheticFixtureCommon(/*ET_PSP_PRX*/ 0xFFA0U, true);
}

} // namespace pw::analyzer
