#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "CU/arm_64_cu.h"

using common::types::bits_t;
using namespace common::types;
using namespace cu::arm64;

namespace {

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

void dump_registers(const Arm64Cu& cpu) {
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
    std::cout << "\n";
}

void install_default_svc(Arm64Cu& cpu, bool quiet = false) {
    cpu.set_svc_handler([quiet](Arm64Cu& c, std::uint16_t imm) {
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

void run_self_tests() {
    // 1. Immediate + Register 산술/논리/시프트/Bitfield/Extract/조건선택·비교
    {
        Arm64Cu cpu;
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
        Arm64Cu cpu;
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
        Arm64Cu cpu;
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

    std::cout << "[PASS] Built-in ARM64 ISA self-tests passed.\n\n";
}

void run_recursive_sum_demo() {
    std::cout << "=== Demo 1: Recursive ARM64 sum(10) (RAM fetch + stack frames + SVC) ===\n";
    Arm64Cu cpu;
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

void run_mul_div_trace_demo() {
    std::cout << "=== Demo 2: Multi-cycle MUL/UDIV + BitManip trace ===\n";
    Arm64Cu cpu;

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

int run_binary_file(const std::string& path, bool trace, std::uint64_t max_cycles) {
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

    Arm64Cu cpu;
    install_default_svc(cpu);
    for (std::size_t i = 0; i < raw.size(); ++i) {
        cpu.ram().write8(i, raw[i]);
    }
    cpu.set_pc(0x0000);
    cpu.set_sp(cpu.ram().size() - 0x1000);

    const auto has_budget = [&] { return max_cycles == 0 || cpu.total_cycles() < max_cycles; };
    while (!cpu.is_halted() && has_budget()) {
        const std::uint64_t pc_before = trace ? cpu.pc().data : 0;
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
            std::cout << "  PC=0x" << std::hex << std::setw(4) << std::setfill('0') << pc_before
                      << " | INSN=0x" << std::setw(8) << cycle.instruction.data
                      << " | +" << std::dec << delta << " cyc";
            if (cpu.is_busy()) std::cout << " (in progress)";
            std::cout << "\n";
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

} // namespace

int main(int argc, char* argv[]) {
    if (argc >= 2) {
        std::string bin_path = argv[1];
        bool trace = false;
        std::uint64_t max_cycles = 1000000;
        for (int i = 2; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--trace") {
                trace = true;
            } else if (arg == "--max-cycles" && i + 1 < argc) {
                max_cycles = std::strtoull(argv[++i], nullptr, 10);
            }
        }
        return run_binary_file(bin_path, trace, max_cycles);
    }

    run_self_tests();
    run_recursive_sum_demo();
    run_mul_div_trace_demo();
    return 0;
}
