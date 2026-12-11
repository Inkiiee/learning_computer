#ifndef BIT_MANIP_C_H
#define BIT_MANIP_C_H

#include <cstdint>
#include <cstddef>

#include "ALU/Algebra/adder.h"
#include "common/common_functions.h"
#include "common/common_types.h"

namespace alu::bit_manip{
    using common::types::bits_t;
    using common::types::bits_cal_result_t;
    using common::functions::mux;
    using common::functions::mux8;

    template <std::size_t SIZE>
    inline bits_cal_result_t<SIZE> bit_manip_cal(const bits_t<SIZE>& operand, const bits_t<3>& flags){
        // flags (3bits):
        // 000 = RBIT  (비트 역순)
        // 001 = REV16 (16비트 하프워드 내 바이트 스왑)
        // 010 = REV32 (32비트 워드 내 바이트 스왑, 32비트 모드에서는 REV)
        // 011 = REV   (64비트 전체 바이트 스왑)
        // 100 = CLZ   (선행 0 비트 개수)
        // 101 = CLS   (MSB와 동일한 선행 부호 비트 개수, MSB 제외)

        bits_t<SIZE> rbit_res;
        for(std::size_t i = 0; i < SIZE; i++){
            rbit_res.set_bit(i, operand.get_bit(SIZE - 1 - i));
        }

        bits_t<SIZE> rev16_res;
        if constexpr (SIZE >= 16 && (SIZE % 16 == 0)){
            for(std::size_t i = 0; i < SIZE; i++){
                rev16_res.set_bit(i, operand.get_bit(i ^ 8));
            }
        }

        bits_t<SIZE> rev32_res;
        if constexpr (SIZE >= 32 && (SIZE % 32 == 0)){
            for(std::size_t i = 0; i < SIZE; i++){
                rev32_res.set_bit(i, operand.get_bit(i ^ 24));
            }
        }

        bits_t<SIZE> rev64_res;
        if constexpr (SIZE == 64){
            for(std::size_t i = 0; i < SIZE; i++){
                rev64_res.set_bit(i, operand.get_bit(i ^ 56));
            }
        }

        // CLZ: MSB부터 첫 1이 나오기 전까지의 0 개수
        std::uint8_t seen_clz = 0;
        bits_t<7> clz_cnt(0);
        for(std::size_t k = 0; k < SIZE; k++){
            std::size_t idx = SIZE - 1 - k;
            seen_clz |= operand.get_bit(idx);
            bits_t<7> inc = algebra::adder<7>(clz_cnt, bits_t<7>(1), bits_t<3>(0)).first;
            for(std::size_t b = 0; b < 7; b++){
                clz_cnt.set_bit(b, mux(inc.get_bit(b), clz_cnt.get_bit(b), seen_clz));
            }
        }
        bits_t<SIZE> clz_res(clz_cnt.data);

        // CLS: MSB 다음 비트부터 MSB와 다른 비트가 나오기 전까지의 연속 개수
        std::uint8_t msb = operand.get_msb();
        std::uint8_t seen_cls = 0;
        bits_t<7> cls_cnt(0);
        for(std::size_t k = 1; k < SIZE; k++){
            std::size_t idx = SIZE - 1 - k;
            seen_cls |= (operand.get_bit(idx) ^ msb);
            bits_t<7> inc = algebra::adder<7>(cls_cnt, bits_t<7>(1), bits_t<3>(0)).first;
            for(std::size_t b = 0; b < 7; b++){
                cls_cnt.set_bit(b, mux(inc.get_bit(b), cls_cnt.get_bit(b), seen_cls));
            }
        }
        bits_t<SIZE> cls_res(cls_cnt.data);

        bits_t<SIZE> result;
        std::uint8_t z = 0;
        for(std::size_t i = 0; i < SIZE; i++){
            bits_t<8> candidates;
            candidates.set_bit(0, rbit_res.get_bit(i));
            candidates.set_bit(1, rev16_res.get_bit(i));
            candidates.set_bit(2, rev32_res.get_bit(i));
            candidates.set_bit(3, rev64_res.get_bit(i));
            candidates.set_bit(4, clz_res.get_bit(i));
            candidates.set_bit(5, cls_res.get_bit(i));

            std::uint8_t bit = mux8(candidates, flags);
            result.set_bit(i, bit);
            z |= bit;
        }

        bits_t<4> nzco;
        nzco.set_bit(common::types::n_offset, result.get_msb());
        nzco.set_bit(common::types::z_offset, !z);
        return {result, nzco};
    }
}

#endif
