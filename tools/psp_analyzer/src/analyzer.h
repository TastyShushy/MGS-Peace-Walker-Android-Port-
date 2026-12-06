#pragma once

#include "allegrex_decoder.h"
#include "elf_loader.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace pw::analyzer {

struct ManualHint {
    uint32_t address = 0;
    std::string name;
    std::string category; // "function", "jump_table", "data_island", "trampoline"
    std::string reason;
};

struct AnalysisProfile {
    std::string profileId = "default";
    std::string targetGameId = "GENERIC";
    std::string targetRegion = "ANY";
    std::string schemaVersion = "1.0";

    bool discoverFromEntryPoint = true;
    bool discoverFromDirectCalls = true;
    bool discoverFromStackPrologues = true;
    bool discoverFromImportStubs = true;
    bool ignoreGetPcJalIdiom = true; // Ignore jal .+8 used for PIC/address calculation
    bool detectJumpTableIdioms = true;
    bool flagDelaySlotHazards = true;
    bool trackVfpuInstructions = true;

    std::vector<std::string> dynamicModuleLibraries = {
        "ModuleMgrForUser",
        "sceUtility"
    };
    std::vector<ManualHint> manualHints;
    std::vector<std::string> notes;
};

struct AnalyzeOptions {
    size_t disassemblySampleLimit = 128;
    bool redactAddresses = false;
    bool strictMode = false;
};

struct DiscoveredFunction {
    uint32_t startVaddr = 0;
    uint32_t endVaddr = 0;
    std::string name;
    std::string discoverySource; // "entry_point", "direct_call", "import_stub", "stack_prologue", "manual_hint"
    uint32_t instructionCount = 0;
    bool hasReturn = false;
    bool usesVfpu = false;
};

struct DelaySlotHazard {
    uint32_t branchPc = 0;
    uint32_t delaySlotPc = 0;
    std::string reason;
};

struct IndirectControlFlowRecord {
    uint32_t pc = 0;
    std::string mnemonic;
    uint8_t jumpReg = 0;
    bool isJumpTableCandidate = false;
    bool isIndirectCall = false;
    std::string detail;
};

struct UnsupportedInstructionRecord {
    uint32_t pc = 0;
    uint32_t rawWord = 0;
    std::string mnemonic;
};

struct DisassemblyLine {
    uint32_t pc = 0;
    uint32_t rawWord = 0;
    std::string text;
    bool inDelaySlot = false;
};

struct AnalysisReport {
    std::string profileId;
    std::string targetGameId;
    bool addressesRedacted = false;

    ElfImage image;

    uint64_t totalInstructions = 0;
    uint64_t supportedInstructions = 0;
    uint64_t partialInstructions = 0;
    uint64_t unsupportedInstructionCount = 0;

    std::map<std::string, uint64_t> categoryCounts;
    std::map<std::string, uint64_t> vfpuMnemonicCounts;
    uint64_t totalVfpuInstructions = 0;
    uint64_t totalBranchInstructions = 0;
    uint64_t totalDelaySlotInstructions = 0;
    uint64_t totalGetPcIdioms = 0;

    std::vector<DiscoveredFunction> functions;
    std::vector<DelaySlotHazard> delaySlotHazards;
    std::vector<IndirectControlFlowRecord> indirectControlFlow;
    std::vector<UnsupportedInstructionRecord> unsupportedInstructions;
    std::vector<PspImportRecord> unresolvedImports;
    std::vector<PspImportRecord> dynamicModuleImports;
    std::vector<DisassemblyLine> disassemblySample;

    std::vector<std::string> warnings;
    CliExitCode recommendedExitCode = CliExitCode::kOk;
};

AnalysisProfile loadAnalysisProfile(const std::string& jsonPath, std::string& errorOut);
AnalysisReport analyzeElfImage(const ElfImage& image,
                               const AnalysisProfile& profile,
                               const AnalyzeOptions& options);

std::string formatReportAsJson(const AnalysisReport& report);
std::string formatReportAsMarkdown(const AnalysisReport& report);

// Synthetic test fixture builders (100% original synthetic machine code, zero proprietary data).
std::vector<uint8_t> buildSyntheticMipsElfFixture();
std::vector<uint8_t> buildSyntheticPspPrxFixture();

} // namespace pw::analyzer
