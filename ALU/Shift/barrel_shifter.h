#ifndef BARREL_SHIFTER_C_H
#define BARREL_SHIFTER_C_H

#include <cstdint>

#include "common/common_functions.h"
#include "common/common_types.h"

namespace alu::shift{
    using common::types::bits_t;
    using common::functions::mux;

    template<std::size_t SIZE>
    inline bits_t<SIZE> logical_shift(const bits_t<SIZE>& operand1, const bits_t<SIZE>& operand2, std::uint8_t left){
        int term = 1;
        std::size_t op2_idx = SIZE >= 1 ? SIZE - 1 : 0;
        bits_t<SIZE> result = operand1;

        while(term < SIZE){
            bits_t<SIZE> temp{};
            for(int i=0; i < SIZE; i++){
                std::uint8_t left_bit = (i + term >= SIZE) ? 0x00 : (result[i + term] & 0x01);
                std::uint8_t right_bit = (i - term < 0) ? 0x00 : (result[i - term] & 0x01);
                std::uint8_t in2 = mux(right_bit, left_bit, left & 0x01) & 0x01;
                std::uint8_t in1 = result[i] & 0x01;

                temp[i] = mux(in1, in2, operand2[op2_idx] & 0x01);
            }
            result = temp;
            --op2_idx;
            term *= 2;
        }
        return result;
    }
}

#endif