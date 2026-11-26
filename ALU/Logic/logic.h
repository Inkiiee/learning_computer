#ifndef LOGIC_C_H
#define LOGIC_C_H

#include <cstdint>

#include "common/common_types.h"
#include "common/common_functions.h"

namespace alu::logic{
    using common::types::bits_t;
    using common::types::bits_cal_result_t;
    using common::functions::mux;

    inline static std::uint8_t bit_and(std::uint8_t a, std::uint8_t b){
        return a & b;
    }
    inline static std::uint8_t bit_or(std::uint8_t a, std::uint8_t b){
        return a | b;
    }
    inline static std::uint8_t bit_xor(std::uint8_t a, std::uint8_t b){
        return a ^ b;
    }
    inline static std::uint8_t bit_not(std::uint8_t a){
        return !a;
    }

    template<std::size_t SIZE>
    inline bits_cal_result_t<SIZE> logic_cal(const bits_t<SIZE>& operand1, const bits_t<SIZE>& operand2, const bits_t<3>& flags){
        // flags: not_op2, op0, op1
        bits_t<SIZE> result;
        for(std::size_t i = 0; i < SIZE; i++){
            std::uint8_t a = operand1.get_bit(i);

            // not_op2가 set이면 operand2를 반전
            std::uint8_t b = mux(operand2.get_bit(i), bit_not(operand2.get_bit(i)), flags.get_bit(2));
            result.set_bit(i,
                            mux(
                                mux(bit_and(a, b), bit_xor(a, b), flags.get_bit(1)), 
                                mux(bit_or(a, b), bit_not(a), flags.get_bit(1)), 
                                flags.get_bit(0)
                            )
                        );
        }

        std::uint8_t z = 0;
        for(int i=0; i < SIZE; i++)
            z |= result.get_bit(i);

        bits_t<4> nzco;
        nzco.set_bit(common::types::n_offset, result.get_msb());
        nzco.set_bit(common::types::z_offset, !z);
        return {result, nzco};
    }
}

#endif