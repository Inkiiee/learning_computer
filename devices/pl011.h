#ifndef DEVICES_PL011_H
#define DEVICES_PL011_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <utility>

namespace devices {
    // Polled transmit model of the Arm PrimeCell UART (PL011 r1p5).
    class Pl011 {
    public:
        static constexpr std::uint64_t address_space_size = 0x1000;
        using Transmit = std::function<void(std::uint8_t)>;

        explicit Pl011(Transmit transmit) : transmit_(std::move(transmit)) {}

        std::uint64_t read(std::uint64_t offset, std::size_t bytes) const {
            if (!valid_access(offset, bytes)) return 0;
            const auto reg = offset & ~std::uint64_t{3};
            if (reg >= id_offset) {
                return bytes == 4 ? identification_[(reg - id_offset) / 4] : 0;
            }
            const auto shift = (offset & 3) * 8;
            return (register_value(reg) >> shift) & access_mask(bytes);
        }

        void write(std::uint64_t offset, std::size_t bytes, std::uint64_t value) {
            if (!valid_access(offset, bytes)) return;
            const auto shift = (offset & 3) * 8;
            const auto mask = access_mask(bytes) << shift;
            const auto data = (static_cast<std::uint32_t>(value) & access_mask(bytes)) << shift;
            const auto update = [mask, data](std::uint32_t old, std::uint32_t writable_bits) {
                const auto changed_bits = mask & writable_bits;
                return (old & ~changed_bits) | (data & changed_bits);
            };
            switch (offset & ~std::uint64_t{3}) {
            case data_offset:
                if ((mask & 0xFF) && transmit_fifo_.size() < fifo_capacity()) {
                    transmit_fifo_.push_back(static_cast<std::uint8_t>(data));
                    transmit_pending();
                }
                break;
            case integer_baud_offset:
                integer_baud_ = update(integer_baud_, 0xFFFF);
                break;
            case fractional_baud_offset:
                fractional_baud_ = update(fractional_baud_, 0x3F);
                break;
            case line_control_offset: {
                const auto next = update(line_control_, 0xFF);
                if ((line_control_ & fifo_enable) && !(next & fifo_enable)) {
                    transmit_fifo_.clear();
                }
                line_control_ = next;
                break;
            }
            case control_offset:
                control_ = update(control_, 0xFF87);
                transmit_pending();
                break;
            }
        }

    private:
        static constexpr std::uint64_t data_offset = 0x000;
        static constexpr std::uint64_t flags_offset = 0x018;
        static constexpr std::uint64_t integer_baud_offset = 0x024;
        static constexpr std::uint64_t fractional_baud_offset = 0x028;
        static constexpr std::uint64_t line_control_offset = 0x02C;
        static constexpr std::uint64_t control_offset = 0x030;
        static constexpr std::uint64_t id_offset = 0xFE0;

        static constexpr std::uint32_t uart_enable = 1U << 0;
        static constexpr std::uint32_t transmit_enable = 1U << 8;
        static constexpr std::uint32_t receive_enable = 1U << 9;
        static constexpr std::uint32_t fifo_enable = 1U << 4;
        static constexpr std::uint32_t busy = 1U << 3;
        static constexpr std::uint32_t receive_empty = 1U << 4;
        static constexpr std::uint32_t transmit_full = 1U << 5;
        static constexpr std::uint32_t transmit_empty = 1U << 7;
        static constexpr std::array<std::uint8_t, 8> identification_{
            0x11, 0x10, 0x34, 0x00, 0x0D, 0xF0, 0x05, 0xB1
        };

        static bool valid_access(std::uint64_t offset, std::size_t bytes) {
            return offset < address_space_size && (bytes == 1 || bytes == 2 || bytes == 4)
                && (offset & (bytes - 1)) == 0;
        }

        static std::uint32_t access_mask(std::size_t bytes) {
            return ~std::uint32_t{0} >> (32 - 8 * bytes);
        }

        std::size_t fifo_capacity() const {
            return line_control_ & fifo_enable ? 32 : 1;
        }

        std::uint32_t register_value(std::uint64_t offset) const {
            switch (offset) {
            case flags_offset:
                if (transmit_fifo_.empty()) return receive_empty | transmit_empty;
                return receive_empty | busy | (transmit_fifo_.size() == fifo_capacity() ? transmit_full : 0);
            case integer_baud_offset: return integer_baud_;
            case fractional_baud_offset: return fractional_baud_;
            case line_control_offset: return line_control_;
            case control_offset: return control_;
            default: return 0;
            }
        }

        void transmit_pending() {
            constexpr auto enable = uart_enable | transmit_enable;
            while ((control_ & enable) == enable && !transmit_fifo_.empty()) {
                const auto pending = transmit_fifo_.front();
                transmit_fifo_.pop_front();
                const auto word_bits = 5 + ((line_control_ >> 5) & 3);
                const auto byte = static_cast<std::uint8_t>(pending & ((1U << word_bits) - 1));
                if (transmit_) transmit_(byte);
            }
        }

        Transmit transmit_;
        std::deque<std::uint8_t> transmit_fifo_;
        std::uint32_t integer_baud_ = 0;
        std::uint32_t fractional_baud_ = 0;
        std::uint32_t line_control_ = 0;
        std::uint32_t control_ = transmit_enable | receive_enable;
    };
}

#endif
