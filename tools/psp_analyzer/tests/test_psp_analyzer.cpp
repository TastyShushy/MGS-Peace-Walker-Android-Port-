#include "allegrex_decoder.h"
#include "analyzer.h"
#include "elf_loader.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace pw::analyzer;

void testEncryptedTildePspRejected() {
    std::vector<uint8_t> encrypted = {'~', 'P', 'S', 'P', 0x00, 0x00, 0x00, 0x00,
                                      0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    const ElfImage img = parseElfBuffer(encrypted, "synthetic_encrypted_EBOOT.BIN");
    assert(img.format == InputFileFormat::kEncryptedPspPrx);
    assert(img.exitCode == CliExitCode::kEncryptedPspInput);
    assert(!img.isAnalyzableElf());
    assert(!img.errorMessage.empty());
    std::cout << "[PASS] testEncryptedTildePspRejected\n";
}

void testInvalidAndNonMipsElfRejected() {
    // Truncated garbage
    std::vector<uint8_t> junk = {0xDE, 0xAD, 0xBE, 0xEF};
    const ElfImage bad = parseElfBuffer(junk, "junk.bin");
    assert(bad.exitCode == CliExitCode::kUnsupportedOrInvalidFormat);
    assert(!bad.isAnalyzableElf());

    // Valid ELF32 magic, little-endian, but EM_X86_64 (62) instead of EM_MIPS (8)
    std::vector<uint8_t> x64Elf(64, 0);
    x64Elf[0] = 0x7F; x64Elf[1] = 'E'; x64Elf[2] = 'L'; x64Elf[3] = 'F';
    x64Elf[4] = 1; // ELFCLASS32
    x64Elf[5] = 1; // ELFDATA2LSB
    x64Elf[16] = 2; // ET_EXEC
    x64Elf[18] = 62; // EM_X86_64
    const ElfImage nonMips = parseElfBuffer(x64Elf, "x86_64.elf");
    assert(nonMips.format == InputFileFormat::kElfUnsupported);
    assert(nonMips.exitCode == CliExitCode::kUnsupportedOrInvalidFormat);
    assert(!nonMips.isAnalyzableElf());

    // Missing file on disk
    const ElfImage missing = loadElfFile("does_not_exist_9f8e7d6c.elf");
    assert(missing.exitCode == CliExitCode::kIoOrCliError);
    std::cout << "[PASS] testInvalidAndNonMipsElfRejected\n";
}

void testSyntheticMipsElfAnalysis() {
    const std::vector<uint8_t> elfBytes = buildSyntheticMipsElfFixture();
    const ElfImage img = parseElfBuffer(elfBytes, "synthetic_mips.elf");
    assert(img.isAnalyzableElf());
    assert(img.format == InputFileFormat::kElf32MipsExec);
    assert(img.entryPoint == 0x08804000U);
    assert(img.programHeaders.size() == 1);
    assert(img.sections.size() == 5);
    assert(img.executableRegions.size() == 1);
    assert(img.imports.size() == 3);

    AnalysisProfile profile;
    profile.profileId = "synthetic_test_profile";
    profile.targetGameId = "SYNTH-00001";

    AnalyzeOptions opts;
    opts.strictMode = false;
    opts.redactAddresses = false;
    const AnalysisReport report = analyzeElfImage(img, profile, opts);

    assert(report.recommendedExitCode == CliExitCode::kOk);
    assert(report.totalInstructions == 30);
    assert(report.totalGetPcIdioms == 1);      // jal .+8 must not be treated as a call
    assert(report.totalVfpuInstructions == 2); // vadd.q + vdot.q
    assert(report.unsupportedInstructionCount == 1); // 0xFC000000
    assert(report.unresolvedImports.size() == 1);    // 0xDEADBEEF
    assert(report.dynamicModuleImports.size() == 1); // ModuleMgrForUser::sceKernelLoadModule

    // Must discover _start, fn_0x08804024, and the 3 import stubs (5 total)
    assert(report.functions.size() == 5);
    bool foundVfpuFn = false;
    for (const auto& fn : report.functions) {
        if (fn.startVaddr == 0x08804024U) {
            assert(fn.usesVfpu);
            assert(fn.hasReturn);
            foundVfpuFn = true;
        }
    }
    assert(foundVfpuFn);

    // Indirect control flow: 1 jump-table candidate (jr $t0) + 1 indirect call (jalr $ra, $t1)
    assert(report.indirectControlFlow.size() == 2);
    assert(report.indirectControlFlow[0].isJumpTableCandidate);
    assert(report.indirectControlFlow[1].isIndirectCall);

    // Strict mode should return exit code 4 because fixture has unsupported op + unresolved NID
    AnalyzeOptions strictOpts = opts;
    strictOpts.strictMode = true;
    const AnalysisReport strictReport = analyzeElfImage(img, profile, strictOpts);
    assert(strictReport.recommendedExitCode == CliExitCode::kStrictAnalysisWarnings);

    // Address redaction check
    AnalyzeOptions redactOpts = opts;
    redactOpts.redactAddresses = true;
    const AnalysisReport redacted = analyzeElfImage(img, profile, redactOpts);
    const std::string json = formatReportAsJson(redacted);
    const std::string md = formatReportAsMarkdown(redacted);
    assert(json.find("0xREDACTED") != std::string::npos);
    assert(json.find("0x08804000") == std::string::npos);
    assert(md.find("# PSP Executable Analysis Report") != std::string::npos);

    std::cout << "[PASS] testSyntheticMipsElfAnalysis\n";
}

void testSyntheticPspPrxAndRelocations() {
    const std::vector<uint8_t> prxBytes = buildSyntheticPspPrxFixture();
    const ElfImage img = parseElfBuffer(prxBytes, "synthetic_module.prx");
    assert(img.isAnalyzableElf());
    assert(img.format == InputFileFormat::kElf32PspPrx);
    assert(img.elfType == 0xFFA0U);
    assert(img.relocations.size() == 1);
    assert(img.relocations[0].sectionType == 0x700000A0U);
    assert(img.relocations[0].entryCount == 2);
    std::cout << "[PASS] testSyntheticPspPrxAndRelocations\n";
}

void testDelaySlotHazardDetection() {
    // Verify Allegrex decoder handles branch-in-delay-slot hazard when fed into analyzer.
    std::vector<uint8_t> elfBytes = buildSyntheticMipsElfFixture();
    // Overwrite the nop at +0x0C (delay slot of jal .+8) with `j 0x08804000` (0x0A201000)
    const size_t patchOff = 0x0100 + 0x0C;
    const uint32_t branchInDelaySlot = 0x0A201000U;
    elfBytes[patchOff + 0] = static_cast<uint8_t>(branchInDelaySlot & 0xFFU);
    elfBytes[patchOff + 1] = static_cast<uint8_t>((branchInDelaySlot >> 8U) & 0xFFU);
    elfBytes[patchOff + 2] = static_cast<uint8_t>((branchInDelaySlot >> 16U) & 0xFFU);
    elfBytes[patchOff + 3] = static_cast<uint8_t>((branchInDelaySlot >> 24U) & 0xFFU);

    const ElfImage img = parseElfBuffer(elfBytes, "hazard_fixture.elf");
    assert(img.isAnalyzableElf());
    AnalysisProfile profile;
    AnalyzeOptions opts;
    const AnalysisReport report = analyzeElfImage(img, profile, opts);
    assert(!report.delaySlotHazards.empty());
    std::cout << "[PASS] testDelaySlotHazardDetection\n";
}

void testLoadNidRegistryCsv() {
    std::string err;
    const size_t missingCount = loadNidRegistryCsv("nonexistent_nids_registry.csv", err);
    assert(missingCount == 0);
    assert(!err.empty());

    const std::string tmpPath = "tmp_test_nids.csv";
    {
        std::ofstream ofs(tmpPath);
        assert(ofs.is_open());
        ofs << "# Comment line\n";
        ofs << "library,nid,name\n";
        ofs << "sceUmdUser,0xC6183D47,sceUmdActivate\n";
        ofs << "scePower,0x737486F2,scePowerSetClockFrequency\n";
    }
    err.clear();
    const size_t loaded = loadNidRegistryCsv(tmpPath, err);
    assert(loaded == 2);
    assert(err.empty());
    assert(resolveKnownPspNid("sceUmdUser", 0xC6183D47U) == "sceUmdActivate");
    assert(resolveKnownPspNid("scePower", 0x737486F2U) == "scePowerSetClockFrequency");
    std::remove(tmpPath.c_str());
    std::cout << "[PASS] testLoadNidRegistryCsv\n";
}

} // namespace

int main() {
    testEncryptedTildePspRejected();
    testInvalidAndNonMipsElfRejected();
    testSyntheticMipsElfAnalysis();
    testSyntheticPspPrxAndRelocations();
    testDelaySlotHazardDetection();
    testLoadNidRegistryCsv();
    std::cout << "All pw_psp_analyzer synthetic tests passed.\n";
    return 0;
}
