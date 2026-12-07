// Unit tests for cooperative PSP kernel, savedata KIRK crypto/store, PSMF demuxer, and HLE.
#include "psp_runtime/hle/hle_common.hpp"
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
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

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

} // namespace

int main() {
    test_aes128_fips197();
    test_savedata_crypto_and_store();
    test_psmf_demuxer();
    test_kernel_memory_and_media();
    test_iso_image_fd_operations();
    std::cout << "pw_psp_kernel_tests: all tests passed.\n";
    return 0;
}
