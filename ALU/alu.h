#ifndef ALU_C_H
#define ALU_C_H

#include <cstdint>

#include "ALU/Shift/barrel_shifter.h"
#include "ALU/Algebra/adder.h"
#include "ALU/Logic/logic.h"
#include "ALU/BitManip/bit_manip.h"
#include "common/common_types.h"
#include "common/common_functions.h"

namespace alu{
    using common::functions::mux;
    using common::types::bits_t;
    using common::types::bits_cal_result_t;

    template <std::size_t SIZE>
    inline bits_cal_result_t<SIZE> alu_cal(const bits_t<SIZE>& operand1, const bits_t<SIZE>& operand2, const bits_t<5>& op){
        auto al_v = algebra::adder<SIZE>(operand1, operand2, bits_t<3>(op.data));
        auto sh_v = shift::logical_shift(operand1, operand2, bits_t<3>(op.data));
        auto lo_v = logic::logic_cal(operand1, operand2, bits_t<3>(op.data));
        auto bm_v = bit_manip::bit_manip_cal<SIZE>(operand1, bits_t<3>(op.data));

        bits_t<SIZE> result;
        for(std::size_t i = 0; i < SIZE; i++){
            std::uint8_t al_b = al_v.first.get_bit(i);
            std::uint8_t sh_b = sh_v.first.get_bit(i);
            std::uint8_t lo_b = lo_v.first.get_bit(i);
            std::uint8_t bm_b = bm_v.first.get_bit(i);
            result.set_bit(i, mux(mux(al_b, sh_b, op.get_bit(3)), mux(lo_b, bm_b, op.get_bit(3)), op.get_bit(4)));
        }

        bits_t<4> nzco;
        for(std::size_t i = 0; i < 4; i++){
            std::uint8_t al_nzco = al_v.second.get_bit(i);
            std::uint8_t sh_nzco = sh_v.second.get_bit(i);
            std::uint8_t lo_nzco = lo_v.second.get_bit(i);
            std::uint8_t bm_nzco = bm_v.second.get_bit(i);
            nzco.set_bit(i, mux(mux(al_nzco, sh_nzco, op.get_bit(3)), mux(lo_nzco, bm_nzco, op.get_bit(3)), op.get_bit(4)));
        }
        return {result, nzco};
    }
}

#endif