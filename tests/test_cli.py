import argparse
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest


RAM_SIZE = 64 * 1024
HLT_42 = 0xD4400540
MOV_X1_1 = 0xD2800021
MOV_X1_RAM_END = 0xD2A00021  # MOVZ X1, #1, LSL #16
BR_X1 = 0xD61F0020


def instructions(*words):
    return struct.pack(f"<{len(words)}I", *words)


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
        self, name, program, *, args=(), exit_code=0, stdout="", stderr="", trace_text=""
    ):
        binary = self.directory / f"{name}.bin"
        if program is not None:
            binary.write_bytes(program)

        for trace in (False, True):
            cli_args = [str(binary), *args]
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
                    self.assertIn(trace_text, gate.stdout)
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
