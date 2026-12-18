#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <new>
#include <string>
#include <vector>

#include "boot/arm64_linux.h"
#include "CU/arm_64_cu.h"
#include "devices/pl011.h"
#include "perf/arm64_cpu.h"

using common::types::bits_t;
using namespace common::types;
using namespace cu::arm64;

namespace {

constexpr std::uint64_t pl011_base = 0x09000000;
constexpr std::uint64_t gic_distributor_base = 0x08000000;
constexpr std::uint64_t gic_cpu_interface_base = 0x08010000;

void require(bool passed, const char* description) {
    if (!passed) {
        std::cerr << "ARM64 check failed (" << description << ")\n";
        std::exit(EXIT_FAILURE);
    }
}

void print_nzcv(const bits_t<4>& flags) {
    std::cout << (flags.get_bit(n_offset) ? 'N' : '-')
              << (flags.get_bit(z_offset) ? 'Z' : '-')
              << (flags.get_bit(c_offset) ? 'C' : '-')
              << (flags.get_bit(o_offset) ? 'V' : '-');
}

template <typename Cpu>
void dump_registers(const Cpu& cpu) {
    std::cout << "=== Register State ===\n";
    for (std::uint8_t i = 0; i < 31; ++i) {
        const std::uint64_t val = cpu.read_x(i).data;
        if (val != 0 || i < 8 || i >= 29) {
            std::cout << "  X" << std::setw(2) << std::setfill('0') << static_cast<int>(i)
                      << " = 0x" << std::hex << std::setw(16) << val
                      << " (" << std::dec << val << ")\n";
        }
    }
    std::cout << "  SP  = 0x" << std::hex << std::setw(16) << std::setfill('0') << cpu.sp().data << "\n"
              << "  PC  = 0x" << std::hex << std::setw(16) << std::setfill('0') << cpu.pc().data << "\n"
              << "  NZCV= ";
    print_nzcv(cpu.nzcv());
    std::cout << std::dec << " | Cycles=" << cpu.total_cycles()
              << " | Halted=" << (cpu.is_halted() ? "yes" : "no");
    if (cpu.is_halted()) {
        std::cout << " (code=" << cpu.halt_code()
                  << (cpu.halted_by_brk() ? ", BRK" : ", HLT/SVC") << ")";
    }
    std::cout << " | EL=" << cpu.exception_level() << "\n";
}

template <typename Cpu>
void install_default_svc(Cpu& cpu, bool quiet = false) {
    cpu.set_svc_handler([quiet](Cpu& c, std::uint16_t imm) {
        if (imm != 0) return;
        const std::uint64_t syscall_no = c.read_x(8).data;
        if (syscall_no == 1) {
            // 간이 정수 출력: X0
            if (!quiet) {
                const std::uint64_t v = c.read_x(0).data;
                std::cout << "  [SVC print] X0 = " << std::dec << v
                          << " (0x" << std::hex << v << std::dec << ")\n";
            }
        } else if (syscall_no == 64) {
            // Linux AArch64 write(fd=X0, buf=X1, len=X2)
            const std::uint64_t addr = c.read_x(1).data;
            const std::uint64_t len  = c.read_x(2).data;
            std::string out;
            out.reserve(static_cast<std::size_t>(len));
            for (std::uint64_t i = 0; i < len; ++i) {
                if (!c.ram().contains(addr + i, 1)) break;
                out.push_back(static_cast<char>(c.ram().read8(addr + i).data));
            }
            if (!quiet) {
                std::cout << out;
            }
            c.write_x(0, out.size());
        } else if (syscall_no == 93) {
            // Linux AArch64 exit(code=X0)
            c.halt(static_cast<std::uint16_t>(c.read_x(0).data));
        }
    });
}

template <typename Cpu>
void check_memory_bus() {
    constexpr std::uint64_t ram_base = 0x40000000;
    constexpr std::uint64_t device_base = 0x09000000;
    Cpu cpu(0x1000, ram_base);
    unsigned reads = 0;
    unsigned writes = 0;
    std::uint64_t device_byte = 0;
    const auto read = [&](std::uint64_t offset, std::size_t bytes) {
        require(offset == 1 && bytes == 1, "MMIO read offset and width");
        ++reads;
        return device_byte | 0xAB00;
    };
    const auto write = [&](std::uint64_t offset, std::size_t bytes, std::uint64_t value) {
        require(offset == 1 && bytes == 1, "MMIO write offset and width");
        ++writes;
        device_byte = value;
    };
    auto& bus = cpu.bus();
    require(bus.map_mmio(device_base, 8, read, write), "map MMIO");
    require(bus.map_mmio(device_base + 8, 8, read, {}), "map adjacent read-only MMIO");
    require(!bus.map_mmio(device_base + 7, 2, read, write), "reject overlapping MMIO");
    require(!bus.map_mmio(ram_base - 1, 2, read, write), "reject MMIO overlapping RAM");
    require(!bus.map_mmio(~std::uint64_t{0}, 2, read, write), "reject wrapping MMIO");
    require(!bus.try_write(device_base + 9, 0, 0x41), "reject write to read-only MMIO");

    constexpr std::uint32_t program[] = {
        0x91000024U, // ADD X4, X1, #0
        0x39000420U, // STRB W0, [X1, #1]
        0x39400422U, // LDRB W2, [X1, #1]
        0xD4400000U, // HLT
        0xA9000820U, // STP X0, X2, [X1]
        0xC85FFC22U, // LDAXR X2, [X1]
    };
    require(!cpu.load_program(device_base, program), "reject program loading into MMIO");
    require(cpu.load_program(ram_base, program), "load program at physical RAM base");
    cpu.set_pc(ram_base);
    cpu.write_x(0, 0x141);
    cpu.write_x(1, device_base);
    require(cpu.run(4) == 4 && cpu.is_halted(), "fetch and run at physical RAM base");
    require(cpu.read_x(4).data == device_base, "compute MMIO address");
    require(device_byte == 0x41 && cpu.read_x(2).data == 0x41, "MMIO byte transfer");
    require(reads == 1 && writes == 1, "only explicit loads and stores access MMIO");

    cpu.resume();
    require(cpu.step_cycle_result().status == CycleStatus::data_out_of_bounds, "reject pair spanning devices");
    cpu.set_pc(ram_base + 20);
    require(cpu.step_cycle_result().status == CycleStatus::data_out_of_bounds, "reject exclusive MMIO load");
    cpu.set_pc(device_base);
    require(cpu.step_cycle_result().status == CycleStatus::fetch_out_of_bounds, "reject fetch from MMIO");
    require(reads == 1 && writes == 1 && cpu.total_cycles() == 4, "failed accesses leave device and cycle state unchanged");
}

template <typename Cpu>
void run_self_tests() {
    // 1. Immediate + Register 산술/논리/시프트/Bitfield/Extract/조건선택·비교
    {
        Cpu cpu;
        cpu.step(bits_t<32>(0xD2824680U)); // MOVZ X0, #0x1234
        cpu.step(bits_t<32>(0xF2AACF00U)); // MOVK X0, #0x5678, LSL #16
        require(cpu.read_x(0).data == 0x56781234ULL, "MOVZ and MOVK");

        cpu.step(bits_t<32>(0xB2401FE1U)); // ORR X1, XZR, #0xFF
        cpu.step(bits_t<32>(0x9200F022U)); // AND X2, X1, #0x5555555555555555 -> 0x55
        require(cpu.read_x(2).data == 0x55ULL, "ORR and AND");

        cpu.step(bits_t<32>(0xD37CEC43U)); // LSL X3, X2, #4 (UBFM) -> 0x550
        require(cpu.read_x(3).data == 0x550ULL, "LSL");

        cpu.write_x(4, 0x0123456789ABCDEFULL);
        cpu.step(bits_t<32>(0x93C42085U)); // ROR X5, X4, #8 (EXTR)
        require(cpu.read_x(5).data == 0xEF0123456789ABCDULL, "ROR");

        cpu.step(bits_t<32>(0xF101545FU)); // CMP X2, #0x55 -> Z=1
        cpu.step(bits_t<32>(0x9A9F17E6U)); // CSET X6, EQ -> 1
        require(cpu.read_x(6).data == 1ULL, "CMP and CSET");

        cpu.step(bits_t<32>(0xDAC00C87U)); // REV X7, X4
        require(cpu.read_x(7).data == 0xEFCDAB8967452301ULL, "REV");

        cpu.write_x(8, 0x0000000000100000ULL);
        cpu.step(bits_t<32>(0xDAC01008U + (8U << 5))); // CLZ X8, X8 -> 43
        require(cpu.read_x(8).data == 43ULL, "CLZ");
    }

    // 2. 멀티사이클 곱셈/나눗셈 (step_cycle PC stall 검증 포함)
    {
        Cpu cpu;
        const std::uint32_t prog[] = {
            0x1B027C20U, // MUL W0, W1, W2  (97 cycles)
            0x1AC20803U, // UDIV W3, W0, W2 (129 cycles)
            0xD4400000U  // HLT #0          (1 cycle)
        };
        require(cpu.load_program(0x00, prog), "load MUL/UDIV self-test");
        cpu.write_x(1, 25);
        cpu.write_x(2, 4);
        cpu.set_pc(0x00);

        require(cpu.step_cycle(), "start MUL");
        require(cpu.is_busy() && cpu.pc().data == 0x00, "stall PC during MUL");
        cpu.run(500);
        require(cpu.is_halted(), "halt after MUL and UDIV");
        require(cpu.read_x(0).data == 100ULL, "MUL result");
        require(cpu.read_x(3).data == 25ULL, "UDIV result");
        require(cpu.total_cycles() == 97 + 129 + 1, "MUL/UDIV/HLT cycle count");
    }

    // 3. 메모리, Exclusive LL/SC 경합 재시도, CAS, 시스템 레지스터(MRS/MSR)
    {
        Cpu cpu;
        const std::uint32_t prog[] = {
            0xC85FFC22U, // 0x00: LDAXR X2, [X1]
            0x91000442U, // 0x04: ADD   X2, X2, #1
            0xC803FC22U, // 0x08: STLXR W3, X2, [X1]
            0x35FFFFA3U, // 0x0C: CBNZ  W3, 0x00
            0xD4400540U  // 0x10: HLT   #42 (42 << 5)
        };
        require(cpu.load_program(0x00, prog), "load exclusive self-test");
        cpu.ram().write64(0x500, 41ULL);
        cpu.write_x(1, 0x500);
        cpu.set_pc(0x00);

        require(cpu.step_cycle(), "LDAXR");
        require(cpu.step_cycle(), "ADD before STLXR");
        cpu.clear_exclusive(); // 경합 시뮬레이션 -> 첫 STLXR 실패 후 재시도
        cpu.run(100);
        require(cpu.is_halted() && cpu.halt_code() == 42, "HLT after STLXR retry");
        require(cpu.ram().read64(0x500).data == 42ULL, "STLXR retry result");

        cpu.resume();
        require(!cpu.is_halted() && cpu.pc().data == 0x14, "resume after HLT");
        cpu.write_x(4, 42ULL);
        cpu.write_x(5, 100ULL);
        cpu.step(bits_t<32>(0xC8E4FC25U)); // CASAL X4, X5, [X1]
        require(cpu.read_x(4).data == 42ULL && cpu.ram().read64(0x500).data == 100ULL, "CASAL result");

        cpu.write_x(6, 0xA0000000ULL);
        cpu.step(bits_t<32>(0xD51B4206U)); // MSR NZCV, X6
        cpu.step(bits_t<32>(0xD53B4207U)); // MRS X7, NZCV
        require(cpu.read_x(7).data == 0xA0000000ULL, "MSR and MRS NZCV");

        cpu.write_x(1, 0x501);
        require(!cpu.step_cycle(0xC85FFC22U) && !cpu.is_exclusive_active(), "reject unaligned LDAXR");
    }

    {
        Cpu cpu;
        cpu.write_x(1, ~std::uint64_t{0});
        cpu.write_x(2, 0x8000000000000000ULL);
        cpu.step(0xB1000423U); // ADDS X3, X1, #1
        require(cpu.read_x(3).data == 0 && cpu.nzcv().data == 0b0110, "ADDS carry");
        cpu.step(0x9A1F03E4U); // ADC X4, XZR, XZR
        require(cpu.read_x(4).data == 1, "ADC carry input");
        cpu.step(0xF1000445U); // SUBS X5, X2, #1
        require(cpu.read_x(5).data == 0x7FFFFFFFFFFFFFFFULL && cpu.nzcv().data == 0b0011, "SUBS overflow");
        cpu.step(0x9AC10C47U); // SDIV X7, X2, X1
        require(cpu.read_x(7).data == 0x8000000000000000ULL, "SDIV signed overflow");
        cpu.write_x(8, ~std::uint64_t{0});
        cpu.step(0x1ADF0C28U); // SDIV W8, W1, WZR
        require(cpu.read_x(8).data == 0, "SDIV by zero and W-register write");
        cpu.step(0x9B447C49U); // SMULH X9, X2, X4
        require(cpu.read_x(9).data == ~std::uint64_t{0}, "SMULH negative product");
        cpu.step(0x9BC17C2AU); // UMULH X10, X1, X1
        require(cpu.read_x(10).data == 0xFFFFFFFFFFFFFFFEULL, "UMULH upper word");
        cpu.step(0xDAC0142BU); // CLS X11, X1
        cpu.step(0xDAC0004CU); // RBIT X12, X2
        require(cpu.read_x(11).data == 63 && cpu.read_x(12).data == 1, "CLS and RBIT edge cases");
    }

    check_memory_bus<Cpu>();
    std::cout << "[PASS] Built-in ARM64 ISA self-tests passed.\n\n";
}

template <typename Cpu>
void run_recursive_sum_demo() {
    std::cout << "=== Demo 1: Recursive ARM64 sum(10) (RAM fetch + stack frames + SVC) ===\n";
    Cpu cpu;
    install_default_svc(cpu);

    // 0x000: MOVZ X0, #10
    // 0x004: BL   sum (0x018)
    // 0x008: MOVZ X8, #1 (SVC print X0)
    // 0x00C: SVC  #0
    // 0x010: MOVZ X8, #93 (SVC exit with X0)
    // 0x014: SVC  #0
    // sum (0x018):
    // 0x018: CBZ  X0, +32 (0x038 RET)
    // 0x01C: STP  X29, X30, [SP, #-32]!
    // 0x020: STR  X0, [SP, #16]
    // 0x024: SUB  X0, X0, #1
    // 0x028: BL   sum (0x018)
    // 0x02C: LDR  X1, [SP, #16]
    // 0x030: ADD  X0, X0, X1
    // 0x034: LDP  X29, X30, [SP], #32
    // 0x038: RET
    const std::uint32_t program[] = {
        0xD2800140U,
        0x94000005U,
        0xD2800028U,
        0xD4000001U,
        0xD2800BA8U,
        0xD4000001U,
        0xB4000100U,
        0xA9BE7BFDU,
        0xF9000BE0U,
        0xD1000400U,
        0x97FFFFFCU,
        0xF9400BE1U,
        0x8B010000U,
        0xA8C27BFDU,
        0xD65F03C0U
    };

    require(cpu.load_program(0x000, program), "load recursive sum demo");
    cpu.set_pc(0x000);
    cpu.set_sp(0x4000);
    cpu.run(1000);

    require(cpu.is_halted() && cpu.halt_code() == 55, "recursive sum SVC exit");
    require(cpu.sp().data == 0x4000ULL, "restore SP after recursive sum");
    dump_registers(cpu);
    std::cout << "\n";
}

template <typename Cpu>
void run_mul_div_trace_demo() {
    std::cout << "=== Demo 2: Multi-cycle MUL/UDIV + BitManip trace ===\n";
    Cpu cpu;

    // 0x00: MOVZ W1, #123
    // 0x04: MOVZ W2, #45
    // 0x08: MUL  W0, W1, W2      (123 * 45 = 5535, 97 cycles)
    // 0x0C: MOVZ W3, #10
    // 0x10: UDIV W4, W0, W3      (5535 / 10 = 553, 129 cycles)
    // 0x14: CLZ  W5, W4          (leading zeros of 553 in 32-bit = 22)
    // 0x18: REV  W6, W0          (byte swap of 0x0000159F -> 0x9F150000)
    // 0x1C: HLT  #0
    const std::uint32_t program[] = {
        0x52800F61U,
        0x528005A2U,
        0x1B027C20U,
        0x52800143U,
        0x1AC30804U,
        0x5AC01085U,
        0x5AC00806U,
        0xD4400000U
    };

    require(cpu.load_program(0x00, program), "load MUL/UDIV trace demo");
    cpu.set_pc(0x00);

    while (!cpu.is_halted()) {
        const std::uint64_t pc_before = cpu.pc().data;
        const std::uint32_t insn = static_cast<std::uint32_t>(cpu.fetch().data);
        const std::uint64_t cyc_before = cpu.total_cycles();

        auto res = cpu.step();
        if (res.options.get_bit(opt_unsupported_offset)) {
            std::cerr << "Stopped on unsupported instruction at PC=0x" << std::hex << pc_before << "\n";
            break;
        }
        const std::uint64_t delta = cpu.total_cycles() - cyc_before;
        std::cout << "  PC=0x" << std::hex << std::setw(4) << std::setfill('0') << pc_before
                  << " | INSN=0x" << std::setw(8) << insn
                  << " | +" << std::dec << std::setw(3) << std::setfill(' ') << delta << " cyc\n";
    }

    require(cpu.read_x(0).data == 5535ULL, "trace demo MUL result");
    require(cpu.read_x(4).data == 553ULL, "trace demo UDIV result");
    require(cpu.read_x(5).data == 22ULL, "trace demo CLZ result");
    require(cpu.read_x(6).data == 0x9F150000ULL, "trace demo REV result");
    dump_registers(cpu);
}

void print_execution_error(const CycleResult& cycle, std::uint64_t pc) {
    std::cerr << "Execution error at PC=0x" << std::hex << pc << std::dec << ": ";
    switch (cycle.status) {
    case CycleStatus::unaligned_pc:
        std::cerr << "instruction address is not 4-byte aligned";
        break;
    case CycleStatus::fetch_out_of_bounds:
        std::cerr << "instruction fetch is outside RAM";
        break;
    case CycleStatus::unsupported_instruction:
        std::cerr << "unsupported instruction 0x" << std::hex << cycle.instruction.data << std::dec;
        break;
    case CycleStatus::data_out_of_bounds:
        std::cerr << "data access is outside RAM";
        break;
    case CycleStatus::unaligned_data:
        std::cerr << "data address does not meet the instruction's alignment requirement";
        break;
    case CycleStatus::success:
    case CycleStatus::halted:
        std::cerr << "unexpected cycle status";
        break;
    }
    std::cerr << '\n';
}

template <typename Cpu>
int run_guest(Cpu& cpu, bool trace, bool system, std::uint64_t max_cycles) {
    devices::Pl011 uart([](std::uint8_t byte) { std::cout.put(static_cast<char>(byte)).flush(); });
    if (!cpu.bus().map_mmio(
            pl011_base, devices::Pl011::address_space_size,
            [&](std::uint64_t offset, std::size_t bytes) { return uart.read(offset, bytes); },
            [&](std::uint64_t offset, std::size_t bytes, std::uint64_t value) { uart.write(offset, bytes, value); })) {
        std::cerr << "Failed to map PL011 UART.\n";
        return 1;
    }
    cpu.set_memory_fault_exceptions(system);
    if (system) {
        auto& gic = cpu.gic();
        if (!cpu.bus().map_mmio(
                gic_distributor_base, devices::GicV2::distributor_size,
                [&gic](std::uint64_t offset, std::size_t bytes) { return gic.read_distributor(offset, bytes); },
                [&gic](std::uint64_t offset, std::size_t bytes, std::uint64_t value) {
                    gic.write_distributor(offset, bytes, value);
                }) || !cpu.bus().map_mmio(
                gic_cpu_interface_base, devices::GicV2::cpu_interface_size,
                [&gic](std::uint64_t offset, std::size_t bytes) { return gic.read_cpu_interface(offset, bytes); },
                [&gic](std::uint64_t offset, std::size_t bytes, std::uint64_t value) {
                    gic.write_cpu_interface(offset, bytes, value);
                })) {
            std::cerr << "Failed to map GICv2.\n";
            return 1;
        }
    } else {
        install_default_svc(cpu);
    }
    const auto has_budget = [&] { return max_cycles == 0 || cpu.total_cycles() < max_cycles; };
    while (!cpu.is_halted() && has_budget()) {
        const std::uint64_t pc_before = trace ? cpu.pc().data : 0;
        const unsigned el_before = cpu.exception_level();
        const std::uint64_t cyc_before = cpu.total_cycles();
        auto cycle = cpu.step_cycle_result();
        while (cycle.status == CycleStatus::success && cpu.is_busy() && has_budget()) {
            cycle.status = cpu.step_cycle_result().status;
        }
        if (cycle.status != CycleStatus::success) {
            print_execution_error(cycle, cpu.pc().data);
            dump_registers(cpu);
            return 1;
        }
        if (trace) {
            const std::uint64_t delta = cpu.total_cycles() - cyc_before;
            std::cout << "  PC=0x" << std::hex << std::setw(4) << std::setfill('0') << pc_before;
            if (cycle.irq_taken) std::cout << " | IRQ";
            else if (cycle.instruction_fetched) std::cout << " | INSN=0x" << std::setw(8) << cycle.instruction.data;
            else std::cout << " | FETCH FAULT";
            std::cout << " | +" << std::dec << delta << " cyc";
            if (cpu.is_busy()) std::cout << " (in progress)";
            std::cout << " | EL=" << el_before;
            if (cpu.exception_level() != el_before) std::cout << " -> " << cpu.exception_level();
            std::cout << '\n';
        }
    }

    dump_registers(cpu);
    if (!cpu.is_halted()) {
        std::cerr << "Cycle limit reached (" << max_cycles << " cycles) at PC=0x"
                  << std::hex << cpu.pc().data << std::dec << '\n';
        return 2;
    }
    return 0;
}

template <typename Cpu>
int run_binary_file(const std::string& path, bool trace, bool system, std::uint64_t max_cycles) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        std::cerr << "Failed to open binary file: " << path << "\n";
        return 1;
    }

    const std::streamsize byte_len = file.tellg();
    if (byte_len > static_cast<std::streamsize>(Ram::default_size)) {
        std::cerr << "Binary is too large for RAM (" << byte_len << " bytes, maximum "
                  << Ram::default_size << " bytes).\n";
        return 1;
    }
    if (byte_len <= 0 || (byte_len % 4) != 0) {
        std::cerr << "Binary size must be a positive multiple of 4 bytes.\n";
        return 1;
    }
    file.seekg(0, std::ios::beg);

    std::vector<std::uint8_t> raw(static_cast<std::size_t>(byte_len));
    if (!file.read(reinterpret_cast<char*>(raw.data()), byte_len)) {
        std::cerr << "Failed to read binary file.\n";
        return 1;
    }

    Cpu cpu;
    if (!cpu.ram().load_bytes(0, raw.data(), raw.size())) {
        std::cerr << "Failed to load binary into RAM.\n";
        return 1;
    }
    cpu.set_pc(0);
    cpu.set_sp(cpu.ram().size() - 0x1000);
    return run_guest(cpu, trace, system, max_cycles);
}

template <typename Cpu>
int run_linux_image(const std::string& image_path, const std::string& dtb_path,
                    bool trace, std::uint64_t max_cycles) {
    using BootImage = boot::Arm64LinuxImage;
    BootImage image;
    std::string error;
    if (!image.open(image_path, dtb_path, error)) {
        std::cerr << error << '\n';
        return 1;
    }

    try {
        Cpu cpu(BootImage::ram_size, BootImage::ram_base);
        if (!image.load_into(cpu.ram(), error)) {
            std::cerr << error << '\n';
            return 1;
        }
        cpu.set_pc(image.entry());
        cpu.write_x(0, BootImage::dtb_address);
        std::cout << "Linux boot | RAM=1 GiB at 0x" << std::hex << BootImage::ram_base
                  << " | Image=0x" << image.entry() << " | DTB=0x" << BootImage::dtb_address << std::dec << '\n';
        return run_guest(cpu, trace, true, max_cycles);
    } catch (const std::bad_alloc&) {
        std::cerr << "Not enough host memory for Linux boot with 1 GiB of guest RAM.\n";
        return 1;
    }
}

template <typename Cpu>
int run_cli(int argc, char* argv[]) {
    if (argc < 2) {
        run_self_tests<Cpu>();
        run_recursive_sum_demo<Cpu>();
        run_mul_div_trace_demo<Cpu>();
        return 0;
    }

    const bool linux_boot = std::string(argv[1]) == "--linux";
    if (linux_boot && argc < 3) {
        std::cerr << "Usage: arm64_cpu [--perf] --linux Image --dtb file.dtb [--trace] [--max-cycles N]\n";
        return 1;
    }

    const int path_arg = linux_boot ? 2 : 1;
    std::string dtb_path;
    bool trace = false;
    bool system = false;
    std::uint64_t max_cycles = 1000000;
    for (int i = path_arg + 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--trace") {
            trace = true;
        } else if (arg == "--system") {
            system = true;
        } else if (arg == "--max-cycles" && i + 1 < argc) {
            max_cycles = std::strtoull(argv[++i], nullptr, 10);
        } else if (linux_boot && arg == "--dtb" && i + 1 < argc) {
            dtb_path = argv[++i];
        } else if (linux_boot) {
            std::cerr << "Invalid Linux boot argument: " << arg << '\n';
            return 1;
        }
    }
    if (linux_boot) {
        if (dtb_path.empty()) {
            std::cerr << "Linux boot requires --dtb file.dtb.\n";
            return 1;
        }
        return run_linux_image<Cpu>(argv[path_arg], dtb_path, trace, max_cycles);
    }
    return run_binary_file<Cpu>(argv[path_arg], trace, system, max_cycles);
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc >= 2 && std::string(argv[1]) == "--perf") {
        return run_cli<perf::Arm64Cu>(argc - 1, argv + 1);
    }
    return run_cli<Arm64Cu>(argc, argv);
}
