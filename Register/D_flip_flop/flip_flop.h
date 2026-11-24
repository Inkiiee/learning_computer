#ifndef D_FLIP_FLOP_C_H
#define D_FLIP_FLOP_C_H

#include <cstdint>

#include "types/common_types.h"

namespace storage::flip_flop_memory{
    using common::types::bits_adder_result_t;
    using common::types::bits_t;

    class DFlipFlop{
    public:
        inline std::uint8_t clock_d_latch(std::uint8_t d, std::uint8_t clock){
            master_pre_ = d_latch(master_pre_, d, !clock);
            slave_pre_ = d_latch(slave_pre_, master_pre_, clock);
            return slave_pre_;
        }
        inline std::uint8_t out() const {
            return slave_pre_;
        }
    private:
        std::uint8_t master_pre_ = 0;
        std::uint8_t slave_pre_ = 0;

        inline static std::uint8_t nor(std::uint8_t a, std::uint8_t b){
            return !(a | b);
        }

        inline static std::uint8_t sr_latch(std::uint8_t pre, std::uint8_t s, std::uint8_t r){
            return nor(r, nor(s, pre));
        }

        inline static std::uint8_t d_latch(std::uint8_t pre, std::uint8_t d, std::uint8_t e){
            return sr_latch(pre, (d & e), ((!d) & e));
        }
    };

    template<std::size_t SIZE>
    class BitsRegister{
    public:
        inline bits_t<SIZE> tick(const bits_t<SIZE>& data_in, std::uint8_t load, std::uint8_t clock){
            load &= 0x01;
            clock &= 0x01;
            
            bits_t result{};
            for(std::size_t i = 0; i < SIZE; i++){
                auto bit = data_in[i] & 0x01;
                auto pre_bit = bits_[i].out();

                std::uint8_t next = mux(load, bit, pre_bit);
                result[i] = bits_[i].clock_d_latch(next, clock);
            }
            return result;
        }
        inline bits_t<SIZE> out() const {
            bits_t<SIZE> result{};
            for(std::size_t i=0; i<SIZE; i++)
                result[i] = bits_[i].out();
            return result;
        }
    private:
        std::array<DFlipFlop, SIZE> bits_;

        inline static std::uint8_t mux(std::uint8_t load, std::uint8_t data_in, std::uint8_t pre){
            return ((load & 0x01) & (data_in & 0x01)) | (((!load) & 0x01) & (pre & 0x01));
        }
    };
}
#endif