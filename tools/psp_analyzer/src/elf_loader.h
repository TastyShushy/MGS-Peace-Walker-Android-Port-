#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pw::analyzer {

enum class CliExitCode : int {
    kOk = 0,
    kIoOrCliError = 1,
    kEncryptedPspInput = 2,
    kUnsupportedOrInvalidFormat = 3,
    kStrictAnalysisWarnings = 4
};

enum class InputFileFormat {
    kUnknown,
    kEncryptedPspPrx, // ~PSP (0x7E 0x50 0x53 0x50) - NOT an executable ELF
    kPbpContainer,    // \x00PBP
    kElf32MipsExec,   // ET_EXEC (2), EM_MIPS (8)
    kElf32PspPrx,     // ET_PSP_PRX (0xFFA0), EM_MIPS (8)
    kElfUnsupported   // Non-MIPS or 64-bit or big-endian ELF
};

struct ElfProgramHeader {
    uint32_t type = 0;
    uint32_t offset = 0;
    uint32_t vaddr = 0;
    uint32_t paddr = 0;
    uint32_t filesz = 0;
    uint32_t memsz = 0;
    uint32_t flags = 0;
    uint32_t align = 0;
};

struct ElfSectionHeader {
    std::string name;
    uint32_t type = 0;
    uint32_t flags = 0;
    uint32_t addr = 0;
    uint32_t offset = 0;
    uint32_t size = 0;
    uint32_t link = 0;
    uint32_t info = 0;
    uint32_t addralign = 0;
    uint32_t entsize = 0;
};

struct ExecutableRegion {
    std::string name;
    uint32_t vaddr = 0;
    uint32_t fileOffset = 0;
    uint32_t size = 0;
    std::vector<uint8_t> bytes;
};

struct PspImportRecord {
    std::string libraryName;
    uint32_t nid = 0;
    uint32_t stubVaddr = 0;
    std::string resolvedName;
    bool resolved = false;
    bool isDynamicModuleLoader = false;
};

struct RelocationSummary {
    std::string sectionName;
    uint32_t sectionType = 0;
    uint32_t entryCount = 0;
};

struct ElfImage {
    InputFileFormat format = InputFileFormat::kUnknown;
    std::string inputPath;
    size_t fileSizeBytes = 0;

    uint16_t elfType = 0;
    uint16_t elfMachine = 0;
    uint32_t entryPoint = 0;
    uint32_t elfFlags = 0;

    std::vector<ElfProgramHeader> programHeaders;
    std::vector<ElfSectionHeader> sections;
    std::vector<ExecutableRegion> executableRegions;
    std::vector<PspImportRecord> imports;
    std::vector<RelocationSummary> relocations;

    std::vector<std::string> limitations;
    std::string errorMessage;
    CliExitCode exitCode = CliExitCode::kOk;

    bool isAnalyzableElf() const {
        return exitCode == CliExitCode::kOk &&
               (format == InputFileFormat::kElf32MipsExec || format == InputFileFormat::kElf32PspPrx);
    }
};

const char* inputFormatToString(InputFileFormat fmt);
const char* elfMachineToString(uint16_t machine);
size_t loadNidRegistryCsv(const std::string& csvPath, std::string& errorOut);
std::string resolveKnownPspNid(const std::string& libraryName, uint32_t nid);

ElfImage parseElfBuffer(const std::vector<uint8_t>& data, const std::string& label);
ElfImage loadElfFile(const std::string& path);

} // namespace pw::analyzer
