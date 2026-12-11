#ifndef COMMON_TYPE_C_H
#define COMMON_TYPE_C_H

#include <cstdint>
#include <cstddef>
#include <utility>

namespace common::types{
    constexpr inline std::uint8_t n_offset = 3;
    constexpr inline std::uint8_t z_offset = 2; 
    constexpr inline std::uint8_t c_offset = 1;
    constexpr inline std::uint8_t o_offset = 0;

    template <std::size_t SIZE>
    struct bits_t{
        static_assert(SIZE >= 1 && SIZE <= 64, "SIZE must be between 1 and 64");

        static constexpr std::size_t bit_count = SIZE;
        static constexpr std::uint64_t mask = (~std::uint64_t{0}) >> (64 - SIZE);

        std::uint64_t data = 0;
        inline void set_bit(std::size_t b, std::uint8_t val){
            if(b >= SIZE) return;
            data ^= (((data >> b) & 0x01) << b);
            data |= ((static_cast<std::uint64_t>(val & 0x01)) << b);
        }
        inline std::uint8_t get_bit(std::size_t b) const {
            if(b >= SIZE) return 0x00;
            return (data >> b) & 0x01;
        }
        inline std::uint8_t get_msb() const {
            return (data >> (SIZE - 1)) & 0x01;
        }

        bits_t(): data{0} {}
        bits_t(std::uint64_t d): data{d & mask} {}
    };

    template<std::size_t SIZE>
    using bits_cal_result_t = std::pair<bits_t<SIZE>, bits_t<4>>; // second is flags
}

#endif