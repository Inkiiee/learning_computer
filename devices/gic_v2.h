#ifndef DEVICES_GIC_V2_H
#define DEVICES_GIC_V2_H

#include <array>
#include <cstddef>
#include <cstdint>

namespace devices {
    // Single CPU, one IRQ group, level-sensitive PPIs and SPIs.
    class GicV2 {
    public:
        static constexpr std::uint64_t distributor_size = 0x1000;
        static constexpr std::uint64_t cpu_interface_size = 0x2000;
        static constexpr unsigned spurious_id = 1023;

        void set_level(unsigned id, bool asserted) {
            if (id < first_ppi || id >= interrupt_count) return;
            const auto bit = 1ULL << id;
            if (asserted) input_levels_ |= bit;
            else input_levels_ &= ~bit;
        }

        bool irq_pending() const { return deliverable_interrupt() != spurious_id; }

        std::uint64_t read_distributor(std::uint64_t offset, std::size_t bytes) const {
            if (valid_priority_access(offset, bytes)) {
                std::uint32_t value = 0;
                for (std::size_t i = 0; i < bytes; ++i) {
                    value |= std::uint32_t{priorities_[offset - priority_base + i]} << (i * 8);
                }
                return value;
            }
            if (valid_target_access(offset, bytes)) {
                std::uint32_t value = 0;
                for (std::size_t i = 0; i < bytes; ++i) {
                    const auto id = offset - target_base + i;
                    const auto target = id < first_spi ? 1U : static_cast<std::uint32_t>((spi_targets_ >> id) & 1);
                    value |= target << (i * 8);
                }
                return value;
            }
            if (!valid_word(offset, bytes)) return 0;

            if (in_bank(offset, 0x100) || in_bank(offset, 0x180)) return bank_word(enabled_, offset);
            if (in_bank(offset, 0x200) || in_bank(offset, 0x280)) return bank_word(pending(), offset);
            if (in_bank(offset, 0x300) || in_bank(offset, 0x380)) return bank_word(active_, offset);
            switch (offset) {
            case 0x000: return distributor_enabled_;             // GICD_CTLR
            case 0x004: return (interrupt_count / 32) - 1;        // GICD_TYPER
            case 0xc00: return 0xaaaaaaaa;                        // SGI configuration is fixed as edge-triggered
            default:    return 0;
            }
        }

        void write_distributor(std::uint64_t offset, std::size_t bytes, std::uint64_t value) {
            if (valid_priority_access(offset, bytes)) {
                for (std::size_t i = 0; i < bytes; ++i) {
                    priorities_[offset - priority_base + i] = static_cast<std::uint8_t>(value >> (i * 8));
                }
                return;
            }
            if (valid_target_access(offset, bytes)) {
                for (std::size_t i = 0; i < bytes; ++i) {
                    const auto id = offset - target_base + i;
                    if (id < first_spi) continue;
                    const auto bit = 1ULL << id;
                    spi_targets_ = (spi_targets_ & ~bit) | (((value >> (i * 8)) & 1) << id);
                }
                return;
            }
            if (!valid_word(offset, bytes)) return;

            const auto bits = (std::uint64_t{static_cast<std::uint32_t>(value)} << bank_shift(offset)) & line_mask;
            if (in_bank(offset, 0x100)) enabled_ |= bits;
            else if (in_bank(offset, 0x180)) enabled_ &= ~bits;
            else if (in_bank(offset, 0x200)) software_pending_ |= bits;
            else if (in_bank(offset, 0x280)) software_pending_ &= ~bits;
            else if (offset == 0x000) distributor_enabled_ = (value & 1) != 0;
        }

        std::uint64_t read_cpu_interface(std::uint64_t offset, std::size_t bytes) {
            if (!valid_word(offset, bytes)) return 0;
            switch (offset) {
            case 0x00: return cpu_enabled_;                      // GICC_CTLR
            case 0x04: return priority_mask_;                    // GICC_PMR
            case 0x08: return binary_point_;                     // GICC_BPR
            case 0x0c: return acknowledge();                    // GICC_IAR
            case 0x14: return running_priority();                // GICC_RPR
            case 0x18: return highest_pending_interrupt();      // GICC_HPPIR
            default:   return 0;
            }
        }

        void write_cpu_interface(std::uint64_t offset, std::size_t bytes, std::uint64_t value) {
            if (!valid_word(offset, bytes)) return;
            switch (offset) {
            case 0x00: cpu_enabled_ = (value & 1) != 0; break;
            case 0x04: priority_mask_ = static_cast<std::uint8_t>(value); break;
            case 0x08: binary_point_ = static_cast<unsigned>(value & 7); break;
            case 0x10: end_interrupt(static_cast<unsigned>(value & 0x3ff)); break; // GICC_EOIR
            }
        }

    private:
        static constexpr unsigned interrupt_count = 64;
        static constexpr unsigned first_ppi = 16;
        static constexpr unsigned first_spi = 32;
        static constexpr std::uint64_t line_mask = ~0ULL << first_ppi;
        static constexpr std::uint64_t ppi_mask = 0xffffULL << first_ppi;
        static constexpr std::uint64_t priority_base = 0x400;
        static constexpr std::uint64_t target_base = 0x800;

        struct ActiveInterrupt {
            unsigned id;
            std::uint8_t priority;
        };

        static bool valid_word(std::uint64_t offset, std::size_t bytes) { return bytes == 4 && (offset & 3) == 0; }

        static bool valid_byte_register_access(std::uint64_t offset, std::size_t bytes, std::uint64_t base) {
            return offset >= base && offset < base + interrupt_count && (bytes == 1 || valid_word(offset, bytes));
        }

        static bool valid_priority_access(std::uint64_t offset, std::size_t bytes) {
            return valid_byte_register_access(offset, bytes, priority_base);
        }

        static bool valid_target_access(std::uint64_t offset, std::size_t bytes) {
            return valid_byte_register_access(offset, bytes, target_base);
        }

        static bool in_bank(std::uint64_t offset, std::uint64_t base) {
            return offset >= base && offset < base + (interrupt_count / 32) * 4;
        }

        static unsigned bank_shift(std::uint64_t offset) { return (offset & 4) ? 32 : 0; }

        static std::uint32_t bank_word(std::uint64_t bits, std::uint64_t offset) {
            return static_cast<std::uint32_t>(bits >> bank_shift(offset));
        }

        std::uint64_t pending() const { return software_pending_ | input_levels_; }

        std::uint8_t running_priority() const {
            return active_depth_ == 0 ? 0xff : active_stack_[active_depth_ - 1].priority;
        }

        unsigned highest_pending_interrupt() const {
            if (!distributor_enabled_ || !cpu_enabled_) return spurious_id;
            const auto eligible = pending() & enabled_ & (ppi_mask | spi_targets_) & ~active_;
            if (!eligible) return spurious_id;
            unsigned selected = spurious_id;
            unsigned priority = 0x100;
            for (unsigned id = first_ppi; id < interrupt_count; ++id) {
                if ((eligible & (1ULL << id)) && priorities_[id] < priority) {
                    selected = id;
                    priority = priorities_[id];
                }
            }
            return selected;
        }

        unsigned deliverable_interrupt() const {
            const auto id = highest_pending_interrupt();
            if (id == spurious_id || priorities_[id] >= priority_mask_) return spurious_id;
            const auto group_shift = binary_point_ + 1;
            if (active_depth_ != 0 && (priorities_[id] >> group_shift) >= (running_priority() >> group_shift)) {
                return spurious_id;
            }
            return id;
        }

        unsigned acknowledge() {
            const auto id = deliverable_interrupt();
            if (id == spurious_id) return id;
            const auto bit = 1ULL << id;
            software_pending_ &= ~bit;
            active_ |= bit;
            active_stack_[active_depth_++] = {id, priorities_[id]};
            return id;
        }

        void end_interrupt(unsigned id) {
            if (active_depth_ == 0 || active_stack_[active_depth_ - 1].id != id) return;
            --active_depth_;
            active_ &= ~(1ULL << id);
        }

        std::array<std::uint8_t, interrupt_count> priorities_{};
        std::array<ActiveInterrupt, interrupt_count> active_stack_{};
        std::size_t active_depth_ = 0;
        std::uint64_t enabled_ = 0;
        std::uint64_t spi_targets_ = 0;
        std::uint64_t software_pending_ = 0;
        std::uint64_t input_levels_ = 0;
        std::uint64_t active_ = 0;
        std::uint8_t priority_mask_ = 0;
        unsigned binary_point_ = 0;
        bool distributor_enabled_ = false;
        bool cpu_enabled_ = false;
    };
}

#endif
