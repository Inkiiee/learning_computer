#ifndef BYTE_ADDER_C_H
#define BYTE_ADDER_C_H

#include <cstdint>
#include <utility>

#include "common/common_types.h"
#include "common/common_functions.h"

namespace alu::algebra{
    using common::types::bits_cal_result_t;
    using common::types::bits_t;
    using common::functions::mux;

    inline static std::uint8_t full_adder_bit(std::uint8_t a, std::uint8_t b, std::uint8_t c){
        auto xor_a_b = a ^ b;
        return (((a & b) | (xor_a_b & c)) << 1) | (xor_a_b ^ c);
    }

    template <std::size_t SIZE>
    inline bits_cal_result_t<SIZE> adder(const bits_t<SIZE>& a, const bits_t<SIZE>& b, const bits_t<3>& flags){
        // flags: sub, with_carry, pre_c
        bits_t<SIZE> result;
        std::uint8_t s = flags.get_bit(2);
        std::uint8_t z = 0x00;
        std::uint8_t c = mux(s, flags.get_bit(0), flags.get_bit(1));

        const std::uint8_t msb_a = a.get_msb();
        const std::uint8_t msb_b = b.get_msb() ^ s;
        for(std::size_t i=0; i < SIZE; i++){
            auto r = full_adder_bit(a.get_bit(i), (b.get_bit(i) ^ s), c);
            result.set_bit(i, r & 0x01);
            c = (r >> 1) & 0x01;
            z |= result.get_bit(i);
        }
        
        std::uint8_t o = (!(msb_a ^ msb_b)) & (msb_a ^ result.get_msb());
        bits_t<4> nzco;
        nzco.set_bit(common::types::n_offset, result.get_msb());
        nzco.set_bit(common::types::z_offset, !z);
        nzco.set_bit(common::types::c_offset, c);
        nzco.set_bit(common::types::o_offset, o);
        return {result, nzco};
    }
}

#endif
