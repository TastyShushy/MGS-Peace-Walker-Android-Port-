#include "elf_loader.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace pw::analyzer {

namespace {

constexpr uint16_t kEtExec = 2;
constexpr uint16_t kEtPspPrx = 0xFFA0;
constexpr uint16_t kEmMips = 8;

constexpr uint32_t kShtStrTab = 3;
constexpr uint32_t kShtRel = 9;
constexpr uint32_t kShtPrxReloc = 0x700000A0u;
constexpr uint32_t kShtPrxReloc2 = 0x700000A1u;
constexpr uint32_t kShfExecInstr = 0x4u;
constexpr uint32_t kPtLoad = 1;
constexpr uint32_t kPfX = 0x1u;

bool readU16LE(const std::vector<uint8_t>& buf, size_t off, uint16_t& out) {
    if (off + 2 > buf.size()) return false;
    out = static_cast<uint16_t>(buf[off]) |
          (static_cast<uint16_t>(buf[off + 1]) << 8);
    return true;
}

bool readU32LE(const std::vector<uint8_t>& buf, size_t off, uint32_t& out) {
    if (off + 4 > buf.size()) return false;
    out = static_cast<uint32_t>(buf[off]) |
          (static_cast<uint32_t>(buf[off + 1]) << 8) |
          (static_cast<uint32_t>(buf[off + 2]) << 16) |
          (static_cast<uint32_t>(buf[off + 3]) << 24);
    return true;
}

std::string readCStringBounded(const std::vector<uint8_t>& buf, size_t off, size_t maxLen = 128) {
    if (off >= buf.size()) return {};
    std::string s;
    const size_t limit = std::min(buf.size(), off + maxLen);
    for (size_t i = off; i < limit && buf[i] != 0; ++i) {
        if (buf[i] >= 0x20 && buf[i] <= 0x7E) {
            s.push_back(static_cast<char>(buf[i]));
        }
    }
    return s;
}

bool vaddrToFileOffset(const ElfImage& img, uint32_t vaddr, size_t& outFileOff) {
    for (const auto& sec : img.sections) {
        if (sec.size == 0 || sec.addr == 0) continue;
        if (vaddr >= sec.addr && vaddr < sec.addr + sec.size) {
            outFileOff = static_cast<size_t>(sec.offset) + (vaddr - sec.addr);
            return true;
        }
    }
    for (const auto& ph : img.programHeaders) {
        if (ph.filesz == 0) continue;
        if (vaddr >= ph.vaddr && vaddr < ph.vaddr + ph.filesz) {
            outFileOff = static_cast<size_t>(ph.offset) + (vaddr - ph.vaddr);
            return true;
        }
    }
    return false;
}

} // namespace

const char* inputFormatToString(InputFileFormat fmt) {
    switch (fmt) {
        case InputFileFormat::kEncryptedPspPrx: return "Encrypted PSP PRX (~PSP)";
        case InputFileFormat::kPbpContainer: return "PSP PBP Container (\\x00PBP)";
        case InputFileFormat::kElf32MipsExec: return "ELF32 Little-Endian MIPS Executable (ET_EXEC)";
        case InputFileFormat::kElf32PspPrx: return "ELF32 Little-Endian PSP PRX Module (ET_PSP_PRX 0xFFA0)";
        case InputFileFormat::kElfUnsupported: return "Unsupported ELF Architecture/Class";
        case InputFileFormat::kUnknown:
        default: return "Unknown / Invalid Binary";
    }
}

const char* elfMachineToString(uint16_t machine) {
    switch (machine) {
        case 8: return "EM_MIPS (8)";
        case 40: return "EM_ARM (40)";
        case 62: return "EM_X86_64 (62)";
        case 183: return "EM_AARCH64 (183)";
        default: return "Other/Unknown";
    }
}

namespace {

std::unordered_map<std::string, std::string>& externalNidMap() {
    static std::unordered_map<std::string, std::string> map;
    return map;
}

std::string makeNidKey(const std::string& libraryName, uint32_t nid) {
    std::ostringstream oss;
    oss << libraryName << ":" << std::hex << nid;
    return oss.str();
}

std::string trimAscii(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

} // namespace

size_t loadNidRegistryCsv(const std::string& csvPath, std::string& errorOut) {
    std::ifstream ifs(csvPath);
    if (!ifs.is_open()) {
        errorOut = "Unable to open NID CSV file: " + csvPath;
        return 0;
    }
    size_t loaded = 0;
    std::string line;
    auto& table = externalNidMap();
    while (std::getline(ifs, line)) {
        line = trimAscii(line);
        if (line.empty() || line[0] == '#') continue;
        const size_t c1 = line.find(',');
        if (c1 == std::string::npos) continue;
        const size_t c2 = line.find(',', c1 + 1);
        if (c2 == std::string::npos) continue;
        const std::string lib = trimAscii(line.substr(0, c1));
        const std::string nidStr = trimAscii(line.substr(c1 + 1, c2 - c1 - 1));
        const std::string name = trimAscii(line.substr(c2 + 1));
        if (lib.empty() || nidStr.empty() || name.empty() || lib == "library") continue;
        try {
            const uint32_t nid = static_cast<uint32_t>(std::stoul(nidStr, nullptr, 0));
            table[makeNidKey(lib, nid)] = name;
            ++loaded;
        } catch (...) {
            continue;
        }
    }
    return loaded;
}

std::string resolveKnownPspNid(const std::string& libraryName, uint32_t nid) {
    const auto& ext = externalNidMap();
    const auto it = ext.find(makeNidKey(libraryName, nid));
    if (it != ext.end()) {
        return it->second;
    }
    // Built-in fallback table (publicly documented PSP SDK NIDs)
    if (libraryName == "ThreadManForUser") {
        switch (nid) {
            case 0x446D8DE6u: return "sceKernelCreateThread";
            case 0xF475845Du: return "sceKernelStartThread";
            case 0x9ACE131Eu: return "sceKernelSleepThread";
            case 0x82826F70u: return "sceKernelSleepThreadCB";
            case 0xAA73C935u: return "sceKernelExitThread";
            case 0x278C0DF5u: return "sceKernelWaitThreadEnd";
            case 0xCEADEB47u: return "sceKernelDelayThread";
            case 0xD6DA4BA1u: return "sceKernelCreateSema";
            case 0x4E3A1105u: return "sceKernelWaitSema";
            case 0x3F53E640u: return "sceKernelSignalSema";
            case 0x55C20A00u: return "sceKernelCreateEventFlag";
            case 0x82BC5777u: return "sceKernelGetSystemTimeWide";
            default: break;
        }
    } else if (libraryName == "SysMemUserForUser") {
        switch (nid) {
            case 0x237DBD4Fu: return "sceKernelAllocPartitionMemory";
            case 0xB6D61D02u: return "sceKernelFreePartitionMemory";
            case 0x9D9A5BA1u: return "sceKernelGetBlockHeadAddr";
            case 0xA291F107u: return "sceKernelMaxFreeMemSize";
            default: break;
        }
    } else if (libraryName == "IoFileMgrForUser") {
        switch (nid) {
            case 0x109F50BCu: return "sceIoOpen";
            case 0x6A638D83u: return "sceIoRead";
            case 0x42EC03ACu: return "sceIoWrite";
            case 0x27EB27B8u: return "sceIoLseek";
            case 0x810C4BC3u: return "sceIoClose";
            default: break;
        }
    } else if (libraryName == "sceGe_user") {
        switch (nid) {
            case 0xAB49E76Au: return "sceGeListEnQueue";
            case 0xE0D68148u: return "sceGeListUpdateStallAddr";
            case 0x03444EB4u: return "sceGeListSync";
            case 0xB287BD61u: return "sceGeDrawSync";
            default: break;
        }
    } else if (libraryName == "sceDisplay") {
        switch (nid) {
            case 0x289D82FEu: return "sceDisplaySetFrameBuf";
            case 0x984C27E7u: return "sceDisplayWaitVblankStart";
            case 0x46F186C3u: return "sceDisplayWaitVblankStartCB";
            case 0x9C6EAAD7u: return "sceDisplayGetVcount";
            default: break;
        }
    } else if (libraryName == "ModuleMgrForUser") {
        switch (nid) {
            case 0x977DE386u: return "sceKernelLoadModule";
            case 0x50F0C1ECu: return "sceKernelStartModule";
            case 0xD1FF982Au: return "sceKernelStopModule";
            case 0x2E0911AAu: return "sceKernelUnloadModule";
            default: break;
        }
    } else if (libraryName == "sceAtrac3plus") {
        switch (nid) {
            case 0x7A20E7AFu: return "sceAtracSetDataAndGetID";
            case 0x6A8C3CD5u: return "sceAtracDecodeData";
            default: break;
        }
    } else if (libraryName == "sceCtrl") {
        switch (nid) {
            case 0x1F803938u: return "sceCtrlReadBufferPositive";
            case 0x3A622550u: return "sceCtrlPeekBufferPositive";
            default: break;
        }
    } else if (libraryName == "LoadExecForUser") {
        switch (nid) {
            case 0x05572A5Fu: return "sceKernelExitGame";
            case 0x4AC57943u: return "sceKernelRegisterExitCallback";
            default: break;
        }
    }
    return {};
}

ElfImage parseElfBuffer(const std::vector<uint8_t>& data, const std::string& label) {
    ElfImage img{};
    img.inputPath = label;
    img.fileSizeBytes = data.size();

    if (data.size() < 4) {
        img.format = InputFileFormat::kUnknown;
        img.exitCode = CliExitCode::kUnsupportedOrInvalidFormat;
        img.errorMessage = "Input file is smaller than 4 bytes.";
        return img;
    }

    // Reject encrypted Sony ~PSP binaries explicitly (never pretend they are executable ELFs)
    if (data[0] == 0x7E && data[1] == 0x50 && data[2] == 0x53 && data[3] == 0x50) {
        img.format = InputFileFormat::kEncryptedPspPrx;
        img.exitCode = CliExitCode::kEncryptedPspInput;
        img.errorMessage =
            "Input is a Sony KIRK-encrypted PSP binary (~PSP), not a decrypted ELF. "
            "PW Native contains no proprietary decryption keys; supply a legitimately prepared decrypted ELF.";
        img.limitations.push_back("Encrypted ~PSP headers cannot be disassembled or statically recompiled directly.");
        return img;
    }

    if (data[0] == 0x00 && data[1] == 0x50 && data[2] == 0x42 && data[3] == 0x50) {
        img.format = InputFileFormat::kPbpContainer;
        img.exitCode = CliExitCode::kUnsupportedOrInvalidFormat;
        img.errorMessage = "Input is a PSP PBP container (\\x00PBP). Extract the decrypted ELF payload before analysis.";
        return img;
    }

    if (data[0] != 0x7F || data[1] != 'E' || data[2] != 'L' || data[3] != 'F') {
        img.format = InputFileFormat::kUnknown;
        img.exitCode = CliExitCode::kUnsupportedOrInvalidFormat;
        img.errorMessage = "Unrecognized file header (expected \\x7FELF).";
        return img;
    }

    if (data.size() < 52) {
        img.format = InputFileFormat::kElfUnsupported;
        img.exitCode = CliExitCode::kUnsupportedOrInvalidFormat;
        img.errorMessage = "Truncated ELF32 header (< 52 bytes).";
        return img;
    }

    const uint8_t eiClass = data[4];
    const uint8_t eiData = data[5];
    if (eiClass != 1 || eiData != 1) {
        img.format = InputFileFormat::kElfUnsupported;
        img.exitCode = CliExitCode::kUnsupportedOrInvalidFormat;
        img.errorMessage = "Unsupported ELF class/endianness (requires 32-bit little-endian Allegrex MIPS).";
        return img;
    }

    uint32_t ePhoff = 0, eShoff = 0;
    uint16_t ePhentsize = 0, ePhnum = 0, eShentsize = 0, eShnum = 0, eShstrndx = 0;

    readU16LE(data, 16, img.elfType);
    readU16LE(data, 18, img.elfMachine);
    readU32LE(data, 24, img.entryPoint);
    readU32LE(data, 28, ePhoff);
    readU32LE(data, 32, eShoff);
    readU32LE(data, 36, img.elfFlags);
    readU16LE(data, 42, ePhentsize);
    readU16LE(data, 44, ePhnum);
    readU16LE(data, 46, eShentsize);
    readU16LE(data, 48, eShnum);
    readU16LE(data, 50, eShstrndx);

    if (img.elfMachine != kEmMips) {
        img.format = InputFileFormat::kElfUnsupported;
        img.exitCode = CliExitCode::kUnsupportedOrInvalidFormat;
        img.errorMessage = std::string("Unsupported ELF machine ") + elfMachineToString(img.elfMachine) +
                           " (expected EM_MIPS / Allegrex).";
        return img;
    }

    if (img.elfType == kEtExec) {
        img.format = InputFileFormat::kElf32MipsExec;
    } else if (img.elfType == kEtPspPrx) {
        img.format = InputFileFormat::kElf32PspPrx;
        img.limitations.push_back(
            "Relocatable PSP PRX (ET_PSP_PRX 0xFFA0): runtime load base relocation must be applied before execution."
        );
    } else {
        img.format = InputFileFormat::kElfUnsupported;
        img.exitCode = CliExitCode::kUnsupportedOrInvalidFormat;
        img.errorMessage = "Unsupported ELF type " + std::to_string(img.elfType) +
                           " (expected ET_EXEC=2 or ET_PSP_PRX=0xFFA0).";
        return img;
    }

    // Parse Program Headers with strict bounds validation
    if (ePhnum > 0) {
        if (ePhentsize < 32 || static_cast<size_t>(ePhoff) + static_cast<size_t>(ePhnum) * ePhentsize > data.size()) {
            img.exitCode = CliExitCode::kUnsupportedOrInvalidFormat;
            img.errorMessage = "Program header table exceeds file bounds.";
            return img;
        }
        img.programHeaders.reserve(ePhnum);
        for (uint16_t i = 0; i < ePhnum; ++i) {
            const size_t base = static_cast<size_t>(ePhoff) + static_cast<size_t>(i) * ePhentsize;
            ElfProgramHeader ph{};
            readU32LE(data, base + 0, ph.type);
            readU32LE(data, base + 4, ph.offset);
            readU32LE(data, base + 8, ph.vaddr);
            readU32LE(data, base + 12, ph.paddr);
            readU32LE(data, base + 16, ph.filesz);
            readU32LE(data, base + 20, ph.memsz);
            readU32LE(data, base + 24, ph.flags);
            readU32LE(data, base + 28, ph.align);
            if (static_cast<size_t>(ph.offset) + ph.filesz > data.size()) {
                img.exitCode = CliExitCode::kUnsupportedOrInvalidFormat;
                img.errorMessage = "Program header segment " + std::to_string(i) + " exceeds file bounds.";
                return img;
            }
            img.programHeaders.push_back(ph);
        }
    }

    // Parse Section Headers with strict bounds validation
    std::vector<uint32_t> nameOffsets;
    if (eShnum > 0) {
        if (eShentsize < 40 || static_cast<size_t>(eShoff) + static_cast<size_t>(eShnum) * eShentsize > data.size()) {
            img.exitCode = CliExitCode::kUnsupportedOrInvalidFormat;
            img.errorMessage = "Section header table exceeds file bounds.";
            return img;
        }
        img.sections.reserve(eShnum);
        nameOffsets.reserve(eShnum);
        for (uint16_t i = 0; i < eShnum; ++i) {
            const size_t base = static_cast<size_t>(eShoff) + static_cast<size_t>(i) * eShentsize;
            uint32_t shName = 0;
            ElfSectionHeader sh{};
            readU32LE(data, base + 0, shName);
            readU32LE(data, base + 4, sh.type);
            readU32LE(data, base + 8, sh.flags);
            readU32LE(data, base + 12, sh.addr);
            readU32LE(data, base + 16, sh.offset);
            readU32LE(data, base + 20, sh.size);
            readU32LE(data, base + 24, sh.link);
            readU32LE(data, base + 28, sh.info);
            readU32LE(data, base + 32, sh.addralign);
            readU32LE(data, base + 36, sh.entsize);
            if (sh.type != 8 /* SHT_NOBITS */ && static_cast<size_t>(sh.offset) + sh.size > data.size()) {
                img.exitCode = CliExitCode::kUnsupportedOrInvalidFormat;
                img.errorMessage = "Section " + std::to_string(i) + " exceeds file bounds.";
                return img;
            }
            nameOffsets.push_back(shName);
            img.sections.push_back(sh);
        }

        // Resolve section names from shstrtab
        if (eShstrndx < img.sections.size() && img.sections[eShstrndx].type == kShtStrTab) {
            const auto& strSec = img.sections[eShstrndx];
            for (size_t i = 0; i < img.sections.size(); ++i) {
                if (nameOffsets[i] < strSec.size) {
                    img.sections[i].name = readCStringBounded(data, strSec.offset + nameOffsets[i]);
                }
            }
        }
    } else {
        img.limitations.push_back("No ELF section header table present; falling back to executable PT_LOAD segments.");
    }

    // Collect executable code regions from SHF_EXECINSTR sections (or PF_X PT_LOAD fallback)
    for (const auto& sec : img.sections) {
        if ((sec.flags & kShfExecInstr) != 0 && sec.size > 0 && sec.type != 8) {
            ExecutableRegion region{};
            region.name = sec.name.empty() ? ".text" : sec.name;
            region.vaddr = sec.addr;
            region.fileOffset = sec.offset;
            region.size = sec.size;
            region.bytes.assign(data.begin() + sec.offset, data.begin() + sec.offset + sec.size);
            img.executableRegions.push_back(std::move(region));
        }

        if (sec.type == kShtRel || sec.type == kShtPrxReloc || sec.type == kShtPrxReloc2) {
            RelocationSummary rel{};
            rel.sectionName = sec.name.empty() ? ".rel" : sec.name;
            rel.sectionType = sec.type;
            const uint32_t stride = sec.entsize > 0 ? sec.entsize : 8;
            rel.entryCount = sec.size / stride;
            img.relocations.push_back(rel);
        }
    }

    if (img.executableRegions.empty()) {
        for (size_t i = 0; i < img.programHeaders.size(); ++i) {
            const auto& ph = img.programHeaders[i];
            if (ph.type == kPtLoad && (ph.flags & kPfX) != 0 && ph.filesz > 0) {
                ExecutableRegion region{};
                region.name = "PT_LOAD[" + std::to_string(i) + "]";
                region.vaddr = ph.vaddr;
                region.fileOffset = ph.offset;
                region.size = ph.filesz;
                region.bytes.assign(data.begin() + ph.offset, data.begin() + ph.offset + ph.filesz);
                img.executableRegions.push_back(std::move(region));
            }
        }
    }

    if (img.executableRegions.empty()) {
        img.exitCode = CliExitCode::kUnsupportedOrInvalidFormat;
        img.errorMessage = "ELF contains no executable code sections or PT_LOAD PF_X segments.";
        return img;
    }

    // Validate entry point resides inside an executable region
    bool entryInExec = false;
    for (const auto& reg : img.executableRegions) {
        if (img.entryPoint >= reg.vaddr && img.entryPoint < reg.vaddr + reg.size) {
            entryInExec = true;
            break;
        }
    }
    if (!entryInExec) {
        img.limitations.push_back(
            "ELF entry point does not fall within a mapped executable section (common in relocatable PRX modules with entry offset 0)."
        );
    }

    // Parse PSP .lib.stub import table (20-byte SceLibStubEntry records)
    for (const auto& sec : img.sections) {
        if (sec.name == ".lib.stub" && sec.size >= 20) {
            size_t pos = sec.offset;
            const size_t end = sec.offset + sec.size;
            while (pos + 20 <= end) {
                uint32_t namePtr = 0, nidTablePtr = 0, stubTablePtr = 0;
                uint16_t stubCount = 0;
                readU32LE(data, pos + 0, namePtr);
                readU16LE(data, pos + 10, stubCount);
                readU32LE(data, pos + 12, nidTablePtr);
                readU32LE(data, pos + 16, stubTablePtr);

                size_t nameOff = 0, nidOff = 0;
                std::string libName = "<unresolved_lib>";
                if (namePtr != 0 && vaddrToFileOffset(img, namePtr, nameOff)) {
                    libName = readCStringBounded(data, nameOff, 64);
                }

                if (stubCount > 0 && stubCount <= 2048 && nidTablePtr != 0 &&
                    vaddrToFileOffset(img, nidTablePtr, nidOff)) {
                    for (uint16_t k = 0; k < stubCount; ++k) {
                        uint32_t nid = 0;
                        if (!readU32LE(data, nidOff + static_cast<size_t>(k) * 4, nid)) break;
                        PspImportRecord imp{};
                        imp.libraryName = libName;
                        imp.nid = nid;
                        imp.stubVaddr = stubTablePtr + static_cast<uint32_t>(k) * 8u;
                        imp.resolvedName = resolveKnownPspNid(libName, nid);
                        imp.resolved = !imp.resolvedName.empty();
                        imp.isDynamicModuleLoader =
                            (libName == "ModuleMgrForUser") ||
                            (imp.resolvedName == "sceKernelLoadModule") ||
                            (imp.resolvedName == "sceKernelStartModule");
                        img.imports.push_back(std::move(imp));
                    }
                }
                pos += 20;
            }
        }
    }

    img.exitCode = CliExitCode::kOk;
    return img;
}

ElfImage loadElfFile(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        ElfImage err{};
        err.inputPath = path;
        err.exitCode = CliExitCode::kIoOrCliError;
        err.errorMessage = "Unable to open input file: " + path;
        return err;
    }
    const std::streamsize sz = ifs.tellg();
    if (sz < 0) {
        ElfImage err{};
        err.inputPath = path;
        err.exitCode = CliExitCode::kIoOrCliError;
        err.errorMessage = "Failed to query file size: " + path;
        return err;
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (sz > 0 && !ifs.read(reinterpret_cast<char*>(buf.data()), sz)) {
        ElfImage err{};
        err.inputPath = path;
        err.exitCode = CliExitCode::kIoOrCliError;
        err.errorMessage = "Failed to read input file bytes: " + path;
        return err;
    }
    return parseElfBuffer(buf, path);
}

} // namespace pw::analyzer
