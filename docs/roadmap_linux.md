# 향후 확장 로드맵 (포트폴리오 정리 → OS / 리눅스 커널 부팅)

현재 시뮬레이터는 ARMv8-A 정수 핵심 ISA와 AArch64 EL0·EL1 사이의 `SVC`·`ERET`을 실행할 수 있습니다.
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

1. **PL011 UART MMIO**
   - Raw 바이너리 실행에서 PL011을 `0x09000000`에 연결합니다. 게스트는 송신을 활성화한 뒤 `UARTDR`에 바이트를 써서 호스트 표준 출력으로 보낼 수 있습니다.
   - `examples/pl011_printf/`의 베어메탈 C 예제는 Picolibc 표준 출력을 PL011에 연결합니다. 링크된 ELF를 raw 바이너리로 변환해 실행합니다.
2. **간이 ELF64 (`EM_AARCH64`) 로더**
   - `e_machine == 183`을 확인하고 `PT_LOAD` 세그먼트를 링크 스크립트에서 지정한 RAM 주소에 적재합니다. `e_entry`를 초기 `PC`로 사용합니다.
3. **트레이스 디스어셈블러**
   - `--trace` 출력에 32비트 기계어와 함께 어셈블리 니모닉(`ADD X0, X0, X1`, `MUL W0, W1, W2` 등) 표시.
4. **LSE Atomic 보완**: `SWP`, `LDADD`, `LDCLR`, `LDEOR`, `LDSET` 추가.

---

## Phase 3. 미니 OS / 교육용 커널 (xv6-aarch64 수준) 부팅

OS 커널 실행에 필요한 특권 모델과 가상 메모리를 추가하는 단계입니다.

1. **예외 레벨(EL0 / EL1) 및 예외 처리**
   - `VBAR_EL1`, `ELR_EL1`, `SPSR_EL1`, `ESR_EL1`, `SP_EL0`, `SP_EL1` 기반 스택 선택과 `SVC`·`ERET` 경로를 구현했습니다. EL0에서 PL011로 출력하는 예제가 있습니다.
   - 물리 버스의 명령 인출·데이터 접근 실패를 EL1에 전달하고 `FAR_EL1`에 주소를 기록합니다. `examples/el0_abort/`는 EL0 복귀 후 PL011 출력을 검증합니다.
2. **MMU (4KB 페이지, 4단계 페이지 테이블 워크)**
   - `SCTLR_EL1`, `TCR_EL1`, `TTBR0_EL1`, `TTBR1_EL1`, `MAIR_EL1`으로 EL0·EL1 1단계 주소 변환을 구현했습니다. 변환·권한 실패는 기존 Instruction/Data Abort 경로로 전달합니다.
   - `examples/el0_mmu/`에서 가상 PL011 주소와 `FAR_EL1`을 검증합니다. 커널의 TLB 유지 명령(`TLBI`)과 추가 MMU 기능은 실제 부팅 경로에 맞춰 보완합니다.
3. **타이머 + 인터럽트 컨트롤러**
   - ARM Generic Timer의 EL1 가상 타이머를 단일 코어 GICv2의 PPI 27에 연결했습니다. `examples/el0_timer_irq/`는 MMU를 켠 상태에서 IRQ 진입, `ERET`, PL011 출력을 검증합니다.
   - 리눅스 부팅에서 사용하는 물리 타이머, GIC 레지스터와 장치 IRQ는 부팅 경로에 맞춰 보완합니다.

---

## Phase 4. 실제 ARM64 리눅스 커널(`Image`) 부팅

Phase 3 위에 리눅스 커널 전용 요구 사항과 실행 속도 문제를 해결하는 단계입니다.

1. **CPU 시스템 레지스터와 캐시 유지 명령**
   - `CTR_EL0` 읽기는 명령·데이터 캐시 라인 크기를 64바이트로 보고합니다. Debian 커널은 `ID_AA64DFR0_EL1`의 임시 값 0을 읽고 `MRS X1, ID_AA64PFR0_EL1`에서 멈춥니다. 부팅 트레이스는 `docs/README.md`의 리눅스 커널 진입 절에서 재현할 수 있습니다.
   - `ID_AA64DFR0_EL1`의 임시 값을 디버그 구현에 맞게 갱신하고, `ID_AA64PFR0_EL1` 등 나머지 `ID_AA64*` 레지스터와 `MIDR_EL1`, `MPIDR_EL1`, `DCZID_EL0`, `CLIDR_EL1`, `CSSELR_EL1`, `CCSIDR_EL1`을 구현합니다.
   - `IC IALLU`와 `DC ZVA`(메모리 블록 0 채우기) 구현.
2. **AArch64 리눅스 부트 프로토콜 + DTB + initramfs**
   - 1GiB RAM에 커널 `Image`와 DTB를 적재하고, 정해진 레지스터 상태로 EL1에서 실행하는 `--linux` 경로를 구현했습니다.
   - initramfs(cpio)를 RAM에 적재하고 DTB의 `/chosen`에 위치를 전달하는 경로를 추가합니다.
3. **유저랜드 FP/SIMD 대응**
   - 최소 스칼라 FP(`V0..V31`, `FMOV`/`FADD`/`FMUL`/`FCMP`/`LDR D`/`STR D`) 구현 또는 soft-float BusyBox 사용.
4. **직접 정수 연산 백엔드로 부팅 성능 검증**
   - `--perf`로 현재 정수 명령어의 직접 연산 백엔드를 선택할 수 있습니다. MMU와 장치 모델을 추가한 뒤 커널 부팅 시간을 측정하고 병목을 확인합니다.
