#ifndef MEMORY_BUS_H
#define MEMORY_BUS_H

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <stdexcept>
#include <utility>

#include "Memory/ram.h"

namespace bus {
    class MemoryBus {
    public:
        using Ram = storage::memory::Ram;
        using ReadHandler = std::function<std::uint64_t(std::uint64_t offset, std::size_t bytes)>;
        using WriteHandler = std::function<void(std::uint64_t offset, std::size_t bytes, std::uint64_t value)>;

        enum class Access { read, write };

        explicit MemoryBus(std::size_t ram_bytes = Ram::default_size, std::uint64_t ram_base = 0)
            : ram_base_(ram_base), ram_(checked_ram_size(ram_base, ram_bytes)) {}

        Ram& ram() { return ram_; }
        const Ram& ram() const { return ram_; }

        bool map_mmio(std::uint64_t base, std::uint64_t bytes, ReadHandler read, WriteHandler write) {
            if (!valid_range(base, bytes) || (!read && !write)) return false;
            if (ranges_overlap(base, bytes, ram_base_, ram_.size())) return false;
            for (const auto& region : devices_) {
                if (ranges_overlap(base, bytes, region.base, region.bytes)) return false;
            }
            devices_.push_back({base, bytes, std::move(read), std::move(write)});
            return true;
        }

        bool contains_ram(std::uint64_t address, std::size_t bytes) const {
            return address >= ram_base_ && ram_.contains(address - ram_base_, bytes);
        }

        bool contains(std::uint64_t address, std::size_t bytes, Access access) const {
            if (bytes == 0) return false;
            if (contains_ram(address, bytes)) return true;
            const auto* device = find_device(address, bytes);
            if (!device) return false;
            return access == Access::read ? static_cast<bool>(device->read) : static_cast<bool>(device->write);
        }

        // size_code is the RAM encoding: 0=1 byte, 1=2 bytes, 2=4 bytes, 3=8 bytes.
        bool try_read(std::uint64_t address, std::uint8_t size_code, common::types::bits_t<64>& value) const {
            if (size_code > 3) return false;
            const std::size_t bytes = std::size_t{1} << size_code;
            if (contains_ram(address, bytes)) {
                value = ram_.read(address - ram_base_, size_code);
                return true;
            }
            const auto* device = find_device(address, bytes);
            if (!device || !device->read) return false;
            value = device->read(address - device->base, bytes) & byte_mask(bytes);
            return true;
        }

        bool try_write(std::uint64_t address, std::uint8_t size_code, common::types::bits_t<64> value) {
            if (size_code > 3) return false;
            const std::size_t bytes = std::size_t{1} << size_code;
            if (contains_ram(address, bytes)) {
                ram_.write(address - ram_base_, value, size_code);
                return true;
            }
            const auto* device = find_device(address, bytes);
            if (!device || !device->write) return false;
            device->write(address - device->base, bytes, value.data & byte_mask(bytes));
            return true;
        }

        bool try_fetch32(std::uint64_t address, common::types::bits_t<32>& instruction) const {
            if (!contains_ram(address, 4)) return false;
            instruction = ram_.read32(address - ram_base_);
            return true;
        }

        bool load_program(std::uint64_t address, const std::uint32_t* words, std::size_t count) {
            return address >= ram_base_ && ram_.load_program(address - ram_base_, words, count);
        }

    private:
        struct DeviceRegion {
            std::uint64_t base;
            std::uint64_t bytes;
            ReadHandler read;
            WriteHandler write;
        };

        static bool valid_range(std::uint64_t base, std::uint64_t bytes) {
            return bytes != 0 && bytes - 1 <= std::numeric_limits<std::uint64_t>::max() - base;
        }

        static std::size_t checked_ram_size(std::uint64_t base, std::size_t bytes) {
            if (bytes != 0 && !valid_range(base, bytes)) {
                throw std::invalid_argument("RAM range exceeds the physical address space");
            }
            return bytes;
        }

        static bool ranges_overlap(
            std::uint64_t first, std::uint64_t first_bytes, std::uint64_t second, std::uint64_t second_bytes
        ) {
            if (first_bytes == 0 || second_bytes == 0) return false;
            return first <= second ? second - first < first_bytes : first - second < second_bytes;
        }

        static std::uint64_t byte_mask(std::size_t bytes) {
            return std::numeric_limits<std::uint64_t>::max() >> (64 - 8 * bytes);
        }

        const DeviceRegion* find_device(std::uint64_t address, std::size_t bytes) const {
            for (const auto& device : devices_) {
                if (address < device.base) continue;
                const auto offset = address - device.base;
                if (offset < device.bytes && bytes <= device.bytes - offset) return &device;
            }
            return nullptr;
        }

        std::uint64_t ram_base_;
        Ram ram_;
        std::deque<DeviceRegion> devices_;
    };
}

#endif
