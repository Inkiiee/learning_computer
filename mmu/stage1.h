#ifndef ARM64_STAGE1_MMU_H
#define ARM64_STAGE1_MMU_H

#include <cstdint>

#include "bus/memory_bus.h"

namespace mmu {
    inline constexpr std::uint64_t page_size = 4096;
    inline constexpr std::uint8_t no_fault = 0xff;
    inline constexpr std::uint8_t address_size_fault = 0x00;
    inline constexpr std::uint8_t external_abort = 0x10;
    inline constexpr std::uint8_t alignment_fault = 0x21;

    enum class Access { fetch, read, write };

    struct Translation {
        std::uint64_t physical_address = 0;
        std::uint8_t fault = no_fault;
        bool device = false;
    };

    class Stage1 {
    public:
        std::uint64_t sctlr = 0;
        std::uint64_t tcr = 0;
        std::uint64_t ttbr0 = 0;
        std::uint64_t ttbr1 = 0;
        std::uint64_t mair = 0;

        bool enabled() const { return (sctlr & 1) != 0; }
        bool alignment_check_enabled() const { return (sctlr & (1ULL << 1)) != 0; }

        Translation translate(const bus::MemoryBus& bus, std::uint64_t address, Access access, bool user) const {
            if (!enabled()) return {address};

            const bool upper = (address >> 63) != 0;
            const auto size_offset = static_cast<unsigned>((tcr >> (upper ? 16 : 0)) & 0x3f);
            const auto granule = (tcr >> (upper ? 30 : 14)) & 3;
            const auto ips = (tcr >> 32) & 7;
            constexpr unsigned physical_bits[] = {32, 36, 40, 42, 44, 48};
            if (size_offset < 16 || size_offset > 39 || granule != (upper ? 2 : 0) || ips >= 6) {
                return failure(address_size_fault, 0);
            }

            const auto va_bits = 64 - size_offset;
            // The offset takes 12 bits and each full table index takes nine.
            const unsigned first_level = 4 - (va_bits - 12 + 8) / 9;
            const auto high_bits = upper ? (~std::uint64_t{0} >> va_bits) : 0;
            if ((address >> va_bits) != high_bits) return failure(address_size_fault, first_level);
            if (tcr & (1ULL << (upper ? 23 : 7))) return failure(translation_fault, first_level);

            const unsigned root_index_bits = va_bits - level_shift(first_level);
            const auto root_entries = 1ULL << root_index_bits;
            const auto ttbr = upper ? ttbr1 : ttbr0;
            const auto physical_limit = 1ULL << physical_bits[ips];
            constexpr auto output_mask = ((1ULL << 48) - 1) & ~(page_size - 1);
            auto table_base = (ttbr & ((1ULL << 48) - 1)) & ~((root_entries * 8) - 1);
            std::uint64_t index_mask = root_entries - 1;
            std::uint64_t table_permissions = 0;
            const bool hierarchical_permissions = (tcr & (1ULL << (upper ? 42 : 41))) == 0;

            for (unsigned level = first_level; level <= 3; ++level) {
                if (table_base >= physical_limit) return failure(address_size_fault, level);
                const auto shift = level_shift(level);
                const auto entry = table_base + (((address >> shift) & index_mask) * 8);
                common::types::bits_t<64> value;
                if (!bus.contains_ram(entry, 8) || !bus.try_read(entry, 3, value)) {
                    return failure(external_abort_on_walk, level);
                }

                const auto descriptor = value.data;
                const auto type = descriptor & 3;
                if ((type & 1) == 0) return failure(translation_fault, level);
                if (level < 3 && type == 3) {
                    if (hierarchical_permissions) table_permissions |= descriptor;
                    table_base = descriptor & output_mask;
                    index_mask = 0x1ff;
                    continue;
                }
                if (level == 0 || (level == 3 && type != 3)) return failure(translation_fault, level);

                const auto offset_mask = (1ULL << shift) - 1;
                const auto physical_base = descriptor & output_mask;
                if ((physical_base & offset_mask) != 0) return failure(translation_fault, level);
                if (physical_base >= physical_limit) return failure(address_size_fault, level);
                if ((descriptor & (1ULL << 10)) == 0) return failure(access_flag_fault, level);

                const auto attr_index = (descriptor >> 2) & 7;
                const bool device = ((mair >> (attr_index * 8)) & 0xf0) == 0;
                if (!permits(descriptor, table_permissions, access, user, device)) {
                    return failure(permission_fault, level);
                }
                return {physical_base | (address & offset_mask), no_fault, device};
            }
            return failure(translation_fault, 3);
        }

    private:
        static constexpr std::uint8_t translation_fault = 0x04;
        static constexpr std::uint8_t access_flag_fault = 0x08;
        static constexpr std::uint8_t permission_fault = 0x0c;
        static constexpr std::uint8_t external_abort_on_walk = 0x14;

        static unsigned level_shift(unsigned level) { return 12 + (3 - level) * 9; }

        static Translation failure(std::uint8_t fault, unsigned level) {
            return {0, static_cast<std::uint8_t>(fault + level)};
        }

        bool permits(std::uint64_t descriptor, std::uint64_t table_permissions, Access access,
                     bool user, bool device) const {
            const bool user_access = (descriptor & (1ULL << 6)) && !(table_permissions & (1ULL << 61));
            const bool read_only = (descriptor & (1ULL << 7)) || (table_permissions & (1ULL << 62));
            if (access != Access::fetch) {
                return (!user || user_access) && (access != Access::write || !read_only);
            }

            const bool xn = (descriptor & (1ULL << (user ? 54 : 53)))
                || (table_permissions & (1ULL << (user ? 60 : 59)));
            const bool writable_here = !read_only && (!user || user_access);
            const bool user_writable_at_el1 = !user && !read_only && user_access;
            const bool writable_xn = user_writable_at_el1 || (writable_here && (sctlr & (1ULL << 19)));
            return !device && !xn && !writable_xn;
        }
    };
}

#endif
