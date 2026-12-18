#ifndef ARM_64_CU_C_H
#define ARM_64_CU_C_H

#include <cstdint>
#include <cstddef>
#include <functional>
#include <type_traits>
#include <utility>

#include "ALU/alu.h"
#include "bus/memory_bus.h"
#include "common/common_functions.h"
#include "common/common_types.h"
#include "devices/generic_timer.h"
#include "devices/gic_v2.h"
#include "mmu/stage1.h"
#include "Register/D_flip_flop/flip_flop.h"
#include "perf/integer_ops.h"

namespace cu::arm64{
    using bus::MemoryBus;
    using common::types::bits_t;
    using common::types::bits_cal_result_t;
    using common::functions::mux;
    using common::functions::mux4;
    using common::functions::mux8;
    using common::functions::mux32;
    using common::functions::mux64;
    using common::functions::dmux32;
    using storage::flip_flop_memory::BitsRegister;
    using storage::memory::Ram;

    // cu_result_t::options (16 bits) 레이아웃
    // [4:0]  : ALU 5비트 op (alu::alu_cal 에 그대로 전달)
    // [9:5]  : 목적지 레지스터 번호 Rd (0..31) / CCMP·CCMN 거짓 분기 시 [8:5]=즉시값 NZCV
    // [10]   : sf (1: 64비트 X 레지스터, 0: 32비트 W 레지스터)
    // [11]   : set_flags (1: NZCV 플래그 갱신)
    // [12]   : reg_write (1: Rd 레지스터에 결과 기록)
    // [13]   : rd_is_sp (reg_write=1: Rd==31을 SP로 취급 / reg_write=0 & set_flags=1: [8:5]를 NZCV에 직접 기록)
    // [14]   : pc_write (1: ALU 결과를 PC에 기록, reg_write 동시 활성화 시 Rd에 PC+4 기록)
    // [15]   : unsupported (1: 미지원·미정의 명령어, 실행 중 새 명령 발행 거절, 인출·메모리 접근 실패)
    constexpr inline std::uint8_t opt_alu_op_offset      = 0;
    constexpr inline std::uint8_t opt_rd_offset          = 5;
    constexpr inline std::uint8_t opt_sf_offset          = 10;
    constexpr inline std::uint8_t opt_set_flags_offset   = 11;
    constexpr inline std::uint8_t opt_reg_write_offset   = 12;
    constexpr inline std::uint8_t opt_rd_is_sp_offset    = 13;
    constexpr inline std::uint8_t opt_pc_write_offset    = 14;
    constexpr inline std::uint8_t opt_unsupported_offset = 15;

    // cu_mem_t::ctrl (11 bits) 레이아웃
    // [0]   : is_mem     (1: 메모리 접근 명령어)
    // [1]   : is_store   (1: Store, 0: Load)
    // [2]   : is_pair    (1: LDP/STP/LDPSW/LDXP/STXP 쌍 접근)
    // [4:3] : size_code  (00=1B, 01=2B, 10=4B, 11=8B)
    // [5]   : sign_ext   (1: Load 시 부호 확장 - LDRSB/LDRSH/LDRSW/LDPSW)
    // [6]   : writeback  (1: 베이스 레지스터 Rn에 계산된 주소(op1+op2) 기록)
    // [7]   : post_index (1: 메모리 주소로 op1 사용, 0: op1+op2 사용)
    // [8]   : is_excl    (1: LDXR/STXR/LDXP/STXP Exclusive 모니터 연동)
    // [9]   : is_cas     (1: CAS/CASB/CASH 원자적 비교 후 교환)
    // [10]  : is_ordered (1: LDAR/STLR 및 바이트·하프워드 변형)
    constexpr inline std::uint8_t mem_is_mem_offset     = 0;
    constexpr inline std::uint8_t mem_is_store_offset   = 1;
    constexpr inline std::uint8_t mem_is_pair_offset    = 2;
    constexpr inline std::uint8_t mem_size_offset       = 3;
    constexpr inline std::uint8_t mem_sign_ext_offset   = 5;
    constexpr inline std::uint8_t mem_writeback_offset  = 6;
    constexpr inline std::uint8_t mem_post_index_offset = 7;
    constexpr inline std::uint8_t mem_is_excl_offset    = 8;
    constexpr inline std::uint8_t mem_is_cas_offset     = 9;
    constexpr inline std::uint8_t mem_is_ordered_offset = 10;

    struct cu_mem_t{
        bits_t<64> store_val;
        bits_t<64> store_val2;
        bits_t<5>  rn;
        bits_t<5>  rt2;
        bits_t<11> ctrl;
    };

    // cu_mcycle_t::ctrl (4 bits) 레이아웃 (멀티사이클 마이크로옵 제어)
    // [0]   : is_mcycle     (1: 멀티사이클 마이크로옵 시퀀스 진입)
    // [2:1] : kind          (00=MUL_ACC, 01=MUL_HIGH, 10=DIV)
    // [3]   : sub_or_signed (MUL_ACC: 1=MSUB/0=MADD, MUL_HIGH: 1=SMULH/0=UMULH, DIV: 1=SDIV/0=UDIV)
    constexpr inline std::uint8_t mc_is_mcycle_offset     = 0;
    constexpr inline std::uint8_t mc_kind_offset          = 1;
    constexpr inline std::uint8_t mc_sub_or_signed_offset = 3;

    constexpr inline std::uint8_t mc_kind_mul_acc  = 0;
    constexpr inline std::uint8_t mc_kind_mul_high = 1;
    constexpr inline std::uint8_t mc_kind_div      = 2;

    struct cu_mcycle_t{
        bits_t<64> op3;  // MADD/MSUB/SMADDL/UMADDL용 Ra 값
        bits_t<4>  ctrl;
    };

    // cu_sys_t::ctrl (5 bits) 레이아웃 (시스템/예외 명령어 제어)
    // [0]   : is_sys (1: 예외/특수 시스템 명령어)
    // [4:1] : sys_op
    constexpr inline std::uint8_t sys_is_sys_offset = 0;
    constexpr inline std::uint8_t sys_op_offset     = 1;

    constexpr inline std::uint8_t sys_op_daif  = 0;
    constexpr inline std::uint8_t sys_op_hlt   = 1;
    constexpr inline std::uint8_t sys_op_brk   = 2;
    constexpr inline std::uint8_t sys_op_svc   = 3;
    constexpr inline std::uint8_t sys_op_msr   = 4;
    constexpr inline std::uint8_t sys_op_clrex = 5;
    constexpr inline std::uint8_t sys_op_mrs   = 6;
    constexpr inline std::uint8_t sys_op_eret  = 7;
    constexpr inline std::uint8_t sys_op_dc_civac = 8;
    constexpr inline std::uint8_t sys_op_dc_ivac  = 9;
    constexpr inline std::uint8_t sys_op_tlbi_vmalle1 = 10;

    struct cu_sys_t{
        bits_t<16> imm16; // 예외 즉시값 또는 MRS/MSR의 시스템 레지스터 번호
        bits_t<5>  ctrl;
    };

    struct cu_result_t{
        bits_t<64>  op1;
        bits_t<64>  op2;
        bits_t<16>  options;
        cu_mem_t    mem;
        cu_mcycle_t mcycle;
        cu_sys_t    sys;
    };

    enum class CycleStatus{
        success,
        halted,
        unaligned_pc,
        fetch_out_of_bounds,
        unsupported_instruction,
        data_out_of_bounds,
        unaligned_data
    };

    struct CycleResult{
        CycleStatus status;
        bits_t<32> instruction;
        bool instruction_fetched = false;
        bool irq_taken = false;
    };

    template <bool Direct>
    class BasicArm64Cu{
    public:
        using SvcHandler = std::function<void(BasicArm64Cu&, std::uint16_t)>;

        explicit BasicArm64Cu(std::size_t ram_bytes = Ram::default_size, std::uint64_t ram_base = 0)
            : bus_(ram_bytes, ram_base) {}

        inline bits_t<32> fetch() const {
            bits_t<32> command;
            try_fetch(command);
            return command;
        }

        inline bool try_fetch(bits_t<32>& command) const {
            return fetch_instruction(command).status == CycleStatus::success;
        }

        inline cu_result_t decode(const bits_t<32>& command) const {
            //28~25까지 모두 0이면 RESERVED / SVE
            //27번째 비트가 0이고 26번째 비트가 0이면 imm
            //27번째 비트가 0이고 26번째 비트가 1이면 branch/system
            //27번째 비트가 1이고 25번째가 0이면 Loads & Stores
            //27번째 비트가 1이고 25번째가 1이고 26번째가 0이면 Data Processing(REG)
            //27번째 비트가 1이고 25번째가 1이고 26번째가 1이면 FP & SIMD

            std::uint8_t bit28 = command.get_bit(28);
            std::uint8_t bit27 = command.get_bit(27);
            std::uint8_t bit26 = command.get_bit(26);
            std::uint8_t bit25 = command.get_bit(25);

            if constexpr (Direct) {
                if (!bit27) {
                    if (!bit28) return reserved_decode(command);
                    return bit26 ? branch_system_decode(command) : imm_decode(command);
                }
                if (!bit25) return loads_and_store_decode(command);
                return bit26 ? fp_simd_decode(command) : data_processing_decode(command);
            } else {

                auto decoded0 = reserved_decode(command);
                auto decoded1 = imm_decode(command);
                auto decoded2 = branch_system_decode(command);
                auto decoded3 = loads_and_store_decode(command);
                auto decoded4 = data_processing_decode(command);
                auto decoded5 = fp_simd_decode(command);

                return mux_cu_result(
                    mux_cu_result(decoded0, mux_cu_result(decoded1, decoded2, bit26), bit28),
                    mux_cu_result(decoded3, mux_cu_result(decoded4, decoded5, bit26), bit25),
                    bit27
                );
            }
        }

        inline bool execute(const cu_result_t& decoded_command){
            if(halted_ || uop_.active) return false;
            return execute_instruction(decoded_command) == CycleStatus::success;
        }

    private:
        inline CycleStatus execute_instruction(const cu_result_t& decoded_command){
            if(illegal_execution_state_){
                take_synchronous_exception(pc_reg_.out(), esr_a64 | esr_illegal_state);
                advance_cycle();
                return CycleStatus::success;
            }
            if(decoded_command.options.get_bit(opt_unsupported_offset)){
                return CycleStatus::unsupported_instruction;
            }

            if(decoded_command.sys.ctrl.get_bit(sys_is_sys_offset)){
                return execute_system_instruction(decoded_command);
            }

            // 멀티사이클 명령어(곱셈/나눗셈)는 CU 내부 마이크로옵 FSM으로 진입하고 PC를 정지(stall)
            if(decoded_command.mcycle.ctrl.get_bit(mc_is_mcycle_offset)){
                start_micro_op(decoded_command);
                advance_cycle();
                return CycleStatus::success;
            }

            const bits_t<5> alu_op(decoded_command.options.data >> opt_alu_op_offset);
            const bits_t<5> rd(decoded_command.options.data >> opt_rd_offset);
            const std::uint8_t sf = decoded_command.options.get_bit(opt_sf_offset);
            const std::uint8_t set_flags = decoded_command.options.get_bit(opt_set_flags_offset);
            const std::uint8_t reg_write = decoded_command.options.get_bit(opt_reg_write_offset);
            const std::uint8_t rd_is_sp = decoded_command.options.get_bit(opt_rd_is_sp_offset);
            const std::uint8_t pc_write = decoded_command.options.get_bit(opt_pc_write_offset);

            const std::uint8_t is_mem     = decoded_command.mem.ctrl.get_bit(mem_is_mem_offset);
            const std::uint8_t is_store   = decoded_command.mem.ctrl.get_bit(mem_is_store_offset);
            const std::uint8_t is_pair    = decoded_command.mem.ctrl.get_bit(mem_is_pair_offset);
            const bits_t<2>    size_code(decoded_command.mem.ctrl.data >> mem_size_offset);
            const std::uint8_t sign_ext   = decoded_command.mem.ctrl.get_bit(mem_sign_ext_offset);
            const std::uint8_t writeback  = decoded_command.mem.ctrl.get_bit(mem_writeback_offset);
            const std::uint8_t post_index = decoded_command.mem.ctrl.get_bit(mem_post_index_offset);
            const std::uint8_t is_excl    = decoded_command.mem.ctrl.get_bit(mem_is_excl_offset);
            const std::uint8_t is_cas     = decoded_command.mem.ctrl.get_bit(mem_is_cas_offset);
            const std::uint8_t is_ordered = decoded_command.mem.ctrl.get_bit(mem_is_ordered_offset);

            const auto [alu_result, alu_nzcv] = execute_alu(decoded_command, alu_op, sf, is_mem);

            // 메모리 접근 처리 (Load / Store / Pair / Exclusive / CAS / Base Writeback)
            const bits_t<64>   mem_addr   = mux_bits<64>(alu_result, decoded_command.op1, post_index);
            const std::size_t elem_bytes = std::size_t{1} << size_code.data;
            const auto access_bytes = elem_bytes * (is_pair ? 2 : 1);
            const bool data_write = is_store || is_cas;
            DataAddress physical;
            if(is_mem){
                const bool natural_alignment = is_excl || is_cas || is_ordered;
                const auto alignment = natural_alignment ? access_bytes : elem_bytes;
                const bool misaligned = (mem_addr.data & (alignment - 1)) != 0;
                const bool alignment_required = natural_alignment || mmu_.alignment_check_enabled();
                if(mmu_.enabled() && misaligned && alignment_required){
                    return handle_data_fault(mem_addr.data, mmu::alignment_fault, data_write);
                }
                const auto fault = prepare_data_access(mem_addr.data, elem_bytes, access_bytes,
                    data_write, is_excl || is_cas, physical);
                if(fault.code != mmu::no_fault){
                    return handle_data_fault(fault.address, fault.code, data_write);
                }
                if(misaligned && (alignment_required || physical.device)){
                    return handle_data_fault(mem_addr.data, mmu::alignment_fault, data_write);
                }
            }

            const auto size = static_cast<std::uint8_t>(size_code.data);
            const std::uint8_t do_load = is_mem & ((!is_store) | is_cas);
            bits_t<64> raw_load1, load_val1, load_val2;
            if (do_load) {
                if (!read_data(physical, 0, size, raw_load1)) {
                    return handle_data_fault(mem_addr.data, mmu::external_abort, data_write);
                }
                load_val1 = extend_loaded_value(raw_load1, size_code, sign_ext);
                if (is_pair) {
                    bits_t<64> raw_load2;
                    if (!read_data(physical, elem_bytes, size, raw_load2)) {
                        return handle_data_fault(mem_addr.data + elem_bytes, mmu::external_abort, data_write);
                    }
                    load_val2 = extend_loaded_value(raw_load2, size_code, sign_ext);
                }
            }

            // Exclusive Store / CAS 판정
            std::uint8_t excl_store_ok = 0;
            if(is_mem && is_excl && is_store){
                excl_store_ok = (excl_valid_ && excl_addr_ == physical.first && excl_size_ == access_bytes) ? 0x01 : 0x00;
                excl_valid_ = false;
            }

            std::uint8_t cas_match = 0;
            if(is_mem && is_cas){
                const std::uint64_t sz_mask = (elem_bytes == 8) ? ~std::uint64_t{0} : ((std::uint64_t{1} << (elem_bytes * 8)) - 1ULL);
                cas_match = ((raw_load1.data & sz_mask) == (decoded_command.mem.store_val2.data & sz_mask)) ? 0x01 : 0x00;
            }

            const std::uint8_t do_store = is_mem & ((is_store & ((!is_excl) | excl_store_ok)) | (is_cas & cas_match));
            if (do_store) {
                if (!write_data_memory(physical, 0, size, decoded_command.mem.store_val)) {
                    return handle_data_fault(mem_addr.data, mmu::external_abort, true);
                }
                if (is_pair && !write_data_memory(physical, elem_bytes, size, decoded_command.mem.store_val2)) {
                    return handle_data_fault(mem_addr.data + elem_bytes, mmu::external_abort, true);
                }
            }

            // Exclusive 모니터 갱신: LDXR/LDXP 설정, 비-exclusive Store가 감시 영역에 기록하면 해제
            if(is_mem && is_excl && !is_store){
                excl_valid_ = true;
                excl_addr_  = physical.first;
                excl_size_  = static_cast<std::uint8_t>(access_bytes);
            } else if(do_store && !is_excl && excl_valid_){
                const auto overlaps = [&](std::uint64_t address, std::size_t bytes) {
                    return address <= excl_addr_ ? excl_addr_ - address < bytes : address - excl_addr_ < excl_size_;
                };
                if(overlaps(physical.first, physical.first_bytes)
                    || (physical.first_bytes < access_bytes && overlaps(physical.second, access_bytes - physical.first_bytes))){
                    excl_valid_ = false;
                }
            }

            // Pre/Post-index 베이스 레지스터 Writeback (Rn=31은 항상 SP)
            bits_t<6> wb_addr(decoded_command.mem.rn.data); // w=0 (64비트 주소)
            write(wb_addr, alu_result, is_mem & writeback, 0x01);

            // 기본 다음 PC = PC + 4
            const auto pc_plus_4 = add_address(pc_reg_.out(), 4);

            // 일반 ALU 결과 / BL·BLR용 PC+4 / Load·CAS 결과 / STXR 상태(0=성공, 1=실패) 중 선택
            bits_t<64> non_mem_data  = mux_bits<64>(alu_result, pc_plus_4, pc_write);
            bits_t<64> mem_reg_data  = mux_bits<64>(non_mem_data, load_val1, do_load);
            bits_t<64> excl_st_val(!excl_store_ok);
            bits_t<64> write_data    = mux_bits<64>(mem_reg_data, excl_st_val, is_mem & is_excl & is_store);

            // 레지스터 기록 (bit 5 = w = !sf)
            bits_t<6> rd_addr((static_cast<std::uint64_t>(!sf) << 5) | rd.data);
            write(rd_addr, write_data, reg_write, rd_is_sp);

            // LDP / LDPSW / LDXP / LDAXP 두 번째 레지스터 기록 (Rt2=31은 XZR/WZR)
            bits_t<6> rt2_addr((static_cast<std::uint64_t>(!sf) << 5) | decoded_command.mem.rt2.data);
            write(rt2_addr, load_val2, do_load & is_pair, 0x00);

            // NZCV 플래그 기록 (CCMP/CCMN 조건 거짓 시 rd[3:0] 즉시값 NZCV 직접 기록)
            std::uint8_t direct_nzcv = (!reg_write) & set_flags & rd_is_sp;
            bits_t<4> next_nzcv = mux_bits<4>(alu_nzcv, bits_t<4>(rd.data), direct_nzcv);
            commit_register(nzcv_reg_, next_nzcv, set_flags);

            // 실행에 성공했으므로 PC를 갱신한다.
            bits_t<64> next_pc = mux_bits<64>(pc_plus_4, alu_result, pc_write);
            commit_register(pc_reg_, next_pc);
            advance_cycle();
            return CycleStatus::success;
        }

    public:
        // 1클록 사이클 실행: 멀티사이클 진행 중이면 ALU 마이크로옵 1회 수행, 아니면 새 명령 1회 실행
        // 반환값: true = 정상 1사이클 진행, false = halt/fetch/decode/메모리 오류
        inline bool step_cycle(const bits_t<32>& command){
            if(halted_) return false;
            if(uop_.active){
                execute_micro_op_cycle();
                return true;
            }
            if(take_pending_irq()) return true;
            auto decoded = decode(command);
            return execute(decoded);
        }

        inline bool step_cycle(){
            return step_cycle_result().status == CycleStatus::success;
        }

        // 새 명령을 인출한 경우에만 instruction에 해당 명령어가 들어간다.
        inline CycleResult step_cycle_result(){
            if(halted_) return {CycleStatus::halted, {}};
            if(uop_.active){
                execute_micro_op_cycle();
                return {CycleStatus::success, {}};
            }
            if(take_pending_irq()) return {CycleStatus::success, {}, false, true};
            bits_t<32> command;
            const auto fetch = fetch_instruction(command);
            if(fetch.status != CycleStatus::success) return {handle_fetch_fault(fetch), {}};
            return {execute_instruction(decode(command)), command, true};
        }

        // 명령어 1개가 완전히 끝날 때까지 실행 (멀티사이클 명령어는 완료될 때까지 자동 사이클 진행)
        // 이미 멀티사이클 명령을 실행 중이면 새 명령은 발행하지 않는다.
        inline cu_result_t step(const bits_t<32>& command){
            if(!halted_ && !uop_.active && take_pending_irq()) return {};
            return step_instruction(command);
        }

    private:
        inline cu_result_t step_instruction(const bits_t<32>& command){
            auto decoded = decode(command);
            if(!execute(decoded)){
                decoded.options.set_bit(opt_unsupported_offset, 0x01);
                return decoded;
            }
            while(uop_.active){
                execute_micro_op_cycle();
            }
            return decoded;
        }

    public:
        inline cu_result_t step(){
            if(halted_) return make_unsupported();
            if(uop_.active){
                const auto decoded = uop_.decoded;
                while(uop_.active){
                    execute_micro_op_cycle();
                }
                return decoded;
            }
            if(take_pending_irq()) return {};
            bits_t<32> command;
            const auto fetch = fetch_instruction(command);
            if(fetch.status == CycleStatus::success) return step_instruction(command);
            if(handle_fetch_fault(fetch) == CycleStatus::success) return {};
            return make_unsupported();
        }

        // HLT/BRK/오류 또는 max_cycles(0이면 무제한)에 도달할 때까지 RAM에서 fetch하여 실행
        inline std::uint64_t run(std::uint64_t max_cycles = 0){
            std::uint64_t executed = 0;
            while(!halted_ && (max_cycles == 0 || executed < max_cycles)){
                if(!step_cycle()) break;
                ++executed;
            }
            return executed;
        }

        inline bool is_busy() const { return uop_.active != 0; }
        inline bool is_halted() const { return halted_; }
        inline bool halted_by_brk() const { return halt_is_brk_; }
        inline std::uint16_t halt_code() const { return halt_code_; }
        inline std::uint16_t last_svc_imm() const { return last_svc_imm_; }
        inline void halt(std::uint16_t code = 0){
            halted_ = true;
            halt_code_ = code;
            halt_is_brk_ = false;
            advance_pc_on_resume_ = false;
        }
        inline void resume(){
            // HLT/BRK는 정지 위치를 PC에 남긴다. 호스트가 PC를 지정했다면 그 위치에서 재개한다.
            if(advance_pc_on_resume_){
                set_pc(pc_reg_.out().data + 4);
            }
            halted_ = false;
            halt_is_brk_ = false;
        }
        inline void set_svc_handler(SvcHandler handler){
            svc_handler_ = std::move(handler);
        }

        inline void set_memory_fault_exceptions(bool enabled){
            memory_fault_exceptions_ = enabled;
        }

        inline bits_t<64> tpidr_el0() const { return tpidr_el0_reg_.out(); }
        inline void set_tpidr_el0(std::uint64_t val){
            commit_register(tpidr_el0_reg_, bits_t<64>(val));
        }

        inline bool is_exclusive_active() const { return excl_valid_; }
        inline void clear_exclusive(){
            excl_valid_ = false;
            excl_addr_ = 0;
            excl_size_ = 0;
        }

        inline std::uint64_t total_cycles() const { return total_cycles_; }
        inline void reset_cycles() { total_cycles_ = 0; }

        // 메모리 접근 및 프로그램 적재 도우미
        inline MemoryBus& bus() { return bus_; }
        inline const MemoryBus& bus() const { return bus_; }
        inline devices::GicV2& gic() { return gic_; }
        inline Ram& ram() { return bus_.ram(); }
        inline const Ram& ram() const { return bus_.ram(); }

        inline bool load_program(std::uint64_t base_addr, const std::uint32_t* instructions, std::size_t count){
            return bus_.load_program(base_addr, instructions, count);
        }

        template <std::size_t N>
        inline bool load_program(std::uint64_t base_addr, const std::uint32_t (&instructions)[N]){
            return load_program(base_addr, instructions, N);
        }

        // 외부 테스트 및 상태 확인용 접근자
        inline bits_t<64> read_x(std::uint8_t reg_idx) const {
            return read1(bits_t<6>(reg_idx & 0x1F), 0x00);
        }

        inline bits_t<32> read_w(std::uint8_t reg_idx) const {
            return bits_t<32>(read1(bits_t<6>((1U << 5) | (reg_idx & 0x1F)), 0x00).data);
        }

        inline void write_x(std::uint8_t reg_idx, std::uint64_t val){
            write(bits_t<6>(reg_idx & 0x1F), bits_t<64>(val), 0x01, 0x00);
        }

        inline unsigned exception_level() const { return static_cast<unsigned>(pstate_mode_) >> 2; }

        inline bits_t<64> sp() const { return active_sp().out(); }
        inline void set_sp(std::uint64_t val){
            commit_register(active_sp(), bits_t<64>(val));
        }

        inline bits_t<64> pc() const { return pc_reg_.out(); }
        inline void set_pc(std::uint64_t val){
            commit_register(pc_reg_, bits_t<64>(val));
            advance_pc_on_resume_ = false;
        }

        inline bits_t<4> nzcv() const { return nzcv_reg_.out(); }
        inline void set_nzcv(const bits_t<4>& flags){
            commit_register(nzcv_reg_, flags);
        }

    private:
        enum class PStateMode : std::uint8_t { el0t = 0, el1t = 4, el1h = 5 };

        enum SystemRegister : std::uint16_t {
            sysreg_mdscr_el1   = 0x0012,
            sysreg_id_aa64pfr0_el1 = 0x4020,
            sysreg_id_aa64dfr0_el1 = 0x4028,
            sysreg_sctlr_el1   = 0x4080,
            sysreg_cpacr_el1   = 0x4082,
            sysreg_ttbr0_el1   = 0x4100,
            sysreg_ttbr1_el1   = 0x4101,
            sysreg_tcr_el1     = 0x4102,
            sysreg_spsr_el1   = 0x4200,
            sysreg_elr_el1    = 0x4201,
            sysreg_sp_el0     = 0x4208,
            sysreg_spsel      = 0x4210,
            sysreg_currentel  = 0x4212,
            sysreg_esr_el1    = 0x4290,
            sysreg_far_el1    = 0x4300,
            sysreg_mair_el1    = 0x4510,
            sysreg_vbar_el1   = 0x4600,
            sysreg_cntkctl_el1 = 0x4708,
            sysreg_ctr_el0    = 0x5801,
            sysreg_nzcv       = 0x5a10,
            sysreg_daif       = 0x5a11,
            sysreg_tpidr_el0  = 0x5e82,
            sysreg_cntfrq_el0 = 0x5f00,
            sysreg_cntvct_el0 = 0x5f02,
            sysreg_cntv_tval_el0 = 0x5f18,
            sysreg_cntv_ctl_el0  = 0x5f19,
            sysreg_cntv_cval_el0 = 0x5f1a
        };

        static constexpr std::uint32_t daif_mask = 0xfU << 6;
        static constexpr std::uint32_t irq_mask = 1U << 7;
        static constexpr std::uint32_t user_counter_enable = 1U << 1;
        static constexpr std::uint32_t user_timer_enable = 1U << 8;
        static constexpr std::uint64_t user_mask_access = 1ULL << 9;
        static constexpr std::uint64_t user_cache_type_access = 1ULL << 15; // SCTLR_EL1.UCT
        static constexpr std::uint64_t user_cache_maintenance = 1ULL << 26; // SCTLR_EL1.UCI
        static constexpr std::uint32_t cpacr_fpen_mask = 3U << 20; // CPACR_EL1.FPEN
        static constexpr std::uint32_t mdscr_control_mask =
            (1U << 15) | (1U << 13) | (1U << 12) | 1U; // MDE, KDE, TDCC, SS
        static constexpr std::uint64_t id_aa64pfr0_value =
            (0xfULL << 20) | (0xfULL << 16) // AdvSIMD and FP are absent.
            | (1ULL << 4) | 1ULL; // EL1 and EL0 are AArch64-only.
        static constexpr std::uint32_t dc_civac_encoding = 0xd50b7e20U; // SYS #3, C7, C14, #1, Xt
        static constexpr std::uint32_t dc_ivac_encoding  = 0xd5087620U; // SYS #0, C7, C6, #1, Xt
        static constexpr std::uint32_t tlbi_vmalle1_encoding = 0xd508871fU; // SYS #0, C8, C7, #0, XZR
        static constexpr std::uint32_t cache_line_words_log2 = 4; // 64 bytes, or 16 words
        static constexpr std::uint32_t cache_type_register = (1U << 31) | (1U << 24) // RES1, CWG
            | (cache_line_words_log2 << 16) | (3U << 14) | cache_line_words_log2; // DminLine, PIPT, IminLine
        static constexpr std::uint32_t pstate_il = 1U << 20;
        static constexpr std::uint32_t pstate_mode_mask = 0x1f;
        static constexpr std::uint32_t nzcv_mask = 0xfU << 28;
        static constexpr std::uint32_t esr_a64 = 1U << 25;
        static constexpr std::uint32_t esr_illegal_state = 0x0eU << 26;
        static constexpr std::uint32_t esr_svc = 0x15U << 26;
        static constexpr std::uint32_t esr_system_register_trap = 0x18U << 26;
        static constexpr std::uint32_t esr_instruction_abort = 0x20U << 26;
        static constexpr std::uint32_t esr_pc_alignment = 0x22U << 26;
        static constexpr std::uint32_t esr_data_abort = 0x24U << 26;
        static constexpr std::uint32_t esr_same_el = 1U << 26;
        static constexpr std::uint32_t esr_write = 1U << 6;
        static constexpr std::uint32_t esr_cache_maintenance = 1U << 8;
        struct FetchResult {
            CycleStatus status;
            std::uint8_t fault = mmu::no_fault;
        };

        struct DataFault {
            std::uint64_t address = 0;
            std::uint8_t code = mmu::no_fault;
        };

        struct DataAddress {
            std::uint64_t first = 0;
            std::uint64_t second = 0;
            std::size_t first_bytes = 0;
            bool device = false;

            std::uint64_t at(std::size_t offset) const {
                return offset < first_bytes ? first + offset : second + (offset - first_bytes);
            }

            bool splits_element(std::size_t offset, std::size_t bytes) const {
                return offset < first_bytes && offset + bytes > first_bytes;
            }
        };

        struct pending_instruction_t {
            std::uint8_t active = 0;
            std::uint8_t sf = 0;
            bits_t<5> rd;
            cu_result_t decoded;
        };

        // CU 내부 멀티사이클 마이크로옵 상태 (숨겨진 마이크로아키텍처 임시 레지스터)
        struct micro_op_state_t : pending_instruction_t {
            std::uint8_t kind = 0;          // 0=MUL_ACC, 1=MUL_HIGH, 2=DIV
            std::uint8_t phase = 0;         // 현재 마이크로옵 단계
            std::uint8_t sub_or_signed = 0; // MSUB / SMULH / SDIV 여부
            std::uint8_t sign_a = 0;        // 부호 저장 (SMULH / SDIV)
            std::uint8_t sign_b = 0;
            std::uint8_t div_zero = 0;      // 0 나눗셈 플래그
            std::uint8_t carry_bit = 0;     // 단계 간 1비트 캐리/몫 비트 전달
            bits_t<7>  iter;                // 반복 카운터 (0..32 또는 0..64)
            bits_t<64> reg_a;               // 피승수 / 제수
            bits_t<64> reg_b;               // 승수 / 피제수
            bits_t<64> reg_acc;             // 누적기 / 상위곱 / 나머지
            bits_t<64> reg_q;               // 하위곱 / 몫
        };

        struct direct_op_state_t : pending_instruction_t {
            bits_t<64> result;
            std::size_t cycles_left = 0;
        };

        template <std::size_t Size>
        using Register = std::conditional_t<Direct, perf::Register<Size>, BitsRegister<Size>>;
        Register<64> generic_regs_[31];
        Register<64> sp_el0_reg_;
        Register<64> sp_el1_reg_;
        Register<64> pc_reg_;
        Register<4> nzcv_reg_;
        Register<64> tpidr_el0_reg_;
        PStateMode pstate_mode_ = PStateMode::el1h;
        std::uint32_t daif_ = daif_mask;
        bool illegal_execution_state_ = false;
        std::uint64_t vbar_el1_ = 0;
        std::uint64_t elr_el1_ = 0;
        std::uint64_t far_el1_ = 0;
        std::uint32_t spsr_el1_ = 0;
        std::uint32_t esr_el1_ = 0;
        std::uint32_t cpacr_el1_ = 0;
        std::uint32_t mdscr_el1_ = 0;
        bool memory_fault_exceptions_ = false;
        MemoryBus bus_;
        mmu::Stage1 mmu_;
        devices::GenericTimer timer_;
        devices::GicV2 gic_;
        // Preserve the simulator's existing EL0 counter access at startup.
        std::uint32_t cntkctl_el1_ = user_counter_enable;
        std::conditional_t<Direct, direct_op_state_t, micro_op_state_t> uop_;
        std::uint64_t total_cycles_ = 0;
        bool halted_ = false;
        bool halt_is_brk_ = false;
        bool advance_pc_on_resume_ = false;
        std::uint16_t halt_code_ = 0;
        std::uint16_t last_svc_imm_ = 0;
        SvcHandler svc_handler_;
        bool excl_valid_ = false;
        std::uint64_t excl_addr_ = 0;
        std::uint8_t excl_size_ = 0;

        template <std::size_t Size>
        static void commit_register(Register<Size>& reg, const bits_t<Size>& value, std::uint8_t load = 1) {
            if constexpr (Direct) {
                if (load & 1) reg.store(value);
            } else {
                reg.tick(value, load, 0);
                reg.tick(value, load, 1);
            }
        }

        static bits_t<64> add_address(bits_t<64> base, std::uint64_t offset) {
            if constexpr (Direct) {
                return base.data + offset;
            } else {
                return alu::algebra::adder<64>(base, bits_t<64>(offset), bits_t<3>(0)).first;
            }
        }

        Register<64>& active_sp(){
            return pstate_mode_ == PStateMode::el1h ? sp_el1_reg_ : sp_el0_reg_;
        }

        const Register<64>& active_sp() const {
            return pstate_mode_ == PStateMode::el1h ? sp_el1_reg_ : sp_el0_reg_;
        }

        void enter_el1_exception(bits_t<64> return_pc, std::uint64_t offset){
            // AArch64 exception vector groups for current EL with SP0/SPx and lower EL.
            if(pstate_mode_ == PStateMode::el1h) offset += 0x200;
            if(pstate_mode_ == PStateMode::el0t) offset += 0x400;

            spsr_el1_ = static_cast<std::uint32_t>(nzcv_reg_.out().data << 28) | daif_
                | (illegal_execution_state_ ? pstate_il : 0) | static_cast<std::uint8_t>(pstate_mode_);
            elr_el1_ = return_pc.data;
            pstate_mode_ = PStateMode::el1h;
            daif_ = daif_mask;
            illegal_execution_state_ = false;
            commit_register(pc_reg_, add_address(bits_t<64>(vbar_el1_), offset));
        }

        void take_synchronous_exception(bits_t<64> return_pc, std::uint32_t syndrome){
            esr_el1_ = syndrome;
            enter_el1_exception(return_pc, 0);
        }

        void advance_cycle(){
            ++total_cycles_;
            timer_.tick();
            gic_.set_level(devices::GenericTimer::virtual_interrupt_id, timer_.irq_asserted());
        }

        bool take_pending_irq(){
            if((daif_ & irq_mask) || illegal_execution_state_ || !gic_.irq_pending()) return false;
            // No instruction has been fetched yet. Resume at this PC after ERET.
            enter_el1_exception(pc_reg_.out(), 0x80);
            advance_cycle();
            return true;
        }

        CycleStatus take_memory_exception(std::uint64_t address, std::uint32_t syndrome){
            far_el1_ = address;
            take_synchronous_exception(pc_reg_.out(), esr_a64 | syndrome);
            advance_cycle();
            return CycleStatus::success;
        }

        CycleStatus handle_fetch_fault(FetchResult fetch){
            if(!memory_fault_exceptions_ && !mmu_.enabled()) return fetch.status;
            const auto syndrome = fetch.status == CycleStatus::unaligned_pc ? esr_pc_alignment
                : esr_instruction_abort | (exception_level() == 1 ? esr_same_el : 0) | fetch.fault;
            return take_memory_exception(pc_reg_.out().data, syndrome);
        }

        CycleStatus handle_data_fault(std::uint64_t address, std::uint8_t fault, bool write, std::uint32_t iss_flags = 0){
            if(!memory_fault_exceptions_ && !mmu_.enabled()){
                return fault == mmu::alignment_fault ? CycleStatus::unaligned_data : CycleStatus::data_out_of_bounds;
            }
            const auto same_el = exception_level() == 1 ? esr_same_el : 0;
            return take_memory_exception(address, esr_data_abort | same_el | (write ? esr_write : 0) | iss_flags | fault);
        }

        DataFault prepare_data_access(std::uint64_t address, std::size_t element_bytes, std::size_t bytes,
                                      bool write, bool ram_only, DataAddress& physical) const {
            const auto bus_access = write ? MemoryBus::Access::write : MemoryBus::Access::read;
            const auto contains = [&](std::uint64_t start, std::size_t length) {
                return ram_only ? bus_.contains_ram(start, length) : bus_.contains(start, length, bus_access);
            };

            const auto access = write ? mmu::Access::write : mmu::Access::read;
            const bool user = exception_level() == 0;
            const auto first = mmu_.translate(bus_, address, access, user);
            if(first.fault != mmu::no_fault) return {address, first.fault};

            physical = {first.physical_address, 0, bytes, first.device};
            const auto page_remaining = mmu::page_size - (address & (mmu::page_size - 1));
            if(mmu_.enabled() && bytes > page_remaining){
                // 두 페이지를 모두 변환하고 검사한 뒤 읽기나 쓰기를 시작한다.
                const auto second_address = address + page_remaining;
                if(second_address < address) return {address, mmu::address_size_fault};
                const auto second = mmu_.translate(bus_, second_address, access, user);
                if(second.fault != mmu::no_fault) return {second_address, second.fault};
                physical.second = second.physical_address;
                physical.first_bytes = static_cast<std::size_t>(page_remaining);
                physical.device = first.device || second.device;
                if(!contains(physical.first, physical.first_bytes)) return {address, mmu::external_abort};
                if(!contains(physical.second, bytes - physical.first_bytes)) return {second_address, mmu::external_abort};
                return {};
            }

            if(!contains(physical.first, bytes)){
                const auto failed_offset = bytes > element_bytes && contains(physical.first, element_bytes)
                    ? element_bytes : 0;
                return {address + failed_offset, mmu::external_abort};
            }
            return {};
        }

        bool read_data(const DataAddress& address, std::size_t offset, std::uint8_t size, bits_t<64>& value) const {
            const std::size_t bytes = std::size_t{1} << size;
            if(!address.splits_element(offset, bytes)) return bus_.try_read(address.at(offset), size, value);
            std::uint64_t combined = 0;
            for(std::size_t i = 0; i < bytes; ++i){
                bits_t<64> byte;
                if(!bus_.try_read(address.at(offset + i), 0, byte)) return false;
                combined |= byte.data << (8 * i);
            }
            value = bits_t<64>(combined);
            return true;
        }

        bool write_data_memory(const DataAddress& address, std::size_t offset, std::uint8_t size, bits_t<64> value){
            const std::size_t bytes = std::size_t{1} << size;
            if(!address.splits_element(offset, bytes)) return bus_.try_write(address.at(offset), size, value);
            for(std::size_t i = 0; i < bytes; ++i){
                const bits_t<64> byte((value.data >> (8 * i)) & 0xff);
                if(!bus_.try_write(address.at(offset + i), 0, byte)) return false;
            }
            return true;
        }

        void return_from_exception(){
            const auto saved_mode = static_cast<PStateMode>(spsr_el1_ & pstate_mode_mask);
            const bool valid_mode = saved_mode == PStateMode::el0t || saved_mode == PStateMode::el1t
                || saved_mode == PStateMode::el1h;
            if(valid_mode) pstate_mode_ = saved_mode;
            illegal_execution_state_ = !valid_mode || (spsr_el1_ & pstate_il) != 0;
            daif_ = spsr_el1_ & daif_mask;
            set_nzcv(bits_t<4>(spsr_el1_ >> 28));
            clear_exclusive();
            commit_register(pc_reg_, bits_t<64>(elr_el1_));
        }

        bool can_access_system_register(SystemRegister reg, bool read) const {
            if(reg == sysreg_nzcv || reg == sysreg_tpidr_el0 || reg == sysreg_daif) return true;
            if(reg == sysreg_ctr_el0 || reg == sysreg_cntvct_el0) return read;
            if(reg == sysreg_cntfrq_el0) return read || exception_level() == 1;
            if(reg >= sysreg_cntv_tval_el0 && reg <= sysreg_cntv_cval_el0) return true;
            if(exception_level() == 0) return false;
            if(reg == sysreg_sp_el0) return pstate_mode_ == PStateMode::el1h;
            return reg != sysreg_currentel || read;
        }

        bool trap_el0_system_access(SystemRegister reg, bool read) const {
            if(exception_level() != 0) return false;
            if(reg == sysreg_daif) return (mmu_.sctlr & user_mask_access) == 0;
            if(reg == sysreg_ctr_el0) return read && (mmu_.sctlr & user_cache_type_access) == 0;
            if(reg >= sysreg_cntv_tval_el0 && reg <= sysreg_cntv_cval_el0){
                return (cntkctl_el1_ & user_timer_enable) == 0;
            }
            return read && (reg == sysreg_cntfrq_el0 || reg == sysreg_cntvct_el0)
                && (cntkctl_el1_ & user_counter_enable) == 0;
        }

        static std::uint32_t system_access_syndrome(std::uint32_t encoding, std::uint32_t rt, bool read){
            const auto op0 = (encoding >> 14) & 3U;
            const auto op1 = (encoding >> 11) & 7U;
            const auto crn = (encoding >> 7) & 15U;
            const auto crm = (encoding >> 3) & 15U;
            const auto op2 = encoding & 7U;
            return esr_a64 | esr_system_register_trap | (op0 << 20) | (op2 << 17)
                | (op1 << 14) | (crn << 10) | (rt << 5) | (crm << 1) | static_cast<std::uint32_t>(read);
        }

        std::uint64_t read_system_register(SystemRegister reg) const {
            switch(reg){
            case sysreg_mdscr_el1:  return mdscr_el1_;
            case sysreg_id_aa64pfr0_el1: return id_aa64pfr0_value;
            case sysreg_id_aa64dfr0_el1: return 0; // Temporary value for Linux boot testing.
            case sysreg_sctlr_el1:  return mmu_.sctlr;
            case sysreg_cpacr_el1:  return cpacr_el1_;
            case sysreg_ttbr0_el1:  return mmu_.ttbr0;
            case sysreg_ttbr1_el1:  return mmu_.ttbr1;
            case sysreg_tcr_el1:    return mmu_.tcr;
            case sysreg_spsr_el1:   return spsr_el1_;
            case sysreg_elr_el1:    return elr_el1_;
            case sysreg_sp_el0:     return sp_el0_reg_.out().data;
            case sysreg_spsel:      return pstate_mode_ == PStateMode::el1h;
            case sysreg_currentel:  return exception_level() << 2;
            case sysreg_esr_el1:    return esr_el1_;
            case sysreg_far_el1:    return far_el1_;
            case sysreg_mair_el1:   return mmu_.mair;
            case sysreg_vbar_el1:   return vbar_el1_;
            case sysreg_cntkctl_el1: return cntkctl_el1_;
            case sysreg_ctr_el0:    return cache_type_register;
            case sysreg_nzcv:       return nzcv_reg_.out().data << 28;
            case sysreg_daif:       return daif_;
            case sysreg_tpidr_el0:  return tpidr_el0_reg_.out().data;
            case sysreg_cntfrq_el0: return timer_.frequency();
            case sysreg_cntvct_el0: return timer_.counter();
            case sysreg_cntv_tval_el0: return timer_.timer_value();
            case sysreg_cntv_ctl_el0:  return timer_.control();
            case sysreg_cntv_cval_el0: return timer_.compare();
            }
            return 0;
        }

        void write_system_register(SystemRegister reg, std::uint64_t value){
            switch(reg){
            case sysreg_mdscr_el1: mdscr_el1_ = static_cast<std::uint32_t>(value) & mdscr_control_mask; break;
            case sysreg_sctlr_el1: mmu_.sctlr = value; break;
            case sysreg_cpacr_el1: cpacr_el1_ = static_cast<std::uint32_t>(value) & cpacr_fpen_mask; break;
            case sysreg_ttbr0_el1: mmu_.ttbr0 = value; break;
            case sysreg_ttbr1_el1: mmu_.ttbr1 = value; break;
            case sysreg_tcr_el1:   mmu_.tcr = value; break;
            case sysreg_spsr_el1:
                spsr_el1_ = static_cast<std::uint32_t>(value) & (nzcv_mask | pstate_il | daif_mask | pstate_mode_mask);
                break;
            case sysreg_elr_el1:   elr_el1_ = value; break;
            case sysreg_sp_el0:    commit_register(sp_el0_reg_, bits_t<64>(value)); break;
            case sysreg_spsel:     pstate_mode_ = (value & 1) ? PStateMode::el1h : PStateMode::el1t; break;
            case sysreg_esr_el1:   esr_el1_ = static_cast<std::uint32_t>(value); break;
            case sysreg_far_el1:   far_el1_ = value; break;
            case sysreg_mair_el1:  mmu_.mair = value; break;
            case sysreg_vbar_el1:  vbar_el1_ = value & ~0x7ffULL; break;
            case sysreg_cntkctl_el1:
                cntkctl_el1_ = static_cast<std::uint32_t>(value) & (user_counter_enable | user_timer_enable);
                break;
            case sysreg_nzcv:      set_nzcv(bits_t<4>(value >> 28)); break;
            case sysreg_daif:      daif_ = static_cast<std::uint32_t>(value) & daif_mask; break;
            case sysreg_tpidr_el0: set_tpidr_el0(value); break;
            case sysreg_cntfrq_el0:    timer_.set_frequency(static_cast<std::uint32_t>(value)); break;
            case sysreg_cntv_tval_el0: timer_.set_timer_value(static_cast<std::uint32_t>(value)); break;
            case sysreg_cntv_ctl_el0:  timer_.set_control(static_cast<std::uint32_t>(value)); break;
            case sysreg_cntv_cval_el0: timer_.set_compare(value); break;
            case sysreg_id_aa64pfr0_el1:
            case sysreg_id_aa64dfr0_el1:
            case sysreg_ctr_el0:
            case sysreg_currentel:
            case sysreg_cntvct_el0: break; // 읽기 전용
            }
        }

        CycleStatus execute_system_instruction(const cu_result_t& decoded){
            const auto operation = static_cast<std::uint8_t>(decoded.sys.ctrl.data >> sys_op_offset);
            const auto operand = static_cast<std::uint16_t>(decoded.sys.imm16.data);
            const auto pc = pc_reg_.out();
            const auto next_pc = add_address(pc, 4);

            switch(operation){
            case sys_op_daif: {
                if(trap_el0_system_access(sysreg_daif, false)){
                    constexpr auto sctlr_uma_trap = (3U << 14) | (4U << 10) | (31U << 5);
                    const auto clr = (operand >> 4) & 1;
                    const auto iss = sctlr_uma_trap | ((6U | clr) << 17) | ((operand & 0xfU) << 1);
                    take_synchronous_exception(pc, esr_a64 | esr_system_register_trap | iss);
                    break;
                }
                const auto mask = static_cast<std::uint32_t>(operand & 0xfU) << 6;
                if(operand & 0x10) daif_ &= ~mask;
                else daif_ |= mask;
                commit_register(pc_reg_, next_pc);
                break;
            }
            case sys_op_hlt:
            case sys_op_brk:
                halt(operand);
                halt_is_brk_ = operation == sys_op_brk;
                advance_pc_on_resume_ = true;
                break;
            case sys_op_svc:
                last_svc_imm_ = operand;
                if(svc_handler_){
                    commit_register(pc_reg_, next_pc);
                    advance_cycle();
                    svc_handler_(*this, operand);
                    return CycleStatus::success;
                }
                take_synchronous_exception(next_pc, esr_svc | esr_a64 | operand);
                break;
            case sys_op_eret:
                if(exception_level() == 0) take_synchronous_exception(pc, esr_a64);
                else return_from_exception();
                break;
            case sys_op_clrex:
                clear_exclusive();
                commit_register(pc_reg_, next_pc);
                break;
            case sys_op_tlbi_vmalle1:
                if(exception_level() == 0){
                    take_synchronous_exception(pc, esr_a64);
                } else {
                    // The stage-1 MMU walks the page tables on every access.
                    commit_register(pc_reg_, next_pc);
                }
                break;
            case sys_op_dc_civac:
            case sys_op_dc_ivac: {
                const bool invalidate_only = operation == sys_op_dc_ivac;
                const bool user = exception_level() == 0;
                if(user){
                    if(invalidate_only){
                        take_synchronous_exception(pc, esr_a64); // DC IVAC is undefined at EL0.
                        break;
                    }
                    if((mmu_.sctlr & user_cache_maintenance) == 0){
                        const bits_t<5> rt(decoded.options.data >> opt_rd_offset);
                        take_synchronous_exception(pc, system_access_syndrome(dc_civac_encoding >> 5,
                            static_cast<std::uint32_t>(rt.data), false));
                        break;
                    }
                }
                const auto address = decoded.op1.data;
                const auto access = invalidate_only ? mmu::Access::write : mmu::Access::read;
                const auto translation = mmu_.translate(bus_, address, access, user);
                if(translation.fault != mmu::no_fault){
                    // Cache maintenance aborts report CM=1 and WnR=1.
                    return handle_data_fault(address, translation.fault, true, esr_cache_maintenance);
                }
                // Memory accesses go directly to the bus, so the address checks complete the operation.
                commit_register(pc_reg_, next_pc);
                break;
            }
            case sys_op_mrs:
            case sys_op_msr: {
                const auto reg = static_cast<SystemRegister>(operand);
                const bool read = operation == sys_op_mrs;
                const bits_t<5> rt(decoded.options.data >> opt_rd_offset);
                if(trap_el0_system_access(reg, read)){
                    // MRS/MSR encodings have the high bit of op0 set.
                    take_synchronous_exception(pc, system_access_syndrome(0x8000U | reg,
                        static_cast<std::uint32_t>(rt.data), read));
                    break;
                }
                if(!can_access_system_register(reg, read)){
                    take_synchronous_exception(pc, esr_a64);
                    break;
                }
                if(read){
                    write_x(static_cast<std::uint8_t>(rt.data), read_system_register(reg));
                } else {
                    write_system_register(reg, decoded.op1.data);
                }
                commit_register(pc_reg_, next_pc);
                break;
            }
            default:
                return CycleStatus::unsupported_instruction;
            }

            advance_cycle();
            return CycleStatus::success;
        }

        inline FetchResult fetch_instruction(bits_t<32>& command) const {
            const auto address = pc_reg_.out().data;
            if((address & 0x03) != 0) return {CycleStatus::unaligned_pc};
            const auto translation = mmu_.translate(bus_, address, mmu::Access::fetch, exception_level() == 0);
            if(translation.fault != mmu::no_fault) return {CycleStatus::fetch_out_of_bounds, translation.fault};
            if(!bus_.try_fetch32(translation.physical_address, command)){
                return {CycleStatus::fetch_out_of_bounds, mmu::external_abort};
            }
            return {CycleStatus::success};
        }

        static std::uint8_t mux(std::uint8_t a, std::uint8_t b, std::uint8_t sel) {
            if constexpr (Direct) {
                return sel ? b : a;
            } else {
                return common::functions::mux(a, b, sel);
            }
        }

        template <std::size_t SIZE>
        inline static bits_t<SIZE> mux_bits(const bits_t<SIZE>& a, const bits_t<SIZE>& b, std::uint8_t sel){
            if constexpr (Direct) {
                return (sel & 1) ? b : a;
            } else {
                bits_t<SIZE> result;
                for(std::size_t i = 0; i < SIZE; i++){
                    result.set_bit(i, mux(a.get_bit(i), b.get_bit(i), sel));
                }
                return result;
            }
        }

        inline static cu_result_t mux_cu_result(const cu_result_t& a, const cu_result_t& b, std::uint8_t sel){
            if constexpr (Direct) {
                return (sel & 1) ? b : a;
            } else {
                cu_result_t result;
                result.op1 = mux_bits<64>(a.op1, b.op1, sel);
                result.op2 = mux_bits<64>(a.op2, b.op2, sel);
                result.options = mux_bits<16>(a.options, b.options, sel);
                result.mem.store_val  = mux_bits<64>(a.mem.store_val,  b.mem.store_val,  sel);
                result.mem.store_val2 = mux_bits<64>(a.mem.store_val2, b.mem.store_val2, sel);
                result.mem.rn   = mux_bits<5>(a.mem.rn,   b.mem.rn,   sel);
                result.mem.rt2  = mux_bits<5>(a.mem.rt2,  b.mem.rt2,  sel);
                result.mem.ctrl = mux_bits(a.mem.ctrl, b.mem.ctrl, sel);
                result.mcycle.op3  = mux_bits<64>(a.mcycle.op3,  b.mcycle.op3,  sel);
                result.mcycle.ctrl = mux_bits<4>(a.mcycle.ctrl, b.mcycle.ctrl, sel);
                result.sys.imm16 = mux_bits<16>(a.sys.imm16, b.sys.imm16, sel);
                result.sys.ctrl  = mux_bits(a.sys.ctrl, b.sys.ctrl, sel);
                return result;
            }
        }

        inline static bits_t<5> make_sys_ctrl(std::uint8_t is_sys, std::uint8_t sys_op){
            bits_t<5> ctrl(static_cast<std::uint64_t>(sys_op) << sys_op_offset);
            ctrl.set_bit(sys_is_sys_offset, is_sys);
            return ctrl;
        }

        template <std::size_t SIZE>
        inline static std::uint8_t bits_equal(const bits_t<SIZE>& a, std::uint64_t pattern){
            if constexpr (Direct) {
                return a.data == bits_t<SIZE>(pattern).data;
            } else {
                bits_t<SIZE> diff(a.data ^ pattern);
                std::uint8_t any = 0;
                for(std::size_t i = 0; i < SIZE; i++) any |= diff.get_bit(i);
                return !any;
            }
        }

        inline static bits_t<4> make_mcycle_ctrl(
            std::uint8_t is_mcycle,
            std::uint8_t kind,
            std::uint8_t sub_or_signed
        ){
            bits_t<4> ctrl;
            ctrl.set_bit(mc_is_mcycle_offset, is_mcycle);
            ctrl.set_bit(mc_kind_offset, kind & 0x01);
            ctrl.set_bit(mc_kind_offset + 1, (kind >> 1) & 0x01);
            ctrl.set_bit(mc_sub_or_signed_offset, sub_or_signed);
            return ctrl;
        }

        // 단일 ALU 호출 도우미 (마이크로옵 1사이클 = alu_cal 1회)
        static bits_cal_result_t<64> execute_alu(
            const cu_result_t& decoded, bits_t<5> op, std::uint8_t sf, std::uint8_t is_mem
        ) {
            const auto a = decoded.op1;
            const auto b = decoded.op2;
            const bits_t<32> a32(a.data), b32(b.data);
            if constexpr (Direct) {
                if (sf) return perf::calculate(a, b, op);
                if (is_mem) {
                    auto result = perf::calculate(a, b, op);
                    if (decoded.options.get_bit(opt_set_flags_offset)) {
                        result.second = perf::calculate(a32, b32, op).second;
                    }
                    return result;
                }
                const auto [result, flags] = perf::calculate(a32, b32, op);
                return {result.data, flags};
            } else {
                // 메모리 주소 계산은 64비트이며 NZCV는 sf에 해당하는 연산에서 선택한다.
                const auto [result64, flags64] = alu::alu_cal(a, b, op);
                const auto [result32, flags32] = alu::alu_cal(a32, b32, op);
                return {mux_bits<64>(result32.data, result64, sf | is_mem), mux_bits(flags32, flags64, sf)};
            }
        }

        inline static bits_cal_result_t<64> run_sized_alu(
            const bits_t<64>& a,
            const bits_t<64>& b,
            const bits_t<5>& alu_op,
            std::uint8_t sf
        ){
            if(sf){
                return alu::alu_cal<64>(a, b, alu_op);
            }
            const auto result = alu::alu_cal<32>(bits_t<32>(a.data), bits_t<32>(b.data), alu_op);
            return {bits_t<64>(result.first.data), result.second};
        }

        inline void finish_micro_op(const bits_t<64>& final_val){
            bits_t<6> rd_addr((static_cast<std::uint64_t>(!uop_.sf) << 5) | uop_.rd.data);
            write(rd_addr, final_val, 0x01, 0x00);

            commit_register(pc_reg_, add_address(pc_reg_.out(), 4));

            uop_.active = 0;
        }

        inline void start_micro_op(const cu_result_t& decoded){
            uop_ = {};
            uop_.decoded = decoded;
            uop_.active = 1;
            uop_.sf = decoded.options.get_bit(opt_sf_offset);
            uop_.rd = bits_t<5>(decoded.options.data >> opt_rd_offset);
            const auto kind = static_cast<std::uint8_t>((decoded.mcycle.ctrl.data >> mc_kind_offset) & 0x03);
            const auto sub_or_signed = decoded.mcycle.ctrl.get_bit(mc_sub_or_signed_offset);
            if constexpr (Direct) {
                const auto a = decoded.op1.data;
                const auto b = decoded.op2.data;
                const std::size_t width = uop_.sf ? 64 : 32;
                // Dispatch already consumed one cycle. Commit the result at the same point as the gate model.
                switch (kind) {
                case mc_kind_mul_acc: {
                    const auto product = a * b;
                    const auto acc = decoded.mcycle.op3.data;
                    uop_.result = sub_or_signed ? acc - product : acc + product;
                    uop_.cycles_left = 3 * width;
                    break;
                }
                case mc_kind_mul_high:
                    uop_.result = perf::multiply_high(a, b, sub_or_signed);
                    uop_.cycles_left = 3 * 64 + (sub_or_signed ? 2 : 0);
                    break;
                default:
                    uop_.result = perf::divide(a, b, uop_.sf, sub_or_signed);
                    uop_.cycles_left = 4 * width + (sub_or_signed ? 3 : 0);
                    break;
                }
            } else {
                start_gate_micro_op(decoded, kind, sub_or_signed);
            }
        }

        void start_gate_micro_op(const cu_result_t& decoded, std::uint8_t kind, std::uint8_t sub_or_signed) {
            uop_.kind = kind;
            uop_.sub_or_signed = sub_or_signed;

            if(uop_.kind == mc_kind_mul_acc){
                uop_.reg_a   = decoded.op1;
                uop_.reg_b   = decoded.op2;
                uop_.reg_acc = decoded.mcycle.op3; // Ra
                uop_.phase   = 0;
            } else if(uop_.kind == mc_kind_mul_high){
                uop_.reg_a   = decoded.op1;
                uop_.reg_b   = decoded.op2; // SMULH 보정용 원본 Rm 보존
                uop_.reg_acc = bits_t<64>(0);
                uop_.reg_q   = decoded.op2;
                uop_.sign_a  = decoded.op1.get_bit(63);
                uop_.sign_b  = decoded.op2.get_bit(63);
                uop_.phase   = 0;
            } else { // mc_kind_div
                uop_.reg_b   = decoded.op1; // dividend (Rn)
                uop_.reg_a   = decoded.op2; // divisor  (Rm)
                uop_.reg_acc = bits_t<64>(0);
                uop_.reg_q   = bits_t<64>(0);
                std::size_t msb_idx = uop_.sf ? 63 : 31;
                uop_.sign_b  = decoded.op1.get_bit(msb_idx) & uop_.sub_or_signed;
                uop_.sign_a  = decoded.op2.get_bit(msb_idx) & uop_.sub_or_signed;

                std::uint8_t any_d = 0;
                std::size_t width = uop_.sf ? 64 : 32;
                for(std::size_t i = 0; i < width; i++){
                    any_d |= decoded.op2.get_bit(i);
                }
                uop_.div_zero = !any_d;
                uop_.phase = uop_.sub_or_signed ? 5 : 0; // SDIV는 절댓값 준비 단계(5,6) 먼저 수행
            }
        }

        inline void execute_micro_op_cycle(){
            advance_cycle();
            if constexpr (Direct) {
                if (--uop_.cycles_left == 0) finish_micro_op(uop_.result);
            } else {
                execute_gate_micro_op_cycle();
            }
        }

        // 매 클록 1회 호출: 기존 alu_cal을 정확히 1번만 사용해 곱셈/나눗셈 진행
        void execute_gate_micro_op_cycle(){
            const bits_t<5> alu_add(0b00000);
            const bits_t<5> alu_sub(0b00100);
            const bits_t<5> alu_lsl(0b01100);
            const bits_t<5> alu_lsr(0b01000);
            const bits_t<64> one(1);
            const std::uint64_t width = uop_.sf ? 64 : 32;

            if(uop_.kind == mc_kind_mul_acc){
                if(uop_.phase == 0){
                    bits_t<5> acc_op = mux_bits<5>(alu_add, alu_sub, uop_.sub_or_signed);
                    auto res = run_sized_alu(uop_.reg_acc, uop_.reg_a, acc_op, uop_.sf);
                    uop_.reg_acc = mux_bits<64>(uop_.reg_acc, res.first, uop_.reg_b.get_bit(0));
                    uop_.phase = 1;
                } else if(uop_.phase == 1){
                    uop_.reg_a = run_sized_alu(uop_.reg_a, one, alu_lsl, uop_.sf).first;
                    uop_.phase = 2;
                } else {
                    uop_.reg_b = run_sized_alu(uop_.reg_b, one, alu_lsr, uop_.sf).first;
                    uop_.iter = alu::algebra::adder<7>(uop_.iter, bits_t<7>(1), bits_t<3>(0)).first;
                    if(uop_.iter.data >= width){
                        finish_micro_op(uop_.reg_acc);
                    } else {
                        uop_.phase = 0;
                    }
                }
            } else if(uop_.kind == mc_kind_mul_high){
                if(uop_.phase == 0){
                    auto res = alu::alu_cal<64>(uop_.reg_acc, uop_.reg_a, alu_add);
                    std::uint8_t en = uop_.reg_q.get_bit(0);
                    uop_.reg_acc = mux_bits<64>(uop_.reg_acc, res.first, en);
                    uop_.carry_bit = mux(0x00, res.second.get_bit(common::types::c_offset), en);
                    uop_.phase = 1;
                } else if(uop_.phase == 1){
                    bits_t<64> lo_sh = alu::alu_cal<64>(uop_.reg_q, one, alu_lsr).first;
                    lo_sh.set_bit(63, uop_.reg_acc.get_bit(0));
                    uop_.reg_q = lo_sh;
                    uop_.phase = 2;
                } else if(uop_.phase == 2){
                    bits_t<64> hi_sh = alu::alu_cal<64>(uop_.reg_acc, one, alu_lsr).first;
                    hi_sh.set_bit(63, uop_.carry_bit);
                    uop_.reg_acc = hi_sh;
                    uop_.iter = alu::algebra::adder<7>(uop_.iter, bits_t<7>(1), bits_t<3>(0)).first;
                    if(uop_.iter.data >= 64){
                        if(uop_.sub_or_signed){
                            uop_.phase = 3; // SMULH 부호 보정 단계
                        } else {
                            finish_micro_op(uop_.reg_acc);
                        }
                    } else {
                        uop_.phase = 0;
                    }
                } else if(uop_.phase == 3){
                    auto diff = alu::alu_cal<64>(uop_.reg_acc, uop_.reg_b, alu_sub).first;
                    uop_.reg_acc = mux_bits<64>(uop_.reg_acc, diff, uop_.sign_a);
                    uop_.phase = 4;
                } else {
                    auto diff = alu::alu_cal<64>(uop_.reg_acc, uop_.reg_a, alu_sub).first;
                    uop_.reg_acc = mux_bits<64>(uop_.reg_acc, diff, uop_.sign_b);
                    finish_micro_op(uop_.reg_acc);
                }
            } else { // mc_kind_div (UDIV / SDIV)
                if(uop_.phase == 5){
                    auto neg_b = run_sized_alu(bits_t<64>(0), uop_.reg_b, alu_sub, uop_.sf).first;
                    uop_.reg_b = mux_bits<64>(uop_.reg_b, neg_b, uop_.sign_b);
                    uop_.phase = 6;
                } else if(uop_.phase == 6){
                    auto neg_a = run_sized_alu(bits_t<64>(0), uop_.reg_a, alu_sub, uop_.sf).first;
                    uop_.reg_a = mux_bits<64>(uop_.reg_a, neg_a, uop_.sign_a);
                    uop_.phase = 0;
                } else if(uop_.phase == 0){
                    bits_t<64> rem_sh = run_sized_alu(uop_.reg_acc, one, alu_lsl, uop_.sf).first;
                    rem_sh.set_bit(0, uop_.reg_b.get_bit(static_cast<std::size_t>(width - 1)));
                    uop_.reg_acc = rem_sh;
                    uop_.phase = 1;
                } else if(uop_.phase == 1){
                    uop_.reg_b = run_sized_alu(uop_.reg_b, one, alu_lsl, uop_.sf).first;
                    uop_.phase = 2;
                } else if(uop_.phase == 2){
                    auto res = run_sized_alu(uop_.reg_acc, uop_.reg_a, alu_sub, uop_.sf);
                    std::uint8_t geq = res.second.get_bit(common::types::c_offset);
                    uop_.reg_acc = mux_bits<64>(uop_.reg_acc, res.first, geq);
                    uop_.carry_bit = geq;
                    uop_.phase = 3;
                } else if(uop_.phase == 3){
                    bits_t<64> q_sh = run_sized_alu(uop_.reg_q, one, alu_lsl, uop_.sf).first;
                    q_sh.set_bit(0, uop_.carry_bit);
                    uop_.reg_q = q_sh;
                    uop_.iter = alu::algebra::adder<7>(uop_.iter, bits_t<7>(1), bits_t<3>(0)).first;
                    if(uop_.iter.data >= width){
                        if(uop_.sub_or_signed){
                            uop_.phase = 4;
                        } else {
                            finish_micro_op(mux_bits<64>(uop_.reg_q, bits_t<64>(0), uop_.div_zero));
                        }
                    } else {
                        uop_.phase = 0;
                    }
                } else { // phase 4: SDIV 최종 부호 복원
                    auto neg_q = run_sized_alu(bits_t<64>(0), uop_.reg_q, alu_sub, uop_.sf).first;
                    bits_t<64> signed_q = mux_bits<64>(uop_.reg_q, neg_q, uop_.sign_a ^ uop_.sign_b);
                    finish_micro_op(mux_bits<64>(signed_q, bits_t<64>(0), uop_.div_zero));
                }
            }
        }

        inline static bits_t<11> make_mem_ctrl(
            std::uint8_t is_mem,
            std::uint8_t is_store,
            std::uint8_t is_pair,
            const bits_t<2>& size_code,
            std::uint8_t sign_ext,
            std::uint8_t writeback,
            std::uint8_t post_index,
            std::uint8_t is_excl = 0x00,
            std::uint8_t is_cas = 0x00,
            std::uint8_t is_ordered = 0x00
        ){
            bits_t<11> ctrl;
            ctrl.set_bit(mem_is_mem_offset, is_mem);
            ctrl.set_bit(mem_is_store_offset, is_store);
            ctrl.set_bit(mem_is_pair_offset, is_pair);
            ctrl.set_bit(mem_size_offset, size_code.get_bit(0));
            ctrl.set_bit(mem_size_offset + 1, size_code.get_bit(1));
            ctrl.set_bit(mem_sign_ext_offset, sign_ext);
            ctrl.set_bit(mem_writeback_offset, writeback);
            ctrl.set_bit(mem_post_index_offset, post_index);
            ctrl.set_bit(mem_is_excl_offset, is_excl);
            ctrl.set_bit(mem_is_cas_offset, is_cas);
            ctrl.set_bit(mem_is_ordered_offset, is_ordered);
            return ctrl;
        }

        inline static bits_t<64> extend_loaded_value(
            const bits_t<64>& raw,
            const bits_t<2>& size_code,
            std::uint8_t sign_ext
        ){
            if constexpr (Direct) {
                return perf::extend(raw.data, std::size_t{8} << size_code.data, sign_ext);
            } else {
                std::uint8_t s1 = size_code.get_bit(1);
                std::uint8_t s0 = size_code.get_bit(0);

                bits_t<4> sign_bits;
                sign_bits.set_bit(0, raw.get_bit(7));
                sign_bits.set_bit(1, raw.get_bit(15));
                sign_bits.set_bit(2, raw.get_bit(31));
                sign_bits.set_bit(3, raw.get_bit(63));
                std::uint8_t fill = mux(0x00, mux4(sign_bits, size_code), sign_ext);

                bits_t<64> result;
                for(std::size_t i = 0; i < 64; i++){
                    std::uint8_t keep = 0x01;
                    if(i >= 32){
                        keep = s1 & s0;
                    } else if(i >= 16){
                        keep = s1;
                    } else if(i >= 8){
                        keep = s1 | s0;
                    }
                    result.set_bit(i, mux(fill, raw.get_bit(i), keep));
                }
                return result;
            }
        }

        inline static bits_t<16> make_options(
            const bits_t<5>& alu_op,
            const bits_t<5>& rd,
            std::uint8_t sf,
            std::uint8_t set_flags,
            std::uint8_t reg_write,
            std::uint8_t rd_is_sp,
            std::uint8_t pc_write,
            std::uint8_t unsupported
        ){
            bits_t<16> opt;
            for(std::size_t i = 0; i < 5; i++){
                opt.set_bit(opt_alu_op_offset + i, alu_op.get_bit(i));
                opt.set_bit(opt_rd_offset + i, rd.get_bit(i));
            }
            opt.set_bit(opt_sf_offset, sf);
            opt.set_bit(opt_set_flags_offset, set_flags);
            opt.set_bit(opt_reg_write_offset, reg_write);
            opt.set_bit(opt_rd_is_sp_offset, rd_is_sp);
            opt.set_bit(opt_pc_write_offset, pc_write);
            opt.set_bit(opt_unsupported_offset, unsupported);
            return opt;
        }

        inline static cu_result_t make_unsupported(){
            cu_result_t result;
            result.options.set_bit(opt_unsupported_offset, 0x01);
            return result;
        }

        template <std::size_t FROM_BITS>
        inline static bits_t<64> sign_extend(const bits_t<FROM_BITS>& val){
            if constexpr (Direct) {
                return perf::extend(val.data, FROM_BITS, true);
            } else {
                bits_t<64> result;
                std::uint8_t sign = val.get_msb();
                for(std::size_t i = 0; i < 64; i++){
                    result.set_bit(i, (i < FROM_BITS) ? val.get_bit(i) : sign);
                }
                return result;
            }
        }

        // bit 5: w (1 = 32비트 W 레지스터, 0 = 64비트 X 레지스터), bits 4..0: 레지스터 인덱스
        inline bits_t<64> read_reg_port(const bits_t<6>& address, std::uint8_t use_sp) const {
            std::uint8_t w = address.get_bit(5);
            bits_t<5> reg_idx(address.data);
            if constexpr (Direct) {
                const auto value = reg_idx.data != 31 ? generic_regs_[reg_idx.data].out().data
                    : (use_sp & 1) ? sp().data : 0;
                return w ? static_cast<std::uint32_t>(value) : value;
            } else {
                bits_t<64> sp_val = sp();
                bits_t<64> register_outputs[31];
                for(std::size_t r = 0; r < 31; r++){
                    register_outputs[r] = generic_regs_[r].out();
                }
                bits_t<64> result;

                for(std::size_t b = 0; b < 64; b++){
                    bits_t<32> col;
                    for(std::size_t r = 0; r < 31; r++){
                        col.set_bit(r, register_outputs[r].get_bit(b));
                    }
                    col.set_bit(31, mux(0x00, sp_val.get_bit(b), use_sp));

                    std::uint8_t bit_val = mux32(col, reg_idx);
                    result.set_bit(b, (b >= 32) ? mux(bit_val, 0x00, w) : bit_val);
                }
                return result;
            }
        }

        inline bits_t<64> read1(const bits_t<6>& address, std::uint8_t use_sp = 0x00) const {
            return read_reg_port(address, use_sp);
        }

        inline bits_t<64> read2(const bits_t<6>& address, std::uint8_t use_sp = 0x00) const {
            return read_reg_port(address, use_sp);
        }

        inline void write(const bits_t<6>& address, const bits_t<64>& data, std::uint8_t load, std::uint8_t use_sp = 0x00){
            std::uint8_t w = address.get_bit(5);
            bits_t<5> reg_idx(address.data);
            if constexpr (Direct) {
                if (!(load & 1)) return;
                const bits_t<64> value(w ? static_cast<std::uint32_t>(data.data) : data.data);
                if (reg_idx.data != 31) generic_regs_[reg_idx.data].store(value);
                else if (use_sp & 1) active_sp().store(value);
                return;
            } else {

                bits_t<64> write_data;
                for(std::size_t i = 0; i < 64; i++){
                    std::uint8_t bit = data.get_bit(i);
                    write_data.set_bit(i, (i >= 32) ? mux(bit, 0x00, w) : bit);
                }

                bits_t<32> enables = dmux32(load & 0x01, reg_idx);
                for(std::size_t r = 0; r < 31; r++){
                    std::uint8_t en = enables.get_bit(r);
                    commit_register(generic_regs_[r], write_data, en);
                }

                std::uint8_t sp_en = enables.get_bit(31) & (use_sp & 0x01);
                commit_register(active_sp(), write_data, sp_en);
            }
        }

        // ARM64 2비트 shift_type (00=LSL, 01=LSR, 10=ASR, 11=ROR) -> barrel_shifter 3비트 flags (left, sign, rotation)
        inline static bits_t<3> arm_shift_to_flags(const bits_t<2>& shift_type){
            std::uint8_t st1 = shift_type.get_bit(1);
            std::uint8_t st0 = shift_type.get_bit(0);
            bits_t<3> flags;
            flags.set_bit(2, (!st1) & (!st0)); // left (00)
            flags.set_bit(1, st1 & (!st0));    // sign (10)
            flags.set_bit(0, st1 & st0);       // rotation (11)
            return flags;
        }

        inline static bits_t<64> shift_operand(
            const bits_t<64>& val,
            const bits_t<2>& shift_type,
            const bits_t<6>& amount,
            std::uint8_t sf
        ){
            bits_t<3> flags = arm_shift_to_flags(shift_type);
            if constexpr (Direct) {
                if (sf) return perf::shift(val, amount.data, flags);
                return perf::shift(bits_t<32>(val.data), amount.data, flags).data;
            } else {
                auto sh64 = alu::shift::logical_shift<64>(val, bits_t<64>(amount.data), flags).first;
                auto sh32 = alu::shift::logical_shift<32>(bits_t<32>(val.data), bits_t<32>(amount.data), flags).first;

                bits_t<64> result;
                for(std::size_t i = 0; i < 64; i++){
                    std::uint8_t b32 = (i < 32) ? sh32.get_bit(i) : 0x00;
                    result.set_bit(i, mux(b32, sh64.get_bit(i), sf));
                }
                return result;
            }
        }

        // Add/subtract (extended register)용 확장 + 좌시프트
        inline static bits_t<64> extend_operand(
            const bits_t<64>& val,
            const bits_t<3>& option,
            const bits_t<3>& imm3,
            std::uint8_t sf
        ){
            std::uint8_t is_signed = option.get_bit(2);
            if constexpr (Direct) {
                const auto width = std::size_t{8} << (option.data & 3);
                const auto result = perf::extend(val.data, width, is_signed) << imm3.data;
                return sf ? result : static_cast<std::uint32_t>(result);
            } else {
                std::uint8_t opt1 = option.get_bit(1);
                std::uint8_t opt0 = option.get_bit(0);
                bits_t<2> opt_lo(option.data);

                bits_t<4> sign_candidates;
                sign_candidates.set_bit(0, val.get_bit(7));
                sign_candidates.set_bit(1, val.get_bit(15));
                sign_candidates.set_bit(2, val.get_bit(31));
                sign_candidates.set_bit(3, val.get_bit(63));
                std::uint8_t fill = mux(0x00, mux4(sign_candidates, opt_lo), is_signed);

                bits_t<64> extended;
                for(std::size_t i = 0; i < 64; i++){
                    std::uint8_t keep = 0x01;
                    if(i >= 32){
                        keep = opt1 & opt0;
                    } else if(i >= 16){
                        keep = opt1;
                    } else if(i >= 8){
                        keep = opt1 | opt0;
                    }
                    extended.set_bit(i, mux(fill, val.get_bit(i), keep));
                }

                return shift_operand(extended, bits_t<2>(0b00), bits_t<6>(imm3.data), sf);
            }
        }

        template <std::size_t ESIZE>
        inline static std::pair<bits_t<64>, std::uint8_t> build_bitmask_elem(
            const bits_t<6>& immr,
            const bits_t<6>& imms
        ){
            constexpr std::uint64_t levels = ESIZE - 1;
            const std::uint64_t s_val = imms.data & levels;
            const std::uint64_t r_val = immr.data & levels;

            bits_t<6> diff(s_val ^ levels);
            std::uint8_t s_not_all_ones = 0;
            for(std::size_t i = 0; i < 6; i++){
                s_not_all_ones |= diff.get_bit(i);
            }

            const std::uint64_t ones = (~std::uint64_t{0}) >> (64 - (s_val + 1));
            bits_t<ESIZE> welem(ones);
            bits_t<ESIZE> rotated = alu::shift::logical_shift<ESIZE>(
                welem,
                bits_t<ESIZE>(r_val),
                bits_t<3>(0b001) // ROR
            ).first;

            bits_t<64> replicated;
            for(std::size_t i = 0; i < 64; i++){
                replicated.set_bit(i, rotated.get_bit(i % ESIZE));
            }
            return {replicated, s_not_all_ones};
        }

        // ARM64 DecodeBitMasks(N, imms, immr) -> {64비트 마스크, valid}
        inline static std::pair<bits_t<64>, std::uint8_t> decode_bitmask_imm(
            std::uint8_t sf,
            std::uint8_t n,
            const bits_t<6>& immr,
            const bits_t<6>& imms
        ){
            if constexpr (Direct) {
                return perf::decode_bitmask(sf, n, immr.data, imms.data);
            } else {
                std::uint8_t n5 = !imms.get_bit(5);
                std::uint8_t n4 = !imms.get_bit(4);
                std::uint8_t n3 = !imms.get_bit(3);
                std::uint8_t n2 = !imms.get_bit(2);
                std::uint8_t n1 = !imms.get_bit(1);

                std::uint8_t is_len6 = n;
                std::uint8_t is_len5 = (!n) & n5;
                std::uint8_t is_len4 = (!n) & (!n5) & n4;
                std::uint8_t is_len3 = (!n) & (!n5) & (!n4) & n3;
                std::uint8_t is_len2 = (!n) & (!n5) & (!n4) & (!n3) & n2;
                std::uint8_t is_len1 = (!n) & (!n5) & (!n4) & (!n3) & (!n2) & n1;

                auto e64 = build_bitmask_elem<64>(immr, imms);
                auto e32 = build_bitmask_elem<32>(immr, imms);
                auto e16 = build_bitmask_elem<16>(immr, imms);
                auto e8  = build_bitmask_elem<8>(immr, imms);
                auto e4  = build_bitmask_elem<4>(immr, imms);
                auto e2  = build_bitmask_elem<2>(immr, imms);

                bits_t<64> val;
                val = mux_bits<64>(val, e2.first,  is_len1);
                val = mux_bits<64>(val, e4.first,  is_len2);
                val = mux_bits<64>(val, e8.first,  is_len3);
                val = mux_bits<64>(val, e16.first, is_len4);
                val = mux_bits<64>(val, e32.first, is_len5);
                val = mux_bits<64>(val, e64.first, is_len6);

                std::uint8_t valid_s = 0;
                valid_s = mux(valid_s, e2.second,  is_len1);
                valid_s = mux(valid_s, e4.second,  is_len2);
                valid_s = mux(valid_s, e8.second,  is_len3);
                valid_s = mux(valid_s, e16.second, is_len4);
                valid_s = mux(valid_s, e32.second, is_len5);
                valid_s = mux(valid_s, e64.second, is_len6);

                // 32비트 모드(sf=0)에서는 상위 32비트 마스킹 및 N=1 금지
                for(std::size_t i = 32; i < 64; i++){
                    val.set_bit(i, mux(0x00, val.get_bit(i), sf));
                }

                std::uint8_t has_len = is_len1 | is_len2 | is_len3 | is_len4 | is_len5 | is_len6;
                std::uint8_t valid = has_len & valid_s & (!(n & (!sf)));
                return {val, valid};
            }
        }

        // ARM64 4비트 조건 코드(cond) 평가
        inline std::uint8_t eval_cond(const bits_t<4>& cond) const {
            bits_t<4> flags = nzcv_reg_.out();
            std::uint8_t n = flags.get_bit(common::types::n_offset);
            std::uint8_t z = flags.get_bit(common::types::z_offset);
            std::uint8_t c = flags.get_bit(common::types::c_offset);
            std::uint8_t v = flags.get_bit(common::types::o_offset);

            bits_t<8> cond_table;
            cond_table.set_bit(0, z);                        // EQ / NE
            cond_table.set_bit(1, c);                        // CS / CC
            cond_table.set_bit(2, n);                        // MI / PL
            cond_table.set_bit(3, v);                        // VS / VC
            cond_table.set_bit(4, c & (!z));                 // HI / LS
            cond_table.set_bit(5, !(n ^ v));                 // GE / LT
            cond_table.set_bit(6, (!z) & (!(n ^ v)));        // GT / LE
            cond_table.set_bit(7, 0x01);                     // AL / NV

            bits_t<3> upper(cond.data >> 1);
            std::uint8_t base = Direct ? cond_table.get_bit(upper.data) : mux8(cond_table, upper);
            std::uint8_t is_al_nv = upper.get_bit(2) & upper.get_bit(1) & upper.get_bit(0);
            return base ^ (cond.get_bit(0) & (!is_al_nv));
        }

        // Branch / System (bits[28:26] == 101)
        inline cu_result_t branch_system_decode(const bits_t<32>& command) const {
            std::uint8_t b31 = command.get_bit(31);
            std::uint8_t b30 = command.get_bit(30);
            std::uint8_t b29 = command.get_bit(29);
            std::uint8_t b25 = command.get_bit(25);
            std::uint8_t b24 = command.get_bit(24);

            bits_t<64> pc_val = pc_reg_.out();
            bits_t<5> alu_add(0b00000);
            bits_t<5> lr_reg(30);
            bits_t<5> zr_reg(31);

            // 1) B / BL (bits[30:26] == 00101)
            std::uint8_t is_b_bl = (!b30) & (!b29);
            cu_result_t res_b_bl;
            if (!Direct || is_b_bl) {
                bits_t<28> off28(command.data << 2); // imm26 << 2
                res_b_bl.op1 = pc_val;
                res_b_bl.op2 = sign_extend<28>(off28);
                res_b_bl.options = make_options(alu_add, lr_reg, 0x01, 0x00, b31, 0x00, 0x01, 0x00);
            }

            // 2) B.cond (bits[31:24] == 01010100, bit4 == 0)
            std::uint8_t is_b_cond = (!b31) & b30 & (!b29) & (!b25) & (!b24) & (!command.get_bit(4));
            cu_result_t res_b_cond;
            if (!Direct || is_b_cond) {
                bits_t<21> off21(((command.data >> 5) & 0x7FFFFULL) << 2); // imm19 << 2
                std::uint8_t take = eval_cond(bits_t<4>(command.data));
                res_b_cond.op1 = pc_val;
                res_b_cond.op2 = sign_extend<21>(off21);
                res_b_cond.options = make_options(alu_add, zr_reg, 0x01, 0x00, 0x00, 0x00, take, 0x00);
            }

            // 3) CBZ / CBNZ (bits[30:25] == 011010)
            std::uint8_t is_cbz = (!b30) & b29 & (!b25);
            cu_result_t res_cbz;
            if (!Direct || is_cbz) {
                bits_t<6> rt_addr((static_cast<std::uint64_t>(!b31) << 5) | (command.data & 0x1FULL));
                bits_t<64> rt_val = read1(rt_addr, 0x00);
                std::uint8_t any_bit = 0;
                for(std::size_t i = 0; i < 64; i++){
                    any_bit |= rt_val.get_bit(i);
                }
                std::uint8_t take = (!any_bit) ^ b24; // b24=0: CBZ, b24=1: CBNZ
                bits_t<21> off21(((command.data >> 5) & 0x7FFFFULL) << 2);
                res_cbz.op1 = pc_val;
                res_cbz.op2 = sign_extend<21>(off21);
                res_cbz.options = make_options(alu_add, zr_reg, 0x01, 0x00, 0x00, 0x00, take, 0x00);
            }

            // 4) TBZ / TBNZ (bits[30:25] == 011011)
            std::uint8_t is_tbz = (!b30) & b29 & b25;
            cu_result_t res_tbz;
            if (!Direct || is_tbz) {
                bits_t<6> rt_addr(command.data & 0x1FULL);
                bits_t<64> rt_val = read1(rt_addr, 0x00);
                bits_t<6> bit_pos((static_cast<std::uint64_t>(b31) << 5) | ((command.data >> 19) & 0x1FULL));
                std::uint8_t bit_val = Direct ? rt_val.get_bit(bit_pos.data) : mux64(rt_val, bit_pos);
                std::uint8_t take = (!bit_val) ^ b24; // b24=0: TBZ, b24=1: TBNZ
                bits_t<16> off16(((command.data >> 5) & 0x3FFFULL) << 2); // imm14 << 2
                res_tbz.op1 = pc_val;
                res_tbz.op2 = sign_extend<16>(off16);
                res_tbz.options = make_options(alu_add, zr_reg, 0x01, 0x00, 0x00, 0x00, take, 0x00);
            }

            // 5) BR / BLR / RET (bits[31:25] == 1101011, bits[20:10] == 11111000000, bits[4:0] == 00000)
            bits_t<4> br_opc(command.data >> 21);
            bits_t<11> br_mid(command.data >> 10);
            bits_t<5> br_low(command.data);
            std::uint8_t mid_match = 0x01;
            {
                bits_t<11> diff(br_mid.data ^ 0b11111000000ULL);
                std::uint8_t any = 0;
                for(std::size_t i = 0; i < 11; i++) any |= diff.get_bit(i);
                mid_match = !any;
            }
            std::uint8_t low_zero = 0x01;
            {
                std::uint8_t any = 0;
                for(std::size_t i = 0; i < 5; i++) any |= br_low.get_bit(i);
                low_zero = !any;
            }
            std::uint8_t is_br_op  = (!br_opc.get_bit(3)) & (!br_opc.get_bit(2)) & (!br_opc.get_bit(1)) & (!br_opc.get_bit(0)); // 0000
            std::uint8_t is_blr_op = (!br_opc.get_bit(3)) & (!br_opc.get_bit(2)) & (!br_opc.get_bit(1)) & br_opc.get_bit(0);    // 0001
            std::uint8_t is_ret_op = (!br_opc.get_bit(3)) & (!br_opc.get_bit(2)) & br_opc.get_bit(1)    & (!br_opc.get_bit(0)); // 0010
            std::uint8_t is_br_reg = b31 & b30 & (!b29) & b25 & mid_match & low_zero & (is_br_op | is_blr_op | is_ret_op);
            cu_result_t res_br_reg;
            if (!Direct || is_br_reg) {
                bits_t<6> rn_addr((command.data >> 5) & 0x1FULL);
                res_br_reg.op1 = read1(rn_addr, 0x00);
                res_br_reg.op2 = bits_t<64>(0);
                res_br_reg.options = make_options(alu_add, lr_reg, 0x01, 0x00, is_blr_op, 0x00, 0x01, 0x00);
            }

            // 6) Exception generation: SVC / BRK / HLT (bits[31:24] == 11010100)
            std::uint8_t is_exc_group = b31 & b30 & (!b29) & (!b25) & (!b24);
            bits_t<3> exc_opc(command.data >> 21);
            bits_t<5> exc_low(command.data);
            std::uint8_t is_svc = is_exc_group & bits_equal<3>(exc_opc, 0b000) & bits_equal<5>(exc_low, 0b00001);
            std::uint8_t is_brk = is_exc_group & bits_equal<3>(exc_opc, 0b001) & bits_equal<5>(exc_low, 0b00000);
            std::uint8_t is_hlt = is_exc_group & bits_equal<3>(exc_opc, 0b010) & bits_equal<5>(exc_low, 0b00000);
            std::uint8_t is_exc = is_svc | is_brk | is_hlt;
            cu_result_t res_exc;
            if (!Direct || is_exc) {
                bits_t<3> sop(sys_op_hlt);
                sop = mux_bits<3>(sop, bits_t<3>(sys_op_brk), is_brk);
                sop = mux_bits<3>(sop, bits_t<3>(sys_op_svc), is_svc);
                res_exc.options = make_options(alu_add, zr_reg, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00);
                res_exc.sys.imm16 = bits_t<16>(command.data >> 5);
                res_exc.sys.ctrl  = make_sys_ctrl(0x01, static_cast<std::uint8_t>(sop.data));
            }

            // 7) System Hints (NOP/YIELD/WFE/WFI/SEV/SEVL 등) & Barriers (DSB/DMB/ISB) + CLREX
            bits_t<20> sys_hi20(command.data >> 12);
            bits_t<5>  sys_low5(command.data);
            bits_t<3>  sys_op2(command.data >> 5);
            std::uint8_t is_hint    = bits_equal<20>(sys_hi20, 0xD5032ULL) & bits_equal<5>(sys_low5, 0x1FULL);
            std::uint8_t is_bar_hi  = bits_equal<20>(sys_hi20, 0xD5033ULL) & bits_equal<5>(sys_low5, 0x1FULL);
            std::uint8_t is_clrex   = is_bar_hi & bits_equal<3>(sys_op2, 0b010);
            std::uint8_t is_bar_op2 = bits_equal<3>(sys_op2, 0b100) // DSB
                                    | bits_equal<3>(sys_op2, 0b101) // DMB
                                    | bits_equal<3>(sys_op2, 0b110); // ISB
            std::uint8_t is_barrier = is_bar_hi & is_bar_op2;
            std::uint8_t is_nop_sys = is_hint | is_barrier;
            cu_result_t res_nop;
            res_nop.options = make_options(alu_add, zr_reg, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00);

            cu_result_t res_clrex;
            res_clrex.options  = make_options(alu_add, zr_reg, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00);
            res_clrex.sys.ctrl = make_sys_ctrl(0x01, sys_op_clrex);

            const std::uint8_t is_daif = bits_equal<20>(sys_hi20, 0xD5034U)
                & bits_equal<8>(bits_t<8>(command.data & 0xdfU), 0xdfU);
            cu_result_t res_daif;
            res_daif.options = make_options(alu_add, zr_reg, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00);
            res_daif.sys.ctrl = make_sys_ctrl(0x01, sys_op_daif);
            res_daif.sys.imm16 = bits_t<16>(((command.data >> 8) & 0xf) | (command.get_bit(5) << 4));

            const auto is_dc_civac = bits_equal<27>(bits_t<27>(command.data >> 5), dc_civac_encoding >> 5);
            const auto is_dc_ivac = bits_equal<27>(bits_t<27>(command.data >> 5), dc_ivac_encoding >> 5);
            const std::uint8_t is_dc = is_dc_civac | is_dc_ivac;
            cu_result_t res_dc;
            if (!Direct || is_dc) {
                const bits_t<5> rt(command.data);
                const auto operation = mux_bits<4>(bits_t<4>(sys_op_dc_civac), bits_t<4>(sys_op_dc_ivac), is_dc_ivac);
                res_dc.op1 = read1(bits_t<6>(rt.data));
                res_dc.options = make_options(alu_add, rt, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00);
                res_dc.sys.ctrl = make_sys_ctrl(0x01, static_cast<std::uint8_t>(operation.data));
            }

            // Treat non-XZR Rt encodings as XZR, as permitted by the architecture.
            const auto is_tlbi_vmalle1 = bits_equal<27>(bits_t<27>(command.data >> 5), tlbi_vmalle1_encoding >> 5);
            cu_result_t res_tlbi_vmalle1;
            res_tlbi_vmalle1.options = make_options(alu_add, zr_reg, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00);
            res_tlbi_vmalle1.sys.ctrl = make_sys_ctrl(0x01, sys_op_tlbi_vmalle1);

            // 8) MRS / MSR (시스템 레지스터)
            //    bits[31:22] == 1101010100, bit20 == 1, L=bit21 (1=MRS, 0=MSR)
            const std::uint8_t is_sysreg = bits_equal<10>(bits_t<10>(command.data >> 22), 0b1101010100ULL)
                & command.get_bit(20);
            const auto is_mrs = command.get_bit(21);
            const bits_t<15> sysreg_id(command.data >> 5);
            const std::uint8_t known_reg = bits_equal<15>(sysreg_id, sysreg_mdscr_el1)
                | (is_mrs & bits_equal<15>(sysreg_id, sysreg_id_aa64pfr0_el1))
                | (is_mrs & bits_equal<15>(sysreg_id, sysreg_id_aa64dfr0_el1))
                | bits_equal<15>(sysreg_id, sysreg_sctlr_el1)
                | bits_equal<15>(sysreg_id, sysreg_cpacr_el1)
                | bits_equal<15>(sysreg_id, sysreg_ttbr0_el1)
                | bits_equal<15>(sysreg_id, sysreg_ttbr1_el1)
                | bits_equal<15>(sysreg_id, sysreg_tcr_el1)
                | bits_equal<15>(sysreg_id, sysreg_spsr_el1)
                | bits_equal<15>(sysreg_id, sysreg_elr_el1)
                | bits_equal<15>(sysreg_id, sysreg_sp_el0)
                | bits_equal<15>(sysreg_id, sysreg_spsel)
                | bits_equal<15>(sysreg_id, sysreg_currentel)
                | bits_equal<15>(sysreg_id, sysreg_esr_el1)
                | bits_equal<15>(sysreg_id, sysreg_far_el1)
                | bits_equal<15>(sysreg_id, sysreg_mair_el1)
                | bits_equal<15>(sysreg_id, sysreg_vbar_el1)
                | bits_equal<15>(sysreg_id, sysreg_cntkctl_el1)
                | (is_mrs & bits_equal<15>(sysreg_id, sysreg_ctr_el0))
                | bits_equal<15>(sysreg_id, sysreg_nzcv)
                | bits_equal<15>(sysreg_id, sysreg_daif)
                | bits_equal<15>(sysreg_id, sysreg_tpidr_el0)
                | bits_equal<15>(sysreg_id, sysreg_cntfrq_el0)
                | (is_mrs & bits_equal<15>(sysreg_id, sysreg_cntvct_el0))
                | bits_equal<15>(sysreg_id, sysreg_cntv_tval_el0)
                | bits_equal<15>(sysreg_id, sysreg_cntv_ctl_el0)
                | bits_equal<15>(sysreg_id, sysreg_cntv_cval_el0);
            const std::uint8_t is_register_access = is_sysreg & known_reg;
            cu_result_t res_sysreg;
            if (!Direct || is_register_access) {
                const bits_t<5> rt(command.data);
                const auto operation = mux_bits<3>(bits_t<3>(sys_op_msr), bits_t<3>(sys_op_mrs), is_mrs);
                if (!Direct || !is_mrs) res_sysreg.op1 = read1(bits_t<6>(rt.data));
                res_sysreg.options = make_options(alu_add, rt, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00);
                res_sysreg.sys.ctrl = make_sys_ctrl(0x01, static_cast<std::uint8_t>(operation.data));
                res_sysreg.sys.imm16 = bits_t<16>(sysreg_id.data);
            }

            const auto is_eret = bits_equal<32>(command, 0xd69f03e0U);
            cu_result_t res_eret;
            res_eret.options = make_options(alu_add, zr_reg, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00);
            res_eret.sys.ctrl = make_sys_ctrl(0x01, sys_op_eret);

            cu_result_t result = make_unsupported();
            result = mux_cu_result(result, res_b_bl,      is_b_bl);
            result = mux_cu_result(result, res_b_cond,    is_b_cond);
            result = mux_cu_result(result, res_cbz,       is_cbz);
            result = mux_cu_result(result, res_tbz,       is_tbz);
            result = mux_cu_result(result, res_br_reg,    is_br_reg);
            result = mux_cu_result(result, res_exc,       is_exc);
            result = mux_cu_result(result, res_nop,       is_nop_sys);
            result = mux_cu_result(result, res_clrex,     is_clrex);
            result = mux_cu_result(result, res_daif,      is_daif);
            result = mux_cu_result(result, res_dc,        is_dc);
            result = mux_cu_result(result, res_tlbi_vmalle1, is_tlbi_vmalle1);
            result = mux_cu_result(result, res_sysreg,   is_register_access);
            result = mux_cu_result(result, res_eret,     is_eret);
            return result;
        }

        // Data Processing -- Immediate (bits[28:26] == 100)
        inline cu_result_t imm_decode(const bits_t<32>& command) const {
            std::uint8_t sf  = command.get_bit(31);
            std::uint8_t op0 = command.get_bit(30);
            std::uint8_t s   = command.get_bit(29);
            std::uint8_t b25 = command.get_bit(25);
            std::uint8_t b24 = command.get_bit(24);
            std::uint8_t b23 = command.get_bit(23);

            bits_t<5> rn(command.data >> 5);
            bits_t<5> rd(command.data);
            bits_t<6> rn_addr((static_cast<std::uint64_t>(!sf) << 5) | rn.data);
            bits_t<6> rd_addr((static_cast<std::uint64_t>(!sf) << 5) | rd.data);

            // 1) PC-rel addressing: ADR / ADRP (bits[25:24] == 00)
            std::uint8_t is_pcrel = (!b25) & (!b24);
            cu_result_t res_pcrel;
            if (!Direct || is_pcrel) {
                std::uint8_t is_adrp = sf;
                std::uint64_t immlo = (command.data >> 29) & 0x3ULL;
                std::uint64_t immhi = (command.data >> 5) & 0x7FFFFULL;
                bits_t<21> imm21((immhi << 2) | immlo);
                bits_t<64> off_adr = sign_extend<21>(imm21);
                bits_t<64> off_adrp(off_adr.data << 12);

                bits_t<64> pc_val = pc_reg_.out();
                bits_t<64> pc_page(pc_val.data & ~0xFFFULL);

                res_pcrel.op1 = mux_bits<64>(pc_val, pc_page, is_adrp);
                res_pcrel.op2 = mux_bits<64>(off_adr, off_adrp, is_adrp);
                res_pcrel.options = make_options(bits_t<5>(0b00000), rd, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00);
            }

            // 2) Add/subtract (immediate): ADD / ADDS / SUB / SUBS (bits[25:23] == 010)
            std::uint8_t is_addsub_imm = (!b25) & b24 & (!b23);
            cu_result_t res_addsub_imm;
            if (!Direct || is_addsub_imm) {
                std::uint8_t sh = command.get_bit(22);
                bits_t<12> imm12(command.data >> 10);
                bits_t<64> imm_lo(imm12.data);
                bits_t<64> imm_hi(imm12.data << 12);

                bits_t<5> alu_op;
                alu_op.set_bit(2, op0); // 0=ADD, 1=SUB

                res_addsub_imm.op1 = read1(rn_addr, 0x01); // Rn=31 -> SP
                res_addsub_imm.op2 = mux_bits<64>(imm_lo, imm_hi, sh);
                res_addsub_imm.options = make_options(alu_op, rd, sf, s, 0x01, !s, 0x00, 0x00);
            }

            // 3) Logical (immediate): AND / ORR / EOR / ANDS (bits[25:23] == 100)
            std::uint8_t is_logic_imm = b25 & (!b24) & (!b23);
            cu_result_t res_logic_imm;
            if (!Direct || is_logic_imm) {
                std::uint8_t n_bit = command.get_bit(22);
                bits_t<6> immr(command.data >> 16);
                bits_t<6> imms(command.data >> 10);
                auto bm = decode_bitmask_imm(sf, n_bit, immr, imms);

                // opc = (op0, s): 00=AND, 01=ORR, 10=EOR, 11=ANDS
                std::uint8_t set_flags = op0 & s;
                bits_t<5> alu_op;
                alu_op.set_bit(4, 0x01);             // Logic
                alu_op.set_bit(1, op0 & (!s));       // XOR (10)
                alu_op.set_bit(0, (!op0) & s);       // OR  (01)

                res_logic_imm.op1 = read1(rn_addr, 0x00); // Rn=31 -> XZR/WZR
                res_logic_imm.op2 = bm.first;
                res_logic_imm.options = make_options(alu_op, rd, sf, set_flags, 0x01, !set_flags, 0x00, !bm.second);
            }

            // 4) Move wide (immediate): MOVN / MOVZ / MOVK (bits[25:23] == 101)
            std::uint8_t is_movwide = b25 & (!b24) & b23;
            cu_result_t res_movwide;
            if (!Direct || is_movwide) {
                // opc = (op0, s): 00=MOVN, 01=unallocated, 10=MOVZ, 11=MOVK
                std::uint8_t is_movn = (!op0) & (!s);
                std::uint8_t is_movk = op0 & s;
                std::uint8_t is_unalloc_opc = (!op0) & s;

                bits_t<2> hw(command.data >> 21);
                std::uint8_t invalid_hw = (!sf) & hw.get_bit(1);
                bits_t<16> imm16(command.data >> 5);

                bits_t<64> imm_h0(imm16.data);
                bits_t<64> imm_h1(imm16.data << 16);
                bits_t<64> imm_h2(imm16.data << 32);
                bits_t<64> imm_h3(imm16.data << 48);
                bits_t<64> imm_lo = mux_bits<64>(imm_h0, imm_h1, hw.get_bit(0));
                bits_t<64> imm_hi = mux_bits<64>(imm_h2, imm_h3, hw.get_bit(0));
                bits_t<64> shifted_imm = mux_bits<64>(imm_lo, imm_hi, hw.get_bit(1));

                // MOVK용으로 현재 Rd의 해당 16비트 레인만 0으로 마스킹
                bits_t<64> cur_rd = read1(rd_addr, 0x00);
                bits_t<64> lane_m0(0xFFFFULL);
                bits_t<64> lane_m1(0xFFFFULL << 16);
                bits_t<64> lane_m2(0xFFFFULL << 32);
                bits_t<64> lane_m3(0xFFFFULL << 48);
                bits_t<64> lane_lo = mux_bits<64>(lane_m0, lane_m1, hw.get_bit(0));
                bits_t<64> lane_hi = mux_bits<64>(lane_m2, lane_m3, hw.get_bit(0));
                bits_t<64> lane_mask = mux_bits<64>(lane_lo, lane_hi, hw.get_bit(1));

                bits_t<64> movk_base;
                if constexpr (Direct) {
                    movk_base = cur_rd.data & ~lane_mask.data;
                } else {
                    for(std::size_t i = 0; i < 64; i++){
                        movk_base.set_bit(i, mux(cur_rd.get_bit(i), 0x00, lane_mask.get_bit(i)));
                    }
                }

                // MOVN: ORN (0 | ~op2), MOVZ: ORR (0 | op2), MOVK: ORR (movk_base | op2)
                bits_t<5> alu_op;
                alu_op.set_bit(4, 0x01);    // Logic
                alu_op.set_bit(2, is_movn); // not_op2
                alu_op.set_bit(0, 0x01);    // OR

                res_movwide.op1 = mux_bits<64>(bits_t<64>(0), movk_base, is_movk);
                res_movwide.op2 = shifted_imm;
                res_movwide.options = make_options(alu_op, rd, sf, 0x00, 0x01, 0x00, 0x00, is_unalloc_opc | invalid_hw);
            }

            // 5) Bitfield: SBFM / BFM / UBFM (bits[25:23] == 110)
            //    LSL/LSR/ASR #imm, SXTB/H/W, UXTB/H, BFI/BFXIL/SBFX/UBFX 포함
            std::uint8_t is_bitfield = b25 & b24 & (!b23);
            cu_result_t res_bitfield;
            if (!Direct || is_bitfield) {
                std::uint8_t n_bit = command.get_bit(22);
                bits_t<6> immr(command.data >> 16);
                bits_t<6> imms(command.data >> 10);

                std::uint8_t invalid = (op0 & s)
                    | (n_bit ^ sf)
                    | ((!sf) & (immr.get_bit(5) | imms.get_bit(5)));

                std::uint8_t inzero = !((!op0) & s);   // opc != 01 (SBFM/UBFM)
                std::uint8_t extend = (!op0) & (!s);   // opc == 00 (SBFM)

                bits_t<6> r_eff = immr;
                bits_t<6> s_eff = imms;
                r_eff.set_bit(5, mux(0x00, immr.get_bit(5), sf));
                s_eff.set_bit(5, mux(0x00, imms.get_bit(5), sf));

                // diff = (imms - immr) mod datasize
                bits_t<6> diff;
                if constexpr (Direct) {
                    diff = (s_eff.data - r_eff.data) & (sf ? 63 : 31);
                } else {
                    bits_t<6> diff64 = alu::algebra::adder<6>(s_eff, r_eff, bits_t<3>(0b100)).first;
                    bits_t<5> diff32 = alu::algebra::adder<5>(bits_t<5>(s_eff.data), bits_t<5>(r_eff.data), bits_t<3>(0b100)).first;
                    diff = mux_bits<6>(bits_t<6>(diff32.data), diff64, sf);
                }

                bits_t<64> welem((~std::uint64_t{0}) >> (63 - s_eff.data));
                bits_t<64> wmask = shift_operand(welem, bits_t<2>(0b11), r_eff, sf);
                bits_t<64> tmask((~std::uint64_t{0}) >> (63 - diff.data));

                bits_t<64> src = read1(rn_addr, 0x00);
                bits_t<64> cur_rd = read2(rd_addr, 0x00);
                bits_t<64> dst = mux_bits<64>(cur_rd, bits_t<64>(0), inzero);
                bits_t<64> src_rot = shift_operand(src, bits_t<2>(0b11), r_eff, sf);
                std::uint8_t sign_bit = Direct ? src.get_bit(s_eff.data) : mux64(src, s_eff);

                bits_t<64> bf_res;
                if constexpr (Direct) {
                    const auto bot = (dst.data & ~wmask.data) | (src_rot.data & wmask.data);
                    const auto top = extend ? std::uint64_t{0} - sign_bit : dst.data;
                    bf_res = (top & ~tmask.data) | (bot & tmask.data);
                } else {
                    for(std::size_t i = 0; i < 64; i++){
                        std::uint8_t bot = mux(dst.get_bit(i), src_rot.get_bit(i), wmask.get_bit(i));
                        std::uint8_t top = mux(dst.get_bit(i), sign_bit, extend);
                        bf_res.set_bit(i, mux(top, bot, tmask.get_bit(i)));
                    }
                }

                res_bitfield.op1 = bf_res;
                res_bitfield.op2 = bits_t<64>(0);
                res_bitfield.options = make_options(bits_t<5>(0b00000), rd, sf, 0x00, 0x01, 0x00, 0x00, invalid);
            }

            // 6) Extract: EXTR (bits[25:23] == 111) — ROR #imm 별칭 포함
            std::uint8_t is_extr = b25 & b24 & b23;
            cu_result_t res_extr;
            if (!Direct || is_extr) {
                std::uint8_t n_bit = command.get_bit(22);
                std::uint8_t o0 = command.get_bit(21);
                bits_t<5> rm(command.data >> 16);
                bits_t<6> imms(command.data >> 10);

                std::uint8_t invalid = op0 | s | o0 | (n_bit ^ sf) | ((!sf) & imms.get_bit(5));

                bits_t<6> lsb = imms;
                lsb.set_bit(5, mux(0x00, imms.get_bit(5), sf));

                bits_t<6> rm_addr((static_cast<std::uint64_t>(!sf) << 5) | rm.data);
                bits_t<64> rn_val = read1(rn_addr, 0x00);
                bits_t<64> rm_val = read2(rm_addr, 0x00);

                bits_t<64> rn_rot = shift_operand(rn_val, bits_t<2>(0b11), lsb, sf);
                bits_t<64> rm_rot = shift_operand(rm_val, bits_t<2>(0b11), lsb, sf);
                bits_t<64> lo_mask = shift_operand(bits_t<64>(~std::uint64_t{0}), bits_t<2>(0b01), lsb, sf);

                bits_t<64> extr_res;
                if constexpr (Direct) {
                    extr_res = (rn_rot.data & ~lo_mask.data) | (rm_rot.data & lo_mask.data);
                } else {
                    for(std::size_t i = 0; i < 64; i++){
                        extr_res.set_bit(i, mux(rn_rot.get_bit(i), rm_rot.get_bit(i), lo_mask.get_bit(i)));
                    }
                }

                res_extr.op1 = extr_res;
                res_extr.op2 = bits_t<64>(0);
                res_extr.options = make_options(bits_t<5>(0b00000), rd, sf, 0x00, 0x01, 0x00, 0x00, invalid);
            }

            cu_result_t result = make_unsupported();
            result = mux_cu_result(result, res_pcrel,      is_pcrel);
            result = mux_cu_result(result, res_addsub_imm, is_addsub_imm);
            result = mux_cu_result(result, res_logic_imm,  is_logic_imm);
            result = mux_cu_result(result, res_movwide,    is_movwide);
            result = mux_cu_result(result, res_bitfield,   is_bitfield);
            result = mux_cu_result(result, res_extr,       is_extr);
            return result;
        }

        // Loads & Stores (bits[27] == 1, bits[25] == 0)
        inline cu_result_t loads_and_store_decode(const bits_t<32>& command) const {
            std::uint8_t b31 = command.get_bit(31);
            std::uint8_t b30 = command.get_bit(30);
            std::uint8_t b29 = command.get_bit(29);
            std::uint8_t b28 = command.get_bit(28);
            std::uint8_t b26 = command.get_bit(26); // 1이면 FP/SIMD -> 미지원
            std::uint8_t b24 = command.get_bit(24);
            std::uint8_t b23 = command.get_bit(23);
            std::uint8_t b22 = command.get_bit(22);
            std::uint8_t b21 = command.get_bit(21);

            bits_t<5> rn(command.data >> 5);
            bits_t<5> rt(command.data);
            bits_t<5> alu_add(0b00000);

            bits_t<64> base_sp = read1(bits_t<6>(rn.data), 0x01); // Rn=31 -> SP
            bits_t<64> rt_val  = read2(bits_t<6>(rt.data), 0x00); // Rt=31 -> XZR

            // 단일 레지스터 Load/Store 공통 (size=bits[31:30], opc=bits[23:22]) 해석
            bits_t<2> size_2b(command.data >> 30);
            std::uint8_t s1 = b31;
            std::uint8_t s0 = b30;
            std::uint8_t o1 = b23;
            std::uint8_t o0 = b22;

            std::uint8_t ls_is_store = (!o1) & (!o0);
            std::uint8_t ls_is_prfm  = s1 & s0 & o1 & (!o0);
            std::uint8_t ls_invalid  = s1 & o1 & o0; // size=10/11, opc=11
            std::uint8_t ls_sign_ext = o1 & (!ls_is_prfm);
            std::uint8_t ls_sf       = (s1 & s0) | (o1 & (!o0));
            std::uint8_t ls_is_mem   = !ls_is_prfm;
            std::uint8_t ls_reg_wr   = (!ls_is_store) & (!ls_is_prfm);

            // 1) Load/Store Register (Unsigned Immediate): bits[29:24] == 111001
            std::uint8_t is_uimm = b29 & b28 & (!b26) & b24;
            cu_result_t res_uimm;
            if (!Direct || is_uimm) {
                bits_t<12> imm12(command.data >> 10);
                bits_t<64> offset = shift_operand(bits_t<64>(imm12.data), bits_t<2>(0b00), bits_t<6>(size_2b.data), 0x01);

                res_uimm.op1 = base_sp;
                res_uimm.op2 = offset;
                res_uimm.options = make_options(alu_add, rt, ls_sf, 0x00, ls_reg_wr, 0x00, 0x00, ls_invalid);
                res_uimm.mem.store_val = rt_val;
                res_uimm.mem.rn = rn;
                res_uimm.mem.ctrl = make_mem_ctrl(ls_is_mem, ls_is_store, 0x00, size_2b, ls_sign_ext, 0x00, 0x00);
            }

            // 2) Load/Store Register (Unscaled LDUR/STUR, Pre-indexed, Post-indexed):
            //    bits[29:24] == 111000, bit21 == 0, idx=bits[11:10] != 10
            std::uint8_t idx1 = command.get_bit(11);
            std::uint8_t idx0 = command.get_bit(10);
            std::uint8_t is_unscaled_idx = b29 & b28 & (!b26) & (!b24) & (!b21) & (!(idx1 & (!idx0)));
            cu_result_t res_unscaled_idx;
            if (!Direct || is_unscaled_idx) {
                std::uint8_t wb   = idx0;               // 01(post) 또는 11(pre)
                std::uint8_t post = (!idx1) & idx0;     // 01(post)
                std::uint8_t inv  = ls_invalid | (ls_is_prfm & wb); // PRFM은 pre/post-index 미지원

                bits_t<9> imm9(command.data >> 12);
                res_unscaled_idx.op1 = base_sp;
                res_unscaled_idx.op2 = sign_extend<9>(imm9);
                res_unscaled_idx.options = make_options(alu_add, rt, ls_sf, 0x00, ls_reg_wr, 0x00, 0x00, inv);
                res_unscaled_idx.mem.store_val = rt_val;
                res_unscaled_idx.mem.rn = rn;
                res_unscaled_idx.mem.ctrl = make_mem_ctrl(ls_is_mem, ls_is_store, 0x00, size_2b, ls_sign_ext, wb, post);
            }

            // 3) Load/Store Register (Register Offset):
            //    bits[29:24] == 111000, bit21 == 1, bits[11:10] == 10
            std::uint8_t is_reg_off = b29 & b28 & (!b26) & (!b24) & b21 & idx1 & (!idx0);
            cu_result_t res_reg_off;
            if (!Direct || is_reg_off) {
                bits_t<5> rm(command.data >> 16);
                bits_t<3> ext_opt(command.data >> 13);
                std::uint8_t scale_s = command.get_bit(12);

                std::uint8_t inv = ls_invalid | (!ext_opt.get_bit(1)); // option[1] == 0은 미정의
                bits_t<3> shift_amt;
                shift_amt.set_bit(0, s0 & scale_s);
                shift_amt.set_bit(1, s1 & scale_s);

                bits_t<64> rm_full = read2(bits_t<6>(rm.data), 0x00);
                res_reg_off.op1 = base_sp;
                res_reg_off.op2 = extend_operand(rm_full, ext_opt, shift_amt, 0x01);
                res_reg_off.options = make_options(alu_add, rt, ls_sf, 0x00, ls_reg_wr, 0x00, 0x00, inv);
                res_reg_off.mem.store_val = rt_val;
                res_reg_off.mem.rn = rn;
                res_reg_off.mem.ctrl = make_mem_ctrl(ls_is_mem, ls_is_store, 0x00, size_2b, ls_sign_ext, 0x00, 0x00);
            }

            // 4) Load Register (Literal, PC-relative): bits[29:24] == 011000
            std::uint8_t is_literal = (!b29) & b28 & (!b26) & (!b24);
            cu_result_t res_literal;
            if (!Direct || is_literal) {
                // opc = bits[31:30]: 00=LDR Wt(4B), 01=LDR Xt(8B), 10=LDRSW Xt(4B sext), 11=PRFM(NOP)
                std::uint8_t lit_prfm = s1 & s0;
                std::uint8_t lit_sf   = s1 ^ s0;        // 01(64b) 또는 10(LDRSW 64b)
                std::uint8_t lit_sext = s1 & (!s0);     // 10(LDRSW)
                bits_t<2> lit_size;
                lit_size.set_bit(1, 0x01);              // 4B(10) 또는 8B(11)
                lit_size.set_bit(0, (!s1) & s0);        // 01일 때 8B

                bits_t<21> off21(((command.data >> 5) & 0x7FFFFULL) << 2);
                res_literal.op1 = pc_reg_.out();
                res_literal.op2 = sign_extend<21>(off21);
                res_literal.options = make_options(alu_add, rt, lit_sf, 0x00, !lit_prfm, 0x00, 0x00, 0x00);
                res_literal.mem.ctrl = make_mem_ctrl(!lit_prfm, 0x00, 0x00, lit_size, lit_sext, 0x00, 0x00);
            }

            // 5) Load/Store Register Pair (LDP / STP / LDPSW / LDNP / STNP): bits[29:26] == 1010
            std::uint8_t is_pair_op = b29 & (!b28) & (!b26);
            cu_result_t res_pair;
            if (!Direct || is_pair_op) {
                // opc=bits[31:30]: 00=32b, 01=LDPSW(L=1만 유효), 10=64b, 11=invalid
                // type=bits[24:23]: 00=NP, 01=post-idx, 10=signed-off, 11=pre-idx
                std::uint8_t is_load_p = b22;
                std::uint8_t pair_inv  = (s1 & s0)
                    | ((!s1) & s0 & (!is_load_p))
                    | ((!s1) & s0 & (!b24) & (!b23)); // LDNPSW 미존재
                std::uint8_t pair_sf   = s1 | s0;               // 01(LDPSW) 또는 10(64b)
                std::uint8_t pair_sext = (!s1) & s0;            // 01(LDPSW)
                std::uint8_t pair_wb   = b23;                   // 01(post) 또는 11(pre)
                std::uint8_t pair_post = (!b24) & b23;          // 01(post)

                bits_t<2> pair_size;
                pair_size.set_bit(1, 0x01);                     // 4B(10) 또는 8B(11)
                pair_size.set_bit(0, s1);                       // 64b일 때 8B

                bits_t<7> imm7(command.data >> 15);
                bits_t<64> sext7 = sign_extend<7>(imm7);
                bits_t<64> off4(sext7.data << 2);
                bits_t<64> off8(sext7.data << 3);
                bits_t<64> pair_off = mux_bits<64>(off4, off8, s1);

                bits_t<5> rt2(command.data >> 10);
                bits_t<64> rt2_val = read2(bits_t<6>(rt2.data), 0x00);

                res_pair.op1 = base_sp;
                res_pair.op2 = pair_off;
                res_pair.options = make_options(alu_add, rt, pair_sf, 0x00, is_load_p, 0x00, 0x00, pair_inv);
                res_pair.mem.store_val  = rt_val;
                res_pair.mem.store_val2 = rt2_val;
                res_pair.mem.rn   = rn;
                res_pair.mem.rt2  = rt2;
                res_pair.mem.ctrl = make_mem_ctrl(0x01, !is_load_p, 0x01, pair_size, pair_sext, pair_wb, pair_post);
            }

            // 6) Load/Store Exclusive & Ordered (LDAR/STLR, LDXR/STXR, LDAXR/STLXR, LDXP/STXP, LDAXP/STLXP) + CAS
            //    bits[29:24] == 001000 (b29=0, b28=0, b26=0, b24=0)
            std::uint8_t is_excl_group = (!b29) & (!b28) & (!b26) & (!b24);
            cu_result_t res_excl;
            if (!Direct || is_excl_group) {
                std::uint8_t ex_o2 = b23;
                std::uint8_t is_l  = b22;
                std::uint8_t ex_o1 = b21;
                std::uint8_t ex_o0 = command.get_bit(15);
                bits_t<5> rs(command.data >> 16);
                bits_t<5> rt2(command.data >> 10);

                // 서브분류:
                // - o2=0: Exclusive (LDXR/STXR/LDAXR/STLXR: o1=0, LDXP/STXP/LDAXP/STLXP: o1=1 & s1=1)
                // - o2=1, o1=0, o0=1: Ordered Acquire/Release (LDAR/STLR + B/H)
                // - o2=1, o1=1, rt2=11111: CAS / CASB / CASH / CASA / CASL / CASAL
                std::uint8_t is_excl_op = !ex_o2;
                std::uint8_t is_ordered = ex_o2 & (!ex_o1) & ex_o0;
                std::uint8_t is_cas_op  = ex_o2 & ex_o1 & bits_equal<5>(rt2, 0x1FULL);
                std::uint8_t valid_excl = (is_excl_op & ((!ex_o1) | s1)) | is_ordered | is_cas_op;

                std::uint8_t ex_is_store = (!is_cas_op) & (!is_l);
                std::uint8_t ex_is_pair  = is_excl_op & ex_o1;
                std::uint8_t is_stxr     = is_excl_op & (!is_l);

                // 목적지 레지스터 및 폭:
                // - STXR/STXP: Ws(Rs, 32비트)에 성공(0)/실패(1) 기록
                // - CAS: Rs에 기존 메모리 값 기록 (64비트: s1&s0, 그 외 32비트)
                // - LDXR/LDXP/LDAR: Rt에 로드 값 기록
                bits_t<5> dest_reg = mux_bits<5>(rt, rs, is_stxr | is_cas_op);
                std::uint8_t dest_sf = mux(s1 & s0, 0x00, is_stxr);
                std::uint8_t dest_wr = is_l | is_stxr | is_cas_op;

                bits_t<64> rs_val  = read2(bits_t<6>(rs.data), 0x00);
                bits_t<64> rt2_val = read2(bits_t<6>(rt2.data), 0x00);

                res_excl.op1 = base_sp;
                res_excl.op2 = bits_t<64>(0);
                res_excl.options = make_options(alu_add, dest_reg, dest_sf, 0x00, dest_wr, 0x00, 0x00, !valid_excl);
                res_excl.mem.store_val  = rt_val;
                res_excl.mem.store_val2 = mux_bits<64>(rt2_val, rs_val, is_cas_op); // CAS에서는 비교값(Rs) 전달
                res_excl.mem.rn   = rn;
                res_excl.mem.rt2  = rt2;
                res_excl.mem.ctrl = make_mem_ctrl(
                    0x01, ex_is_store, ex_is_pair, size_2b, 0x00, 0x00, 0x00, is_excl_op, is_cas_op, is_ordered
                );
            }

            cu_result_t result = make_unsupported();
            result = mux_cu_result(result, res_uimm,         is_uimm);
            result = mux_cu_result(result, res_unscaled_idx, is_unscaled_idx);
            result = mux_cu_result(result, res_reg_off,      is_reg_off);
            result = mux_cu_result(result, res_literal,      is_literal);
            result = mux_cu_result(result, res_pair,         is_pair_op);
            result = mux_cu_result(result, res_excl,         is_excl_group);
            return result;
        }

        // Data Processing -- Register (bits[27:25] == 101)
        inline cu_result_t data_processing_decode(const bits_t<32>& command) const {
            std::uint8_t sf  = command.get_bit(31); // 64bits set -> if sf is 1 then 64, else sf is 0 then 32
            std::uint8_t op0 = command.get_bit(30); // op: 0 -> Add or op: 1 -> Sub
            std::uint8_t s   = command.get_bit(29); // nzcv flag 갱신할지 유무
            std::uint8_t op1 = command.get_bit(28);

            bits_t<4> op2(command.data >> 21); // 21 ~ 24
            bits_t<6> op3(command.data >> 10); // 10 ~ 15

            bits_t<2> shift_type(command.data >> 22); // shift 연산 종류
            bits_t<6> shift_value(command.data >> 10); // shift할 크기

            bits_t<5> operand2(command.data >> 16); // 피연산자 2 (Rm)
            bits_t<5> operand1(command.data >> 5);  // 피연산자 1 (Rn)
            bits_t<5> destination(command.data);    // 대입 대상 (Rd)

            bits_t<6> rn_addr((static_cast<std::uint64_t>(!sf) << 5) | operand1.data);
            bits_t<6> rm_addr((static_cast<std::uint64_t>(!sf) << 5) | operand2.data);

            bits_t<64> rn_zr = read1(rn_addr, 0x00);
            bits_t<64> rn_sp = read1(rn_addr, 0x01);
            bits_t<64> rm_val = read2(rm_addr, 0x00);
            bits_t<64> rm_shifted = shift_operand(rm_val, shift_type, shift_value, sf);

            // 1) Logical (shifted register): AND / BIC / ORR / ORN / EOR / EON / ANDS / BICS
            //    op1 == 0, op2[3] == 0
            std::uint8_t is_logical = (!op1) & (!op2.get_bit(3));
            cu_result_t res_logical;
            if (!Direct || is_logical) {
                std::uint8_t n_inv = op2.get_bit(0); // bit 21
                std::uint8_t set_flags = op0 & s;
                std::uint8_t invalid = (!sf) & shift_value.get_bit(5);

                bits_t<5> alu_op;
                alu_op.set_bit(4, 0x01);        // Logic
                alu_op.set_bit(2, n_inv);       // not_op2
                alu_op.set_bit(1, op0 & (!s));  // XOR (opc=10)
                alu_op.set_bit(0, (!op0) & s);  // OR  (opc=01)

                res_logical.op1 = rn_zr;
                res_logical.op2 = rm_shifted;
                res_logical.options = make_options(alu_op, destination, sf, set_flags, 0x01, 0x00, 0x00, invalid);
            }

            // 2) Add/subtract (shifted register): ADD / ADDS / SUB / SUBS
            //    op1 == 0, op2[3] == 1, op2[0] == 0
            std::uint8_t is_addsub_shift = (!op1) & op2.get_bit(3) & (!op2.get_bit(0));
            cu_result_t res_addsub_shift;
            if (!Direct || is_addsub_shift) {
                std::uint8_t invalid = (shift_type.get_bit(1) & shift_type.get_bit(0)) | ((!sf) & shift_value.get_bit(5));
                bits_t<5> alu_op;
                alu_op.set_bit(2, op0); // 0=ADD, 1=SUB

                res_addsub_shift.op1 = rn_zr;
                res_addsub_shift.op2 = rm_shifted;
                res_addsub_shift.options = make_options(alu_op, destination, sf, s, 0x01, 0x00, 0x00, invalid);
            }

            // 3) Add/subtract (extended register): ADD / ADDS / SUB / SUBS
            //    op1 == 0, op2 == 1001
            std::uint8_t is_addsub_ext = (!op1) & op2.get_bit(3) & (!op2.get_bit(2)) & (!op2.get_bit(1)) & op2.get_bit(0);
            cu_result_t res_addsub_ext;
            if (!Direct || is_addsub_ext) {
                bits_t<3> ext_opt(command.data >> 13);
                bits_t<3> imm3(command.data >> 10);
                std::uint8_t invalid = imm3.get_bit(2) & (imm3.get_bit(1) | imm3.get_bit(0)); // imm3 > 4

                bits_t<64> rm_full = read2(bits_t<6>(operand2.data), 0x00);
                bits_t<5> alu_op;
                alu_op.set_bit(2, op0);

                res_addsub_ext.op1 = rn_sp; // Rn=31 -> SP
                res_addsub_ext.op2 = extend_operand(rm_full, ext_opt, imm3, sf);
                res_addsub_ext.options = make_options(alu_op, destination, sf, s, 0x01, !s, 0x00, invalid);
            }

            // 4) Add/subtract (with carry): ADC / ADCS / SBC / SBCS
            //    op1 == 1, op2 == 0000, op3 == 000000
            std::uint8_t op2_zero = !(op2.get_bit(3) | op2.get_bit(2) | op2.get_bit(1) | op2.get_bit(0));
            std::uint8_t op3_zero = !(op3.get_bit(5) | op3.get_bit(4) | op3.get_bit(3) | op3.get_bit(2) | op3.get_bit(1) | op3.get_bit(0));
            std::uint8_t is_addsub_carry = op1 & op2_zero & op3_zero;
            cu_result_t res_addsub_carry;
            if (!Direct || is_addsub_carry) {
                std::uint8_t cur_c = nzcv_reg_.out().get_bit(common::types::c_offset);
                bits_t<5> alu_op;
                alu_op.set_bit(2, op0);   // sub
                alu_op.set_bit(1, 0x01);  // with_carry
                alu_op.set_bit(0, cur_c); // pre_c

                res_addsub_carry.op1 = rn_zr;
                res_addsub_carry.op2 = rm_val;
                res_addsub_carry.options = make_options(alu_op, destination, sf, s, 0x01, 0x00, 0x00, 0x00);
            }

            // 5) Data-processing (2 source) variable shifts: LSLV / LSRV / ASRV / RORV
            //    op0 == 0, s == 0, op1 == 1, op2 == 0110, op3[5:2] == 0010
            std::uint8_t is_var_shift = (!op0) & (!s) & op1
                & (!op2.get_bit(3)) & op2.get_bit(2) & op2.get_bit(1) & (!op2.get_bit(0))
                & (!op3.get_bit(5)) & (!op3.get_bit(4)) & op3.get_bit(3) & (!op3.get_bit(2));
            cu_result_t res_var_shift;
            if (!Direct || is_var_shift) {
                bits_t<3> sh_flags = arm_shift_to_flags(bits_t<2>(op3.data));
                bits_t<5> alu_op;
                alu_op.set_bit(3, 0x01); // Shift
                alu_op.set_bit(2, sh_flags.get_bit(2));
                alu_op.set_bit(1, sh_flags.get_bit(1));
                alu_op.set_bit(0, sh_flags.get_bit(0));

                res_var_shift.op1 = rn_zr;
                res_var_shift.op2 = rm_val;
                res_var_shift.options = make_options(alu_op, destination, sf, 0x00, 0x01, 0x00, 0x00, 0x00);
            }

            // 6) Conditional select: CSEL / CSINC / CSINV / CSNEG (CSET/CINC/CINV/CNEG 포함)
            //    s == 0, op1 == 1, op2 == 0100, op3[1](bit11) == 0
            std::uint8_t is_csel = (!s) & op1
                & (!op2.get_bit(3)) & op2.get_bit(2) & (!op2.get_bit(1)) & (!op2.get_bit(0))
                & (!op3.get_bit(1));
            cu_result_t res_csel;
            if (!Direct || is_csel) {
                std::uint8_t cond_holds = eval_cond(bits_t<4>(command.data >> 12));
                std::uint8_t cond_false = !cond_holds;
                std::uint8_t op2_bit = op3.get_bit(0); // bit 10

                // cond=1: Rn + 0, cond=0: op0=0,op2=0->Rm / op0=0,op2=1->Rm+1 / op0=1,op2=0->~Rm / op0=1,op2=1->~Rm+1
                bits_t<5> alu_op;
                alu_op.set_bit(2, op0 & cond_false);     // sub
                alu_op.set_bit(1, cond_false);           // with_carry
                alu_op.set_bit(0, op2_bit & cond_false); // pre_c

                res_csel.op1 = mux_bits<64>(bits_t<64>(0), rn_zr, cond_holds);
                res_csel.op2 = mux_bits<64>(rm_val, bits_t<64>(0), cond_holds);
                res_csel.options = make_options(alu_op, destination, sf, 0x00, 0x01, 0x00, 0x00, 0x00);
            }

            // 7) Conditional compare (register / immediate): CCMN / CCMP
            //    s == 1, op1 == 1, op2 == 0010, op3[0](bit10) == 0, destination[4](bit4) == 0
            std::uint8_t is_ccmp = s & op1
                & (!op2.get_bit(3)) & (!op2.get_bit(2)) & op2.get_bit(1) & (!op2.get_bit(0))
                & (!op3.get_bit(0)) & (!destination.get_bit(4));
            cu_result_t res_ccmp;
            if (!Direct || is_ccmp) {
                std::uint8_t is_imm = op3.get_bit(1); // bit 11: 0=reg, 1=imm5
                std::uint8_t cond_holds = eval_cond(bits_t<4>(command.data >> 12));

                bits_t<5> alu_op;
                alu_op.set_bit(2, op0); // 0=CCMN(ADD), 1=CCMP(SUB)

                res_ccmp.op1 = rn_zr;
                res_ccmp.op2 = mux_bits<64>(rm_val, bits_t<64>(operand2.data), is_imm);
                // reg_write=0, set_flags=1, rd_is_sp=!cond_holds -> 거짓이면 destination[3:0] 즉시값 NZCV 기록
                res_ccmp.options = make_options(alu_op, destination, sf, 0x01, 0x00, !cond_holds, 0x00, 0x00);
            }

            // 8) Data-processing (2 source) divide: UDIV / SDIV (멀티사이클 마이크로옵)
            //    op0 == 0, s == 0, op1 == 1, op2 == 0110, op3[5:1] == 00001
            std::uint8_t is_div = (!op0) & (!s) & op1
                & (!op2.get_bit(3)) & op2.get_bit(2) & op2.get_bit(1) & (!op2.get_bit(0))
                & (!op3.get_bit(5)) & (!op3.get_bit(4)) & (!op3.get_bit(3)) & (!op3.get_bit(2)) & op3.get_bit(1);
            cu_result_t res_div;
            if (!Direct || is_div) {
                std::uint8_t is_sdiv = op3.get_bit(0); // 0=UDIV, 1=SDIV
                res_div.op1 = rn_zr;
                res_div.op2 = rm_val;
                res_div.options = make_options(bits_t<5>(0), destination, sf, 0x00, 0x01, 0x00, 0x00, 0x00);
                res_div.mcycle.ctrl = make_mcycle_ctrl(0x01, mc_kind_div, is_sdiv);
            }

            // 9) Data-processing (3 source) multiply: MADD / MSUB / SMADDL / SMSUBL / UMADDL / UMSUBL / SMULH / UMULH
            //    op0 == 0, s == 0, op1 == 1, op2[3] == 1 (bits[28:24] == 11011)
            std::uint8_t is_dp3 = (!op0) & (!s) & op1 & op2.get_bit(3);
            cu_result_t res_mul;
            if (!Direct || is_dp3) {
                std::uint8_t op31_2 = op2.get_bit(2);
                std::uint8_t op31_1 = op2.get_bit(1);
                std::uint8_t op31_0 = op2.get_bit(0);
                std::uint8_t o0 = op3.get_bit(5); // bit 15
                bits_t<5> ra(op3.data);           // bits[14:10]

                std::uint8_t is_madd_msub = (!op31_2) & (!op31_1) & (!op31_0);               // 000
                std::uint8_t is_smaddl    = sf & (!op31_2) & (!op31_1) & op31_0;             // 001 (sf=1)
                std::uint8_t is_umaddl    = sf & op31_2 & (!op31_1) & op31_0;                // 101 (sf=1)
                std::uint8_t is_smulh     = sf & (!op31_2) & op31_1 & (!op31_0) & (!o0);     // 010 (sf=1, o0=0)
                std::uint8_t is_umulh     = sf & op31_2 & op31_1 & (!op31_0) & (!o0);        // 110 (sf=1, o0=0)

                std::uint8_t valid_mul = is_madd_msub | is_smaddl | is_umaddl | is_smulh | is_umulh;
                std::uint8_t is_high   = is_smulh | is_umulh;

                bits_t<6> ra_addr((static_cast<std::uint64_t>(!sf) << 5) | ra.data);
                bits_t<64> ra_val = read1(ra_addr, 0x00);

                // SMADDL/UMADDL은 하위 32비트 Wn, Wm을 64비트로 부호/0 확장
                bits_t<64> rn_u32(bits_t<32>(rn_zr.data).data);
                bits_t<64> rm_u32(bits_t<32>(rm_val.data).data);
                bits_t<64> rn_s32 = sign_extend<32>(bits_t<32>(rn_zr.data));
                bits_t<64> rm_s32 = sign_extend<32>(bits_t<32>(rm_val.data));

                bits_t<64> mul_op1 = rn_zr;
                mul_op1 = mux_bits<64>(mul_op1, rn_u32, is_umaddl);
                mul_op1 = mux_bits<64>(mul_op1, rn_s32, is_smaddl);

                bits_t<64> mul_op2 = rm_val;
                mul_op2 = mux_bits<64>(mul_op2, rm_u32, is_umaddl);
                mul_op2 = mux_bits<64>(mul_op2, rm_s32, is_smaddl);

                std::uint8_t mc_kind = mux(mc_kind_mul_acc, mc_kind_mul_high, is_high);
                std::uint8_t mc_flag = mux(o0, is_smulh, is_high);

                res_mul.op1 = mul_op1;
                res_mul.op2 = mul_op2;
                res_mul.options = make_options(bits_t<5>(0), destination, sf, 0x00, 0x01, 0x00, 0x00, !valid_mul);
                res_mul.mcycle.op3  = ra_val;
                res_mul.mcycle.ctrl = make_mcycle_ctrl(valid_mul, mc_kind, mc_flag);
            }

            // 10) Data-processing (1 source): RBIT / REV16 / REV32 / REV / CLZ / CLS
            //     op0 == 1, s == 0, op1 == 1, op2 == 0110, operand2(opcode2) == 00000, op3[5:3] == 000
            std::uint8_t op2_is_0110 = (!op2.get_bit(3)) & op2.get_bit(2) & op2.get_bit(1) & (!op2.get_bit(0));
            std::uint8_t opcode2_zero = !(operand2.get_bit(4) | operand2.get_bit(3) | operand2.get_bit(2) | operand2.get_bit(1) | operand2.get_bit(0));
            std::uint8_t op3_hi_zero  = !(op3.get_bit(5) | op3.get_bit(4) | op3.get_bit(3));
            std::uint8_t is_dp1 = op0 & (!s) & op1 & op2_is_0110 & opcode2_zero & op3_hi_zero;
            cu_result_t res_dp1;
            if (!Direct || is_dp1) {
                std::uint8_t c2 = op3.get_bit(2);
                std::uint8_t c1 = op3.get_bit(1);
                std::uint8_t c0 = op3.get_bit(0);
                // 110, 111 미정의 및 32비트 모드에서 011(REV64) 미정의
                std::uint8_t invalid_dp1 = (c2 & c1) | ((!sf) & (!c2) & c1 & c0);

                bits_t<5> alu_op;
                alu_op.set_bit(4, 0x01); // BitManip (op[4:3] == 11)
                alu_op.set_bit(3, 0x01);
                alu_op.set_bit(2, c2);
                alu_op.set_bit(1, c1);
                alu_op.set_bit(0, c0);

                res_dp1.op1 = rn_zr;
                res_dp1.op2 = bits_t<64>(0);
                res_dp1.options = make_options(alu_op, destination, sf, 0x00, 0x01, 0x00, 0x00, invalid_dp1);
            }

            cu_result_t result = make_unsupported();
            result = mux_cu_result(result, res_logical,      is_logical);
            result = mux_cu_result(result, res_addsub_shift, is_addsub_shift);
            result = mux_cu_result(result, res_addsub_ext,   is_addsub_ext);
            result = mux_cu_result(result, res_addsub_carry, is_addsub_carry);
            result = mux_cu_result(result, res_var_shift,    is_var_shift);
            result = mux_cu_result(result, res_csel,         is_csel);
            result = mux_cu_result(result, res_ccmp,         is_ccmp);
            result = mux_cu_result(result, res_div,          is_div);
            result = mux_cu_result(result, res_mul,          is_dp3);
            result = mux_cu_result(result, res_dp1,          is_dp1);
            return result;
        }

        inline cu_result_t fp_simd_decode(const bits_t<32>& command) const {
            (void)command;
            return make_unsupported(); // Not supported Yet
        }

        inline cu_result_t reserved_decode(const bits_t<32>& command) const {
            (void)command;
            return make_unsupported(); // Not supported
        }
    };

    using Arm64Cu = BasicArm64Cu<false>;
}

#endif
