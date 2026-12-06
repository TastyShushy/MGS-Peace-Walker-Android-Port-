// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

#include "psp_runtime/save_data/aes128.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace pw::savedata {

struct SaveFiles {
    std::string game_name;    // e.g. "ULUS10509"
    std::string save_name;    // appended to the game name; may be empty
    std::string file_name;    // data file name
    std::optional<Block> key; // game key; encrypted when present, plain when empty
};

struct SaveContents {
    std::vector<std::uint8_t> data; // plaintext
    std::string title;
    std::string savedata_title;
    std::string detail;
    std::uint32_t parental_level{};
    std::vector<std::uint8_t> icon0; // ICON0.PNG
    std::vector<std::uint8_t> icon1; // ICON1.PMF
    std::vector<std::uint8_t> pic1;  // PIC1.PNG
    std::vector<std::uint8_t> snd0;  // SND0.AT3
};

enum class LoadStatus { Ok, NoData, Broken };

struct LoadResult {
    LoadStatus status{LoadStatus::NoData};
    SaveContents contents;
    std::string reason;
};

[[nodiscard]] std::filesystem::path savedata_root(const std::filesystem::path &memory_stick);
[[nodiscard]] std::filesystem::path save_folder(const std::filesystem::path &memory_stick, const SaveFiles &files);

[[nodiscard]] bool save_exists(const std::filesystem::path &memory_stick, const SaveFiles &files);
[[nodiscard]] LoadResult load_save(const std::filesystem::path &memory_stick, const SaveFiles &files);
bool write_save(const std::filesystem::path &memory_stick, const SaveFiles &files, const SaveContents &contents,
    std::string &error);
bool delete_save(const std::filesystem::path &memory_stick, const SaveFiles &files);
[[nodiscard]] std::uint64_t save_size(const std::filesystem::path &memory_stick, const SaveFiles &files);

} // namespace pw::savedata
