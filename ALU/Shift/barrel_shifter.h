#ifndef BARREL_SHIFTER_C_H
#define BARREL_SHIFTER_C_H

#include <cstdint>

#include "common/common_functions.h"
#include "common/common_types.h"

namespace alu::shift{
    using common::types::bits_t;
    using common::types::bits_cal_result_t;
    using common::functions::mux;

    template<std::size_t SIZE>
    inline bits_cal_result_t<SIZE> logical_shift(const bits_t<SIZE>& operand1, const bits_t<SIZE>& operand2, const bits_t<3>& flags){
        //flags: left, sign, rotation.(3bits)
        int term = 1;
        std::size_t op2_idx = 0;
        bits_t<SIZE> result = operand1;

        while(term < static_cast<int>(SIZE)){
            bits_t<SIZE> temp;
            for(int i = 0; i < static_cast<int>(SIZE); i++){
                std::uint8_t left_bit = (i - term < 0) ? mux(0x00, result.get_bit(SIZE + i - term), flags.get_bit(0)) : result.get_bit(i - term);

                // 범위를 벗어나는 시프트이면 회전/부호/0 중 선택.
                // rotation이 set되어있으면 회전 값을 선택.
                // rotation이 set되지않았고 sign이 set되어있으면 msb를 선택
                // rotation과 sign이 모두 set되지 않았으면 0x00을 선택.
                std::uint8_t right_bit = (i + term >= static_cast<int>(SIZE))
                    ? mux(mux(0x00, operand1.get_msb(), flags.get_bit(1)), result.get_bit(i + term - SIZE), flags.get_bit(0))
                    : result.get_bit(i + term);
                std::uint8_t in2 = mux(right_bit, left_bit, flags.get_bit(2)) & 0x01;
                std::uint8_t in1 = result.get_bit(i);

                temp.set_bit(i, mux(in1, in2, operand2.get_bit(op2_idx)));
            }
            result = temp;
            op2_idx++;
            term *= 2;
        }

        std::uint8_t z = 0;
        for(std::size_t i = 0; i < SIZE; i++)
            z |= result.get_bit(i);
    
        bits_t<4> nzco;
        nzco.set_bit(common::types::n_offset, result.get_msb());
        nzco.set_bit(common::types::z_offset, !z);
        return {result, nzco};
    }
}

#endif
