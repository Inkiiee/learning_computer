# ARM64 CPU 아키텍처 설계

이 프로젝트는 가능한 한 실제 디지털 논리 회로의 동작 방식을 C++17로 모사하는 것을 목표로 합니다.
- 레지스터 파일은 **SR/D-Latch → Master-Slave D-FlipFlop → `BitsRegister<SIZE>`** 계층으로 구성합니다.
- 데이터패스 선택은 `if`/`switch` 대신 **`mux`/`mux4`/`mux8`/`mux32`/`mux64`**와 **`dmux32`** 조합 회로를 사용합니다.
- 곱셈·나눗셈은 C++ `*`/`/` 연산자 없이 **CU 내부 멀티사이클 마이크로옵 FSM**이 매 클록 기존 `alu::alu_cal`을 1회씩 호출해 완료합니다.
- 메인 메모리(`Ram`)는 실용성과 단순성을 위해 Little-Endian 바이트 배열(`std::vector<std::uint8_t>`)로 구현합니다.

---

## 1. 전체 데이터패스 개요

```mermaid
flowchart LR
    BUS["MemoryBus"] -->|try_fetch32| DEC["Arm64Cu::decode (6-way Parallel + mux)"]
    BUS <-->|RAM offset| RAM["Ram (Byte Array, LE)"]
    BUS <-->|Device callbacks| MMIO["MMIO devices"]
    DEC -->|cu_result_t| EXEC["Arm64Cu::execute"]
    REGS["Register File (X0..X30, SP_EL0/SP_EL1, PC, NZCV, TPIDR_EL0)"] -->|mux32 read1/read2| DEC
    EXEC -->|32/64-bit op[4:0]| ALU["alu::alu_cal (Adder / Shifter / Logic / BitManip)"]
    ALU -->|result + NZCV| EXEC
    EXEC -->|dmux32 write + tick| REGS
    EXEC <-->|Load / Store / Pair / Excl / CAS| BUS
    EXEC <-->|MUL / DIV 1-op/cycle| FSM["Micro-op FSM (uop_)"]
    FSM -->|1 alu_cal per cycle| ALU
```

---

## 2. 기본 타입 및 조합 회로 (`common/`)

### `common::types::bits_t<SIZE>` (`common/common_types.h`)
- `static_assert(SIZE >= 1 && SIZE <= 64)`로 비트 폭을 컴파일 타임에 검증합니다.
- `mask = (~std::uint64_t{0}) >> (64 - SIZE)`를 생성자에서 적용해 `SIZE` 이상의 상위 비트가 항상 `0`으로 유지됩니다.
- `NZCV` 플래그 비트 위치: `n_offset = 3`, `z_offset = 2`, `c_offset = 1`, `o_offset = 0`.

### 멀티플렉서 / 디멀티플렉서 (`common/common_functions.h`)
- 1비트 `mux(in1, in2, signal)` 및 트리형 `mux4`, `mux8`, `mux16`, `mux32`, `mux64`.
- 1비트 `dmux(in, sel)` 및 트리형 `dmux4`, `dmux8`, `dmux16`, `dmux32`, `dmux64`.

---

## 3. 레지스터 계층 (`Register/D_flip_flop/flip_flop.h`)

- **`DFlipFlop`**: `nor` 게이트 → `sr_latch` → `d_latch` → 마스터(`!clock`)·슬레이브(`clock`) 2단 래치로 구성됩니다.
- **`BitsRegister<SIZE>`**: `std::array<DFlipFlop, SIZE>`로 구성되며, `tick(data_in, load, 0)` 후 `tick(data_in, load, 1)` 상승 에지로 값을 래치합니다.
- **레지스터 파일 접근 (`Arm64Cu`)**:
  - 보유 레지스터: `generic_regs_[31]` (`X0..X30`), `sp_reg_`, `pc_reg_`, `nzcv_reg_` (4비트), `tpidr_el0_reg_`.
  - **읽기 (`read1`/`read2`)**: 주소는 `bits_t<6>`(`bit[5] = w = !sf`, `bits[4:0] = 레지스터 번호`). 64비트 각 비트 열마다 32개 레지스터(`0..30` + `31=XZR 또는 SP`)를 `mux32`로 선택하고 `w == 1`이면 상위 32비트를 `0`으로 마스킹합니다.
  - **쓰기 (`write`)**는 모든 레지스터에 클록을 전달합니다. `dmux32(load, reg_idx)`는 선택된 레지스터의 쓰기 인에이블만 활성화합니다. 인덱스 31은 해당 명령이 SP 쓰기를 허용할 때만 SP를 갱신합니다. `w == 1`이면 상위 32비트를 0으로 채워 기록합니다.

---

## 4. 4-Way ALU (`ALU/alu.h`)

`alu::alu_cal<SIZE>(operand1, operand2, bits_t<5> op)`는 4개 서브 유닛을 병렬 평가한 뒤 `op[4:3]`으로 결과를 `mux` 선택하고 `{result, nzcv}`를 반환합니다.

| `op[4:3]` | 유닛 | 파일 | `op[2:0]` 세부 인코딩 |
|---|---|---|---|
| `00` | **Algebra** | `ALU/Algebra/adder.h` | `[2]=sub`, `[1]=with_carry`, `[0]=pre_c` (`ADD`/`SUB`/`ADC`/`SBC`, ARM64 호환 `N,Z,C,V`) |
| `01` | **Shift** | `ALU/Shift/barrel_shifter.h` | `[2]=left`, `[1]=sign`, `[0]=rotation` (`LSL=100`, `LSR=000`, `ASR=010`, `ROR=001`, `ROL=101`) |
| `10` | **Logic** | `ALU/Logic/logic.h` | `[2]=not_op2`, `[1:0]=op` (`00=AND/BIC`, `01=ORR/ORN`, `10=EOR/EON`, `11=NOT`, `C=0, V=0`) |
| `11` | **BitManip** | `ALU/BitManip/bit_manip.h` | `000=RBIT`, `001=REV16`, `010=REV32(32b REV)`, `011=REV(64b)`, `100=CLZ`, `101=CLS` |

---

## 5. Control Unit (`CU/arm_64_cu.h`)

### 5.1 최상위 디코드 트리 (`decode`)
ARMv8-A A64 최상위 인코딩(`bits[28:25]`)에 따라 6개 디코더 결과를 병렬 생성하고 `mux_cu_result` 트리로 선택합니다.

| `bits[28:25]` | 디코더 메서드 | 분류 |
|---|---|---|
| `00xx` | `reserved_decode` | Reserved / SVE (미지원) |
| `100x` | `imm_decode` | Data Processing — Immediate |
| `101x` | `branch_system_decode` | Branches, Exception Generating & System |
| `x1x0` | `loads_and_store_decode` | Loads & Stores |
| `x101` | `data_processing_decode` | Data Processing — Register |
| `x111` | `fp_simd_decode` | FP & SIMD (미지원) |

### 5.2 디코드 출력 제어 구조 (`cu_result_t`)
`decode()`가 `execute()`로 넘기는 제어 번들입니다.

- **`op1`, `op2`** (`bits_t<64>`): 주 ALU 입력 피연산자(메모리 명령어에서는 `base`와 `offset`).
- **`options`** (`bits_t<16>`):
  - `[4:0]`: `alu_op` (`alu_cal`에 직접 전달)
  - `[9:5]`: `rd` (목적지 레지스터 / `CCMP`·`CCMN` 거짓 분기 및 `MSR NZCV` 시 `[8:5]=즉시값 NZCV`)
  - `[10]`: `sf` (`1`=64비트 `X`, `0`=32비트 `W`)
  - `[11]`: `set_flags` (`NZCV` 갱신 여부)
  - `[12]`: `reg_write` (`Rd` 기록 여부)
  - `[13]`: `rd_is_sp` (`reg_write=1`이면 `Rd==31 → SP`, `reg_write=0 & set_flags=1`이면 `NZCV` 직접 기록)
  - `[14]`: `pc_write` (`ALU` 결과를 `PC`에 기록; `reg_write=1` 동시 설정 시 `Rd`에는 `PC+4` 기록 → `BL`/`BLR`)
  - `[15]`: `unsupported` (`1`=미지원·미정의·실행 거절)
- **`mem`** (`cu_mem_t`): `store_val`, `store_val2`, `rn`(writeback 대상), `rt2`(Pair 2번째 대상), `ctrl` (`bits_t<11>`: `is_mem`, `is_store`, `is_pair`, `size_code[1:0]`, `sign_ext`, `writeback`, `post_index`, `is_excl`, `is_cas`, `is_ordered`).
- **`mcycle`** (`cu_mcycle_t`): `op3`(`Ra` 누적값), `ctrl` (`bits_t<4>`: `is_mcycle`, `kind[1:0]`, `sub_or_signed`).
- **`sys`** (`cu_sys_t`): 예외 즉시값 또는 시스템 레지스터 번호를 담는 `imm16`과 `ctrl`(`is_sys`, `sys_op[3:0]`). 예외 명령, 시스템 레지스터 접근, `CLREX`, 캐시 유지 명령을 제어합니다.

### 5.3 멀티사이클 마이크로옵 FSM (`uop_`)
곱셈·나눗셈 명령어가 `execute()`에 진입하면 `PC` 증가를 멈추고(`is_busy() == true`), 아키텍처 레지스터(`X0..X30`)와 분리된 내부 임시 레지스터(`reg_a`, `reg_b`, `reg_acc`, `reg_q`, `iter`, `phase`)를 사용해 **매 클록 `alu::alu_cal`을 정확히 1회씩** 실행합니다.

| 시퀀스 (`kind`) | 대상 명령어 | 비트당 동작 (1 ALU op / cycle) | 완료 사이클 (dispatch 포함) |
|---|---|---|---|
| `MUL_ACC` (`0`) | `MADD`/`MSUB`/`MUL`/`SMADDL`/`UMADDL` 등 | 조건부 `ADD`/`SUB` → `a LSL 1` → `b LSR 1` | 32비트 `97`, 64비트 `193` |
| `MUL_HIGH` (`1`) | `UMULH`, `SMULH` | 128비트 우시프트 곱셈 + (`SMULH` 2사이클 부호 보정) | `UMULH` `193`, `SMULH` `195` |
| `DIV` (`2`) | `UDIV`, `SDIV` | 복원 나눗셈(`rem LSL 1` → `divd LSL 1` → `SUB` 복원 → `q LSL 1`) + (`SDIV` 부호 처리 3사이클) | 32b `UDIV` `129` / `SDIV` `132`<br>64b `UDIV` `257` / `SDIV` `260` |

### 5.4 실행 인터페이스 및 Exclusive 모니터
- `step_cycle()`: 정확히 **1클록** 진행(멀티사이클 진행 중이면 마이크로옵 1회 수행, 새 명령 fetch 안 함).
- `step_cycle_result()`: 1클록 진행 결과로 정지와 인출·디코드·데이터 접근 오류를 구분합니다. `instruction_fetched`가 참이면 인출한 기계어도 반환합니다. 게스트 예외 진입은 1클록을 소비하며 IRQ 진입은 `irq_taken`으로 표시합니다.
- `step()`: 명령어 **1개가 완전히 끝날 때까지** 실행.
- `run(max_cycles)`: `HLT`/`BRK`/오류 또는 최대 사이클 도달까지 RAM에서 `try_fetch()`하며 실행.
- `HLT`/`BRK` 정지 시 `PC`는 해당 명령어에 머물며, `resume()` 호출 시 기본적으로 다음 명령(`PC + 4`)에서 재개합니다. 정지 중 `set_pc()`를 호출하면 지정한 주소에서 재개합니다.
- **로컬 Exclusive 모니터**: `LDXR`/`LDXP`가 `(excl_valid_, excl_addr_, excl_size_)`를 설정하고, `STXR`/`STXP`는 주소·크기 일치 시에만 메모리에 기록 후 `Ws = 0`(성공) / `1`(실패)을 반환합니다. `CLREX`, `ERET` 또는 감시 영역과 겹치는 일반 Store가 발생하면 모니터가 해제됩니다.

### 5.5 직접 정수 연산 백엔드

`--perf`는 `perf::Arm64Cu`를 선택합니다. `BasicArm64Cu`는 두 백엔드에 명령어 해석 규칙, RAM 접근, 예외 상태, 레지스터 기록 시점을 제공합니다. 기본 모드는 병렬 디코드와 비트 단위 데이터패스를 사용합니다. 직접 연산 모드는 인코딩에 맞는 디코더를 호출하고, 레지스터 배열에서 값을 읽어 해당 폭의 C++ 연산을 수행합니다. 곱셈과 나눗셈은 직접 계산한 결과를 보관하고 지정된 사이클이 끝나면 `PC`와 목적지 레지스터를 갱신합니다.

### 5.6 EL0·EL1 동기 예외

CPU는 `EL1h`에서 시작합니다. `EL1h`는 `SP_EL1`을 사용하고 `EL0t`와 `EL1t`는 `SP_EL0`을 사용합니다. 게스트 `SVC`는 `PC + 4`를 `ELR_EL1`에, 모드·`NZCV`·`DAIF`를 `SPSR_EL1`에, 예외 클래스와 즉시값을 `ESR_EL1`에 저장합니다. 이어 `EL1h`로 전환하고 `DAIF`를 마스킹합니다. 동기 벡터는 진입 전 모드에 따라 `VBAR_EL1 + 0x000`(`EL1t`), `+0x200`(`EL1h`), `+0x400`(`EL0t`)을 사용합니다. `ERET`은 저장된 실행 상태와 주소를 복구합니다. [Arm AArch64 예외 모델](https://documentation-service.arm.com/static/67ac57fb091bfc3e0a9479cc#page=35)

EL0의 `ERET`이나 EL1 전용 시스템 레지스터 접근은 미정의 명령 예외를 발생시킵니다. MMU를 끈 상태에서는 두 EL이 같은 물리 주소 공간을 사용합니다.

`--system`에서 물리 버스 접근 실패는 동기 External Abort로 보고합니다. 명령 인출 실패의 예외 클래스는 하위 EL에서 `0x20`, 동일 EL에서 `0x21`입니다. 데이터 접근 실패로 인한 Abort는 각각 `0x24`, `0x25`이며 `ESR_EL1.WnR`로 읽기와 쓰기를 구분합니다. 기존 데이터 정렬 검사는 Data Abort의 정렬 오류 코드를 사용하며, 비정렬 `PC`는 별도 PC Alignment 예외(`0x22`)가 됩니다. [Arm ESR_EL1 명세](https://support.arm.com/documentation/ddi0601/2024-06/AArch64-Registers/ESR-EL1--Exception-Syndrome-Register--EL1-)

게스트 메모리 예외에서 `FAR_EL1`은 실패한 접근 주소이고 `ELR_EL1`은 실패한 명령의 주소입니다. 핸들러는 원인을 해결해 다시 실행하거나 `ELR_EL1`을 바꿔 복귀할 수 있습니다. 쌍 접근은 전체 주소 범위를 검사한 뒤 실행하며, 첫 원소가 유효하고 둘째 원소에서 실패하면 둘째 원소의 주소를 기록합니다. C++ API는 `set_memory_fault_exceptions(true)`로 게스트 예외를 활성화합니다. [Arm FAR_EL1 명세](https://support.arm.com/documentation/102670/0300/AArch64-registers/AArch64-register-descriptions/AArch64-Generic-System-control-register-description/FAR-EL1--Fault-Address-Register--EL1-)

---

## 6. RAM과 메모리 버스

- `Arm64Cu(ram_bytes, ram_base)`에서 RAM 용량과 물리 시작 주소를 설정합니다. 기본값은 64KiB와 주소 `0`입니다. `load_program()`은 물리 주소를 받고, 호스트의 `ram()` 접근자는 RAM 내부 오프셋을 사용합니다.
- `cpu.bus().map_mmio(base, bytes, read, write)`로 장치를 연결합니다. 읽기·쓰기 함수는 장치 시작 주소 기준 오프셋과 바이트 수를 받습니다. 겹치는 구간 등록과 구간 경계를 넘는 접근은 오류로 처리합니다.
- 명령어 인출은 4바이트로 정렬된 RAM 주소를 사용합니다. Exclusive 명령과 `CAS`도 RAM에서 처리합니다. 일반 Load·Store는 RAM과 MMIO에 접근할 수 있으며, 두 레지스터를 읽거나 쓰는 명령은 전체 범위가 같은 구간에 속해야 합니다.
- `LDAR`/`STLR`, `LDXR`/`STXR`, `LDXP`/`STXP`, `CAS`는 접근 크기에 맞는 자연 정렬을 검사합니다.

### 6.1 EL0·EL1 1단계 MMU

`SCTLR_EL1.M`을 켜면 CU가 명령 인출과 데이터 접근의 가상 주소를 `mmu::Stage1`에 전달합니다. MMU는 `TCR_EL1`과 `TTBR0_EL1`·`TTBR1_EL1`에 따라 물리 RAM에서 테이블을 읽습니다. 4KiB granule, 최대 48비트 주소, 4KiB 페이지와 레벨 1·2 블록을 지원합니다. 리틀 엔디언 디스크립터의 AF·AP·PXN·UXN 및 상위 테이블 권한을 검사하고 `MAIR_EL1`로 Device 메모리 속성을 구분합니다. [Arm 주소 변환 가이드](https://support.arm.com/documentation/101811/0104/Translation-granule)

변환된 물리 주소는 기존 `MemoryBus`로 전달됩니다. 변환이나 접근 권한 검사에 실패하면 `FAR_EL1`에 가상 주소를 기록하고 `ESR_EL1`에 예외 종류와 테이블 레벨을 기록합니다. 페이지 경계를 넘는 데이터 접근은 두 주소 범위를 먼저 확인하며, 둘째 페이지에서 실패하면 해당 페이지의 가상 주소를 기록합니다. 현재 모델은 매번 테이블을 읽고, 게스트가 AF를 설정하는 1단계 변환을 지원합니다. [Arm 예외 상태 레지스터 명세](https://support.arm.com/documentation/ddi0601/2024-06/AArch64-Registers/ESR-EL1--Exception-Syndrome-Register--EL1-)

`DC CIVAC`은 EL0에서 `SCTLR_EL1.UCI`를 확인하고, MMU가 켜져 있으면 대상 주소의 변환과 읽기 권한을 검사합니다. `DC IVAC`은 EL1에서만 실행할 수 있으며, MMU가 켜져 있으면 대상 주소의 변환과 쓰기 권한을 검사합니다. 두 명령 모두 변환이나 권한 검사에 실패하면 `FAR_EL1`에 대상 가상 주소를 기록하고 `ESR_EL1.CM`과 `WnR`을 설정한 Data Abort를 발생시킵니다. 메모리 쓰기가 버스에 직접 반영되는 모델에서 두 명령의 정상 실행은 주소 검사와 PC 전진에 한 사이클을 소비합니다. [Arm `DC CIVAC` 명세](https://support.arm.com/documentation/ddi0487/maa/-Part-C-The-AArch64-Instruction-Set/-Chapter-C5-The-A64-System-Instruction-Class/-C5-3-A64-System-instructions-for-cache-maintenance/-C5-3-21-DC-CIVAC--Data-or-unified-Cache-line-Clean-and-Invalidate-by-VA-to-PoC), [Arm `DC IVAC` 명세](https://support.arm.com/documentation/ddi0601/2022-03/AArch64-Instructions/DC-IVAC--Data-or-unified-Cache-line-Invalidate-by-VA-to-PoC)

`TLBI VMALLE1`은 EL1에서 EL0·EL1의 1단계 주소 변환 캐시를 무효화하는 명령입니다. 현재 MMU는 매번 페이지 테이블을 읽으므로 EL1에서 실행하면 한 사이클 뒤 다음 명령으로 진행합니다. EL0에서 실행하면 미정의 명령 예외가 발생합니다. 이 모델은 Arm 명세에서 허용하는 대로 `Rt` 필드를 `XZR`로 처리합니다. [Arm `TLBI VMALLE1` 명세](https://support.arm.com/documentation/ddi0601/2026-03/AArch64-Instructions/TLBI-VMALLE1--TLBI-VMALLE1NXS--TLB-Invalidate-by-VMID--All-at-stage-1--EL1)

`CPACR_EL1`의 `FPEN[21:20]`은 0으로 초기화하며 EL1에서 읽고 쓸 수 있습니다. 나머지 필드는 읽으면 0이고, EL0에서 레지스터에 접근하면 미정의 명령 예외가 발생합니다. 현재 지원 범위는 레지스터 접근입니다. [Arm `CPACR_EL1` 명세](https://support.arm.com/documentation/ddi0601/2024-03/AArch64-Registers/CPACR-EL1--Architectural-Feature-Access-Control-Register)

`MDSCR_EL1`은 0으로 초기화하며 EL1에서 `MDE`, `KDE`, `TDCC`, `SS`를 읽고 쓸 수 있습니다. 나머지 비트의 읽기값은 0이며, EL0에서 레지스터를 읽거나 쓰면 미정의 명령 예외가 발생합니다. 현재 지원 범위는 디버그 제어 비트의 저장과 읽기입니다. [Arm `MDSCR_EL1` 명세](https://support.arm.com/documentation/ddi0601/latest/AArch64-Registers/MDSCR-EL1--Monitor-Debug-System-Control-Register)

`ID_AA64DFR0_EL1`은 EL1에서 읽을 수 있으며, 현재 리눅스 부팅 검증용 임시 값 0을 반환합니다. `PMUVer=0`은 PMU 미구현을 뜻하며, 이 값에 포함된 `DebugVer=0`은 Arm 명세의 예약값입니다. EL0 읽기는 미정의 명령 예외를 발생시킵니다. [Arm `ID_AA64DFR0_EL1` 명세](https://support.arm.com/documentation/ddi0601/2025-06/AArch64-Registers/ID-AA64DFR0-EL1--AArch64-Debug-Feature-Register-0?lang=en)

`ID_AA64PFR0_EL1`은 EL1에서 `0x0000000000ff0011`을 반환합니다. `EL0=1`, `EL1=1`은 두 예외 레벨에서 AArch64를 지원한다는 뜻이며 `FP=0xf`, `AdvSIMD=0xf`는 해당 연산이 미구현임을 뜻합니다. EL2·EL3와 AMU 필드는 0입니다. GICv2는 메모리 매핑 인터페이스로 접근하므로 GIC 시스템 레지스터 필드도 0입니다. EL0 읽기는 미정의 명령 예외를 발생시킵니다. [Arm `ID_AA64PFR0_EL1` 명세](https://support.arm.com/documentation/ddi0601/2026-03/AArch64-Registers/ID-AA64PFR0-EL1--AArch64-Processor-Feature-Register-0)

### 6.2 가상 타이머와 GICv2 IRQ

가상 카운터는 시뮬레이션 사이클마다 한 틱씩 증가합니다. `CNTFRQ_EL0`의 초기값은 1MHz이며, 호스트 통계의 사이클 초기화와 별도로 카운터가 계속 진행합니다. `CNTV_TVAL_EL0`은 부호 있는 32비트 상대 시간, `CNTV_CVAL_EL0`은 절대 비교값입니다. `CNTV_CTL_EL0`의 `ENABLE`·`IMASK`와 만료 상태에 따라 GIC의 PPI 27에 레벨 신호를 보냅니다. [Arm 가상 타이머 명세](https://support.arm.com/documentation/ddi0601/2024-03/AArch64-Registers/CNTV-TVAL-EL0--Counter-timer-Virtual-Timer-TimerValue-Register)

`--system`은 `GICD`를 물리 주소 `0x08000000`에, `GICC`를 `0x08010000`에 연결합니다. 현재 모델은 단일 코어의 레벨 방식 PPI·SPI, 한 IRQ 그룹, 인터럽트 활성화, 우선순위와 마스크, `IAR`·`EOIR`을 지원합니다. 타이머 핸들러는 타이머 신호를 해제한 뒤 `EOIR`에 쓰는 방식으로 인터럽트를 마칩니다. [Arm GICv2 명세](https://support.arm.com/documentation/ihi0048/b/Interrupt-Handling-and-Prioritization/General-handling-of-interrupts)

CPU는 명령 사이에 `PSTATE.I`와 GIC의 IRQ 출력을 확인합니다. `EL1h`에서는 `VBAR_EL1 + 0x280`, EL0 AArch64에서는 `VBAR_EL1 + 0x480`을 사용합니다. `ELR_EL1`에는 다음 인출 주소를 저장하므로 `ERET` 뒤에 그 명령부터 실행합니다. 이 모델에서 `WFI`는 기존 힌트 동작을 사용하며, 예제는 EL0 루프에서 타이머 IRQ를 기다립니다. [Arm AArch64 예외 모델](https://documentation-service.arm.com/static/63a065c41d698c4dc521cb1c#page=34)

### 6.3 리눅스 부팅용 메모리 배치

`--linux`는 `0x40000000`에서 시작하는 1GiB RAM과 시스템 MMIO를 사용합니다. 로더는 2MiB로 정렬된 RAM 시작 주소에 `Image`의 `text_offset`을 더해 진입 주소를 정하고, `image_size`와 파일 크기 중 큰 값이 DTB 구간과 겹치지 않는지 검사합니다. 구형 헤더의 `image_size=0`은 `0x80000` 오프셋으로 처리합니다. [Linux ARM64 Image 배치 규약](https://docs.kernel.org/arch/arm64/booting.html)

DTB는 `0x7fe00000`에 배치합니다. 헤더의 매직, 전체 크기, 버전 호환성, 각 블록의 범위를 확인한 뒤 파일을 RAM에 복사합니다. `PC`는 Image 진입 주소로, `X0`는 DTB 주소로 설정합니다. 초기 상태는 `EL1h`, `X1`~`X3` 0, MMU 해제, `DAIF` 마스킹입니다. [DTB 바이너리 형식](https://devicetree-specification.readthedocs.io/en/stable/flattened-format.html)
