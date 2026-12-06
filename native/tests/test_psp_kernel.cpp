// Unit tests for cooperative PSP kernel, savedata KIRK crypto/store, PSMF demuxer, and HLE.
#include "psp_runtime/hle/hle_common.hpp"
#include "psp_runtime/kernel/kernel.hpp"
#include "psp_runtime/movie/psmf_demuxer.hpp"
#include "psp_runtime/save_data/aes128.hpp"
#include "psp_runtime/save_data/savedata_crypto.hpp"
#include "psp_runtime/save_data/savedata_store.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

void test_aes128_fips197() {
    // NIST FIPS-197 Appendix B test vector.
    const pw::savedata::Block key = {
        0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
        0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c,
    };
    const pw::savedata::Block pt = {
        0x32, 0x43, 0xf6, 0xa8, 0x88, 0x5a, 0x30, 0x8d,
        0x31, 0x31, 0x98, 0xa2, 0xe0, 0x37, 0x07, 0x34,
    };
    const pw::savedata::Block expected_ct = {
        0x39, 0x25, 0x84, 0x1d, 0x02, 0xdc, 0x09, 0xfb,
        0xdc, 0x11, 0x85, 0x97, 0x19, 0x6a, 0x0b, 0x32,
    };

    pw::savedata::Aes128 aes(key);
    const auto ct = aes.encrypt(pt);
    assert(ct == expected_ct);
    const auto rt = aes.decrypt(ct);
    assert(rt == pt);
}

void test_savedata_crypto_and_store() {
    const pw::savedata::Block game_key = {
        0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76, 0x87,
        0x98, 0xa9, 0xba, 0xcb, 0xdc, 0xed, 0xfe, 0x0f,
    };
    const pw::savedata::Block random_seed = {
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
        0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10,
    };
    const std::vector<std::uint8_t> plain = {
        'P', 'E', 'A', 'C', 'E', '_', 'W', 'A', 'L', 'K', 'E', 'R', '_', 'U', 'L', 'U', 'S', '1', '0', '5', '0', '9'
    };
    const std::size_t expected_padded_size = (plain.size() + 15u) & ~std::size_t{15u};

    // Unaligned payload: PSP savedata pads encrypted payload to a 16-byte AES block boundary with zeros.
    const auto enc = pw::savedata::encrypt_data(plain, pw::savedata::CryptMode::Mode5, &game_key, random_seed);
    assert(enc.size() == pw::savedata::kEncryptedHeaderSize + expected_padded_size);
    const auto dec = pw::savedata::decrypt_data(enc, pw::savedata::CryptMode::Mode5, &game_key);
    assert(dec.has_value());
    assert(dec->size() == expected_padded_size);
    assert(std::equal(plain.begin(), plain.end(), dec->begin()));
    for (std::size_t i = plain.size(); i < dec->size(); ++i) assert((*dec)[i] == 0u);

    // Block-aligned payload (32 bytes): exact byte-for-byte round-trip.
    std::vector<std::uint8_t> aligned_plain(32u, 0x5Au);
    std::copy(plain.begin(), plain.end(), aligned_plain.begin());
    const auto enc_aligned =
        pw::savedata::encrypt_data(aligned_plain, pw::savedata::CryptMode::Mode5, &game_key, random_seed);
    const auto dec_aligned = pw::savedata::decrypt_data(enc_aligned, pw::savedata::CryptMode::Mode5, &game_key);
    assert(dec_aligned.has_value());
    assert(*dec_aligned == aligned_plain);

    const auto tmp = std::filesystem::temp_directory_path() / "pw_savedata_unit_test";
    std::filesystem::remove_all(tmp);

    pw::savedata::SaveFiles files{};
    files.game_name = "ULUS10509";
    files.save_name = "00";
    files.file_name = "DATA.BIN";
    files.key = game_key;

    pw::savedata::SaveContents contents{};
    contents.data = aligned_plain;
    contents.title = "METAL GEAR SOLID PEACE WALKER";
    contents.savedata_title = "MOTHER BASE";
    contents.detail = "Mission 01";

    std::string error;
    assert(pw::savedata::write_save(tmp, files, contents, error));
    assert(pw::savedata::save_exists(tmp, files));
    assert(pw::savedata::save_size(tmp, files) > 0u);

    const auto loaded = pw::savedata::load_save(tmp, files);
    assert(loaded.status == pw::savedata::LoadStatus::Ok);
    assert(loaded.contents.data == aligned_plain);
    assert(loaded.contents.title == contents.title);

    assert(pw::savedata::delete_save(tmp, files));
    assert(!pw::savedata::save_exists(tmp, files));
    std::filesystem::remove_all(tmp);
}

void test_psmf_demuxer() {
    pw::movie::PsmfDemuxer demuxer;
    std::vector<std::uint8_t> pack(pw::movie::kPackSize, 0x00u);
    // MPEG-PS pack header: 00 00 01 BA + 10 bytes (stuffing length 0).
    pack[0] = 0x00;
    pack[1] = 0x00;
    pack[2] = 0x01;
    pack[3] = 0xBA;
    pack[13] = 0x00;
    // Video PES packet (0xE0) carrying an Annex-B AUD (00 00 00 01 09 10) + payload.
    std::size_t p = 14u;
    pack[p++] = 0x00;
    pack[p++] = 0x00;
    pack[p++] = 0x01;
    pack[p++] = 0xE0;
    const std::uint16_t pes_len = 13u; // 3 header bytes + 10 payload bytes
    pack[p++] = static_cast<std::uint8_t>(pes_len >> 8);
    pack[p++] = static_cast<std::uint8_t>(pes_len & 0xFF);
    pack[p++] = 0x80; // marker
    pack[p++] = 0x00; // flags
    pack[p++] = 0x00; // header data length
    // Access Unit Delimiter + dummy slice bytes.
    const std::array<std::uint8_t, 10> nal = {0x00, 0x00, 0x00, 0x01, 0x09, 0x10, 0x00, 0x00, 0x00, 0x01};
    for (std::uint8_t b : nal) pack[p++] = b;

    assert(demuxer.push_pack(pack));
    demuxer.end_of_stream();
    assert(demuxer.video_ready());
    const auto unit = demuxer.pop_video();
    assert(unit.has_value());
    assert(unit->data.size() == nal.size());
}

void test_kernel_memory_and_media() {
    psprecomp::Runtime runtime(64u * 1024u * 1024u);
    auto &k = pw::kernel::kernel();
    k.reset();
    k.install(runtime, 0x08900000u, 0x09000000u);

    const std::uint32_t initial_free = k.free_memory();
    assert(initial_free > 0x02000000u);

    const auto b1 = k.allocate_block("test_low", 0u, 0x4000u, 0u);
    const auto b2 = k.allocate_block("test_high", 1u, 0x8000u, 0u);
    assert(b1 > 0 && b2 > 0);
    assert(k.find_block(b1) != nullptr);
    assert(k.find_block(b2) != nullptr);
    assert(k.find_block(b1)->address < k.find_block(b2)->address);
    assert(k.free_block(b1) == 0);
    assert(k.free_block(b2) == 0);
    assert(k.free_memory() == initial_free);

    pw::hle::reset_media_state();
    pw::hle::HostInputState in{};
    in.buttons = 0x00004000u; // Cross
    in.analog_x = 0xF0u;
    in.analog_y = 0x10u;
    pw::hle::set_host_input(in);
    const auto read_back = pw::hle::host_input();
    assert(read_back.buttons == 0x00004000u);
    assert(read_back.analog_x == 0xF0u);
    assert(read_back.analog_y == 0x10u);
}

} // namespace

int main() {
    test_aes128_fips197();
    test_savedata_crypto_and_store();
    test_psmf_demuxer();
    test_kernel_memory_and_media();
    std::cout << "pw_psp_kernel_tests: all tests passed.\n";
    return 0;
}
