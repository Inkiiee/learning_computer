# ARM64 CPU Simulator 문서

게이트·멀티플렉서(`mux`/`dmux`)와 마스터-슬레이브 D-FlipFlop 레지스터 기반으로 설계한 C++17 **ARMv8-A (AArch64) 정수 CPU 시뮬레이터** 문서 모음입니다.

---

## 문서 목차

| 문서 | 내용 |
|---|---|
| [architecture.md](architecture.md) | 전체 하드웨어 계층 구조, `bits_t`/`mux`·`dmux`, `DFlipFlop` 레지스터 파일, 4-way ALU `op` 인코딩, CU 제어 신호 레이아웃, 멀티사이클 마이크로옵 FSM(`MUL`/`DIV`), Exclusive 모니터 |
| [isa_support.md](isa_support.md) | ARMv8-A A64 분류별 지원 명령어·별칭·사이클 수, 예외/정렬 검사 규칙, 미지원 ISA 영역 |
| [roadmap_linux.md](roadmap_linux.md) | 리팩터링·ELF64/디스어셈블러 확장 및 ARM64 리눅스 커널 부팅을 위한 단계별 로드맵 |

---

## 프로젝트 구조

```text
.
├── arm64_cpu.cpp                 # 진입점: 내장 ISA 자가 테스트, 데모 2종, raw .bin CLI 실행기
├── boot/
│   └── arm64_linux.h              # ARM64 Image와 DTB 검증 및 적재
├── common/
│   ├── common_types.h            # bits_t<SIZE> (1..64비트 자동 마스킹), NZCV 오프셋
│   └── common_functions.h        # mux / mux4..64, dmux / dmux4..64 조합 회로
├── Register/
│   └── D_flip_flop/
│       └── flip_flop.h           # SR/D-Latch, Master-Slave DFlipFlop, BitsRegister<SIZE>
├── ALU/
│   ├── alu.h                     # 5비트 op[4:0] 기반 4-way ALU 통합 라우터
│   ├── Algebra/adder.h           # Full-Adder 기반 가감산기 (ADD/SUB/ADC/SBC, NZCV 생성)
│   ├── Shift/barrel_shifter.h    # 배럴 시프터 (LSL/LSR/ASR/ROR/ROL)
│   ├── Logic/logic.h             # 비트 논리 연산기 (AND/BIC/ORR/ORN/EOR/EON/NOT)
│   └── BitManip/bit_manip.h      # 비트 조작기 (RBIT/REV16/REV32/REV/CLZ/CLS)
├── Memory/
│   └── ram.h                     # Little-Endian 바이트 배열 RAM (기본 64KB, 경계 검사)
├── bus/
│   └── memory_bus.h               # 물리 주소를 RAM 또는 MMIO 장치로 전달
├── devices/
│   ├── pl011.h                    # PL011 UART의 폴링 송신 모델
│   ├── generic_timer.h            # 카운터와 EL1 가상 타이머
│   └── gic_v2.h                   # 단일 코어 GICv2 인터럽트 컨트롤러
├── mmu/
│   └── stage1.h                   # EL0·EL1 4KiB 주소 변환과 접근 권한 검사
├── CU/
│   └── arm_64_cu.h               # ARM64 Control Unit (Fetch/Decode/Execute, 멀티사이클 FSM, 시스템·원자 연산)
├── perf/
│   ├── arm64_cpu.h                # 직접 연산 백엔드의 CU 타입
│   └── integer_ops.h              # 정수 연산 및 값 기반 레지스터
├── tests/
│   └── test_cli.py                # raw 바이너리 실행 및 종료 코드 회귀 테스트
└── docs/                         # 설계·ISA·로드맵 문서
```

---

## 빌드 및 실행

표준 C++17 헤더만 사용하므로 별도 외부 라이브러리 없이 빌드할 수 있습니다.

### MSVC (Windows Developer Command Prompt)
```bat
cl.exe /nologo /O2 /std:c++17 /utf-8 /W4 /EHsc /I . arm64_cpu.cpp /Fe:arm64_cpu.exe
```

### GCC / Clang
```bash
g++ -O2 -std=c++17 -Wall -Wextra -I . arm64_cpu.cpp -o arm64_cpu
```

### 실행 모드

1. **기본 모드 (자가 테스트 + 데모 2종)**
   ```bash
   ./arm64_cpu
   ```
   - `run_self_tests()`: Immediate/Register, `Bitfield`/`EXTR`, `CSEL`, `BitManip`, 멀티사이클 `MUL`/`UDIV` `PC` stall, `LDAXR`/`STLXR` 경합 재시도, 비정렬 접근 거부, `CAS`, `MRS`/`MSR` 검증.
   - **Demo 1**: RAM fetch + 스택 프레임(`STP`/`LDP`) + `SVC` 출력/종료로 재귀 `sum(10)` 실행 (`X0 = 55`, `SP` 복원, 98사이클).
   - **Demo 2**: 멀티사이클 `MUL`(+97사이클) / `UDIV`(+129사이클) + `CLZ`/`REV` 명령어별 사이클 트레이스.

2. **Raw ARM64 `.bin` 실행 모드**
   ```bash
   ./arm64_cpu program.bin [--system] [--trace] [--max-cycles 1000000]
   ```
   - 4바이트 배수 크기의 Little-Endian AArch64 flat 바이너리를 RAM `0x0000`에 적재하고 `SP_EL1 = RAM 크기 - 0x1000`으로 초기화한 뒤 `EL1h`에서 실행합니다.
   - 바이너리가 RAM 용량(65,536바이트)을 초과하면 파일 내용을 읽기 전에 거부합니다.
   - 프로세스 종료 코드는 게스트 정지(`HLT`, `BRK`, `SVC exit`)에 `0`, 파일 적재·실행 오류에 `1`, 사이클 한도 도달에 `2`입니다. 게스트 정지 코드는 레지스터 상태와 함께 출력합니다. `--max-cycles 0`은 사이클 한도를 해제합니다.
   - `--system`을 사용하면 `SVC`와 메모리 접근 예외를 게스트의 `VBAR_EL1` 벡터로 전달하고 GICv2를 MMIO에 연결합니다. 기본 실행에서는 메모리 접근 실패를 CLI 오류로 보고합니다. `--trace`는 타이머 IRQ 진입과 예외 진입·복귀에 따른 EL 전환을 표시합니다.
   - 기본 실행에서 `SVC #0`은 호스트 데모 핸들러를 호출합니다. Linux AArch64와 같이 `X8`에 호출 번호를 두며, 아래 세 동작을 처리합니다.
     - `X8 = 1`은 프로젝트 전용 호출로, `X0`의 정수를 10진수와 16진수로 출력합니다.
     - `X8 = 64`는 `write` 번호를 사용합니다. RAM의 `X1` 주소부터 최대 `X2`바이트를 표준 출력으로 보내고, 출력한 바이트 수를 `X0`에 반환합니다. 입력 `X0`의 파일 디스크립터는 무시합니다.
     - `X8 = 93`은 `exit` 번호를 사용합니다. CPU를 정지시키고 `X0`의 하위 16비트를 정지 코드로 저장합니다.

3. **직접 정수 연산 모드**

   ```bash
   ./arm64_cpu --perf
   ./arm64_cpu --perf program.bin [--system] [--trace] [--max-cycles 1000000]
   ```

   첫 인자에 `--perf`를 주면 레지스터 배열과 C++ 정수 연산을 사용하는 백엔드를 선택합니다. 명령어 인코딩 규칙, RAM, 종료 코드, 시뮬레이션 사이클은 기본 게이트 모드와 공유합니다. 곱셈과 나눗셈은 결과를 먼저 계산하고 해당 명령의 마지막 시뮬레이션 사이클에 기록합니다.

### PL011 UART 송신

Raw 바이너리 실행 모드는 물리 주소 `0x09000000`에 PL011을 연결합니다. `UARTLCR_H`에서 8비트 데이터 형식을 설정하고 `UARTCR`의 `UARTEN`과 `TXE`를 켜면, `UARTDR`에 쓴 바이트가 호스트 표준 출력으로 전달됩니다. FIFO가 찼는지는 `UARTFR`의 `TXFF`로 확인할 수 있습니다. 송신은 활성화된 상태에서 동기식으로 처리됩니다. [Arm PL011 명세](https://documentation-service.arm.com/static/5e8e36c2fd977155116a90b5#page=49)

```asm
movz    x1, #0x900, lsl #16
mov     w0, #0x60
str     w0, [x1, #0x2c]       // UARTLCR_H (8-bit)
mov     w0, #0x301
str     w0, [x1, #0x30]       // UARTCR
1:
ldr     w2, [x1, #0x18]       // UARTFR
tbnz    w2, #5, 1b            // TXFF
mov     w0, #0x41
strb    w0, [x1]              // UARTDR ('A')
mov     w0, #10
strb    w0, [x1]              // UARTDR (newline)
hlt     #0
```

### 베어메탈 C에서 `printf()` 실행

`examples/pl011_printf/`의 `main.c`는 Picolibc의 `stdout`을 PL011에 연결합니다. 빌드에서 Picolibc의 `printf()`와 정수 포매터를 `-mgeneral-regs-only`로 컴파일하고, 주소 `0`에 배치한 ELF를 시뮬레이터용 raw 바이너리로 변환합니다.

Ubuntu 22.04 또는 WSL에서 `make`, `clang-14`, `lld-14`, `llvm-14`, `picolibc-aarch64-linux-gnu` 패키지를 준비합니다. 저장소 루트에서 빌드한 시뮬레이터와 함께 다음 명령을 실행합니다.

```bash
work=$(mktemp -d)
curl -fsSL https://archive.ubuntu.com/ubuntu/pool/universe/p/picolibc/picolibc_1.7.4.orig.tar.gz \
  -o "$work/picolibc.tar.gz"
tar -xf "$work/picolibc.tar.gz" -C "$work"
make -C examples/pl011_printf PICOLIBC_SOURCE="$work/picolibc-1.7.4" BUILD_DIR="$work/guest"
./arm64_cpu "$work/guest/printf.bin"
./arm64_cpu --perf "$work/guest/printf.bin"
```

두 실행 모두 첫 줄에 `value = 42`를 출력하고 `HLT #0`으로 종료합니다.

### EL0에서 `SVC`를 호출하고 PL011로 출력하기

같은 빌드 환경에서 `el0` 타깃을 사용합니다.

```bash
make -C examples/pl011_printf el0 PICOLIBC_SOURCE="$work/picolibc-1.7.4" BUILD_DIR="$work/guest"
./arm64_cpu "$work/guest/printf_el0.bin" --system
./arm64_cpu --perf "$work/guest/printf_el0.bin" --system
```

시작 코드는 `EL1h`에서 벡터와 `SP_EL0`를 설정하고 `ERET`으로 `EL0t`에 진입합니다. C `main()`이 `SVC #1`을 실행하면 EL1 핸들러가 `X0`에 `42`를 넣어 `ERET`합니다. 이어서 EL0의 Picolibc `printf()`가 PL011에 `value = 42`를 출력합니다. 종료 상태의 `EL=0`과 `--trace`로 예외 진입과 복귀를 확인할 수 있습니다.

### EL0 Data Abort에서 복귀하고 PL011로 출력하기

저장소 루트에서 LLVM 도구로 [어셈블리 예제](../examples/el0_abort/start.S)를 빌드합니다.

```bash
work=$(mktemp -d)
llvm-mc-14 -triple=aarch64 -filetype=obj examples/el0_abort/start.S -o "$work/abort.o"
llvm-objcopy-14 -O binary --only-section=.text "$work/abort.o" "$work/abort.bin"
./arm64_cpu "$work/abort.bin" --system
./arm64_cpu --perf "$work/abort.bin" --system
```

EL0의 `LDR`이 기본 RAM 바로 밖인 `0x10000`을 읽으면 EL1 핸들러가 `FAR_EL1`에서 주소를 확인합니다. 핸들러는 `ESR_EL1`과 `ELR_EL1`도 확인한 뒤 `ELR_EL1`을 다음 명령으로 옮겨 `ERET`합니다. EL0으로 돌아오면 PL011에서 `abort handled`를 출력하고, 마지막 상태에 `EL=0`이 표시됩니다.

### MMU를 켜고 가상 주소로 PL011 접근하기

저장소 루트에서 LLVM 도구로 [MMU 어셈블리 예제](../examples/el0_mmu/start.S)를 빌드합니다.

```bash
work=$(mktemp -d)
llvm-mc-14 -triple=aarch64 -filetype=obj examples/el0_mmu/start.S -o "$work/mmu.o"
llvm-objcopy-14 -O binary --only-section=.text "$work/mmu.o" "$work/mmu.bin"
./arm64_cpu "$work/mmu.bin" --system
./arm64_cpu --perf "$work/mmu.bin" --system
```

EL1 시작 코드가 4KiB 페이지 테이블을 만들고, PL011 물리 주소 `0x09000000`을 EL0에서 쓸 수 있는 가상 주소 `0x00400000`에 매핑합니다. EL0이 미매핑 주소 `0x00401000`을 읽으면 EL1 핸들러가 `FAR_EL1 = 0x00401000`과 `ESR_EL1 = 0x92000007`(레벨 3 변환 실패)을 확인합니다. `ERET`으로 돌아온 EL0이 PL011의 가상 주소에 써서 `mmu ok`를 출력합니다.

### MMU를 켠 상태에서 타이머 IRQ 처리하기

저장소 루트에서 LLVM 도구로 [타이머 IRQ 예제](../examples/el0_timer_irq/start.S)를 빌드합니다.

```bash
work=$(mktemp -d)
llvm-mc-14 -triple=aarch64 -filetype=obj examples/el0_timer_irq/start.S -o "$work/irq.o"
llvm-objcopy-14 -O binary --only-section=.text "$work/irq.o" "$work/irq.bin"
./arm64_cpu "$work/irq.bin" --system --trace
./arm64_cpu --perf "$work/irq.bin" --system --trace
```

시작 코드는 PL011과 GICv2를 가상 주소에 매핑하고 가상 타이머를 설정한 뒤 EL0으로 진입합니다. 타이머가 만료되면 GIC가 PPI 27을 전달합니다. EL1에서 `GICC_IAR`을 읽어 인터럽트 번호를 확인하고, 타이머를 끈 뒤 `GICC_EOIR`에 씁니다. `ERET`으로 돌아온 EL0이 PL011에 `timer irq ok`를 출력합니다.

### 실제 ARM64 리눅스 커널 진입

리눅스 실행 모드는 물리 주소 `0x40000000`부터 1GiB RAM을 제공합니다. 압축을 푼 리틀 엔디언 ARM64 `Image`의 헤더에 따라 진입 주소를 정하고, DTB는 RAM 마지막 2MiB 구간인 `0x7fe00000`에 둡니다. CPU는 EL1에서 인터럽트를 마스킹하고 MMU를 끈 상태로 시작합니다. `X0`에는 DTB 물리 주소가 들어가고 `X1`부터 `X3`까지는 0입니다. [Linux ARM64 부팅 규약](https://docs.kernel.org/arch/arm64/booting.html)

저장소 루트에서 Debian ARM64 netboot 커널과 이 프로젝트의 [보드 DTS](../examples/linux_boot/board.dts)를 사용해 재현할 수 있습니다. `dtc`는 Linux 또는 WSL의 `device-tree-compiler` 패키지에 있습니다.

```bash
work=$(mktemp -d)
base=https://deb.debian.org/debian/dists/trixie/main/installer-arm64/current/images
curl -fsSL "$base/netboot/debian-installer/arm64/linux" -o "$work/Image"
curl -fsSL "$base/SHA256SUMS" -o "$work/SHA256SUMS"
awk '$2 == "./netboot/debian-installer/arm64/linux" {print $1 "  Image"}' \
  "$work/SHA256SUMS" > "$work/Image.sha256"
(cd "$work" && sha256sum -c Image.sha256)
dtc -I dts -O dtb -o "$work/board.dtb" examples/linux_boot/board.dts
./arm64_cpu --perf --linux "$work/Image" --dtb "$work/board.dtb" --trace --max-cycles 100000
```

검증에 사용한 Debian `6.12.117+deb13-arm64`의 Image SHA-256은 `0c57da85c644612106cba32d3528151c73b752ad72eb0f20b898f677406e5e65`입니다. `--perf --trace`에서 커널은 `DC CIVAC`, `DC IVAC`, `TLBI VMALLE1`과 `CPACR_EL1` 및 `MDSCR_EL1` 쓰기를 통과합니다. `ID_AA64DFR0_EL1`과 `ID_AA64PFR0_EL1`을 읽고 PMU·AMU 접근 제어 레지스터의 초기화를 건너뜁니다. 31,861사이클을 완료한 시점에 `PC=0x41d24984`(`Image+0x1d24984`)에서 첫 미지원 명령 `MRS X9, MIDR_EL1`(`0xd5380009`)을 만납니다. [Linux CPU 초기화 코드](https://github.com/torvalds/linux/blob/v6.12/arch/arm64/mm/proc.S#L423-L454), [PMU·AMU 초기화 매크로](https://github.com/torvalds/linux/blob/v6.12/arch/arm64/include/asm/assembler.h)

## CLI 회귀 테스트

저장소 루트에서 위의 명령으로 시뮬레이터를 빌드한 뒤, 실행 파일 경로를 테스트 스크립트에 전달합니다. 테스트에는 Python 3 표준 라이브러리만 사용합니다.

Windows

```powershell
py -3 tests/test_cli.py ./arm64_cpu.exe
```

Linux

```bash
python3 tests/test_cli.py ./arm64_cpu
```

테스트는 임시 디렉터리에 AArch64 raw 바이너리를 생성해 두 백엔드에서 일반 모드와 `--trace` 모드로 각각 실행합니다. 종료 코드, 레지스터 상태, 멀티사이클 명령의 진행 상태, 64KiB 적재 경계와 PL011 송신을 검증합니다. 예외 테스트는 `SVC` 벡터 선택, Instruction/Data Abort의 상태 레지스터와 `ERET` 복귀를 확인합니다. MMU 검증에는 가상 PL011 접근, 변환·권한 예외, 페이지 경계 접근, 상위 주소 영역의 명령 인출과 가상 타이머 IRQ가 포함됩니다. 타이머 마스크와 CPU IRQ 마스크도 각각 검증합니다.

리눅스 로더 테스트는 작은 `Image`와 DTB를 생성해 진입 주소, EL1 상태, DTB 포인터와 잘못된 헤더의 거부를 검증합니다.

[GitHub Actions 워크플로](../.github/workflows/cli-tests.yml)는 `main` 브랜치에 푸시하거나 `main`을 대상으로 하는 PR을 열고 갱신할 때 Windows/MSVC와 Linux/GCC에서 같은 테스트를 실행합니다. GitHub의 Actions 탭에서 수동 실행도 할 수 있습니다.
