#ifndef LOGIC_C_H
#define LOGIC_C_H

#include <cstdint>

#include "common/common_types.h"
#include "common/common_functions.h"

namespace alu::logic{
    using common::types::bits_t;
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
    inline bits_t<SIZE> logic_cal(const bits_t<SIZE>& operand1, const bits_t<SIZE>& operand2, const bits_t<2>& op){
        bits_t<SIZE> result{};
        for(std::size_t i = 0; i < SIZE; i++){
            std::uint8_t a = operand1[i] & 0x01;
            std::uint8_t b = operand2[i] & 0x01;

            result[i] = mux(
                            mux(bit_and(a, b), bit_xor(a, b), op[0] & 0x01), 
                            mux(bit_or(a, b), bit_not(a), op[0] & 0x01), 
                            op[1] & 0x01
                        );
        }
        return result;
    }
}

#endif