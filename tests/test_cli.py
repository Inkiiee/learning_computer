import argparse
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest


RAM_SIZE = 64 * 1024
HLT_0 = 0xD4400000
HLT_42 = 0xD4400540
ERET = 0xD69F03E0
TLBI_VMALLE1 = 0xD508871F
MOV_X1_1 = 0xD2800021
MOV_X1_RAM_END = 0xD2A00021  # MOVZ X1, #1, LSL #16
BR_X1 = 0xD61F0020


def instructions(*words):
    return struct.pack(f"<{len(words)}I", *words)


EL1_BOOT = instructions(
    0xD2810000,  # MOV X0, #0x800
    0xD518C000,  # MSR VBAR_EL1, X0
)
EL0_BOOT = EL1_BOOT + instructions(
    0xD2800300,  # MOV X0, #0x18
    0xD5184020,  # MSR ELR_EL1, X0
    0xD518401F,  # MSR SPSR_EL1, XZR (EL0t)
    ERET,
)
READ_ABORT_REGISTERS = instructions(
    0xD5386002,  # MRS X2, FAR_EL1
    0xD5385203,  # MRS X3, ESR_EL1
    0xD5384024,  # MRS X4, ELR_EL1
)
SKIP_FAULTING_INSTRUCTION = instructions(
    0x91001085,  # ADD X5, X4, #4
    0xD5184025,  # MSR ELR_EL1, X5
    ERET,
)
MMU_SETUP = instructions(
    0xD2880000,  # MOV X0, #0x4000
    0xD5182000,  # MSR TTBR0_EL1, X0
    0xD2800200,  # MOV X0, #16 (48-bit VAs, 4 KiB TTBR0 granule)
    0xD5182040,  # MSR TCR_EL1, X0
    0xD2801FE0,  # MOV X0, #0xff (MAIR attr0 Normal, attr1 Device)
    0xD518A200,  # MSR MAIR_EL1, X0
    0xD2800020,  # MOV X0, #1
    0xD5181000,  # MSR SCTLR_EL1, X0
)
MMU_EL0_BOOT = EL1_BOOT + MMU_SETUP + instructions(
    0x10000080,  # ADR X0, user entry (0x38)
    0xD5184020,  # MSR ELR_EL1, X0
    0xD518401F,  # MSR SPSR_EL1, XZR
    ERET,
)
MMU_ARGS = ("--system", "--max-cycles", "256")
ENABLE_GIC_TIMER_PPI = instructions(
    0x52800020,  # MOV W0, #1
    0xB9000160,  # STR W0, [X11] (GICD_CTLR)
    0xB9000180,  # STR W0, [X12] (GICC_CTLR)
    0x52A10000,  # MOVZ W0, #0x800, LSL #16 (PPI 27)
    0xB9010160,  # STR W0, [X11, #0x100] (GICD_ISENABLER0)
    0x52801FE0,  # MOV W0, #0xff
    0xB9000580,  # STR W0, [X12, #4] (GICC_PMR)
)


def with_page_tables(program, entries):
    image = bytearray(program.ljust(0x9000, b"\0"))
    tables = {0x4000: 0x5003, 0x5000: 0x6003, 0x6000: 0x7003, 0x7000: 0x4C3}
    tables.update(entries)
    for address, descriptor in tables.items():
        struct.pack_into("<Q", image, address, descriptor)
    return image


def linux_image(*words, text_offset=0x200000, image_size=0x2000, flags=2, magic=0x644D5241):
    header = struct.pack(
        "<II6QII", 0x14000010, 0xD503201F, text_offset, image_size, flags, 0, 0, 0, magic, 0,
    )  # B Image+0x40; NOP; ARM64 Image metadata
    return header + instructions(*words)


def minimal_dtb():
    reserve_map = bytes(16)
    tree = struct.pack(">4I", 1, 0, 2, 9)  # BEGIN_NODE, empty root name, END_NODE, END
    header = struct.pack(">10I", 0xD00DFEED, 72, 56, 72, 40, 17, 16, 0, 0, len(tree))
    return header + reserve_map + tree


class CliTests(unittest.TestCase):
    executable = Path("arm64_cpu.exe" if os.name == "nt" else "arm64_cpu").resolve()

    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="arm64-cli-")
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)

    def run_cli(self, *args):
        return subprocess.run(
            [str(self.executable), *args], capture_output=True, text=True, errors="replace", timeout=10
        )

    def check_binary(
        self, name, program, *, prefix=(), args=(), exit_code=0, stdout="", stderr="", trace_text=""
    ):
        binary = self.directory / f"{name}.bin"
        if program is not None:
            binary.write_bytes(program)

        for trace in (False, True):
            cli_args = [*prefix, str(binary), *args]
            if trace:
                cli_args.append("--trace")
            gate = self.run_cli(*cli_args)
            with self.subTest(binary=name, trace=trace, backend="gate"):
                self.assertEqual(gate.returncode, exit_code, gate)
                if stdout:
                    fragments = (stdout,) if isinstance(stdout, str) else stdout
                    for fragment in fragments:
                        self.assertIn(fragment, gate.stdout)
                else:
                    self.assertEqual(gate.stdout, "")
                if stderr:
                    self.assertIn(stderr, gate.stderr)
                else:
                    self.assertEqual(gate.stderr, "")
                if trace and trace_text:
                    fragments = (trace_text,) if isinstance(trace_text, str) else trace_text
                    for fragment in fragments:
                        self.assertIn(fragment, gate.stdout)
                if not trace:
                    self.assertNotIn(" | INSN=", gate.stdout)
            with self.subTest(binary=name, trace=trace, backend="perf"):
                direct = self.run_cli("--perf", *cli_args)
                self.assertEqual(direct.returncode, gate.returncode, direct)
                self.assertEqual(direct.stderr, gate.stderr)
                self.assertEqual(direct.stdout, gate.stdout)

    def test_builtin_self_tests_and_demos(self):
        gate = self.run_cli()
        direct = self.run_cli("--perf")
        self.assertEqual(gate.returncode, 0, gate)
        self.assertEqual(direct.returncode, 0, direct)
        self.assertIn("[PASS] Built-in ARM64 ISA self-tests passed.", gate.stdout)
        self.assertEqual(direct.stdout, gate.stdout)
        self.assertEqual(direct.stderr, gate.stderr)

    def test_guest_stop(self):
        self.check_binary(
            "hlt_at_limit", instructions(HLT_42), args=("--max-cycles", "1"),
            stdout="Cycles=1 | Halted=yes (code=42",
        )
        self.check_binary(
            "brk", instructions(0xD42000E0),  # BRK #7
            stdout="Halted=yes (code=7, BRK)",
        )
        self.check_binary(
            "svc_exit", instructions(0xD2800BA8, 0xD28006E0, 0xD4000001),  # exit(55)
            stdout="Halted=yes (code=55",
        )

    def test_unsupported_instruction(self):
        self.check_binary(
            "unsupported", instructions(0), exit_code=1,
            stdout="Cycles=0 | Halted=no", stderr="PC=0x0: unsupported instruction 0x0",
        )

    def test_fetch_errors(self):
        self.check_binary(
            "unaligned_pc", instructions(MOV_X1_1, BR_X1), exit_code=1,
            stdout="Cycles=2 | Halted=no",
            stderr="PC=0x1: instruction address is not 4-byte aligned",
        )
        self.check_binary(
            "fetch_outside_ram", instructions(MOV_X1_RAM_END, BR_X1), exit_code=1,
            stdout="Cycles=2 | Halted=no", stderr="PC=0x10000: instruction fetch is outside RAM",
        )

    def test_data_access_errors(self):
        self.check_binary(
            "ldr_outside_ram", instructions(MOV_X1_RAM_END, 0xF9400020),  # LDR X0, [X1]
            exit_code=1, stdout="Cycles=1 | Halted=no",
            stderr="PC=0x4: data access is outside RAM",
        )
        self.check_binary(
            "unaligned_ldaxr", instructions(MOV_X1_1, 0xC85FFC22),  # LDAXR X2, [X1]
            exit_code=1, stdout="Cycles=1 | Halted=no",
            stderr="PC=0x4: data address does not meet the instruction's alignment requirement",
        )

    def test_el0_data_abort_return_and_pl011_output(self):
        program = EL0_BOOT + instructions(
            0xD2800540,  # MOV X0, #42 (the load must leave this value untouched)
            MOV_X1_RAM_END,
            0xF8408420,  # LDR X0, [X1], #8
            0xD2A12006,  # MOVZ X6, #0x900, LSL #16
            0x52800E07,  # MOV W7, #0x70 (8-bit words, FIFO enabled)
            0xB9002CC7,  # STR W7, [X6, #0x2c]
            0x10000107,  # ADR X7, message (0x50)
            0x384014E8,  # LDRB W8, [X7], #1
            0x34000068,  # CBZ W8, 0x44
            0xB90000C8,  # STR W8, [X6]
            0x17FFFFFD,  # B 0x34
            0x52806027,  # MOV W7, #0x301 (UARTEN and TXE)
            0xB90030C7,  # STR W7, [X6, #0x30] (drain TX FIFO)
            HLT_0,
        ) + b"abort handled\n\0"
        program = program.ljust(0xC00, b"\0") + READ_ABORT_REGISTERS + SKIP_FAULTING_INSTRUCTION
        self.check_binary(
            "el0_data_abort_pl011", program, args=("--system",),
            stdout=(
                "abort handled\n",
                "X00 = 0x000000000000002a",  # no load result committed
                "X01 = 0x0000000000010000",  # no post-index writeback
                "X02 = 0x0000000000010000",  # FAR_EL1
                "X03 = 0x0000000092000010",  # EL0 synchronous external Data Abort on a read
                "X04 = 0x0000000000000020",  # ELR_EL1 points at the faulting load
                "Halted=yes (code=0, HLT/SVC) | EL=0",
            ),
            trace_text=(
                "PC=0x0020 | INSN=0xf8408420 | +1 cyc | EL=0 -> 1",
                "PC=0x0c14 | INSN=0xd69f03e0 | +1 cyc | EL=1 -> 0",
                "PC=0x0048 | INSN=0xb90030c7 | +1 cyc | EL=0",
            ),
        )

    def test_guest_instruction_fetch_faults(self):
        cases = (
            ("el0_instruction_abort", 0, 0xD2C00021, 0x100000000, 0x82000010),
            ("el1_instruction_abort", 1, MOV_X1_RAM_END, RAM_SIZE, 0x86000010),
            ("el0_pc_alignment", 0, MOV_X1_1, 1, 0x8A000000),
        )
        for name, el, mov_address, address, syndrome in cases:
            boot, vector = (EL0_BOOT, 0xC00) if el == 0 else (EL1_BOOT, 0xA00)
            program = boot + instructions(mov_address, 0xD63F0020, HLT_0)  # BLR X1
            program = program.ljust(vector, b"\0") + READ_ABORT_REGISTERS + instructions(
                0xD518403E,  # MSR ELR_EL1, X30 (resume after BLR)
                ERET,
            )
            transition = " -> 1" if el == 0 else ""
            self.check_binary(
                name, program, args=("--system",),
                stdout=(
                    f"X02 = 0x{address:016x}",
                    f"X03 = 0x{syndrome:016x}",
                    f"X04 = 0x{address:016x}",
                    f"Halted=yes (code=0, HLT/SVC) | EL={el}",
                ),
                trace_text=(
                    f"PC=0x{address:04x} | FETCH FAULT | +1 cyc | EL={el}{transition}",
                    f"PC=0x{vector:04x} | INSN=0xd5386002",
                ),
            )

    def test_el1_data_abort_syndromes(self):
        handler = READ_ABORT_REGISTERS + SKIP_FAULTING_INSTRUCTION
        pair_store = EL1_BOOT + instructions(
            0xD29FFF01,  # MOV X1, #0xfff8 (last valid 8 bytes of RAM)
            0xD2800540,  # MOV X0, #42
            0xA9000020,  # STP X0, X0, [X1] (second element is outside RAM)
            0xF9400026,  # LDR X6, [X1] (first element was not stored)
            HLT_0,
        )
        self.check_binary(
            "el1_pair_store_abort", pair_store.ljust(0xA00, b"\0") + handler, args=("--system",),
            stdout=("X02 = 0x0000000000010000", "X03 = 0x0000000096000050",  # WnR set
                    "X04 = 0x0000000000000010", "X06 = 0x0000000000000000",
                    "Halted=yes (code=0, HLT/SVC) | EL=1"),
        )
        unaligned_load = EL1_BOOT + instructions(MOV_X1_1, 0xC85FFC22, HLT_0)  # LDAXR X2, [X1]
        self.check_binary(
            "el1_alignment_abort", unaligned_load.ljust(0xA00, b"\0") + handler, args=("--system",),
            stdout=("X02 = 0x0000000000000001", "X03 = 0x0000000096000021",
                    "X04 = 0x000000000000000c", "Halted=yes (code=0, HLT/SVC) | EL=1"),
        )

    def test_mmu_virtual_pl011_and_translation_fault(self):
        program = MMU_EL0_BOOT + instructions(
            0xD2A00806,  # MOVZ X6, #0x40, LSL #16 (UART virtual base)
            0x914004C1,  # ADD X1, X6, #1, LSL #12 (unmapped VA)
            0xF9400020,  # LDR X0, [X1]
            0x52800E07,  # MOV W7, #0x70 (8-bit words, FIFO enabled)
            0xB9002CC7,  # STR W7, [X6, #0x2c]
            0x10000107,  # ADR X7, message (0x6c)
            0x384014E8,  # LDRB W8, [X7], #1
            0x34000068,  # CBZ W8, 0x60
            0xB90000C8,  # STR W8, [X6]
            0x17FFFFFD,  # B 0x50
            0x52806027,  # MOV W7, #0x301 (UARTEN and TXE)
            0xB90030C7,  # STR W7, [X6, #0x30]
            HLT_0,
        ) + b"mmu ok\n\0"
        program = program.ljust(0xC00, b"\0") + READ_ABORT_REGISTERS + SKIP_FAULTING_INSTRUCTION
        program = with_page_tables(program, {
            0x6010: 0x8003,               # L2 entry for VA 0x00400000
            0x8000: 0x0060000009000447,   # EL0/EL1 RW Device page at PA 0x09000000
        })
        self.check_binary(
            "mmu_pl011", program, args=MMU_ARGS,
            stdout=("mmu ok\n", "X02 = 0x0000000000401000", "X03 = 0x0000000092000007",
                    "X04 = 0x0000000000000040", "Halted=yes (code=0, HLT/SVC) | EL=0"),
            trace_text=("PC=0x0040 | INSN=0xf9400020 | +1 cyc | EL=0 -> 1",
                        "PC=0x0c14 | INSN=0xd69f03e0 | +1 cyc | EL=1 -> 0",
                        "PC=0x0064 | INSN=0xb90030c7 | +1 cyc | EL=0"),
        )

    def test_tlbi_vmalle1_without_mmu(self):
        for name, word in (("xzr", TLBI_VMALLE1), ("x1", (TLBI_VMALLE1 & ~31) | 1)):
            self.check_binary(
                f"tlbi_vmalle1_{name}", instructions(MOV_X1_1, word, HLT_0),
                stdout=("X01 = 0x0000000000000001", "Cycles=3 | Halted=yes (code=0, HLT/SVC) | EL=1"),
                trace_text=f"PC=0x0004 | INSN=0x{word:08x} | +1 cyc | EL=1",
            )

    def test_tlbi_vmalle1_after_remapping(self):
        program = EL1_BOOT + MMU_SETUP + instructions(
            0xD2820001,  # MOV X1, #0x1000 (virtual page to remap)
            0xB9400022,  # LDR W2, [X1] (from physical page 0x9000)
            0xD28E0103,  # MOV X3, #0x7008 (address of the leaf descriptor)
            0xF900007F,  # STR XZR, [X3] (invalidate the old descriptor)
            0xD5033A9F,  # DSB ISHST
            TLBI_VMALLE1,
            0xD5033B9F,  # DSB ISH
            0xD2948064,  # MOV X4, #0xa403 (new physical page with AF set)
            0xF9000064,  # STR X4, [X3]
            0xD5033A9F,  # DSB ISHST
            0xD5033FDF,  # ISB
            0xB9400025,  # LDR W5, [X1] (from physical page 0xa000)
            HLT_0,
        )
        image = with_page_tables(program, {0x7008: 0x9403, 0x7038: 0x7403})
        image.extend(instructions(17).ljust(0x1000, b"\0") + instructions(42))
        self.check_binary(
            "tlbi_vmalle1_remap", image, args=MMU_ARGS,
            stdout=("X02 = 0x0000000000000011", "X05 = 0x000000000000002a", "Halted=yes (code=0, HLT/SVC) | EL=1"),
            trace_text="PC=0x003c | INSN=0xd508871f | +1 cyc | EL=1",
        )

    def test_mmu_data_fault_codes(self):
        cases = (
            ("read_only", 0xF900003F, 0x94C3, 0x9200004F),  # STR XZR, [X1]
            ("access_flag_clear", 0xF9400020, 0x9043, 0x9200000B),
            ("privileged_only", 0xF9400020, 0x9403, 0x9200000F),
            ("unmapped_physical", 0xF9400020, 0x22000443, 0x92000010),
        )
        for name, word, descriptor, syndrome in cases:
            program = MMU_EL0_BOOT + instructions(0xD2820001, word, HLT_0)  # MOV X1, #0x1000
            program = program.ljust(0xC00, b"\0") + READ_ABORT_REGISTERS + SKIP_FAULTING_INSTRUCTION
            self.check_binary(
                f"mmu_{name}", with_page_tables(program, {0x7008: descriptor}), args=MMU_ARGS,
                stdout=("X02 = 0x0000000000001000", f"X03 = 0x{syndrome:016x}",
                        "X04 = 0x000000000000003c", "Halted=yes (code=0, HLT/SVC) | EL=0"),
            )

    def test_mmu_cross_page_data_access(self):
        boot = EL1_BOOT + MMU_SETUP + instructions(
            0xD283FF81,  # MOV X1, #0x1ffc
            0xD2E24682,  # MOVZ X2, #0x1234, LSL #48
            0xF28ACF02,  # MOVK X2, #0x5678
            0xF9000022,  # STR X2, [X1] (crosses from page 1 into page 2)
        )
        self.check_binary(
            "mmu_split_access", with_page_tables(boot + instructions(
                0xF9400027,  # LDR X7, [X1] (reload the complete value)
                0x91001026,  # ADD X6, X1, #4
                0xB94000C8,  # LDR W8, [X6] (reload separately from page 2)
                HLT_0,
            ), {0x7008: 0x9443, 0x7010: 0xB443}), args=MMU_ARGS,
            stdout=("X07 = 0x1234000000005678", "X08 = 0x0000000012340000",
                    "Halted=yes (code=0, HLT/SVC) | EL=1"),
        )
        partial = boot + instructions(0xB9400027, HLT_0)  # LDR W7, [X1] (first page)
        partial = partial.ljust(0xA00, b"\0") + READ_ABORT_REGISTERS + SKIP_FAULTING_INSTRUCTION
        self.check_binary(
            "mmu_split_store_fault", with_page_tables(partial, {0x7008: 0x9443}), args=MMU_ARGS,
            stdout=("X02 = 0x0000000000002000", "X03 = 0x0000000096000047",
                    "X07 = 0x0000000000000000", "Halted=yes (code=0, HLT/SVC) | EL=1"),
        )

    def test_mmu_ttbr1_instruction_fetch(self):
        program = EL1_BOOT + MMU_SETUP + instructions(
            0xD2860000,  # MOV X0, #0x3000
            0xD5182020,  # MSR TTBR1_EL1, X0
            0xD2800200,  # MOV X0, #16
            0xF2B00200,  # MOVK X0, #0x8010, LSL #16 (4 KiB TTBR1 granule, T1SZ=16)
            0xD5182040,  # MSR TCR_EL1, X0
            0xD2FFFFE1,  # MOVZ X1, #0xffff, LSL #48
            0x91400821,  # ADD X1, X1, #2, LSL #12
            BR_X1,
        )
        code = instructions(0xD2800540, HLT_0)  # MOV X0, #42
        program = program.ljust(0x2000, b"\0") + code
        for name, entries in (
            ("page", {0x3000: 0x5003, 0x7010: 0x24C3}),
            ("block", {0x3000: 0x1003, 0x1000: 0x481}),  # 1 GiB block rooted at PA 0
        ):
            self.check_binary(
                f"mmu_ttbr1_{name}", with_page_tables(program, entries), args=MMU_ARGS,
                stdout=("X00 = 0x000000000000002a", "PC  = 0xffff000000002004",
                        "Halted=yes (code=0, HLT/SVC) | EL=1"),
                trace_text="PC=0xffff000000002000 | INSN=0xd2800540",
            )

    def test_mmu_el0_instruction_permissions(self):
        program = MMU_EL0_BOOT + instructions(0xD2820001, 0xD63F0020, HLT_0)  # MOV X1, #0x1000; BLR X1
        handler = READ_ABORT_REGISTERS + instructions(0xD518403E, ERET)  # MSR ELR_EL1, X30; ERET
        program = (program.ljust(0xC00, b"\0") + handler).ljust(0x2000, b"\0") + instructions(
            0xD2800540,  # MOV X0, #42
            0xD65F03C0,  # RET
        )
        self.check_binary(
            "mmu_el0_execute_only", with_page_tables(program, {0x7008: 0x2483}), args=MMU_ARGS,
            stdout=("X00 = 0x000000000000002a", "Halted=yes (code=0, HLT/SVC) | EL=0"),
            trace_text="PC=0x1000 | INSN=0xd2800540 | +1 cyc | EL=0",
        )
        self.check_binary(
            "mmu_uxn_fault", with_page_tables(program, {0x7008: (1 << 54) | 0x2483}), args=MMU_ARGS,
            stdout=("X02 = 0x0000000000001000", "X03 = 0x000000008200000f", "X04 = 0x0000000000001000",
                    "Halted=yes (code=0, HLT/SVC) | EL=0"),
            trace_text="PC=0x1000 | FETCH FAULT | +1 cyc | EL=0 -> 1",
        )

    def test_mmu_virtual_timer_irq_return_and_pl011_output(self):
        boot = EL1_BOOT + MMU_SETUP + instructions(
            0xD2A0080A,  # MOVZ X10, #0x40, LSL #16 (PL011 VA)
            0x9140054B,  # ADD X11, X10, #1, LSL #12 (GICD VA)
            0x9140094C,  # ADD X12, X10, #2, LSL #12 (GICC VA)
        ) + ENABLE_GIC_TIMER_PPI
        program = boot + instructions(
            0xD2800180,  # MOV X0, #12
            0xD51BE300,  # MSR CNTV_TVAL_EL0, X0
            0xD2800020,  # MOV X0, #1
            0xD51BE320,  # MSR CNTV_CTL_EL0, X0
            0x10000080,  # ADR X0, user entry (0x70)
            0xD5184020,  # MSR ELR_EL1, X0
            0xD518401F,  # MSR SPSR_EL1, XZR (EL0, IRQ unmasked)
            ERET,
            0x34000005,  # CBZ W5, . (wait for the interrupt)
            0x52800E07,  # MOV W7, #0x70
            0xB9002D47,  # STR W7, [X10, #0x2c]
            0x10000107,  # ADR X7, message (0x9c)
            0x384014E8,  # LDRB W8, [X7], #1
            0x34000068,  # CBZ W8, 0x90
            0xB9000148,  # STR W8, [X10]
            0x17FFFFFD,  # B 0x80
            0x52806027,  # MOV W7, #0x301
            0xB9003147,  # STR W7, [X10, #0x30] (drain UART FIFO)
            HLT_0,
        ) + b"timer irq ok\n\0"
        program = program.ljust(0xC80, b"\0") + instructions(
            0xD5384243,  # MRS X3, CurrentEL
            0xB9400D82,  # LDR W2, [X12, #0xc] (GICC_IAR)
            0xD53BE324,  # MRS X4, CNTV_CTL_EL0
            0xD5384026,  # MRS X6, ELR_EL1
            0xD51BE33F,  # MSR CNTV_CTL_EL0, XZR
            0xB9001182,  # STR W2, [X12, #0x10] (GICC_EOIR)
            0x110004A5,  # ADD W5, W5, #1
            ERET,
        )
        program = with_page_tables(program, {
            0x6010: 0x8003,
            0x8000: 0x0060000009000447,
            0x8008: 0x0060000008000407,
            0x8010: 0x0060000008010407,
        })
        self.check_binary(
            "mmu_timer_irq", program, args=MMU_ARGS,
            stdout=("timer irq ok\n", "X02 = 0x000000000000001b", "X03 = 0x0000000000000004",
                    "X04 = 0x0000000000000005", "X05 = 0x0000000000000001", "X06 = 0x0000000000000070",
                    "Halted=yes (code=0, HLT/SVC) | EL=0"),
            trace_text=("PC=0x0070 | IRQ | +1 cyc | EL=0 -> 1", "PC=0x0c80 | INSN=0xd5384243",
                        "PC=0x0c9c | INSN=0xd69f03e0 | +1 cyc | EL=1 -> 0",
                        "PC=0x0094 | INSN=0xb9003147 | +1 cyc | EL=0"),
        )

    def test_timer_and_cpu_irq_masks_and_eoi(self):
        boot = EL1_BOOT + instructions(
            0xD2A1000B,  # MOVZ X11, #0x800, LSL #16 (GICD PA)
            0xD2A1002C,  # MOVZ X12, #0x801, LSL #16 (GICC PA)
        ) + ENABLE_GIC_TIMER_PPI
        program = boot + instructions(
            0xD50342DF,  # MSR DAIFSet, #2
            0xD2800060,  # MOV X0, #3 (ENABLE and IMASK)
            0xD51BE320,  # MSR CNTV_CTL_EL0, X0
            0xD51BE31F,  # MSR CNTV_TVAL_EL0, XZR (expired immediately)
            0xD53BE327,  # MRS X7, CNTV_CTL_EL0 (status still set while masked)
            0xB9400D88,  # LDR W8, [X12, #0xc] (spurious while the timer is masked)
            0xD2800020,  # MOV X0, #1
            0xD51BE320,  # MSR CNTV_CTL_EL0, X0 (assert interrupt to GIC)
            0xB9420169,  # LDR W9, [X11, #0x200] (GICD_ISPENDR0)
            0xD50342FF,  # MSR DAIFClr, #2
            0xD2800541,  # MOV X1, #42 (next instruction after IRQ)
            0xB9400D8A,  # LDR W10, [X12, #0xc] (spurious again after EOI)
            HLT_0,
        )
        program = program.ljust(0xA80, b"\0") + instructions(
            0xD5384003,  # MRS X3, SPSR_EL1
            0xB9400D82,  # LDR W2, [X12, #0xc] (GICC_IAR)
            0xD5384026,  # MRS X6, ELR_EL1
            0xB9430164,  # LDR W4, [X11, #0x300] (GICD_ISACTIVER0)
            0xD51BE33F,  # MSR CNTV_CTL_EL0, XZR
            0xB9001182,  # STR W2, [X12, #0x10] (GICC_EOIR)
            ERET,
        )
        self.check_binary(
            "timer_irq_masks_and_eoi", program, args=MMU_ARGS,
            stdout=("X01 = 0x000000000000002a", "X02 = 0x000000000000001b", "X03 = 0x0000000000000345",
                    "X04 = 0x0000000008000000", "X06 = 0x0000000000000054", "X07 = 0x0000000000000007",
                    "X08 = 0x00000000000003ff", "X09 = 0x0000000008000000", "X10 = 0x00000000000003ff",
                    "Halted=yes (code=0, HLT/SVC) | EL=1"),
            trace_text=("PC=0x0054 | IRQ | +1 cyc | EL=1", "PC=0x0a80 | INSN=0xd5384003",
                        "PC=0x0054 | INSN=0xd2800541"),
        )

    def test_virtual_timer_registers(self):
        program = instructions(
            0xD53BE000,  # MRS X0, CNTFRQ_EL0
            0xD2800541,  # MOV X1, #42
            0xD51BE001,  # MSR CNTFRQ_EL0, X1
            0xD53BE001,  # MRS X1, CNTFRQ_EL0
            0xD53BE042,  # MRS X2, CNTVCT_EL0
            0xD2800026,  # MOV X6, #1
            0xD51BE326,  # MSR CNTV_CTL_EL0, X6
            0x12800006,  # MOVN W6, #0 (-1 in the 32-bit timer value)
            0xD51BE306,  # MSR CNTV_TVAL_EL0, X6
            0xD53BE323,  # MRS X3, CNTV_CTL_EL0
            0xD53BE344,  # MRS X4, CNTV_CVAL_EL0
            0xD51BE35F,  # MSR CNTV_CVAL_EL0, XZR
            0xD53BE305,  # MRS X5, CNTV_TVAL_EL0
            HLT_0,
        )
        self.check_binary(
            "virtual_timer_registers", program, args=("--system",),
            stdout=("X00 = 0x00000000000f4240", "X01 = 0x000000000000002a", "X02 = 0x0000000000000004",
                    "X03 = 0x0000000000000005", "X04 = 0x0000000000000007", "X05 = 0x00000000fffffff4",
                    "Halted=yes (code=0, HLT/SVC) | EL=1"),
        )

    def test_el0_timer_and_daif_access_traps(self):
        for name, word, syndrome in (
            ("timer_control", 0xD53BE322, 0x6232F847),  # MRS X2, CNTV_CTL_EL0
            ("daif_clear", 0xD50342FF, 0x620ED3E4),    # MSR DAIFClr, #2
        ):
            program = EL0_BOOT + instructions(word, HLT_0)
            program = program.ljust(0xC00, b"\0") + READ_ABORT_REGISTERS + SKIP_FAULTING_INSTRUCTION
            self.check_binary(
                f"el0_{name}_trap", program, args=MMU_ARGS,
                stdout=(f"X03 = 0x{syndrome:016x}", "X04 = 0x0000000000000018",
                        "Halted=yes (code=0, HLT/SVC) | EL=0"),
            )

    def test_arm64_feature_id_registers_are_read_only(self):
        for name, read_word, value in (
            ("id_aa64dfr0_el1", 0xD5380501, 0),
            ("id_aa64pfr0_el1", 0xD5380401, 0x00FF0011),
        ):
            self.check_binary(
                f"{name}_read", instructions(MOV_X1_1, read_word, HLT_0),
                stdout=(f"X01 = 0x{value:016x}", "Cycles=3 | Halted=yes (code=0, HLT/SVC) | EL=1"),
                trace_text=f"PC=0x0004 | INSN=0x{read_word:08x} | +1 cyc | EL=1",
            )
            write_word = read_word & ~(1 << 21)  # Change the MRS encoding to MSR.
            self.check_binary(
                f"{name}_write", instructions(write_word),
                exit_code=1, stdout="Cycles=0 | Halted=no",
                stderr=f"PC=0x0: unsupported instruction 0x{write_word:08x}",
            )

    def test_ctr_el0_read_only_cache_type(self):
        self.check_binary(
            "ctr_el0_read", instructions(0xD53B0023, HLT_0),  # MRS X3, CTR_EL0
            stdout="X03 = 0x000000008104c004",  # RES1, CWG=1, DminLine=4, PIPT, IminLine=4
        )
        self.check_binary(
            "ctr_el0_write", instructions(0xD51B0020),  # MSR S3_3_C0_C0_1, X0
            exit_code=1, stdout="Cycles=0 | Halted=no",
            stderr="PC=0x0: unsupported instruction 0xd51b0020",
        )

    def test_el0_ctr_access_follows_sctlr_uct(self):
        for uct in (0, 1):
            program = EL1_BOOT + instructions(
                0xD2800001 | (uct << 20),  # MOV X1, #(UCT << 15)
                0xD5181001,  # MSR SCTLR_EL1, X1
                0x10000080,  # ADR X0, user entry (0x20)
                0xD5184020,  # MSR ELR_EL1, X0
                0xD518401F,  # MSR SPSR_EL1, XZR
                ERET,
                0xD53B0022,  # MRS X2, CTR_EL0
                HLT_0,
            )
            program = program.ljust(0xC00, b"\0") + READ_ABORT_REGISTERS + SKIP_FAULTING_INSTRUCTION
            expected = ("X02 = 0x000000008104c004",) if uct else (
                "X02 = 0x0000000000000000", "X03 = 0x000000006232c041", "X04 = 0x0000000000000020",
            )
            self.check_binary(
                f"el0_ctr_uct_{uct}", program, args=MMU_ARGS,
                stdout=(*expected, "Halted=yes (code=0, HLT/SVC) | EL=0"),
            )

    def test_dc_cache_maintenance_advances_pc_and_preserves_memory(self):
        for name, word in (("civac", 0xD50B7E21), ("ivac", 0xD5087621)):
            program = instructions(
                0xD28020A1,  # MOV X1, #0x105 (unaligned address inside a cache line)
                0xD2800540,  # MOV X0, #42
                0xB9000020,  # STR W0, [X1]
                word,        # DC CIVAC / DC IVAC, X1
                0xB9400022,  # LDR W2, [X1]
                HLT_0,
            )
            self.check_binary(
                f"dc_{name}_el1", program,
                stdout=("X02 = 0x000000000000002a", "Cycles=6 | Halted=yes"),
                trace_text=f"PC=0x000c | INSN=0x{word:08x} | +1 cyc | EL=1",
            )

    def test_dc_civac_translation_abort(self):
        program = EL1_BOOT + MMU_SETUP + instructions(
            0xD2840061,  # MOV X1, #0x2003 (unmapped)
            0xD50B7E21,  # DC CIVAC, X1
            HLT_0,
        )
        program = program.ljust(0xA00, b"\0") + READ_ABORT_REGISTERS + SKIP_FAULTING_INSTRUCTION
        self.check_binary(
            "dc_civac_translation_abort", with_page_tables(program, {}), args=MMU_ARGS,
            stdout=("X02 = 0x0000000000002003", "X03 = 0x0000000096000147", "X04 = 0x000000000000002c",
                    "Halted=yes (code=0, HLT/SVC) | EL=1"),
        )

    def test_dc_ivac_checks_mmu_write_access(self):
        program = EL1_BOOT + MMU_SETUP + instructions(
            0xD2820061,  # MOV X1, #0x1003
            0xD5087621,  # DC IVAC, X1
            HLT_0,
        )
        program = program.ljust(0xA00, b"\0") + READ_ABORT_REGISTERS + SKIP_FAULTING_INSTRUCTION
        for name, descriptor, syndrome in (
            ("writable", 0x9403, 0),
            ("read_only", 0x9483, 0x9600014F),
            ("unmapped", 0, 0x96000147),
        ):
            expected_far = 0x1003 if syndrome else 0
            expected_elr = 0x2C if syndrome else 0
            self.check_binary(
                f"dc_ivac_{name}", with_page_tables(program, {0x7008: descriptor}), args=MMU_ARGS,
                stdout=(f"X02 = 0x{expected_far:016x}", f"X03 = 0x{syndrome:016x}",
                        f"X04 = 0x{expected_elr:016x}", "Halted=yes (code=0, HLT/SVC) | EL=1"),
            )

    def test_el0_dc_ivac_is_undefined_with_uci_enabled(self):
        program = EL1_BOOT + instructions(
            0xD2A08001,  # MOVZ X1, #0x400, LSL #16 (SCTLR_EL1.UCI)
            0xD5181001,  # MSR SCTLR_EL1, X1
            0x10000080,  # ADR X0, user entry (0x20)
            0xD5184020,  # MSR ELR_EL1, X0
            0xD518401F,  # MSR SPSR_EL1, XZR
            ERET,
            0xD5087620,  # DC IVAC, X0
            HLT_0,
        )
        program = program.ljust(0xC00, b"\0") + READ_ABORT_REGISTERS + SKIP_FAULTING_INSTRUCTION
        self.check_binary(
            "el0_dc_ivac_undefined", program, args=MMU_ARGS,
            stdout=("X03 = 0x0000000002000000", "X04 = 0x0000000000000020",
                    "Halted=yes (code=0, HLT/SVC) | EL=0"),
        )

    def test_el0_dc_civac_access_follows_sctlr_uci(self):
        for uci in (0, 1):
            program = EL1_BOOT + MMU_SETUP + instructions(
                0xD2A00001 | (uci << 15),  # MOVZ X1, #(UCI << 10), LSL #16
                0xF2800021,  # MOVK X1, #1 (keep MMU enabled)
                0xD5181001,  # MSR SCTLR_EL1, X1
                0x10000080,  # ADR X0, user entry (0x44)
                0xD5184020,  # MSR ELR_EL1, X0
                0xD518401F,  # MSR SPSR_EL1, XZR
                ERET,
                0xD2820021,  # MOV X1, #0x1001
                0xD50B7E21,  # DC CIVAC, X1
                HLT_0,
            )
            program = program.ljust(0xC00, b"\0") + READ_ABORT_REGISTERS + SKIP_FAULTING_INSTRUCTION
            expected_syndrome = 0 if uci else 0x6212DC3C
            self.check_binary(
                f"el0_dc_civac_uci_{uci}", with_page_tables(program, {0x7008: 0x94C3}), args=MMU_ARGS,
                stdout=(f"X03 = 0x{expected_syndrome:016x}", "Halted=yes (code=0, HLT/SVC) | EL=0"),
            )

    def test_cycle_limits(self):
        self.check_binary(
            "loop", instructions(0x14000000),  # B .
            args=("--max-cycles", "2"), exit_code=2,
            stdout="Cycles=2 | Halted=no", stderr="Cycle limit reached (2 cycles) at PC=0x0",
        )
        self.check_binary(
            "unlimited", instructions(HLT_42), args=("--max-cycles", "0"),
            stdout="Cycles=1 | Halted=yes (code=42",
        )

    def test_multicycle_instruction(self):
        # MOVZ W1, #123; MOVZ W2, #45; MUL W0, W1, W2; HLT #42
        program = instructions(0x52800F61, 0x528005A2, 0x1B027C20, HLT_42)
        self.check_binary(
            "mul_partial", program, args=("--max-cycles", "5"), exit_code=2,
            stdout="Cycles=5 | Halted=no", stderr="Cycle limit reached (5 cycles) at PC=0x8",
            trace_text="+3 cyc (in progress)",
        )
        self.check_binary(
            "mul_complete", program, args=("--max-cycles", "100"),
            stdout="Cycles=100 | Halted=yes (code=42", trace_text="+97 cyc",
        )

    def test_pl011_transmit(self):
        program = instructions(
            0xD2A12001,  # MOVZ X1, #0x900, LSL #16  (PL011 base)
            0x52800E00,  # MOVZ W0, #0x70  (8-bit data and FIFO enable)
            0xB9002C20,  # STR W0, [X1, #0x2c]  (UARTLCR_H)
            0xB9403024,  # LDR W4, [X1, #0x30]  (UARTCR reset value)
            0x528009E0,  # MOVZ W0, #'O'
            0x39000020,  # STRB W0, [X1]  (UARTDR)
            0x52800960,  # MOVZ W0, #'K'
            0x79000020,  # STRH W0, [X1]
            0x52800140,  # MOVZ W0, #'\n'
            0xB9000020,  # STR W0, [X1]
            0xB9401825,  # LDR W5, [X1, #0x18]  (UARTFR with queued data)
            0x52800020,  # MOVZ W0, #1  (UARTEN alone)
            0xB9003020,  # STR W0, [X1, #0x30]
            0xB9401826,  # LDR W6, [X1, #0x18]  (data still queued)
            0x52806020,  # MOVZ W0, #0x301  (UARTEN and TXE)
            0xB9003020,  # STR W0, [X1, #0x30]  (drain TX FIFO)
            0xB9401827,  # LDR W7, [X1, #0x18]  (TXFE and RXFE)
            0xB94FE028,  # LDR W8, [X1, #0xfe0]  (UARTPeriphID0)
            HLT_42,
        )
        self.check_binary(
            "pl011_tx", program,
            stdout=(
                "OK\n",
                "X04 = 0x0000000000000300",
                "X05 = 0x0000000000000018",
                "X06 = 0x0000000000000018",
                "X07 = 0x0000000000000090",
                "X08 = 0x0000000000000011",
                "Cycles=19 | Halted=yes (code=42",
            ),
        )

    def test_svc_return_to_el0_and_pl011_output(self):
        program = instructions(
            0xD2810240,  # MOV X0, #0x812 (VBAR must read back as 0x800)
            0xD518C000,  # MSR VBAR_EL1, X0
            0xD538C00A,  # MRS X10, VBAR_EL1
            0xD29A0000,  # MOV X0, #0xd000
            0xD5184100,  # MSR SP_EL0, X0
            0x10000080,  # ADR X0, user_entry (0x24)
            0xD5184020,  # MSR ELR_EL1, X0
            0xD518401F,  # MSR SPSR_EL1, XZR (EL0t)
            ERET,
            0xEB1F03FF,  # user_entry: CMP XZR, XZR (NZCV = ZC)
            0xD4024681,  # SVC #0x1234
            0xD53B4202,  # MRS X2, NZCV
            0x910003E3,  # MOV X3, SP
            0xAA0003EC,  # MOV X12, X0 (the SVC result)
            0xD2A12001,  # MOVZ X1, #0x900, LSL #16
            0x52800E00,  # MOV W0, #0x70 (8-bit data and FIFO enable)
            0xB9002C20,  # STR W0, [X1, #0x2c]
            0x10000200,  # ADR X0, prefix (0x84)
            0x3840140D,  # next_char: LDRB W13, [X0], #1
            0x3400006D,  # CBZ W13, digits
            0xB900002D,  # STR W13, [X1]
            0x17FFFFFD,  # B next_char
            0x5280014E,  # digits: MOV W14, #10
            0x1ACE098F,  # UDIV W15, W12, W14
            0x1B0EB1EC,  # MSUB W12, W15, W14, W12
            0x1100C1EF,  # ADD W15, W15, #'0'
            0x1100C18C,  # ADD W12, W12, #'0'
            0xB900002F,  # STR W15, [X1]
            0xB900002C,  # STR W12, [X1]
            0xB900002E,  # STR W14, [X1] (newline)
            0x52806020,  # MOV W0, #0x301 (UARTEN and TXE)
            0xB9003020,  # STR W0, [X1, #0x30] (drain TX FIFO)
            HLT_0,
        ) + b"value = \0"
        program = program.ljust(0xC00, b"\0") + instructions(
            0xD5385204,  # MRS X4, ESR_EL1
            0xD5384025,  # MRS X5, ELR_EL1
            0xD5384006,  # MRS X6, SPSR_EL1
            0xD5384247,  # MRS X7, CurrentEL
            0xD53B4228,  # MRS X8, DAIF
            0x910003E9,  # MOV X9, SP (EL1 stack)
            0xD51B421F,  # MSR NZCV, XZR (ERET must restore the saved flags)
            0xD2800540,  # MOV X0, #42
            ERET,
        )
        self.check_binary(
            "svc_el0_pl011", program, args=("--system",),
            stdout=(
                "value = 42\n",
                "X02 = 0x0000000060000000",  # restored NZCV
                "X03 = 0x000000000000d000",  # SP_EL0
                "X04 = 0x0000000056001234",  # SVC syndrome and immediate
                "X05 = 0x000000000000002c",  # PC after SVC
                "X06 = 0x0000000060000000",  # NZCV with EL0t and DAIF clear
                "X07 = 0x0000000000000004",  # CurrentEL at EL1
                "X08 = 0x00000000000003c0",  # masked DAIF at EL1
                "X09 = 0x000000000000f000",  # SP_EL1
                "X10 = 0x0000000000000800",  # aligned vector base
                "Halted=yes (code=0, HLT/SVC) | EL=0",
            ),
            trace_text=(
                "PC=0x0020 | INSN=0xd69f03e0 | +1 cyc | EL=1 -> 0",
                "PC=0x0028 | INSN=0xd4024681 | +1 cyc | EL=0 -> 1",
                "PC=0x0c20 | INSN=0xd69f03e0 | +1 cyc | EL=1 -> 0",
                "PC=0x007c | INSN=0xb9003020 | +1 cyc | EL=0",
            ),
        )

    def test_same_el_svc_vectors(self):
        for spsel, vector, stack in ((0, 0x800, 0xD000), (1, 0xA00, 0xF000)):
            program = instructions(
                0xD2810000,  # MOV X0, #0x800
                0xD518C000,  # MSR VBAR_EL1, X0
                0xD29A0000,  # MOV X0, #0xd000
                0xD5184100,  # MSR SP_EL0, X0
                0xD2800001 | (spsel << 5),  # MOV X1, #spsel
                0xD5184201,  # MSR SPSel, X1
                0xD40000E1,  # SVC #7
                HLT_0,
            )
            program = program.ljust(vector, b"\0") + instructions(
                0xD5384002,  # MRS X2, SPSR_EL1
                0xD5385203,  # MRS X3, ESR_EL1
                0x910003E5,  # MOV X5, SP (exception handler uses SP_EL1)
                ERET,
            )
            self.check_binary(
                f"svc_el1_spsel_{spsel}", program, args=("--system",),
                stdout=(
                    f"X02 = 0x{0x3C4 + spsel:016x}",
                    "X03 = 0x0000000056000007",
                    "X05 = 0x000000000000f000",
                    f"SP  = 0x{stack:016x}",
                    "Halted=yes (code=0, HLT/SVC) | EL=1",
                ),
                trace_text=f"PC=0x{vector:04x} | INSN=0xd5384002",
            )

    def test_privileged_instructions_trap_in_el0(self):
        cases = (
            ("eret", ERET),
            ("mrs_currentel", 0xD5384242),  # MRS X2, CurrentEL
            ("msr_vbar", 0xD518C000),       # MSR VBAR_EL1, X0
            ("mrs_far", 0xD5386002),        # MRS X2, FAR_EL1
            ("msr_far", 0xD5186000),        # MSR FAR_EL1, X0
            ("mrs_cpacr", 0xD5381042),      # MRS X2, CPACR_EL1
            ("msr_cpacr", 0xD518105F),      # MSR CPACR_EL1, XZR
            ("mrs_mdscr", 0xD5300242),      # MRS X2, MDSCR_EL1
            ("msr_mdscr", 0xD5100241),      # MSR MDSCR_EL1, X1
            ("mrs_id_aa64dfr0", 0xD5380502),  # MRS X2, ID_AA64DFR0_EL1
            ("mrs_id_aa64pfr0", 0xD5380402),  # MRS X2, ID_AA64PFR0_EL1
            ("tlbi_vmalle1", TLBI_VMALLE1),
        )
        for name, word in cases:
            program = (EL0_BOOT + instructions(word, HLT_42)).ljust(0xC00, b"\0") + instructions(
                0xD5385203,  # MRS X3, ESR_EL1
                0xD5384024,  # MRS X4, ELR_EL1
                HLT_0,
            )
            self.check_binary(
                f"el0_privileged_{name}", program, args=("--system",),
                stdout=("X03 = 0x0000000002000000", "X04 = 0x0000000000000018",
                        "Halted=yes (code=0, HLT/SVC) | EL=1"),
            )

    def test_cpacr_el1_reads_writes_and_clears_fpen(self):
        self.check_binary(
            "cpacr_el1", instructions(
                0xD5381042,  # MRS X2, CPACR_EL1 (initial value)
                0x92800001,  # MOVN X1, #0 (all bits set)
                0xD5181041,  # MSR CPACR_EL1, X1
                0xD5381043,  # MRS X3, CPACR_EL1 (only FPEN survives)
                0xD2A00201,  # MOVZ X1, #0x10, LSL #16 (FPEN = 0b01)
                0xD5181041,  # MSR CPACR_EL1, X1
                0xD5381044,  # MRS X4, CPACR_EL1
                0xD518105F,  # MSR CPACR_EL1, XZR (Linux boot initialization)
                0xD5381045,  # MRS X5, CPACR_EL1
                HLT_0,
            ),
            stdout=("X02 = 0x0000000000000000", "X03 = 0x0000000000300000",
                    "X04 = 0x0000000000100000", "X05 = 0x0000000000000000",
                    "Cycles=10 | Halted=yes (code=0, HLT/SVC) | EL=1"),
            trace_text="PC=0x001c | INSN=0xd518105f | +1 cyc | EL=1",
        )

    def test_mdscr_el1_reads_and_writes_debug_controls(self):
        self.check_binary(
            "mdscr_el1", instructions(
                0xD5300242,  # MRS X2, MDSCR_EL1 (initial value)
                0xD2820001,  # MOV X1, #0x1000 (TDCC)
                0xD5100241,  # MSR MDSCR_EL1, X1 (Linux boot initialization)
                0xD5300243,  # MRS X3, MDSCR_EL1
                0x92800001,  # MOVN X1, #0 (all bits set)
                0xD5100241,  # MSR MDSCR_EL1, X1
                0xD5300244,  # MRS X4, MDSCR_EL1 (MDE, KDE, TDCC, SS)
                0xD510025F,  # MSR MDSCR_EL1, XZR
                0xD5300245,  # MRS X5, MDSCR_EL1
                HLT_0,
            ),
            stdout=("X02 = 0x0000000000000000", "X03 = 0x0000000000001000",
                    "X04 = 0x000000000000b001", "X05 = 0x0000000000000000",
                    "Cycles=10 | Halted=yes (code=0, HLT/SVC) | EL=1"),
            trace_text="PC=0x0008 | INSN=0xd5100241 | +1 cyc | EL=1",
        )

    def test_far_el1_can_be_written_in_el1(self):
        self.check_binary(
            "write_far_el1", instructions(
                0xD2C00021,  # MOVZ X1, #1, LSL #32
                0xD5186001,  # MSR FAR_EL1, X1
                0xD5386002,  # MRS X2, FAR_EL1
                HLT_0,
            ), args=("--system",), stdout="X02 = 0x0000000100000000",
        )

    def test_illegal_exception_return(self):
        program = instructions(
            0xD2810000,  # MOV X0, #0x800
            0xD518C000,  # MSR VBAR_EL1, X0
            0xD2800380,  # MOV X0, #0x1c
            0xD5184020,  # MSR ELR_EL1, X0
            0xD2800180,  # MOV X0, #0xc (EL3t)
            0xD5184000,  # MSR SPSR_EL1, X0
            ERET,
            HLT_42,
        ).ljust(0xA00, b"\0") + instructions(
            0xD5384002,  # MRS X2, SPSR_EL1
            0xD5385203,  # MRS X3, ESR_EL1
            0xD5384024,  # MRS X4, ELR_EL1
            HLT_0,
        )
        self.check_binary(
            "illegal_return", program, args=("--system",),
            stdout=("X02 = 0x0000000000100005", "X03 = 0x000000003a000000",
                    "X04 = 0x000000000000001c", "Halted=yes (code=0, HLT/SVC) | EL=1"),
        )

    def test_ram_capacity(self):
        halt = instructions(HLT_42)
        self.check_binary(
            "fits_ram", halt + bytes(RAM_SIZE - len(halt)),
            stdout="Cycles=1 | Halted=yes (code=42",
        )
        self.check_binary(
            "exceeds_ram", halt + bytes(RAM_SIZE), exit_code=1,
            stderr="Binary is too large for RAM (65540 bytes, maximum 65536 bytes).",
        )

    def test_linux_image_dtb_and_el1_entry(self):
        dtb_path = self.directory / "board.dtb"
        dtb_path.write_bytes(minimal_dtb())
        image = linux_image(
            0xB9400004,  # LDR W4, [X0] (DTB magic as a little-endian load)
            0xD53B4225,  # MRS X5, DAIF
            0xD5381006,  # MRS X6, SCTLR_EL1
            0xD5384247,  # MRS X7, CurrentEL
            HLT_42,
        )
        self.check_binary(
            "linux_entry", image, prefix=("--linux",), args=("--dtb", str(dtb_path)),
            stdout=("RAM=1 GiB at 0x40000000 | Image=0x40200000 | DTB=0x7fe00000",
                    "X00 = 0x000000007fe00000", "X01 = 0x0000000000000000", "X02 = 0x0000000000000000",
                    "X03 = 0x0000000000000000", "X04 = 0x00000000edfe0dd0", "X05 = 0x00000000000003c0",
                    "X06 = 0x0000000000000000", "X07 = 0x0000000000000004",
                    "Halted=yes (code=42, HLT/SVC) | EL=1"),
            trace_text="PC=0x40200000 | INSN=0x14000010 | +1 cyc | EL=1",
        )

    def test_linux_rejects_invalid_image_headers(self):
        path = self.directory / "board.dtb"
        path.write_bytes(minimal_dtb())
        for name, image, error in (
            ("truncated", b"\0" * 4, "ARM64 Image header is truncated."),
            ("magic", linux_image(HLT_0, magic=0), "Invalid ARM64 Image magic"),
            ("big_endian", linux_image(HLT_0, flags=1), "ARM64 Image must be little-endian."),
            ("unaligned", linux_image(HLT_0, text_offset=3), "ARM64 Image entry is not 4-byte aligned."),
            ("overlap", linux_image(HLT_0, image_size=1 << 30), "ARM64 Image does not fit in boot RAM before the DTB region."),
        ):
            self.check_binary(
                f"linux_image_{name}", image, prefix=("--linux",), args=("--dtb", str(path)),
                exit_code=1, stderr=error,
            )

    def test_linux_rejects_invalid_dtb_headers(self):
        image = linux_image(HLT_0)
        path = self.directory / "board.dtb"
        oversized = bytearray(minimal_dtb())
        struct.pack_into(">I", oversized, 4, (2 << 20) + 8)
        bad_layout = bytearray(minimal_dtb())
        struct.pack_into(">I", bad_layout, 8, 52)  # Structure overlaps the reservation map.
        for name, dtb, error in (
            ("magic", bytes(40), "Invalid DTB magic."),
            ("truncated", minimal_dtb()[:-1], "DTB total size is invalid"),
            ("oversized", oversized, "DTB total size is invalid"),
            ("layout", bad_layout, "Invalid or unsupported DTB header layout"),
        ):
            path.write_bytes(dtb)
            self.check_binary(
                f"linux_dtb_{name}", image, prefix=("--linux",), args=("--dtb", str(path)),
                exit_code=1, stderr=error,
            )
        self.check_binary(
            "linux_dtb_missing", image, prefix=("--linux",), exit_code=1, stderr="Linux boot requires --dtb file.dtb.",
        )

    def test_invalid_files(self):
        size_error = "Binary size must be a positive multiple of 4 bytes."
        self.check_binary("empty", b"", exit_code=1, stderr=size_error)
        self.check_binary("unaligned_size", b"x", exit_code=1, stderr=size_error)
        self.check_binary("missing", None, exit_code=1, stderr="Failed to open binary file:")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Run the ARM64 simulator CLI regression tests.")
    parser.add_argument("executable", type=Path, help="Path to the built simulator")
    args = parser.parse_args()
    if not args.executable.is_file():
        parser.error(f"simulator executable not found: {args.executable}")
    CliTests.executable = args.executable.resolve()
    unittest.main(argv=[parser.prog], verbosity=2)
