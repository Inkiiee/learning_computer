#ifndef ARM_64_CU_C_H
#define ARM_64_CU_C_H

#include <cstdint>

#include "common/common_functions.h"
#include "common/common_types.h"
#include "Register/D_flip_flop/flip_flop.h"

namespace cu::arm64{
    using common::types::bits_t;
    using common::types::bits_cal_result_t;
    using common::functions::mux;
    using storage::flip_flop_memory::BitsRegister;
    using common::functions::dmux32;
    using common::functions::mux32;

    struct cu_result_t{
        bits_t<64> op1;
        bits_t<64> op2;
        bits_t<16> options;
    };

    class Arm64Cu{
        inline bits_t<32> fetch(){
            bits_t<32> command;
            return command;
        }

        inline cu_result_t decode(const bits_t<32>& command){
            //28~25까지 모두 0이면 RESERVED / SVE
            //27번째 비트가 0이고 26번째 비트가 0이면 imm
            //27번째 비트가 0이고 26번째 비트가 1이면 branch/system
            //27번째 비트가 1이고 25번째가 0이면 Loads & Stores
            //27번째 비트가 1이고 25번째가 1이고 26번째가 0이면 Data Processing(REG)
            //27번째 비트가 1이고 25번째가 1이고 26번째가 1이면 FP & SIMD

            auto decoded0 = reserved_decode(command);
            auto decoded1 = imm_decode(command);
            auto decoded2 = branch_system_decode(command);
            auto decoded3 = loads_and_store_decode(command);
            auto decoded4 = data_processing_decode(command);
            auto decoded5 = fp_simd_decode(command);

            std::uint8_t bit28 = command.get_bit(28);
            std::uint8_t bit27 = command.get_bit(27);
            std::uint8_t bit26 = command.get_bit(26);
            std::uint8_t bit25 = command.get_bit(25);
            cu_result_t result;
            for(std::size_t i = 0; i < 64; i++){
                auto sel_op1 = mux(
                    mux(decoded0.op1.get_bit(i), mux(decoded1.op1.get_bit(i), decoded2.op1.get_bit(i), bit26), bit28),
                    mux(decoded3.op1.get_bit(i), mux(decoded4.op1.get_bit(i), decoded5.op1.get_bit(i), bit26), bit25),
                    bit27
                );
                auto sel_op2 = mux(
                    mux(decoded0.op2.get_bit(i), mux(decoded1.op2.get_bit(i), decoded2.op2.get_bit(i), bit26), bit28),
                    mux(decoded3.op2.get_bit(i), mux(decoded4.op2.get_bit(i), decoded5.op2.get_bit(i), bit26), bit25),
                    bit27
                );
                result.op1.set_bit(i, sel_op1);
                result.op2.set_bit(i, sel_op2);
            }

            for(std::size_t i=0; i < 16; i++){
                auto sel_option = mux(
                    mux(decoded0.options.get_bit(i), mux(decoded1.options.get_bit(i), decoded2.options.get_bit(i), bit26), bit28),
                    mux(decoded3.options.get_bit(i), mux(decoded4.options.get_bit(i), decoded5.options.get_bit(i), bit26), bit25),
                    bit27
                );
                result.options.set_bit(i, sel_option);
            }

            return result;
        }

        inline void excute(const cu_result_t& decoded_command){

        }
    private:
        BitsRegister<64> generic_regs_[31];
        
        inline static bits_t<64> read1(const bits_t<6>& address){
            std::uint8_t w = address.get_bit(5);
            bits_t<64> result;
            return result;
        }
        inline static bits_t<64> read2(const bits_t<6>& address){
            std::uint8_t w = address.get_bit(5);
            bits_t<64> result;
            return result;
        }
        inline static void write(const bits_t<6>& address){
            std::uint8_t w = address.get_bit(5);
        }

        inline static cu_result_t branch_system_decode(const bits_t<32>& command){
            cu_result_t result;
            result.options.set_bit(15, 0x01);
            return result; // Not supported Yet
        }

        inline static cu_result_t imm_decode(const bits_t<32>& command){
            cu_result_t result;
            result.options.set_bit(15, 0x01);
            return result; // Not supported Yet
        }

        inline static cu_result_t loads_and_store_decode(const bits_t<32>& command){
            cu_result_t result;
            result.options.set_bit(15, 0x01);
            return result; // Not supported Yet
        }

        inline static cu_result_t data_processing_decode(const bits_t<32>& command){
            cu_result_t result;

            std::uint8_t sf = command.get_bit(31); // 64bits set -> if sf is 1 then 64, else sf is 0 then 32

            std::uint8_t op0 = command.get_bit(30); // op: 0 -> Add or op: 1 -> Sub
            std::uint8_t op1 = command.get_bit(28);
            bits_t<4> op2(command.data >> 21); // 21 ~ 24
            bits_t<6> op3(command.data >> 10); // 10 ~ 15

            std::uint8_t s = command.get_bit(29); // nzcv flag 갱신할지 유무

            bits_t<2> shift_type(command.data >> 22); // shift 연산 종류
            bits_t<6> shift_value(command.data >> 10); // shift할 크기

            bits_t<5> operand2(command.data >> 16); // 피연산자 2
            bits_t<5> operand1(command.data >> 5); // 피연산자 1
            bits_t<5> destination(command.data); // 대입 대상

            return result;
        }

        inline static cu_result_t fp_simd_decode(const bits_t<32>& command){
            cu_result_t result;
            result.options.set_bit(15, 0x01);
            return result; // Not supported Yet
        }

        inline static cu_result_t reserved_decode(const bits_t<32>& command){
            cu_result_t result;
            result.options.set_bit(15, 0x01);
            return result; // Not supported
        }
    };
}

#endif