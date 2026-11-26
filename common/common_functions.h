#ifndef COMMON_FUNCTIONS_C_H
#define COMMON_FUNCTIONS_C_H

#include <cstdint>
#include <cstddef>

namespace common::functions{
    inline static std::uint8_t mux(std::uint8_t in1, std::uint8_t in2, std::uint8_t signal){
        return (in1 & (!signal)) | (in2 & signal); // signal = true -> in2, signal = false = in1
    }
}

#endif