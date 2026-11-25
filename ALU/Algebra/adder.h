#ifndef BYTE_ADDER_C_H
#define BYTE_ADDER_C_H

#include <cstdint>
#include <utility>

#include "common/common_types.h"

namespace alu::algebra{
    using common::types::bits_adder_result_t;
    using common::types::bits_t;

    constexpr inline std::uint8_t n_offset = 3;
    constexpr inline std::uint8_t z_offset = 2; 
    constexpr inline std::uint8_t c_offset = 1;
    constexpr inline std::uint8_t o_offset = 0;

    constexpr inline std::uint8_t n_flag = 0x01 << n_offset;   // negative flag
    constexpr inline std::uint8_t z_flag = 0x01 << z_offset;   // zero flag
    constexpr inline std::uint8_t c_flag = 0x01 << c_offset;   // carry flag
    constexpr inline std::uint8_t o_flag = 0x01 << o_offset;   // overflow flag

    inline static std::uint8_t full_adder_bit(std::uint8_t a, std::uint8_t b, std::uint8_t c){
        auto xor_a_b = a ^ b;
        return (((a & b) | (xor_a_b & c)) << 1) | (xor_a_b ^ c);
    }

    template <std::size_t SIZE>
    inline bits_adder_result_t<SIZE> adder(const bits_t<SIZE>& a, const bits_t<SIZE>& b, const std::uint8_t sub){
        bits_t<SIZE> result{};
        std::uint8_t s = (sub & 0x01);
        std::uint8_t z = 0x00;
        std::uint8_t c = s;

        const std::uint8_t msb_a = a[0] & 0x01;
        const std::uint8_t msb_b = (b[0] & 0x01) ^ s;
        for(std::size_t i=SIZE; i != 0;){
            --i;
            auto r = full_adder_bit((a[i] & 0x01), (b[i] & 0x01) ^ s, c);
            result[i] = r & 0x01;
            c = (r >> 1) & 0x01;
            z |= result[i];
        }
        
        std::uint8_t o = (!(msb_a ^ msb_b)) & (msb_a ^ result[0]);
        std::uint8_t flags = (result[0] << n_offset) | ((!z) << z_offset) | ((c ^ s) << c_offset) | (o << o_offset);
        return {result, flags};
    }
}

#endif