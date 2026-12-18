# ARMv8-A (AArch64) 명령어 지원 현황

현재 시뮬레이터(`CU/arm_64_cu.h`)의 ARM64 명령어 지원 범위, 별칭, 사이클 수 및 미지원 영역 정리입니다.

---

## 1. 지원 명령어 표

### 1.1 Data Processing — Immediate (`bits[28:26] == 100`)

| 서브그룹 | 지원 명령어 | 주요 어셈블리 별칭 | 사이클 | 비고 |
|---|---|---|---|---|
| PC-rel addressing | `ADR`, `ADRP` | — | 1 | 21비트 부호 확장 오프셋 |
| Add/Sub (imm) | `ADD`, `ADDS`, `SUB`, `SUBS` | `CMP`, `CMN`, `MOV (SP)` | 1 | `sh` 12비트 좌시프트, `Rn=31→SP`, `S=0`일 때 `Rd=31→SP` |
| Logical (imm) | `AND`, `ORR`, `EOR`, `ANDS` | `TST`, `MOV (bitmask imm)` | 1 | `DecodeBitMasks` 전수 16,384 조합 검증 완료 |
| Move wide (imm) | `MOVN`, `MOVZ`, `MOVK` | `MOV (wide imm)` | 1 | 32/64비트, `hw` 16비트 레인 선택 |
| Bitfield | `SBFM`, `BFM`, `UBFM` | `LSL`/`LSR`/`ASR #imm`, `SXTB/H/W`, `UXTB/H`, `BFI`, `BFXIL`, `SBFX`, `UBFX` | 1 | `opc=11`, `N!=sf`, 32비트 `imm>=32` 거부 |
| Extract | `EXTR` | `ROR #imm` | 1 | 32/64비트, `o0!=0`, `N!=sf` 거부 |

### 1.2 Data Processing — Register (`bits[27:25] == 101`)

| 서브그룹 | 지원 명령어 | 주요 어셈블리 별칭 | 사이클 | 비고 |
|---|---|---|---|---|
| Logical (shifted reg) | `AND`, `BIC`, `ORR`, `ORN`, `EOR`, `EON`, `ANDS`, `BICS` | `MOV`, `MVN`, `TST` | 1 | `LSL`/`LSR`/`ASR`/`ROR`, 32비트 `imm6[5]=1` 거부 |
| Add/Sub (shifted reg) | `ADD`, `ADDS`, `SUB`, `SUBS` | `CMP`, `CMN`, `NEG`, `NEGS` | 1 | `shift=11`(ROR) 및 32비트 `imm6[5]=1` 거부 |
| Add/Sub (extended reg) | `ADD`, `ADDS`, `SUB`, `SUBS` | `CMP`, `CMN` | 1 | `Rm` 확장 옵션은 `UXTB`/`UXTH`/`UXTW`/`UXTX`, `SXTB`/`SXTH`/`SXTW`/`SXTX`. `imm3 > 4` 거부, `Rn=31→SP` |
| Add/Sub (with carry) | `ADC`, `ADCS`, `SBC`, `SBCS` | `NGC`, `NGCS` | 1 | `nzcv_reg_`의 `C` 비트 반영 |
| Variable Shifts (2-src) | `LSLV`, `LSRV`, `ASRV`, `RORV` | `LSL`, `LSR`, `ASR`, `ROR` (reg) | 1 | 32비트 mod 32, 64비트 mod 64 |
| Conditional Select | `CSEL`, `CSINC`, `CSINV`, `CSNEG` | `CSET`, `CSETM`, `CINC`, `CINV`, `CNEG` | 1 | 16개 조건 코드 전체 지원 |
| Conditional Compare | `CCMP`, `CCMN` (reg & imm5) | — | 1 | 거짓 분기 시 즉시값 `nzcv[3:0]` 16종 직접 기록 |
| Divide (2-src) | `UDIV`, `SDIV` | — | 129~260 | 멀티사이클 마이크로옵; `/0 → 0`, `INT_MIN/-1 → INT_MIN` |
| Multiply (3-src) | `MADD`, `MSUB`, `SMADDL`, `SMSUBL`, `UMADDL`, `UMSUBL`, `SMULH`, `UMULH` | `MUL`, `MNEG`, `SMULL`, `SMNEGL`, `UMULL`, `UMNEGL` | 97~195 | 멀티사이클 마이크로옵 (128비트 상위 곱 포함) |
| Data-processing (1-src) | `RBIT`, `REV16`, `REV32`, `REV`, `CLZ`, `CLS` | — | 1 | ALU `BitManip`(`op[4:3]=11`) 유닛 연결; 32비트 `opcode=011` 거부 |

### 1.3 Branches, Exception Generating & System (`bits[28:26] == 101`)

| 서브그룹 | 지원 명령어 | 사이클 | 비고 |
|---|---|---|---|
| Unconditional Branch (imm) | `B`, `BL` | 1 | 26비트 부호 확장 오프셋 × 4, `BL`은 `X30 = PC+4` |
| Conditional Branch | `B.cond` (`EQ`..`NV` 16종) | 1 | 16×16 `NZCV` 전수 256 조합 검증 완료 |
| Compare / Test & Branch | `CBZ`, `CBNZ`, `TBZ`, `TBNZ` | 1 | `TBZ`/`TBNZ`는 `mux64`로 0..63비트 검사 |
| Branch (register) | `BR`, `BLR`, `RET` | 1 | `BLR`은 `X30 = PC+4` 기록 |
| Exception Generation | `HLT #imm16`, `BRK #imm16`, `SVC #imm16` | 1 | `HLT`/`BRK`는 시뮬레이터 정지, `SVC`는 EL1 벡터 진입 또는 등록된 호스트 콜백 실행 |
| Exception Return | `ERET` | 1 | EL1에서 `ELR_EL1`과 `SPSR_EL1`로 복귀. AArch64 `EL0t`, `EL1t`, `EL1h` 지원 |
| Hints & Barriers | `NOP`, `YIELD`, `WFE`, `WFI`, `SEV`, `SEVL`, `DSB`, `DMB`, `ISB`, `CLREX` | 1 | `CLREX`는 Exclusive 모니터 해제, 나머지는 단일 코어 NOP |
| System Registers | `MRS`, `MSR` (`NZCV`, `TPIDR_EL0`, `CNTVCT_EL0`, `VBAR_EL1`, `ELR_EL1`, `SPSR_EL1`, `ESR_EL1`, `FAR_EL1`, `SP_EL0`, `CurrentEL`, `SPSel`, `DAIF`) | 1 | `CurrentEL`과 `CNTVCT_EL0`는 읽기 전용. `MSR`은 레지스터 형식을 지원 |
| Architectural Feature Access | `MRS`, `MSR` (`CPACR_EL1`) | 1 | EL1에서 `FPEN[21:20]`을 읽고 씀. 초깃값과 나머지 필드의 읽기값은 0. EL0에서는 미정의 명령 예외 발생 |
| Debug Control | `MRS`, `MSR` (`MDSCR_EL1`) | 1 | EL1에서 `MDE`, `KDE`, `TDCC`, `SS`를 읽고 씀. EL0에서는 미정의 명령 예외 발생 |
| Debug Feature ID | `MRS Xt, ID_AA64DFR0_EL1` | 1 | EL1 읽기는 부팅 검증용 임시 값 0을 반환. EL0 읽기는 미정의 명령 예외 발생 |
| Processor Feature ID | `MRS Xt, ID_AA64PFR0_EL1` | 1 | EL1에서 `0x0000000000ff0011`을 읽음. AArch64 EL0·EL1을 보고하며 FP·AdvSIMD는 미구현. EL0 읽기는 미정의 명령 예외 발생 |
| Cache Type | `MRS Xt, CTR_EL0` | 1 | 명령·데이터 캐시 라인을 각각 64바이트로 보고. EL0 읽기는 `SCTLR_EL1.UCT`로 제어 |
| Cache Maintenance | `DC CIVAC, Xt`, `DC IVAC, Xt` | 1 | `DC CIVAC`은 `SCTLR_EL1.UCI`에 따라 EL0에서 실행 가능. `DC IVAC`은 EL1 전용이며 MMU 쓰기 권한을 검사. 주소 변환이나 권한 검사 실패는 캐시 유지 Data Abort로 전달 |
| TLB Maintenance | `TLBI VMALLE1` | 1 | EL1에서 실행하며 EL0에서는 미정의 명령 예외 발생. 현재 MMU는 주소 변환마다 페이지 테이블을 읽음 |
| Interrupt Masks | `MSR DAIFSet, #imm`, `MSR DAIFClr, #imm` | 1 | 지정한 `PSTATE.DAIF` 비트를 설정하거나 해제 |
| Generic Timer Registers | `MRS`, `MSR` (`CNTFRQ_EL0`, `CNTKCTL_EL1`, `CNTV_TVAL_EL0`, `CNTV_CTL_EL0`, `CNTV_CVAL_EL0`) | 1 | 가상 타이머와 EL0 카운터·타이머 접근 제어 |
| MMU Registers | `MRS`, `MSR` (`SCTLR_EL1`, `TCR_EL1`, `TTBR0_EL1`, `TTBR1_EL1`, `MAIR_EL1`) | 1 | EL0·EL1의 4KiB 1단계 주소 변환 |

### 1.4 Loads & Stores (`bits[27] == 1, bits[25] == 0`)

| 서브그룹 | 지원 명령어 | 사이클 | 비고 |
|---|---|---|---|
| Unsigned Immediate | `LDRB`/`STRB`/`LDRSB`, `LDRH`/`STRH`/`LDRSH`, `LDR`/`STR`/`LDRSW`, `PRFM` | 1 | 크기별 스케일 오프셋, `Rn=31→SP` |
| Unscaled / Pre / Post | `LDUR`/`STUR` (+ `B/H/SB/SH/SW`), `[Xn, #simm9]!`, `[Xn], #simm9` | 1 | 9비트 부호 확장 바이트 오프셋, `Rn` writeback |
| Register Offset | `[Xn, Xm/Wm, UXTW/LSL/SXTW/SXTX {#shift}]` | 1 | `option[1]=0` 미정의 인코딩 거부 |
| Load Literal (PC-rel) | `LDR Wt/Xt`, `LDRSW Xt`, `PRFM` | 1 | `PC + SignExtend(imm19 << 2)` |
| Register Pair | `LDP`, `STP`, `LDPSW`, `LDNP`, `STNP` | 1 | signed offset / pre-index / post-index (`LDNPSW` 거부) |
| Ordered (Acquire/Release) | `LDAR`, `LDARB`, `LDARH`, `STLR`, `STLRB`, `STLRH` | 1 | 자연 정렬 검사 적용 |
| Exclusive (LL/SC) | `LDXR`/`STXR` (+ `B/H`), `LDAXR`/`STLXR` (+ `B/H`), `LDXP`/`STXP`, `LDAXP`/`STLXP` | 1 | 로컬 Exclusive 모니터 + 자연 정렬 검사 |
| ARMv8.1 LSE CAS | `CAS`, `CASB`, `CASH`, `CASA`, `CASL`, `CASAL` | 1 | 자연 정렬 검사, 기존 값을 `Rs`에 반환 |

---

## 2. 공통 오류 및 미지원 처리 규칙

아래 경우 `execute()`는 `false`를 반환하고, `step()`은 `options[15]` (`unsupported`)를 `1`로 설정하며 레지스터·메모리·`PC`를 변경하지 않습니다.
- 미지원·미정의 명령어 인코딩
- 멀티사이클(`MUL`/`DIV`) 진행 중(`is_busy() == true`) 새 명령 발행 시도
- `halted_ == true` 상태에서 실행 시도
- 기본 실행의 메모리 인출·접근 실패와 `PC` 또는 자연 정렬 요구 명령의 비정렬 주소

`--system`은 실행 중 발생한 메모리 접근 실패와 정렬 오류를 EL1 동기 예외로 전달합니다. `try_fetch()`는 인출 가능 여부만 확인합니다.

---

## 3. 현재 미지원 영역

- **LSE Atomic 나머지**: `SWP`, `LDADD`, `LDCLR`, `LDEOR`, `LDSET`, `CASP`
- **FP & SIMD (`bits[27:25] == 111`, Load/Store `bit 26 == 1`)**: `V0..V31`, 부동소수점·NEON 벡터 연산
- **SVE / MTE / PAC**: 확장 명령어 영역
- **특권 시스템**: EL2/EL3, 2단계 주소 변환, TLB 및 `TLBI`, 캐시 유지(`DC ZVA`), 물리 타이머, 저전력 대기 및 멀티코어 GIC 동작
