#ifndef PERF_INTEGER_OPS_H
#define PERF_INTEGER_OPS_H

#include <cstddef>
#include <cstdint>
#include <utility>

#include "common/common_types.h"

namespace perf {
    using common::types::bits_cal_result_t;
    using common::types::bits_t;

    template <std::size_t Size>
    class Register {
    public:
        bits_t<Size> out() const { return value_; }
        void store(bits_t<Size> value) { value_ = value; }

    private:
        bits_t<Size> value_;
    };

    inline constexpr std::uint64_t low_mask(std::size_t width) {
        return ~std::uint64_t{0} >> (64 - width);
    }

    inline std::uint64_t extend(std::uint64_t value, std::size_t width, bool signed_value) {
        value &= low_mask(width);
        const auto sign = signed_value ? std::uint64_t{1} << (width - 1) : 0;
        return (value ^ sign) - sign;
    }

    template <std::size_t Size>
    inline bits_cal_result_t<Size> result_flags(bits_t<Size> result, bool carry = false, bool overflow = false) {
        using namespace common::types;
        bits_t<4> flags;
        flags.set_bit(n_offset, result.get_msb());
        flags.set_bit(z_offset, result.data == 0);
        flags.set_bit(c_offset, carry);
        flags.set_bit(o_offset, overflow);
        return {result, flags};
    }

    template <std::size_t Size>
    inline bits_cal_result_t<Size> add(bits_t<Size> a, bits_t<Size> b, bits_t<3> flags) {
        const bool subtract = flags.get_bit(2);
        const auto carry_in = flags.get_bit(1) ? flags.get_bit(0) : subtract;
        const std::uint64_t rhs = subtract ? b.data ^ bits_t<Size>::mask : b.data;
        const bits_t<Size> partial(a.data + rhs);
        const bits_t<Size> result(partial.data + carry_in);
        const bool carry = partial.data < a.data || result.data < partial.data;
        const auto sign = std::uint64_t{1} << (Size - 1);
        const bool overflow = (~(a.data ^ rhs) & (a.data ^ result.data) & sign) != 0;
        return result_flags(result, carry, overflow);
    }

    inline std::uint64_t rotate_right(std::uint64_t value, std::size_t amount, std::size_t width) {
        if (amount == 0) return value;
        return ((value >> amount) | (value << (width - amount))) & low_mask(width);
    }

    template <std::size_t Size>
    inline bits_t<Size> shift(bits_t<Size> value, std::uint64_t amount, bits_t<3> flags) {
        static_assert((Size & (Size - 1)) == 0, "Shift width must be a power of two");
        amount &= Size - 1;
        if (amount == 0) return value;
        if (flags.get_bit(0)) {
            const auto right_amount = flags.get_bit(2) ? Size - amount : amount;
            return rotate_right(value.data, right_amount, Size);
        }
        if (flags.get_bit(2)) return value.data << amount;
        auto result = value.data >> amount;
        if (flags.get_bit(1) && value.get_msb()) {
            result |= bits_t<Size>::mask ^ low_mask(Size - amount);
        }
        return result;
    }

    inline std::uint64_t reverse_byte_groups(std::uint64_t value, std::size_t bytes, std::size_t group) {
        std::uint64_t result = 0;
        for (std::size_t i = 0; i < bytes; ++i) {
            const auto byte = (value >> (8 * (i ^ (group - 1)))) & 0xFF;
            result |= byte << (8 * i);
        }
        return result;
    }

    template <std::size_t Size>
    inline std::size_t count_leading_zeros(std::uint64_t value) {
        if (value == 0) return Size;
        std::size_t count = 0;
        for (std::size_t step = Size / 2; step != 0; step /= 2) {
            if ((value >> (Size - step)) == 0) {
                count += step;
                value <<= step;
            }
        }
        return count;
    }

    template <std::size_t Size>
    inline bits_t<Size> bit_manipulate(bits_t<Size> value, std::uint64_t op) {
        static_assert(Size == 32 || Size == 64, "Bit operations use W or X registers");
        switch (op) {
        case 0: {
            auto result = value.data;
            result = ((result >> 1) & 0x5555555555555555ULL) | ((result & 0x5555555555555555ULL) << 1);
            result = ((result >> 2) & 0x3333333333333333ULL) | ((result & 0x3333333333333333ULL) << 2);
            result = ((result >> 4) & 0x0F0F0F0F0F0F0F0FULL) | ((result & 0x0F0F0F0F0F0F0F0FULL) << 4);
            return reverse_byte_groups(result, Size / 8, Size / 8);
        }
        case 1: return reverse_byte_groups(value.data, Size / 8, 2);
        case 2: return reverse_byte_groups(value.data, Size / 8, 4);
        case 3: return Size == 64 ? reverse_byte_groups(value.data, 8, 8) : 0;
        case 4: return count_leading_zeros<Size>(value.data);
        case 5: return count_leading_zeros<Size>(value.get_msb() ? value.data ^ bits_t<Size>::mask : value.data) - 1;
        default: return 0;
        }
    }

    template <std::size_t Size>
    inline bits_cal_result_t<Size> calculate(bits_t<Size> a, bits_t<Size> b, bits_t<5> op) {
        const bits_t<3> flags(op.data);
        switch (op.data >> 3) {
        case 0: return add(a, b, flags);
        case 1: return result_flags(shift(a, b.data, flags));
        case 2: {
            const auto rhs = flags.get_bit(2) ? ~b.data : b.data;
            switch (op.data & 3) {
            case 0: return result_flags(bits_t<Size>(a.data & rhs));
            case 1: return result_flags(bits_t<Size>(a.data | rhs));
            case 2: return result_flags(bits_t<Size>(a.data ^ rhs));
            default: return result_flags(bits_t<Size>(~a.data));
            }
        }
        default: return result_flags(bit_manipulate(a, flags.data));
        }
    }

    inline std::pair<bits_t<64>, std::uint8_t> decode_bitmask(
        bool wide, bool n, std::uint64_t immr, std::uint64_t imms
    ) {
        const auto prefix = (static_cast<std::uint64_t>(n) << 6) | (imms ^ 63);
        if (prefix < 2) return {};
        std::size_t width = 2;
        while ((width << 1) <= prefix) width <<= 1;
        const auto ones = (imms & (width - 1)) + 1;
        auto mask = rotate_right(low_mask(ones), immr & (width - 1), width);
        for (auto filled = width; filled < 64; filled *= 2) mask |= mask << filled;
        const auto valid = static_cast<std::uint8_t>((wide || !n) && ones != width);
        return {mask & low_mask(wide ? 64 : 32), valid};
    }

    inline std::uint64_t divide(std::uint64_t a, std::uint64_t b, bool wide, bool signed_values) {
        const auto width = wide ? 64 : 32;
        const auto mask = low_mask(width);
        a &= mask;
        b &= mask;
        if (b == 0) return 0;

        // Unsigned magnitudes also cover INT_MIN / -1 without signed overflow.
        const auto sign_bit = std::uint64_t{1} << (width - 1);
        const bool negative_a = signed_values && (a & sign_bit);
        const bool negative_b = signed_values && (b & sign_bit);
        if (negative_a) a = (0 - a) & mask;
        if (negative_b) b = (0 - b) & mask;
        const auto quotient = a / b;
        return (negative_a != negative_b ? 0 - quotient : quotient) & mask;
    }

    inline std::uint64_t multiply_high(std::uint64_t a, std::uint64_t b, bool signed_values) {
        // Combine four 32-bit products and carry into the upper 64 bits.
        constexpr std::uint64_t low = 0xFFFFFFFFULL;
        const auto a_hi = a >> 32;
        const auto b_hi = b >> 32;
        const auto a_lo = a & low;
        const auto b_lo = b & low;
        const auto cross = a_hi * b_lo + ((a_lo * b_lo) >> 32);
        const auto carry = ((a_lo * b_hi + (cross & low)) >> 32) + (cross >> 32);
        auto result = a_hi * b_hi + carry;
        if (signed_values && (a >> 63)) result -= b;
        if (signed_values && (b >> 63)) result -= a;
        return result;
    }
}

#endif
