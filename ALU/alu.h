#ifndef ALU_C_H
#define ALU_C_H

#include <cstdint>

#include "ALU/Shift/barrel_shifter.h"
#include "ALU/Algebra/adder.h"
#include "ALU/Logic/logic.h"
#include "common/common_types.h"
#include "common/common_functions.h"

namespace alu{
    using common::functions::mux;
    using common::types::bits_t;
    using common::types::bits_adder_result_t;

    template <std::size_t SIZE>
    inline bits_t<SIZE> alu_cal(const bits_t<SIZE>& operand1, const bits_t<SIZE>& operand2, const bits_t<3>& op){
        bits_t<SIZE> result{};

        auto al_v = algebra::adder<SIZE>(operand1, operand2, op[2]).first;
        auto sh_v = shift::logical_shift(operand1, operand2, op[2]);
        auto lo_v = logic::logic_cal(operand1, operand2, bits_t<2>{op[1], op[2]});

        for(std::size_t i = 0; i < SIZE; i++){
            result[i] = mux(mux(al_v[i], sh_v[i], op[1]), lo_v[i], op[0]);
        }
        return result;
    } 
}

#endif