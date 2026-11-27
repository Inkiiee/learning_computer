#ifndef COMMON_FUNCTIONS_C_H
#define COMMON_FUNCTIONS_C_H

#include <cstdint>
#include <cstddef>

#include "common/common_types.h"

namespace common::functions{
    using common::types::bits_t;

    inline static std::uint8_t mux(std::uint8_t in1, std::uint8_t in2, std::uint8_t signal){
        return (in1 & (!signal)) | (in2 & signal); // signal = true -> in2, signal = false = in1
    }

    inline static std::uint8_t mux4(const bits_t<4>& in, const bits_t<2>& signal){
        return mux(
            mux(in.get_bit(0), in.get_bit(2), signal.get_bit(1)),
            mux(in.get_bit(1), in.get_bit(3), signal.get_bit(1)),
            signal.get_bit(0)
        );
    }

    inline static std::uint8_t mux8(const bits_t<8>& in, const bits_t<3>& signal){
        bits_t<2> ls(signal.data);
        return mux(
            mux4(bits_t<4>(in.data), ls),
            mux4(bits_t<4>(in.data >> 4), ls),
            signal.get_bit(2)
        );
    }

    inline static std::uint8_t mux16(const bits_t<16>& in, const bits_t<4>& signal){
        bits_t<3> ls(signal.data);
        return mux(
            mux8(bits_t<8>(in.data), ls),
            mux8(bits_t<8>(in.data >> 8), ls),
            signal.get_bit(3)
        );
    }

    inline static std::uint8_t mux32(const bits_t<32>& in, const bits_t<5>& signal){
        bits_t<4> ls(signal.data);
        return mux(
            mux16(bits_t<16>(in.data), ls),
            mux16(bits_t<16>(in.data >> 16), ls),
            signal.get_bit(4)
        );
    }

    inline static std::uint8_t mux64(const bits_t<64>& in, const bits_t<6>& signal){
        bits_t<5> ls(signal.data);
        return mux(
            mux32(bits_t<32>(in.data), ls),
            mux32(bits_t<32>(in.data >> 32), ls),
            signal.get_bit(5)
        );
    }

    inline static bits_t<2> dmux(std::uint8_t in, std::uint8_t sel){
        bits_t<2> result;
        result.set_bit(0, (in & (!sel)));
        result.set_bit(1, (in & sel));
        return result;
    }

    inline static bits_t<4> dmux4(std::uint8_t in, const bits_t<2>& sel){
        auto d = dmux(in, sel.get_bit(1));

        auto next_sel = sel.get_bit(0);
        auto r1 = dmux(d.get_bit(0), next_sel);
        auto r2 = dmux(d.get_bit(1), next_sel);
        return bits_t<4>(r1.data | (r2.data << 2));
    }

    inline static bits_t<8> dmux8(std::uint8_t in, const bits_t<3>& sel){
        auto d = dmux(in, sel.get_bit(2));

        bits_t<2> next_sel(sel.data);
        auto r1 = dmux4(d.get_bit(0), next_sel);
        auto r2 = dmux4(d.get_bit(1), next_sel);
        return bits_t<8>(r1.data | (r2.data << 4));
    }

    inline static bits_t<16> dmux16(std::uint8_t in, const bits_t<4>& sel){
        auto d = dmux(in, sel.get_bit(3));

        bits_t<3> next_sel(sel.data);
        auto r1 = dmux8(d.get_bit(0), next_sel);
        auto r2 = dmux8(d.get_bit(1), next_sel);
        return bits_t<16>(r1.data | (r2.data << 8));
    }

    inline static bits_t<32> dmux32(std::uint8_t in, const bits_t<5>& sel){
        auto d = dmux(in, sel.get_bit(4));

        bits_t<4> next_sel(sel.data);
        auto r1 = dmux16(d.get_bit(0), next_sel);
        auto r2 = dmux16(d.get_bit(1), next_sel);
        return bits_t<32>(r1.data | (r2.data << 16));
    }

    inline static bits_t<64> dmux64(std::uint8_t in, const bits_t<6>& sel){
        auto d = dmux(in, sel.get_bit(5));

        bits_t<5> next_sel(sel.data);
        auto r1 = dmux32(d.get_bit(0), next_sel);
        auto r2 = dmux32(d.get_bit(1), next_sel);
        return bits_t<64>(r1.data | (r2.data << 32));
    } 
}

#endif