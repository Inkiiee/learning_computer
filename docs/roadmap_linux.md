# 향후 확장 로드맵 (포트폴리오 정리 → OS / 리눅스 커널 부팅)

현재 시뮬레이터는 **EL0(유저 공간) ARMv8-A 정수 핵심 ISA**를 대부분 실행할 수 있는 단계입니다.
목표 범위에 따라 다음 단계로 확장할 수 있도록 정리한 로드맵입니다.

---

## Phase 1. 코드 구조 및 빌드·테스트 정리 (단기)

- **CU 헤더 모듈 분리**: 약 1,950줄의 `CU/arm_64_cu.h`를 역할별 헤더로 분리
  - `CU/cu_types.h` (`cu_result_t`, 제어 오프셋 상수)
  - `CU/decode_imm.h`, `CU/decode_dp_reg.h`, `CU/decode_branch_sys.h`, `CU/decode_load_store.h`
  - `CU/micro_op.h` (멀티사이클 `MUL`/`DIV` FSM)
- **경고 0건 유지**: `ALU/Algebra/adder.h` 17행의 MSVC `C4244` 경고(`int → uint8_t` 암시적 축소) 명시적 캐스팅으로 제거.
- **빌드·테스트 자동화**: `CMakeLists.txt` 및 `tests/` 단위 테스트 타깃(`ctest`) 구성.

---

## Phase 2. 실제 컴파일된 Bare-metal ARM64 바이너리 실행

첫 목표는 운영체제나 libc 없이 빌드한 AArch64 ELF를 실행해 PL011 UART로 한 줄을 출력하는 것입니다. `clang --target=aarch64-none-elf` 또는 `aarch64-linux-gnu-gcc`로 `-ffreestanding -mgeneral-regs-only`를 사용해 컴파일합니다. 스택을 초기화하는 `_start`를 제공하고, 진입점과 RAM 배치 주소를 지정한 링크 스크립트로 `-nostdlib -static` 링크를 합니다.

1. **주소 버스(`MemoryBus`) + PL011 UART MMIO**
   - 물리 RAM(예: `0x40000000` 베이스)과 MMIO 장치(`0x09000000` PL011 UART)를 주소 범위로 라우팅.
   - 게스트가 `UARTDR`에 직접 쓴 바이트를 시뮬레이터의 표준 출력으로 보냅니다. 이후 `printf`/`puts`를 사용하려면 게스트 libc의 출력 함수(예를 들어 Newlib의 `_write`)를 UART에 연결합니다.
2. **간이 ELF64 (`EM_AARCH64`) 로더**
   - `e_machine == 183`을 확인하고 `PT_LOAD` 세그먼트를 링크 스크립트에서 지정한 RAM 주소에 적재합니다. `e_entry`를 초기 `PC`로 사용합니다.
3. **트레이스 디스어셈블러**
   - `--trace` 출력에 32비트 기계어와 함께 어셈블리 니모닉(`ADD X0, X0, X1`, `MUL W0, W1, W2` 등) 표시.
4. **LSE Atomic 보완**: `SWP`, `LDADD`, `LDCLR`, `LDEOR`, `LDSET` 추가.

---

## Phase 3. 미니 OS / 교육용 커널 (xv6-aarch64 수준) 부팅

OS 커널 실행에 필요한 특권 모델과 가상 메모리를 추가하는 단계입니다.

1. **예외 레벨(EL0 / EL1) 및 예외 처리**
   - `VBAR_EL1`, `ELR_EL1`, `SPSR_EL1`, `ESR_EL1`, `FAR_EL1`, `SP_EL0`, `SP_EL1`, `CurrentEL`, `DAIF`, `SPSel`.
   - 예외 진입(동기 예외, `SVC`, IRQ) 및 `ERET` 복귀 구현.
2. **MMU (4KB 페이지, 4단계 페이지 테이블 워크)**
   - `SCTLR_EL1`, `TCR_EL1`, `TTBR0_EL1`, `TTBR1_EL1`, `MAIR_EL1`, `TLBI`.
   - Instruction/Data Abort 예외 발생 → 커널 Page Fault 핸들러 연동.
3. **타이머 + 인터럽트 컨트롤러**
   - ARM Generic Timer (`CNTFRQ_EL0`, `CNTVCT_EL0`, `CNTV_CTL_EL0`, `CNTV_CVAL_EL0`, `CNTV_TVAL_EL0`).
   - GICv2 (`GICD` / `GICC` MMIO)로 타이머·UART IRQ 전달.

---

## Phase 4. 실제 ARM64 리눅스 커널(`Image`) 부팅

Phase 3 위에 리눅스 커널 전용 요구 사항과 실행 속도 문제를 해결하는 단계입니다.

1. **CPU ID 및 캐시 시스템 레지스터**
   - `MIDR_EL1`, `MPIDR_EL1`, `CTR_EL0`, `DCZID_EL0`, `CLIDR_EL1`, `CSSELR_EL1`, `CCSIDR_EL1`, `ID_AA64*` 레지스터 구현.
   - `DC ZVA` (캐시라인 0 채우기) 구현, `DC CIVAC`/`IC IALLU` NOP 처리.
2. **AArch64 리눅스 부트 프로토콜 + DTB + initramfs**
   - RAM에 커널 `Image`, DTB(RAM·CPU·GIC·Timer·PL011 UART·`bootargs`·initramfs 위치 기술), initramfs(cpio) 적재.
   - 진입 상태: `X0 = DTB 물리 주소`, `X1 = X2 = X3 = 0`, `EL1`, MMU OFF, `DAIF` 마스킹.
3. **유저랜드 FP/SIMD 대응**
   - 최소 스칼라 FP(`V0..V31`, `FMOV`/`FADD`/`FMUL`/`FCMP`/`LDR D`/`STR D`) 구현 또는 soft-float BusyBox 사용.
4. **고속 실행 백엔드 분리 (핵심 병목 해결)**
   - 리눅스 부팅에는 수천만~수억 명령어가 소요되므로, 현재의 **게이트/D-FlipFlop/병렬 mux 시뮬레이션 모드**는 검증·포트폴리오용으로 유지하되, 리눅스 부팅 시에는 **고속 실행 모드(직접 연산 + 스위치 디코드)**를 선택할 수 있게 분리하는 구조가 현실적입니다.
