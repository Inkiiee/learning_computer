#ifndef BOOT_ARM64_LINUX_H
#define BOOT_ARM64_LINUX_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>

#include "Memory/ram.h"

namespace boot {
    class Arm64LinuxImage {
    public:
        static constexpr std::uint64_t ram_base = 0x40000000;
        static constexpr std::size_t ram_size = 1ULL << 30;
        static constexpr std::size_t dtb_region_size = 2ULL << 20;
        static constexpr std::uint64_t dtb_address = ram_base + ram_size - dtb_region_size;

        bool open(const std::string& image_path, const std::string& dtb_path, std::string& error) {
            std::array<std::uint8_t, 64> image_header{};
            if (!read_header(image_, image_path, "ARM64 Image", image_header, image_bytes_, error)) return false;
            if (load_le(image_header.data() + 56, 4) != 0x644d5241) {
                error = "Invalid ARM64 Image magic (expected an uncompressed ARM64 Image).";
                return false;
            }
            if ((load_le(image_header.data() + 24, 8) & 1) != 0) {
                error = "ARM64 Image must be little-endian.";
                return false;
            }

            const auto image_size = load_le(image_header.data() + 16, 8);
            // Pre-v3.17 kernels report image_size=0 and use the legacy load offset.
            image_offset_ = image_size == 0 ? 0x80000 : load_le(image_header.data() + 8, 8);
            if ((image_offset_ & 3) != 0) {
                error = "ARM64 Image entry is not 4-byte aligned.";
                return false;
            }
            constexpr auto space_before_dtb = dtb_address - ram_base;
            if (image_offset_ >= space_before_dtb || std::max(image_size, image_bytes_) > space_before_dtb - image_offset_) {
                error = "ARM64 Image does not fit in boot RAM before the DTB region.";
                return false;
            }

            std::array<std::uint8_t, 40> dtb_header{};
            std::uint64_t dtb_file_bytes;
            if (!read_header(dtb_, dtb_path, "DTB", dtb_header, dtb_file_bytes, error)) return false;
            if (load_be32(dtb_header.data()) != 0xd00dfeed) {
                error = "Invalid DTB magic.";
                return false;
            }
            dtb_bytes_ = load_be32(dtb_header.data() + 4);
            if (dtb_bytes_ < dtb_header.size() || dtb_bytes_ > dtb_region_size || dtb_bytes_ > dtb_file_bytes) {
                error = "DTB total size is invalid, exceeds 2 MiB, or exceeds the file size.";
                return false;
            }

            const auto structure = load_be32(dtb_header.data() + 8);
            const auto strings = load_be32(dtb_header.data() + 12);
            const auto reserve = load_be32(dtb_header.data() + 16);
            const auto version = load_be32(dtb_header.data() + 20);
            const auto compatible_version = load_be32(dtb_header.data() + 24);
            const auto strings_size = load_be32(dtb_header.data() + 32);
            const auto structure_size = load_be32(dtb_header.data() + 36);
            if (version < 17 || compatible_version > 17 || reserve < dtb_header.size() || (reserve & 7) != 0 ||
                (structure & 3) != 0 || structure < reserve || structure - reserve < 16 ||
                strings > dtb_bytes_ || structure > strings || structure_size < 4 || (structure_size & 3) != 0 ||
                structure_size > strings - structure || strings_size > dtb_bytes_ - strings) {
                error = "Invalid or unsupported DTB header layout (expected version 17 compatibility).";
                return false;
            }
            return true;
        }

        std::uint64_t entry() const { return ram_base + image_offset_; }

        bool load_into(storage::memory::Ram& ram, std::string& error) {
            if (!copy_to_ram(image_, ram, image_offset_, image_bytes_)) {
                error = "Failed to load ARM64 Image into boot RAM.";
                return false;
            }
            if (!copy_to_ram(dtb_, ram, dtb_address - ram_base, dtb_bytes_)) {
                error = "Failed to load DTB into boot RAM.";
                return false;
            }
            return true;
        }

    private:
        static std::uint64_t load_le(const std::uint8_t* bytes, std::size_t width) {
            std::uint64_t value = 0;
            for (std::size_t i = 0; i < width; ++i) value |= std::uint64_t{bytes[i]} << (8 * i);
            return value;
        }

        static std::uint32_t load_be32(const std::uint8_t* bytes) {
            std::uint32_t value = 0;
            for (std::size_t i = 0; i < 4; ++i) value = (value << 8) | bytes[i];
            return value;
        }

        template <std::size_t Size>
        static bool read_header(std::ifstream& file, const std::string& path, const std::string& kind,
                                std::array<std::uint8_t, Size>& header, std::uint64_t& size, std::string& error) {
            file.open(path, std::ios::binary | std::ios::ate);
            if (!file) {
                error = "Failed to open " + kind + ": " + path;
                return false;
            }
            const auto end = file.tellg();
            if (end < static_cast<std::streamoff>(header.size())) {
                error = kind + " header is truncated.";
                return false;
            }
            size = static_cast<std::uint64_t>(static_cast<std::streamoff>(end));
            file.seekg(0);
            if (!file.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()))) {
                error = "Failed to read " + kind + " header.";
                return false;
            }
            return true;
        }

        static bool copy_to_ram(std::ifstream& file, storage::memory::Ram& ram, std::uint64_t offset,
                                std::uint64_t bytes) {
            if (offset > ram.size() || bytes > ram.size() - offset) return false;
            file.seekg(0);
            std::array<std::uint8_t, 64 * 1024> buffer;
            while (bytes != 0) {
                const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(bytes, buffer.size()));
                if (!file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(count)) ||
                    !ram.load_bytes(offset, buffer.data(), count)) return false;
                offset += count;
                bytes -= count;
            }
            return true;
        }

        std::ifstream image_;
        std::ifstream dtb_;
        std::uint64_t image_offset_ = 0;
        std::uint64_t image_bytes_ = 0;
        std::uint64_t dtb_bytes_ = 0;
    };
}

#endif
