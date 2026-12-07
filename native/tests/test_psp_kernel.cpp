// Unit tests for cooperative PSP kernel, savedata KIRK crypto/store, PSMF demuxer, and HLE.
#include "psp_runtime/hle/hle_common.hpp"
#include "psp_runtime/kernel/eboot_decryptor.hpp"
#include "psp_runtime/kernel/eboot_header_diagnostics.hpp"
#include "psp_runtime/kernel/iso_image.hpp"
#include "psp_runtime/kernel/kernel.hpp"
#include "psp_runtime/movie/psmf_demuxer.hpp"
#include "psp_runtime/save_data/aes128.hpp"
#include "psp_runtime/save_data/savedata_crypto.hpp"
#include "psp_runtime/save_data/savedata_store.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include "libkirk/kirk_engine.h"
#include "libkirk/SHA1.h"
}

#if !defined(_WIN32)
#include <fcntl.h>
#include <unistd.h>
#endif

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

void write_le32_iso(std::vector<std::uint8_t> &buf, std::size_t off, std::uint32_t value) {
    buf[off + 0u] = static_cast<std::uint8_t>(value & 0xFFu);
    buf[off + 1u] = static_cast<std::uint8_t>((value >> 8u) & 0xFFu);
    buf[off + 2u] = static_cast<std::uint8_t>((value >> 16u) & 0xFFu);
    buf[off + 3u] = static_cast<std::uint8_t>((value >> 24u) & 0xFFu);
}

void write_dir_entry(
    std::vector<std::uint8_t> &buf,
    std::size_t &cursor,
    const std::string &name,
    std::uint32_t lba,
    std::uint32_t size,
    bool is_dir) {
    const std::size_t name_len = name.size();
    std::size_t rec_len = 33u + name_len;
    if ((rec_len & 1u) != 0u) ++rec_len;
    buf[cursor + 0u] = static_cast<std::uint8_t>(rec_len);
    write_le32_iso(buf, cursor + 2u, lba);
    write_le32_iso(buf, cursor + 10u, size);
    buf[cursor + 25u] = is_dir ? 0x02u : 0x00u;
    buf[cursor + 32u] = static_cast<std::uint8_t>(name_len);
    std::memcpy(buf.data() + cursor + 33u, name.data(), name_len);
    cursor += rec_len;
}

// Builds a minimal, legally clean synthetic ISO9660 image with:
//   PSP_GAME/PARAM.SFO (LBA 21)
//   PSP_GAME/SYSDIR/EBOOT.BIN (LBA 22, deterministic 4096-byte test payload)
std::vector<std::uint8_t> build_synthetic_iso(
    std::vector<std::uint8_t> &out_param_payload,
    std::vector<std::uint8_t> &out_eboot_payload) {
    constexpr std::size_t kSec = pw::kernel::IsoImage::kSectorSize;
    constexpr std::size_t kTotalSectors = 25u;
    std::vector<std::uint8_t> img(kTotalSectors * kSec, 0u);

    // Sector 16: Primary Volume Descriptor
    const std::size_t pvd = 16u * kSec;
    img[pvd + 0u] = 0x01u;
    std::memcpy(img.data() + pvd + 1u, "CD001", 5u);
    img[pvd + 6u] = 0x01u;
    // Root directory record at PVD+156 -> LBA 18, size 2048
    img[pvd + 156u] = 34u;
    write_le32_iso(img, pvd + 156u + 2u, 18u);
    write_le32_iso(img, pvd + 156u + 10u, static_cast<std::uint32_t>(kSec));
    img[pvd + 156u + 25u] = 0x02u;

    // Sector 18: Root directory -> PSP_GAME (LBA 19)
    std::size_t cur = 18u * kSec;
    write_dir_entry(img, cur, std::string(1u, '\0'), 18u, static_cast<std::uint32_t>(kSec), true);
    write_dir_entry(img, cur, std::string(1u, '\1'), 18u, static_cast<std::uint32_t>(kSec), true);
    write_dir_entry(img, cur, "PSP_GAME", 19u, static_cast<std::uint32_t>(kSec), true);

    // Sector 19: PSP_GAME -> PARAM.SFO (LBA 21, 512 bytes) & SYSDIR (LBA 20)
    out_param_payload.assign(512u, 0u);
    for (std::size_t i = 0; i < out_param_payload.size(); ++i) {
        out_param_payload[i] = static_cast<std::uint8_t>((i * 7u + 13u) & 0xFFu);
    }
    out_param_payload[0] = 0x00;
    out_param_payload[1] = 'P';
    out_param_payload[2] = 'S';
    out_param_payload[3] = 'F';

    cur = 19u * kSec;
    write_dir_entry(img, cur, std::string(1u, '\0'), 19u, static_cast<std::uint32_t>(kSec), true);
    write_dir_entry(img, cur, std::string(1u, '\1'), 18u, static_cast<std::uint32_t>(kSec), true);
    write_dir_entry(img, cur, "PARAM.SFO;1", 21u, static_cast<std::uint32_t>(out_param_payload.size()), false);
    write_dir_entry(img, cur, "SYSDIR", 20u, static_cast<std::uint32_t>(kSec), true);

    // Sector 20: PSP_GAME/SYSDIR -> EBOOT.BIN (LBA 22, 4096 bytes)
    out_eboot_payload.assign(4096u, 0u);
    out_eboot_payload[0] = 0x7Fu;
    out_eboot_payload[1] = 'E';
    out_eboot_payload[2] = 'L';
    out_eboot_payload[3] = 'F';
    for (std::size_t i = 4u; i < out_eboot_payload.size(); ++i) {
        out_eboot_payload[i] = static_cast<std::uint8_t>((i * 31u + 5u) & 0xFFu);
    }

    cur = 20u * kSec;
    write_dir_entry(img, cur, std::string(1u, '\0'), 20u, static_cast<std::uint32_t>(kSec), true);
    write_dir_entry(img, cur, std::string(1u, '\1'), 19u, static_cast<std::uint32_t>(kSec), true);
    write_dir_entry(img, cur, "EBOOT.BIN;1", 22u, static_cast<std::uint32_t>(out_eboot_payload.size()), false);

    // Sector 21: PARAM.SFO bytes
    std::memcpy(img.data() + 21u * kSec, out_param_payload.data(), out_param_payload.size());
    // Sectors 22..23: EBOOT.BIN bytes
    std::memcpy(img.data() + 22u * kSec, out_eboot_payload.data(), out_eboot_payload.size());
    return img;
}

void test_iso_image_fd_operations() {
#if !defined(_WIN32)
    const auto tmp_dir = std::filesystem::temp_directory_path() / "pw_iso_fd_unit_tests";
    std::filesystem::remove_all(tmp_dir);
    std::filesystem::create_directories(tmp_dir);

    std::vector<std::uint8_t> expected_param;
    std::vector<std::uint8_t> expected_eboot;
    const auto iso_bytes = build_synthetic_iso(expected_param, expected_eboot);

    const auto iso_file = tmp_dir / "synthetic_ulus10509.iso";
    {
        std::ofstream out(iso_file, std::ios::binary);
        out.write(reinterpret_cast<const char *>(iso_bytes.data()), static_cast<std::streamsize>(iso_bytes.size()));
    }

    // 1. Open through file descriptor, verify duplication, CLOEXEC, random-access pread,
    //    and strict preservation of the caller's original kernel file position.
    int orig_fd = ::open(iso_file.c_str(), O_RDONLY);
    assert(orig_fd >= 0);
    constexpr off_t kCallerInitialOffset = 1234;
    assert(::lseek(orig_fd, kCallerInitialOffset, SEEK_SET) == kCallerInitialOffset);

    int duplicated_fd_num = -1;
    {
        auto iso = pw::kernel::IsoImage::from_fd(orig_fd, "synthetic_ulus10509.iso");
        assert(iso != nullptr);
        assert(iso->is_open());
        assert(!iso->backed_by_cache());
        assert(iso->size_bytes() == iso_bytes.size());

        duplicated_fd_num = iso->native_fd();
        assert(duplicated_fd_num >= 0);
        assert(duplicated_fd_num != orig_fd);
        const int fd_flags = ::fcntl(duplicated_fd_num, F_GETFD);
        assert(fd_flags >= 0 && (fd_flags & FD_CLOEXEC) != 0);

        // Verify caller file offset was NOT corrupted during open & ISO9660 parsing.
        assert(::lseek(orig_fd, 0, SEEK_CUR) == kCallerInitialOffset);

        // Verify ISO9660 directory tree lookups.
        const auto eboot_entry = iso->find("PSP_GAME/SYSDIR/EBOOT.BIN");
        assert(eboot_entry.has_value());
        assert(!eboot_entry->directory);
        assert(eboot_entry->lba == 22u);
        assert(eboot_entry->size == expected_eboot.size());

        const auto param_entry = iso->find("psp_game\\param.sfo");
        assert(param_entry.has_value());
        assert(!param_entry->directory);
        assert(param_entry->lba == 21u);
        assert(param_entry->size == expected_param.size());

        // Random-access reads at multiple non-sequential offsets (end -> middle -> beginning).
        std::vector<std::uint8_t> tail(256u);
        const std::uint64_t eboot_off =
            static_cast<std::uint64_t>(eboot_entry->lba) * pw::kernel::IsoImage::kSectorSize;
        assert(iso->read(eboot_off + 3000u, tail) == tail.size());
        assert(std::equal(tail.begin(), tail.end(), expected_eboot.begin() + 3000u));

        std::vector<std::uint8_t> param_buf(expected_param.size());
        const std::uint64_t param_off =
            static_cast<std::uint64_t>(param_entry->lba) * pw::kernel::IsoImage::kSectorSize;
        assert(iso->read(param_off, param_buf) == param_buf.size());
        assert(param_buf == expected_param);

        std::vector<std::uint8_t> eboot_buf(expected_eboot.size());
        assert(iso->read(eboot_off, eboot_buf) == eboot_buf.size());
        assert(eboot_buf == expected_eboot);

        // Verify caller's file offset is STILL untouched after all random-access reads.
        assert(::lseek(orig_fd, 0, SEEK_CUR) == kCallerInitialOffset);

        // Verify moving IsoImage transfers FD ownership cleanly without closing it early.
        pw::kernel::IsoImage moved(std::move(*iso));
        assert(!iso->is_open());
        assert(moved.is_open());
        assert(moved.native_fd() == duplicated_fd_num);
        std::vector<std::uint8_t> check4(4u);
        assert(moved.read(eboot_off, check4) == 4u);
        assert(check4[0] == 0x7Fu && check4[1] == 'E' && check4[2] == 'L' && check4[3] == 'F');
    }

    // 2. Verify RAII cleanup closed the duplicated descriptor while preserving caller's orig_fd.
    assert(::fcntl(duplicated_fd_num, F_GETFD) == -1 && errno == EBADF);
    assert(::fcntl(orig_fd, F_GETFD) >= 0);
    assert(::lseek(orig_fd, 0, SEEK_CUR) == kCallerInitialOffset);

    // 3. Verify independent lifetime: closing caller's FD does not affect an open IsoImage duplicate.
    {
        auto iso_independent = pw::kernel::IsoImage::from_fd(orig_fd, "independent.iso");
        ::close(orig_fd);
        orig_fd = -1;
        std::vector<std::uint8_t> head(4u);
        const auto entry = iso_independent->find("PSP_GAME/PARAM.SFO");
        assert(entry.has_value());
        assert(iso_independent->read(
            static_cast<std::uint64_t>(entry->lba) * pw::kernel::IsoImage::kSectorSize, head) == 4u);
        assert(head[0] == 0x00 && head[1] == 'P' && head[2] == 'S' && head[3] == 'F');
    }

    // 4. Verify invalid (-1) and closed descriptors report specific diagnostics.
    {
        bool threw = false;
        try {
            (void)pw::kernel::IsoImage::from_fd(-1, "invalid.iso");
        } catch (const std::exception &ex) {
            threw = true;
            assert(std::string(ex.what()).find("Failed to acquire ISO descriptor") != std::string::npos);
        }
        assert(threw);
    }
    {
        int temp_fd = ::open(iso_file.c_str(), O_RDONLY);
        assert(temp_fd >= 0);
        ::close(temp_fd);
        bool threw = false;
        try {
            (void)pw::kernel::IsoImage::from_fd(temp_fd, "closed.iso");
        } catch (const std::exception &ex) {
            threw = true;
            assert(std::string(ex.what()).find("Failed to duplicate ISO descriptor") != std::string::npos);
        }
        assert(threw);
    }

    // 5. Verify truncated file (< sector 16) and corrupted ISO9660 header diagnostics.
    {
        const auto short_file = tmp_dir / "truncated.iso";
        {
            std::ofstream out(short_file, std::ios::binary);
            std::vector<std::uint8_t> zeros(4096u, 0u);
            out.write(reinterpret_cast<const char *>(zeros.data()), static_cast<std::streamsize>(zeros.size()));
        }
        int sfd = ::open(short_file.c_str(), O_RDONLY);
        assert(sfd >= 0);
        bool threw = false;
        try {
            (void)pw::kernel::IsoImage::from_fd(sfd, "truncated.iso");
        } catch (const std::exception &ex) {
            threw = true;
            assert(std::string(ex.what()).find("Failed to read ISO sector 16") != std::string::npos);
        }
        ::close(sfd);
        assert(threw);
    }
    {
        const auto bad_hdr_file = tmp_dir / "bad_header.iso";
        {
            std::ofstream out(bad_hdr_file, std::ios::binary);
            std::vector<std::uint8_t> garbage(20u * pw::kernel::IsoImage::kSectorSize, 0xAAu);
            out.write(reinterpret_cast<const char *>(garbage.data()), static_cast<std::streamsize>(garbage.size()));
        }
        int bfd = ::open(bad_hdr_file.c_str(), O_RDONLY);
        assert(bfd >= 0);
        bool threw = false;
        try {
            (void)pw::kernel::IsoImage::from_fd(bfd, "bad_header.iso");
        } catch (const std::exception &ex) {
            threw = true;
            assert(std::string(ex.what()).find("Invalid ISO9660 header") != std::string::npos);
        }
        ::close(bfd);
        assert(threw);
    }

    // 6. Verify non-seekable input (POSIX pipe):
    //    (a) fails cleanly with "ISO descriptor is not seekable" when no cache_dir is provided;
    //    (b) streams through the disk-backed cache file fallback when cache_dir is provided.
    {
        int pipe_fds[2] = {-1, -1};
        assert(::pipe(pipe_fds) == 0);
        bool threw = false;
        try {
            (void)pw::kernel::IsoImage::from_fd(pipe_fds[0], "non_seekable_pipe.iso");
        } catch (const std::exception &ex) {
            threw = true;
            assert(std::string(ex.what()).find("ISO descriptor is not seekable") != std::string::npos);
        }
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        assert(threw);
    }
    {
        int pipe_fds[2] = {-1, -1};
        assert(::pipe(pipe_fds) == 0);
        std::thread writer([wfd = pipe_fds[1], &iso_bytes]() {
            std::size_t off = 0u;
            while (off < iso_bytes.size()) {
                const ssize_t n = ::write(wfd, iso_bytes.data() + off, iso_bytes.size() - off);
                if (n <= 0) break;
                off += static_cast<std::size_t>(n);
            }
            ::close(wfd);
        });

        const auto cache_dir = tmp_dir / "iso_cache";
        auto cached_iso = pw::kernel::IsoImage::from_fd(pipe_fds[0], "streamed_pipe.iso", cache_dir);
        writer.join();
        ::close(pipe_fds[0]);

        assert(cached_iso != nullptr);
        assert(cached_iso->backed_by_cache());
        assert(cached_iso->size_bytes() == iso_bytes.size());
        const auto eboot_entry = cached_iso->find("PSP_GAME/SYSDIR/EBOOT.BIN");
        assert(eboot_entry.has_value());
        std::vector<std::uint8_t> read_eboot(eboot_entry->size);
        const std::uint64_t off =
            static_cast<std::uint64_t>(eboot_entry->lba) * pw::kernel::IsoImage::kSectorSize;
        assert(cached_iso->read(off, read_eboot) == expected_eboot.size());
        assert(read_eboot == expected_eboot);

        // Verify HLE IoFileMgrForUser accepts the shared FD-backed IsoImage, reports
        // disc ready via sceUmdGetDriveStat, and closes the duplicated FD on reset_io_state().
        psprecomp::Runtime rt(64u * 1024u * 1024u);
        rt.nids().add("IoFileMgrForUser", 0x109F50BCu, "sceIoOpen");
        rt.nids().add("IoFileMgrForUser", 0x810C4BC3u, "sceIoClose");
        rt.nids().add("IoFileMgrForUser", 0x6A638D83u, "sceIoRead");
        rt.nids().add("IoFileMgrForUser", 0x42EC03ACu, "sceIoWrite");
        rt.nids().add("IoFileMgrForUser", 0x27EB27B8u, "sceIoLseek");
        rt.nids().add("IoFileMgrForUser", 0xACE946E8u, "sceIoGetstat");
        rt.nids().add("IoFileMgrForUser", 0xB29DDF9Cu, "sceIoDopen");
        rt.nids().add("IoFileMgrForUser", 0xEB092469u, "sceIoDclose");
        rt.nids().add("IoFileMgrForUser", 0x779103A0u, "sceIoRename");
        rt.nids().add("IoFileMgrForUser", 0x54F5FB11u, "sceIoDevctl");
        rt.nids().add("sceUmdUser", 0xC6183D47u, "sceUmdActivate");
        rt.nids().add("sceUmdUser", 0x6B4A146Cu, "sceUmdGetDriveStat");
        rt.nids().add("sceUmdUser", 0x20628E6Fu, "sceUmdGetErrorStat");

        pw::hle::reset_kernel_hooks();
        pw::hle::HleRegistrar hle(rt);
        std::shared_ptr<pw::kernel::IsoImage> shared_iso(std::move(cached_iso));
        const int cache_fd_num = shared_iso->native_fd();
        pw::hle::register_io(hle, shared_iso, tmp_dir / "ms0");
        shared_iso.reset();
        assert(::fcntl(cache_fd_num, F_GETFD) >= 0);

        rt.cpu().gpr[31] = 0x08901234u;
        rt.invoke_import("sceUmdUser", 0x6B4A146Cu, rt.cpu());
        assert(rt.cpu().gpr[2] == (0x02u | 0x10u | 0x20u));

        pw::hle::reset_io_state();
        assert(::fcntl(cache_fd_num, F_GETFD) == -1 && errno == EBADF);
    }

    std::filesystem::remove_all(tmp_dir);
#endif
}

void write_le16_buf(std::vector<std::uint8_t> &buf, std::size_t off, std::uint16_t value) {
    buf[off + 0u] = static_cast<std::uint8_t>(value & 0xFFu);
    buf[off + 1u] = static_cast<std::uint8_t>((value >> 8u) & 0xFFu);
}

std::vector<std::uint8_t> build_synthetic_iso_with_eboot(
    const std::vector<std::uint8_t> *eboot_payload,
    std::uint32_t eboot_lba_override = 22u,
    std::uint32_t eboot_size_override = 0u) {
    constexpr std::size_t kSec = pw::kernel::IsoImage::kSectorSize;
    constexpr std::size_t kTotalSectors = 25u;
    std::vector<std::uint8_t> img(kTotalSectors * kSec, 0u);

    const std::size_t pvd = 16u * kSec;
    img[pvd + 0u] = 0x01u;
    std::memcpy(img.data() + pvd + 1u, "CD001", 5u);
    img[pvd + 6u] = 0x01u;
    img[pvd + 156u] = 34u;
    write_le32_iso(img, pvd + 156u + 2u, 18u);
    write_le32_iso(img, pvd + 156u + 10u, static_cast<std::uint32_t>(kSec));
    img[pvd + 156u + 25u] = 0x02u;

    std::size_t cur = 18u * kSec;
    write_dir_entry(img, cur, std::string(1u, '\0'), 18u, static_cast<std::uint32_t>(kSec), true);
    write_dir_entry(img, cur, std::string(1u, '\1'), 18u, static_cast<std::uint32_t>(kSec), true);
    write_dir_entry(img, cur, "PSP_GAME", 19u, static_cast<std::uint32_t>(kSec), true);

    cur = 19u * kSec;
    write_dir_entry(img, cur, std::string(1u, '\0'), 19u, static_cast<std::uint32_t>(kSec), true);
    write_dir_entry(img, cur, std::string(1u, '\1'), 18u, static_cast<std::uint32_t>(kSec), true);
    write_dir_entry(img, cur, "SYSDIR", 20u, static_cast<std::uint32_t>(kSec), true);

    cur = 20u * kSec;
    write_dir_entry(img, cur, std::string(1u, '\0'), 20u, static_cast<std::uint32_t>(kSec), true);
    write_dir_entry(img, cur, std::string(1u, '\1'), 19u, static_cast<std::uint32_t>(kSec), true);
    if (eboot_payload != nullptr) {
        const std::uint32_t declared_size =
            (eboot_size_override != 0u) ? eboot_size_override : static_cast<std::uint32_t>(eboot_payload->size());
        write_dir_entry(img, cur, "EBOOT.BIN;1", eboot_lba_override, declared_size, false);
        if (eboot_lba_override < kTotalSectors) {
            const std::size_t dst_off = static_cast<std::size_t>(eboot_lba_override) * kSec;
            const std::size_t copy_len = std::min(eboot_payload->size(), img.size() - dst_off);
            std::memcpy(img.data() + dst_off, eboot_payload->data(), copy_len);
        }
    }
    return img;
}

void test_eboot_header_diagnostics() {
    // 1. Build a legally clean synthetic ~PSP header (4096 bytes total) with known fields.
    std::vector<std::uint8_t> synthetic_psp(4096u, 0u);
    for (std::size_t i = 0u; i < synthetic_psp.size(); ++i) {
        synthetic_psp[i] = static_cast<std::uint8_t>((i * 17u + 3u) & 0xFFu);
    }
    synthetic_psp[0] = 0x7Eu; // '~'
    synthetic_psp[1] = 'P';
    synthetic_psp[2] = 'S';
    synthetic_psp[3] = 'P';
    write_le16_buf(synthetic_psp, 0x04u, 0x1000u); // mod_attr
    write_le16_buf(synthetic_psp, 0x06u, 0x0001u); // comp_attr (gzip bit 0 set)
    std::fill(synthetic_psp.begin() + 0x0Au, synthetic_psp.begin() + 0x26u, 0u);
    const char *mod_name = "SYNTHETIC_TEST_MOD";
    std::memcpy(synthetic_psp.data() + 0x0Au, mod_name, std::strlen(mod_name));
    write_le32_iso(synthetic_psp, 0x28u, 0x00120000u); // elf_size
    write_le32_iso(synthetic_psp, 0x2Cu, 4096u);       // psp_size
    write_le32_iso(synthetic_psp, 0x30u, 0x00000100u); // boot_entry
    write_le32_iso(synthetic_psp, 0x34u, 0x00004000u); // modinfo_offset
    write_le32_iso(synthetic_psp, 0x38u, 0x00020000u); // bss_size
    write_le32_iso(synthetic_psp, 0x78u, 0x06020010u); // devkit_version
    synthetic_psp[0x7Cu] = 0x02u;                      // decrypt_mode
    write_le32_iso(synthetic_psp, 0xB0u, 4096u - pw::kernel::EbootHeaderReport::kPspHeaderSize); // comp_size
    write_le32_iso(synthetic_psp, 0xB4u, 0x00000000u); // comp_offset
    // Synthetic little-endian 4-byte encryption tag at 0xD0: 0xD91613F0 -> bytes F0 13 16 D9
    write_le32_iso(synthetic_psp, 0xD0u, 0xD91613F0u);

#if !defined(_WIN32)
    const auto tmp_dir = std::filesystem::temp_directory_path() / "pw_eboot_diag_unit_tests";
    std::filesystem::remove_all(tmp_dir);
    std::filesystem::create_directories(tmp_dir);

    auto write_and_open = [&](const std::string &name, const std::vector<std::uint8_t> &bytes) -> int {
        const auto p = tmp_dir / name;
        std::ofstream out(p, std::ios::binary);
        out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        out.close();
        const int fd = ::open(p.c_str(), O_RDONLY);
        assert(fd >= 0);
        return fd;
    };

    // 1a. Inspect synthetic ~PSP EBOOT.BIN through IsoImage::from_fd; verify caller offset is preserved.
    {
        const auto iso_bytes = build_synthetic_iso_with_eboot(&synthetic_psp);
        const int fd = write_and_open("synthetic_psp.iso", iso_bytes);
        assert(::lseek(fd, 777, SEEK_SET) == 777);

        const auto rep = pw::kernel::inspect_eboot_header_from_fd(fd, "synthetic_psp.iso");
        assert(::lseek(fd, 0, SEEK_CUR) == 777);
        ::close(fd);

        assert(rep.ok);
        assert(rep.error_stage.empty());
        assert(rep.entry_found);
        assert(rep.entry_lba == 22u);
        assert(rep.total_size == 4096u);
        assert(rep.bytes_read == pw::kernel::EbootHeaderReport::kHeaderDumpLength);
        assert(rep.raw_header.size() == 0x180u);
        assert(std::equal(rep.raw_header.begin(), rep.raw_header.end(), synthetic_psp.begin()));
        assert(rep.has_magic);
        assert(rep.magic_kind == pw::kernel::EbootMagicKind::EncryptedPsp);
        assert(rep.has_encryption_tag);
        assert(rep.encryption_tag == 0xD91613F0u);
        assert(rep.encryption_tag_bytes[0] == 0xF0u && rep.encryption_tag_bytes[3] == 0xD9u);
        assert(rep.has_psp_header_fields);
        assert(rep.psp_module_name == "SYNTHETIC_TEST_MOD");
        assert(rep.psp_mod_attr == 0x1000u);
        assert(rep.psp_comp_attr == 0x0001u);
        assert(rep.psp_elf_size == 0x00120000u);
        assert(rep.psp_file_size == 4096u);
        assert(rep.psp_comp_size == 4096u - 0x150u);
        assert(rep.psp_boot_entry == 0x00000100u);
        assert(rep.psp_modinfo_offset == 0x00004000u);
        assert(rep.psp_bss_size == 0x00020000u);
        assert(rep.psp_devkit_version == 0x06020010u);
        assert(rep.psp_decrypt_mode == 0x02u);

        const std::string text = pw::kernel::format_eboot_header_report_text(rep);
        assert(text.find("0xD91613F0") != std::string::npos);
        assert(text.find("PSP_PRX (~PSP)") != std::string::npos);
        assert(text.find("SYNTHETIC_TEST_MOD") != std::string::npos);
        assert(text.find("NOT IMPLEMENTED") != std::string::npos);
        assert(text.find("0000:") != std::string::npos);
        assert(text.find("0170:") != std::string::npos);
    }

    // 2. Inspect synthetic decrypted ELF EBOOT.BIN through IsoImage::from_fd.
    {
        std::vector<std::uint8_t> synthetic_elf(4096u, 0x42u);
        synthetic_elf[0] = 0x7Fu;
        synthetic_elf[1] = 'E';
        synthetic_elf[2] = 'L';
        synthetic_elf[3] = 'F';

        const auto iso_bytes = build_synthetic_iso_with_eboot(&synthetic_elf);
        const int fd = write_and_open("synthetic_elf.iso", iso_bytes);
        const auto rep = pw::kernel::inspect_eboot_header_from_fd(fd, "synthetic_elf.iso");
        ::close(fd);

        assert(rep.ok);
        assert(rep.magic_kind == pw::kernel::EbootMagicKind::Elf);
        assert(!rep.has_encryption_tag);
        assert(!rep.has_psp_header_fields);
        assert(rep.total_size == 4096u);
        assert(rep.bytes_read == 0x180u);
        assert(std::equal(rep.raw_header.begin(), rep.raw_header.end(), synthetic_elf.begin()));
    }

    // 3. Error case: EBOOT.BIN missing from ISO.
    {
        const auto iso_bytes = build_synthetic_iso_with_eboot(nullptr);
        const int fd = write_and_open("missing_eboot.iso", iso_bytes);
        const auto rep = pw::kernel::inspect_eboot_header_from_fd(fd, "missing_eboot.iso");
        ::close(fd);

        assert(!rep.ok);
        assert(rep.error_stage == "EBOOT_MISSING");
        assert(!rep.entry_found);
    }

    // 4. Error case: ISO read failure (EBOOT LBA extends past end of ISO).
    {
        const auto iso_bytes = build_synthetic_iso_with_eboot(&synthetic_psp, 99u, 4096u);
        const int fd = write_and_open("oob_eboot.iso", iso_bytes);
        const auto rep = pw::kernel::inspect_eboot_header_from_fd(fd, "oob_eboot.iso");
        ::close(fd);

        assert(!rep.ok);
        assert(rep.error_stage == "ISO_READ_FAILED");
        assert(rep.entry_found);
    }

    // 5. Error case: invalid ISO descriptor (-1).
    {
        const auto rep = pw::kernel::inspect_eboot_header_from_fd(-1, "invalid_fd.iso");
        assert(!rep.ok);
        assert(rep.error_stage == "ISO_OPEN_FAILED");
    }

    std::filesystem::remove_all(tmp_dir);
#endif

    // 6. Direct header parser edge cases: file too small, truncated ~PSP, invalid header, unknown magic.
    {
        const std::array<std::uint8_t, 2> tiny = {0x7Eu, 0x50u};
        const auto rep = pw::kernel::parse_eboot_header_bytes(tiny, 2u);
        assert(!rep.ok);
        assert(rep.error_stage == "FILE_TOO_SMALL");
        assert(!rep.has_magic);
    }
    {
        // Truncated ~PSP with 0xE0 bytes: still recovers 0xD0 tag while flagging FILE_TOO_SMALL.
        std::vector<std::uint8_t> trunc_psp(synthetic_psp.begin(), synthetic_psp.begin() + 0xE0);
        const auto rep = pw::kernel::parse_eboot_header_bytes(trunc_psp, 0xE0u);
        assert(!rep.ok);
        assert(rep.error_stage == "FILE_TOO_SMALL");
        assert(rep.magic_kind == pw::kernel::EbootMagicKind::EncryptedPsp);
        assert(rep.has_encryption_tag);
        assert(rep.encryption_tag == 0xD91613F0u);
        assert(!rep.has_psp_header_fields);
    }
    {
        // Truncated ~PSP with 0x40 bytes: tag unavailable.
        std::vector<std::uint8_t> short_psp(synthetic_psp.begin(), synthetic_psp.begin() + 0x40);
        const auto rep = pw::kernel::parse_eboot_header_bytes(short_psp, 0x40u);
        assert(!rep.ok);
        assert(rep.error_stage == "FILE_TOO_SMALL");
        assert(!rep.has_encryption_tag);
    }
    {
        // Invalid ~PSP header: declared psp_size exceeds total_size.
        std::vector<std::uint8_t> bad_psp = synthetic_psp;
        write_le32_iso(bad_psp, 0x2Cu, 999999u);
        const auto rep = pw::kernel::parse_eboot_header_bytes(
            std::span<const std::uint8_t>(bad_psp.data(), 0x180u), 4096u);
        assert(!rep.ok);
        assert(rep.error_stage == "INVALID_HEADER");
        assert(rep.has_encryption_tag);
    }
    {
        // Invalid ~PSP header: declared comp_size exceeds total_size.
        std::vector<std::uint8_t> bad_comp = synthetic_psp;
        write_le32_iso(bad_comp, 0xB0u, 999999u);
        const auto rep = pw::kernel::parse_eboot_header_bytes(
            std::span<const std::uint8_t>(bad_comp.data(), 0x180u), 4096u);
        assert(!rep.ok);
        assert(rep.error_stage == "INVALID_HEADER");
    }
    {
        // Unsupported / unknown magic.
        std::vector<std::uint8_t> bad_magic(0x180u, 0xABu);
        bad_magic[0] = 'B';
        bad_magic[1] = 'A';
        bad_magic[2] = 'D';
        bad_magic[3] = '!';
        const auto rep = pw::kernel::parse_eboot_header_bytes(bad_magic, 0x180u);
        assert(!rep.ok);
        assert(rep.error_stage == "UNSUPPORTED_MAGIC");
        assert(rep.has_magic);
        assert(rep.magic_kind == pw::kernel::EbootMagicKind::Unknown);
        assert(rep.raw_header.size() == 0x180u);
    }
}

std::vector<std::uint8_t> build_synthetic_type2_prx_D91613F0(
    const std::vector<std::uint8_t> &plain_payload) {
    assert(plain_payload.size() >= 16u && (plain_payload.size() % 16u) == 0u);
    assert(kirk_init() == KIRK_OPERATION_SUCCESS);

    constexpr std::uint32_t kTag = 0xD91613F0u;
    constexpr int kKeyCode = 0x5D;
    const std::array<u8, 16> kSeed = {
        0xEB, 0xFF, 0x40, 0xD8, 0xB4, 0x1A, 0xE1, 0x66,
        0x91, 0x3B, 0x8F, 0x64, 0xB6, 0xFC, 0xB7, 0x12
    };

    const std::uint32_t payload_size = static_cast<std::uint32_t>(plain_payload.size());
    const std::uint32_t total_prx_size = 0x150u + payload_size;

    // 1. Construct 0x80-byte PSP_Header prefix.
    std::array<std::uint8_t, 0x80> prx_header{};
    prx_header[0] = 0x7Eu;
    prx_header[1] = 'P';
    prx_header[2] = 'S';
    prx_header[3] = 'P';
    const char *mod = "mgp_main";
    std::memcpy(prx_header.data() + 0x0Au, mod, std::strlen(mod));
    prx_header[0x28u] = static_cast<std::uint8_t>(payload_size & 0xFFu);
    prx_header[0x29u] = static_cast<std::uint8_t>((payload_size >> 8u) & 0xFFu);
    prx_header[0x2Au] = static_cast<std::uint8_t>((payload_size >> 16u) & 0xFFu);
    prx_header[0x2Bu] = static_cast<std::uint8_t>((payload_size >> 24u) & 0xFFu);
    prx_header[0x2Cu] = static_cast<std::uint8_t>(total_prx_size & 0xFFu);
    prx_header[0x2Du] = static_cast<std::uint8_t>((total_prx_size >> 8u) & 0xFFu);
    prx_header[0x2Eu] = static_cast<std::uint8_t>((total_prx_size >> 16u) & 0xFFu);
    prx_header[0x2Fu] = static_cast<std::uint8_t>((total_prx_size >> 24u) & 0xFFu);

    // 2. Build KIRK CMD1 plaintext packet (0x90 header + 0x80 prx_header + payload) and sign via kirk_CMD0.
    const std::size_t cmd1_size = sizeof(KIRK_CMD1_HEADER) + 0x80u + plain_payload.size();
    std::vector<u8> cmd1_in(cmd1_size, 0u);
    std::vector<u8> cmd1_out(cmd1_size, 0u);
    auto *hdr_in = reinterpret_cast<KIRK_CMD1_HEADER *>(cmd1_in.data());
    for (std::size_t i = 0u; i < 16u; ++i) {
        hdr_in->AES_key[i] = static_cast<u8>(0x30u + i);
        hdr_in->CMAC_key[i] = static_cast<u8>(0xA0u + i);
    }
    hdr_in->mode = KIRK_MODE_CMD1;
    hdr_in->data_size = payload_size;
    hdr_in->data_offset = 0x80u;
    std::memcpy(cmd1_in.data() + sizeof(KIRK_CMD1_HEADER), prx_header.data(), prx_header.size());
    std::memcpy(cmd1_in.data() + sizeof(KIRK_CMD1_HEADER) + 0x80u, plain_payload.data(), plain_payload.size());
    assert(kirk_CMD0(cmd1_out.data(), cmd1_in.data(), static_cast<int>(cmd1_size), 0) == KIRK_OPERATION_SUCCESS);

    // 3. Compute Type 2 expanded xorbuf (identical to expandSeed in PrxDecrypter.cpp).
    std::array<u8, 0x90> xorbuf{};
    for (std::size_t i = 0u; i < xorbuf.size(); i += 0x10u) {
        std::memcpy(xorbuf.data() + i, kSeed.data(), 0x10u);
        xorbuf[i] = static_cast<u8>(i / 0x10u);
    }
    kirk7(xorbuf.data(), xorbuf.data(), xorbuf.size(), kKeyCode);

    // 4. Invert decryptKirkHeader() to obtain plain_kirk_header[0x40].
    std::array<u8, 0x40> plain_kirk_header{};
    for (std::size_t i = 0u; i < 0x40u; ++i) {
        plain_kirk_header[i] = static_cast<u8>(cmd1_out[i] ^ xorbuf[0x50u + i]);
    }
    kirk4(plain_kirk_header.data(), plain_kirk_header.data(), 0x40u, kKeyCode);
    for (std::size_t i = 0u; i < 0x40u; ++i) {
        plain_kirk_header[i] = static_cast<u8>(plain_kirk_header[i] ^ xorbuf[0x10u + i]);
    }

    std::array<u8, 4> tag_bytes = {
        static_cast<u8>(kTag & 0xFFu),
        static_cast<u8>((kTag >> 8u) & 0xFFu),
        static_cast<u8>((kTag >> 16u) & 0xFFu),
        static_cast<u8>((kTag >> 24u) & 0xFFu)
    };
    std::array<u8, 0x58> empty_bytes{};
    std::array<u8, 0x10> plain_id{};
    for (std::size_t i = 0u; i < plain_id.size(); ++i) {
        plain_id[i] = static_cast<u8>(0x11u + i);
    }
    std::array<u8, 0x10> kirk_metadata{};
    std::memcpy(kirk_metadata.data(), cmd1_out.data() + 0x70u, 0x10u);

    // 5. Compute Type 2 header SHA-1 over tag + xorbuf[0..0x0F] + empty + id + kirkHeader + kirkMetadata + prxHeader.
    SHA_CTX sha_ctx;
    SHAInit(&sha_ctx);
    SHAUpdate(&sha_ctx, tag_bytes.data(), static_cast<int>(tag_bytes.size()));
    SHAUpdate(&sha_ctx, xorbuf.data(), 0x10);
    SHAUpdate(&sha_ctx, empty_bytes.data(), static_cast<int>(empty_bytes.size()));
    SHAUpdate(&sha_ctx, plain_id.data(), static_cast<int>(plain_id.size()));
    SHAUpdate(&sha_ctx, plain_kirk_header.data(), static_cast<int>(plain_kirk_header.size()));
    SHAUpdate(&sha_ctx, kirk_metadata.data(), static_cast<int>(kirk_metadata.size()));
    SHAUpdate(&sha_ctx, prx_header.data(), static_cast<int>(prx_header.size()));
    std::array<u8, 0x14> plain_sha1{};
    SHAFinal(plain_sha1.data(), &sha_ctx);

    // 6. Invert PRXType2::decrypt(0x5D) which runs kirk7 over {id[0x10], sha1[0x14], kirkHeader[0x3C]}.
    std::array<u8, 0x60> enc_block{};
    std::memcpy(enc_block.data(), plain_id.data(), 0x10u);
    std::memcpy(enc_block.data() + 0x10u, plain_sha1.data(), 0x14u);
    std::memcpy(enc_block.data() + 0x24u, plain_kirk_header.data(), 0x3Cu);
    kirk4(enc_block.data(), enc_block.data(), enc_block.size(), kKeyCode);

    std::array<u8, 0x40> enc_kirk_header{};
    std::memcpy(enc_kirk_header.data(), enc_block.data() + 0x24u, 0x3Cu);
    std::memcpy(enc_kirk_header.data() + 0x3Cu, plain_kirk_header.data() + 0x3Cu, 0x04u);

    // 7. Assemble final Type 2 ~PSP PRX file.
    std::vector<std::uint8_t> prx(total_prx_size, 0u);
    std::memcpy(prx.data(), prx_header.data(), 0x80u);
    std::memcpy(prx.data() + 0x80u, enc_kirk_header.data(), 0x30u);
    std::memcpy(prx.data() + 0xB0u, kirk_metadata.data(), 0x10u);
    std::memcpy(prx.data() + 0xC0u, enc_kirk_header.data() + 0x30u, 0x10u);
    std::memcpy(prx.data() + 0xD0u, tag_bytes.data(), 4u);
    std::memcpy(prx.data() + 0x12Cu, enc_block.data() + 0x10u, 0x14u);
    std::memcpy(prx.data() + 0x140u, enc_block.data(), 0x10u);
    std::memcpy(prx.data() + 0x150u, cmd1_out.data() + sizeof(KIRK_CMD1_HEADER) + 0x80u, plain_payload.size());
    return prx;
}

void test_eboot_decryptor() {
    // 1. Bounds & negative validation cases.
    {
        const std::vector<std::uint8_t> empty;
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(empty, "empty.bin");
        assert(!res.ok);
        assert(res.status_code == "INPUT_EMPTY");
    }
    {
        const std::array<std::uint8_t, 3> tiny = {0x7Eu, 'P', 'S'};
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(tiny, "tiny.bin");
        assert(!res.ok);
        assert(res.status_code == "INPUT_TOO_SMALL");
    }
    {
        std::vector<std::uint8_t> short_psp(0x100u, 0u);
        short_psp[0] = 0x7Eu;
        short_psp[1] = 'P';
        short_psp[2] = 'S';
        short_psp[3] = 'P';
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(short_psp, "short_psp.bin");
        assert(!res.ok);
        assert(res.status_code == "INPUT_TOO_SMALL");
    }
    {
        std::vector<std::uint8_t> bad_magic(0x200u, 0xCCu);
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(bad_magic, "bad_magic.bin");
        assert(!res.ok);
        assert(res.status_code == "UNSUPPORTED_MAGIC");
    }
    {
        // Truncated ELF.
        std::vector<std::uint8_t> short_elf(32u, 0u);
        short_elf[0] = 0x7Fu;
        short_elf[1] = 'E';
        short_elf[2] = 'L';
        short_elf[3] = 'F';
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(short_elf, "short.elf");
        assert(!res.ok);
        assert(res.status_code == "TRUNCATED_ELF");
    }

    // Build a valid 64-byte synthetic MIPS32 little-endian ELF payload.
    std::vector<std::uint8_t> plain_elf(64u, 0u);
    plain_elf[0] = 0x7Fu;
    plain_elf[1] = 'E';
    plain_elf[2] = 'L';
    plain_elf[3] = 'F';
    plain_elf[4] = 1u; // ELFCLASS32
    plain_elf[5] = 1u; // ELFDATA2LSB
    plain_elf[6] = 1u; // EV_CURRENT
    plain_elf[16] = 2u; // ET_EXEC
    plain_elf[18] = 8u; // EM_MIPS
    plain_elf[20] = 1u; // EV_CURRENT
    plain_elf[24] = 0x00u;
    plain_elf[25] = 0x40u;
    plain_elf[26] = 0x80u;
    plain_elf[27] = 0x08u; // e_entry = 0x08804000
    for (std::size_t i = 52u; i < plain_elf.size(); ++i) {
        plain_elf[i] = static_cast<std::uint8_t>(i ^ 0x5Au);
    }

    // 2. Already-decrypted ELF pass-through.
    {
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(plain_elf, "plain.elf");
        assert(res.ok);
        assert(res.already_decrypted);
        assert(res.status_code == "ALREADY_DECRYPTED_ELF");
        assert(res.valid_elf_magic);
        assert(res.elf_is_mips);
        assert(res.elf_entry_point == 0x08804000u);
        assert(res.decrypted_size == plain_elf.size());
        assert(res.output_bytes == plain_elf);
        assert(res.output_sha256.size() == 64u);
    }

    // 3. Synthetic Type 2 PRX (tag 0xD91613F0) round-trip decryption through verbatim pspDecryptPRX().
    const auto synthetic_prx = build_synthetic_type2_prx_D91613F0(plain_elf);
    {
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(synthetic_prx, "synthetic_type2.prx");
        assert(res.ok);
        assert(!res.already_decrypted);
        assert(res.status_code == "DECRYPTED_ELF_VERIFIED");
        assert(res.tag == 0xD91613F0u);
        assert(res.module_name == "mgp_main");
        assert(res.declared_elf_size == plain_elf.size());
        assert(res.prx_decrypt_return_code == static_cast<int>(plain_elf.size()));
        assert(res.decrypted_size == plain_elf.size());
        assert(res.valid_elf_magic);
        assert(!res.gzip_compressed_output);
        assert(res.elf_is_mips);
        assert(res.elf_machine == 8u);
        assert(res.elf_entry_point == 0x08804000u);
        assert(res.output_bytes == plain_elf);
        assert(res.output_sha256.size() == 64u);

        const std::string json = pw::kernel::eboot_decrypt_result_to_json(res);
        assert(json.find("\"ok\":true") != std::string::npos);
        assert(json.find("\"statusCode\":\"DECRYPTED_ELF_VERIFIED\"") != std::string::npos);
        assert(json.find("\"tagHex\":\"0xD91613F0\"") != std::string::npos);

        const std::string text = pw::kernel::format_eboot_decrypt_report_text(res);
        assert(text.find("0xD91613F0") != std::string::npos);
        assert(text.find("7F 45 4C 46") != std::string::npos);
    }

    // 4. Negative PRX header / payload integrity checks derived from synthetic_prx.
    {
        auto bad_comp = synthetic_prx;
        write_le32_iso(bad_comp, 0xB0u, 0u);
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(bad_comp, "zero_comp.prx");
        assert(!res.ok);
        assert(res.status_code == "INVALID_COMP_SIZE");
    }
    {
        auto bad_off = synthetic_prx;
        write_le32_iso(bad_off, 0xB4u, 0x00100000u);
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(bad_off, "bad_offset.prx");
        assert(!res.ok);
        assert(res.status_code == "INVALID_DATA_OFFSET");
    }
    {
        auto trunc_payload = synthetic_prx;
        write_le32_iso(trunc_payload, 0xB0u, 4096u);
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(trunc_payload, "trunc_payload.prx");
        assert(!res.ok);
        assert(res.status_code == "TRUNCATED_PRX_PAYLOAD");
    }
    {
        auto unknown_tag = synthetic_prx;
        write_le32_iso(unknown_tag, 0xD0u, 0xDEADBEEFu);
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(unknown_tag, "unknown_tag.prx");
        assert(!res.ok);
        assert(res.status_code == "PRX_DECRYPT_FAILED");
        assert(res.prx_decrypt_return_code == -1);
    }
    {
        // Tampering the PRX header SHA-1 must fail header verification across all PRX types (-3).
        auto tampered_header = synthetic_prx;
        tampered_header[0x12Cu] ^= 0xFFu;
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(tampered_header, "tampered_header.prx");
        assert(!res.ok);
        assert(res.status_code == "PRX_DECRYPT_FAILED");
        assert(res.prx_decrypt_return_code == -3);
    }
    {
        // Tampering the encrypted payload breaks Type 2 CMAC; even if pspDecryptPRX() falls through
        // to Type 6 (where libkirk skips ECDSA by default), ELF magic verification must reject it.
        auto tampered_payload = synthetic_prx;
        tampered_payload[0x150u] ^= 0xFFu;
        const auto res = pw::kernel::decrypt_eboot_prx_bytes(tampered_payload, "tampered.prx");
        assert(!res.ok);
        assert(!res.valid_elf_magic);
        assert(res.status_code == "INVALID_ELF_MAGIC" || res.status_code == "PRX_DECRYPT_FAILED");
    }

#if !defined(_WIN32)
    // 5. End-to-end FD-based ISO extraction + PRX decryption + atomic ELF write to private storage.
    {
        const auto tmp_dir = std::filesystem::temp_directory_path() / "pw_eboot_decrypt_unit_tests";
        std::filesystem::remove_all(tmp_dir);
        std::filesystem::create_directories(tmp_dir);

        const auto iso_bytes = build_synthetic_iso_with_eboot(&synthetic_prx);
        const auto iso_path = tmp_dir / "synthetic_pw.iso";
        {
            std::ofstream out(iso_path, std::ios::binary);
            out.write(reinterpret_cast<const char *>(iso_bytes.data()),
                      static_cast<std::streamsize>(iso_bytes.size()));
        }

        const int fd = ::open(iso_path.c_str(), O_RDONLY);
        assert(fd >= 0);
        assert(::lseek(fd, 512, SEEK_SET) == 512);

        const auto out_elf_path = tmp_dir / "runtime" / "EBOOT_decrypted.elf";
        const auto res = pw::kernel::decrypt_iso_eboot_from_fd(fd, "synthetic_pw.iso", out_elf_path);
        // Caller's FD offset must be untouched (IsoImage::from_fd uses dup + pread).
        assert(::lseek(fd, 0, SEEK_CUR) == 512);
        ::close(fd);

        assert(res.ok);
        assert(res.valid_elf_magic);
        assert(res.wrote_output_file);
        assert(res.output_path == out_elf_path.string());
        assert(std::filesystem::exists(out_elf_path));

        std::ifstream elf_in(out_elf_path, std::ios::binary);
        std::vector<std::uint8_t> disk_bytes(
            (std::istreambuf_iterator<char>(elf_in)),
            std::istreambuf_iterator<char>());
        assert(disk_bytes == plain_elf);

        std::filesystem::remove_all(tmp_dir);
    }
#endif
}

} // namespace

int main() {
    test_aes128_fips197();
    test_savedata_crypto_and_store();
    test_psmf_demuxer();
    test_kernel_memory_and_media();
    test_iso_image_fd_operations();
    test_eboot_header_diagnostics();
    test_eboot_decryptor();
    std::cout << "pw_psp_kernel_tests: all tests passed.\n";
    return 0;
}
