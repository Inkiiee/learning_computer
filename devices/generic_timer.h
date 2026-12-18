#ifndef DEVICES_GENERIC_TIMER_H
#define DEVICES_GENERIC_TIMER_H

#include <cstdint>

namespace devices {
    class GenericTimer {
    public:
        static constexpr unsigned virtual_interrupt_id = 27;

        void tick() { ++counter_; }
        std::uint64_t counter() const { return counter_; }
        std::uint32_t frequency() const { return frequency_; }
        void set_frequency(std::uint32_t value) { frequency_ = value; }

        std::uint64_t compare() const { return compare_; }
        void set_compare(std::uint64_t value) { compare_ = value; }

        std::uint32_t timer_value() const { return static_cast<std::uint32_t>(compare_ - counter_); }

        void set_timer_value(std::uint32_t value) {
            compare_ = counter_ + value;
            if (value & (1U << 31)) compare_ -= 1ULL << 32;
        }

        std::uint32_t control() const {
            return control_ | (timer_condition_met() ? status : 0);
        }

        void set_control(std::uint32_t value) { control_ = value & (enable | mask); }

        bool irq_asserted() const { return timer_condition_met() && !(control_ & mask); }

    private:
        static constexpr std::uint32_t enable = 1U << 0;
        static constexpr std::uint32_t mask = 1U << 1;
        static constexpr std::uint32_t status = 1U << 2;

        bool timer_condition_met() const {
            // Test the sign of the counter difference without converting to a signed integer.
            return (control_ & enable) && ((counter_ - compare_) >> 63) == 0;
        }

        std::uint64_t counter_ = 0;
        std::uint64_t compare_ = 0;
        std::uint32_t frequency_ = 1'000'000;
        std::uint32_t control_ = 0;
    };
}

#endif
