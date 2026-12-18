#ifndef RAM_C_H
#define RAM_C_H

#include <cstdint>
#include <cstddef>
#include <vector>
#include <algorithm>

#include "common/common_types.h"

namespace storage::memory{
    using common::types::bits_t;

    // 단순 바이트 배열 기반 Little-Endian RAM
    class Ram{
    public:
        static constexpr std::size_t default_size = 64 * 1024; // 64KB

        explicit Ram(std::size_t byte_size = default_size)
            : mem_(byte_size, 0) {}

        inline std::size_t size() const { return mem_.size(); }

        inline bool contains(std::uint64_t addr, std::size_t bytes) const {
            return addr <= mem_.size() && bytes <= mem_.size() - static_cast<std::size_t>(addr);
        }

        inline void clear(){
            std::fill(mem_.begin(), mem_.end(), static_cast<std::uint8_t>(0));
        }

        // size_code: 0=1B, 1=2B, 2=4B, 3=8B (Little-Endian, zero-extended)
        inline bits_t<64> read(std::uint64_t addr, std::uint8_t size_code) const {
            const std::size_t bytes = std::size_t{1} << (size_code & 0x03);
            if(!contains(addr, bytes)){
                return bits_t<64>(0);
            }
            std::uint64_t val = 0;
            for(std::size_t i = 0; i < bytes; i++){
                val |= static_cast<std::uint64_t>(mem_[static_cast<std::size_t>(addr) + i]) << (i * 8);
            }
            return bits_t<64>(val);
        }

        inline void write(std::uint64_t addr, const bits_t<64>& data, std::uint8_t size_code, std::uint8_t enable = 0x01){
            if((enable & 0x01) == 0) return;
            const std::size_t bytes = std::size_t{1} << (size_code & 0x03);
            if(!contains(addr, bytes)){
                return;
            }
            for(std::size_t i = 0; i < bytes; i++){
                mem_[static_cast<std::size_t>(addr) + i] = static_cast<std::uint8_t>((data.data >> (i * 8)) & 0xFFULL);
            }
        }

        inline bits_t<8>  read8(std::uint64_t addr)  const { return bits_t<8>(read(addr, 0).data); }
        inline bits_t<16> read16(std::uint64_t addr) const { return bits_t<16>(read(addr, 1).data); }
        inline bits_t<32> read32(std::uint64_t addr) const { return bits_t<32>(read(addr, 2).data); }
        inline bits_t<64> read64(std::uint64_t addr) const { return read(addr, 3); }

        inline void write8(std::uint64_t addr, std::uint8_t val)   { write(addr, bits_t<64>(val), 0, 1); }
        inline void write16(std::uint64_t addr, std::uint16_t val) { write(addr, bits_t<64>(val), 1, 1); }
        inline void write32(std::uint64_t addr, std::uint32_t val) { write(addr, bits_t<64>(val), 2, 1); }
        inline void write64(std::uint64_t addr, std::uint64_t val) { write(addr, bits_t<64>(val), 3, 1); }

        inline bool load_bytes(std::uint64_t addr, const std::uint8_t* bytes, std::size_t count){
            if(!contains(addr, count) || (count != 0 && bytes == nullptr)) return false;
            if(count != 0) std::copy_n(bytes, count, mem_.data() + static_cast<std::size_t>(addr));
            return true;
        }

        // 모든 명령어가 RAM에 들어갈 때만 적재한다.
        inline bool load_program(std::uint64_t base_addr, const std::uint32_t* instructions, std::size_t count){
            constexpr std::size_t instruction_bytes = 4;
            if(!contains(base_addr, 0) || (count != 0 && instructions == nullptr)) return false;
            const auto available = size() - static_cast<std::size_t>(base_addr);
            if(count > available / instruction_bytes) return false;

            for(std::size_t i = 0; i < count; i++){
                write32(base_addr + i * instruction_bytes, instructions[i]);
            }
            return true;
        }

        template <std::size_t N>
        inline bool load_program(std::uint64_t base_addr, const std::uint32_t (&instructions)[N]){
            return load_program(base_addr, instructions, N);
        }

        inline bool load_program(std::uint64_t base_addr, const std::vector<std::uint32_t>& instructions){
            return load_program(base_addr, instructions.data(), instructions.size());
        }

    private:
        std::vector<std::uint8_t> mem_;
    };
}

#endif
