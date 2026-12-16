#ifndef PERF_ARM64_CPU_H
#define PERF_ARM64_CPU_H

#include "CU/arm_64_cu.h"

namespace perf {
    using Arm64Cu = cu::arm64::BasicArm64Cu<true>;
}

#endif
