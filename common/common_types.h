#ifndef COMMON_TYPE_C_H
#define COMMON_TYPE_C_H

#include <cstdint>
#include <array>

namespace common::types{
    template<std::size_t SIZE>
    using bits_t = std::array<std::uint8_t, SIZE>;

    template<std::size_t SIZE>
    using bits_adder_result_t = std::pair<bits_t<SIZE>, std::uint8_t>; // second is flags
}

#endif