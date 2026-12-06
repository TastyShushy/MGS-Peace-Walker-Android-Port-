#include "analyzer.h"
#include "elf_loader.h"

#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

void printUsage() {
    std::cout
        << "pw_psp_analyzer — Host-Side PSP Allegrex ELF/PRX Static Analysis CLI (Phase 6A)\n"
        << "Usage:\n"
        << "  pw_psp_analyzer analyze <input_elf_or_prx> [options]\n"
        << "    --profile <path>        Load game analysis profile JSON (e.g., ulus10509_profile.json)\n"
        << "    --nids <path>           Load PSP NID CSV registry (e.g., configs/nids.csv)\n"
        << "    --out-json <path>       Write machine-readable JSON analysis report\n"
        << "    --out-md <path>         Write human-readable Markdown analysis report\n"
        << "    --disasm-limit <N>      Max disassembly sample lines (default: 128)\n"
        << "    --redact-addresses      Redact virtual addresses in output reports\n"
        << "    --strict                Return exit code 4 if unsupported ops, unresolved NIDs, or hazards exist\n"
        << "  pw_psp_analyzer generate-synthetic-fixture <out_elf_path> [--prx]\n"
        << "    Generate a clean-room synthetic MIPS/Allegrex ELF (or PRX) for CI & regression tests.\n"
        << "  pw_psp_analyzer --help | --version\n"
        << "\nExit codes:\n"
        << "  0 = Success\n"
        << "  1 = CLI argument or file I/O error\n"
        << "  2 = Encrypted ~PSP input rejected (legitimately decrypted ELF/PRX required)\n"
        << "  3 = Invalid or unsupported binary format\n"
        << "  4 = Strict-mode analysis warnings\n";
}

bool writeTextFile(const std::string& path, const std::string& content) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    return ofs.good();
}

} // namespace

int main(int argc, char** argv) {
    using namespace pw::analyzer;

    if (argc < 2) {
        printUsage();
        return static_cast<int>(CliExitCode::kIoOrCliError);
    }

    const std::string cmd = argv[1];
    if (cmd == "--help" || cmd == "-h") {
        printUsage();
        return static_cast<int>(CliExitCode::kOk);
    }
    if (cmd == "--version") {
        std::cout << "pw_psp_analyzer 0.6.0-phase6a (host-only, non-Android)\n";
        return static_cast<int>(CliExitCode::kOk);
    }

    if (cmd == "generate-synthetic-fixture") {
        if (argc < 3) {
            std::cerr << "Error: missing output path for generate-synthetic-fixture.\n";
            return static_cast<int>(CliExitCode::kIoOrCliError);
        }
        const std::string outPath = argv[2];
        bool asPrx = false;
        for (int i = 3; i < argc; ++i) {
            if (std::string(argv[i]) == "--prx") {
                asPrx = true;
            }
        }
        const std::vector<uint8_t> bytes = asPrx
            ? buildSyntheticPspPrxFixture()
            : buildSyntheticMipsElfFixture();
        std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            std::cerr << "Error: failed to open output file: " << outPath << "\n";
            return static_cast<int>(CliExitCode::kIoOrCliError);
        }
        ofs.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
        if (!ofs.good()) {
            std::cerr << "Error: failed while writing synthetic fixture: " << outPath << "\n";
            return static_cast<int>(CliExitCode::kIoOrCliError);
        }
        std::cout << "Wrote synthetic " << (asPrx ? "PSP PRX" : "MIPS ELF32")
                  << " fixture (" << bytes.size() << " bytes) to " << outPath << "\n";
        return static_cast<int>(CliExitCode::kOk);
    }

    if (cmd != "analyze") {
        std::cerr << "Error: unknown command '" << cmd << "'. Run with --help.\n";
        return static_cast<int>(CliExitCode::kIoOrCliError);
    }

    if (argc < 3) {
        std::cerr << "Error: missing input binary path for analyze.\n";
        return static_cast<int>(CliExitCode::kIoOrCliError);
    }

    const std::string inputPath = argv[2];
    std::string profilePath;
    std::string nidsCsvPath;
    std::string outJsonPath;
    std::string outMdPath;
    AnalyzeOptions options;

    for (int i = 3; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--profile" && i + 1 < argc) {
            profilePath = argv[++i];
        } else if (arg == "--nids" && i + 1 < argc) {
            nidsCsvPath = argv[++i];
        } else if (arg == "--out-json" && i + 1 < argc) {
            outJsonPath = argv[++i];
        } else if (arg == "--out-md" && i + 1 < argc) {
            outMdPath = argv[++i];
        } else if (arg == "--disasm-limit" && i + 1 < argc) {
            try {
                options.disassemblySampleLimit = static_cast<size_t>(std::stoul(argv[++i]));
            } catch (...) {
                std::cerr << "Error: invalid integer for --disasm-limit\n";
                return static_cast<int>(CliExitCode::kIoOrCliError);
            }
        } else if (arg == "--redact-addresses") {
            options.redactAddresses = true;
        } else if (arg == "--strict") {
            options.strictMode = true;
        } else {
            std::cerr << "Error: unrecognized option '" << arg << "'\n";
            return static_cast<int>(CliExitCode::kIoOrCliError);
        }
    }

    if (!nidsCsvPath.empty()) {
        std::string nidErr;
        loadNidRegistryCsv(nidsCsvPath, nidErr);
        if (!nidErr.empty()) {
            std::cerr << "Error: " << nidErr << "\n";
            return static_cast<int>(CliExitCode::kIoOrCliError);
        }
    }

    AnalysisProfile profile;
    if (!profilePath.empty()) {
        std::string profileErr;
        profile = loadAnalysisProfile(profilePath, profileErr);
        if (!profileErr.empty()) {
            std::cerr << "Error: " << profileErr << "\n";
            return static_cast<int>(CliExitCode::kIoOrCliError);
        }
    }

    const ElfImage image = loadElfFile(inputPath);
    const AnalysisReport report = analyzeElfImage(image, profile, options);

    const std::string jsonOut = formatReportAsJson(report);
    const std::string mdOut = formatReportAsMarkdown(report);

    if (!outJsonPath.empty()) {
        if (!writeTextFile(outJsonPath, jsonOut)) {
            std::cerr << "Error: failed to write JSON report to " << outJsonPath << "\n";
            return static_cast<int>(CliExitCode::kIoOrCliError);
        }
    }
    if (!outMdPath.empty()) {
        if (!writeTextFile(outMdPath, mdOut)) {
            std::cerr << "Error: failed to write Markdown report to " << outMdPath << "\n";
            return static_cast<int>(CliExitCode::kIoOrCliError);
        }
    }

    if (outJsonPath.empty() && outMdPath.empty()) {
        std::cout << mdOut;
    } else {
        std::cout << "Analyzed '" << inputPath << "' [" << inputFormatToString(image.format)
                  << "] -> functions=" << report.functions.size()
                  << ", insns=" << report.totalInstructions
                  << ", vfpu=" << report.totalVfpuInstructions
                  << ", unsupported=" << report.unsupportedInstructionCount
                  << ", unresolved_imports=" << report.unresolvedImports.size()
                  << ", exit_code=" << static_cast<int>(report.recommendedExitCode) << "\n";
    }

    if (!image.errorMessage.empty()) {
        std::cerr << "Analyzer status: " << image.errorMessage << "\n";
    }

    return static_cast<int>(report.recommendedExitCode);
}
