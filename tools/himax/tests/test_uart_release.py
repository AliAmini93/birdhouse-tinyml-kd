"""Read-only contract checks on Seeed's exact v2.0.1 input, using local LLVM."""
import ctypes as C
from ctypes.util import find_library
import hashlib
from pathlib import Path
import struct
import unittest

REPO = Path(__file__).resolve().parents[3]
IMAGE = REPO / '.local-tools/recovery-assets/seeed-official-20261112/assets/v2.0.0/tinyuf2-grove_vision_ai_v2.0.1.bin'


class ReleaseCDC(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not IMAGE.is_file() or not find_library('LLVM-18'):
            raise unittest.SkipTest('private v2.0.1 release and LLVM 18 required')
        cls.data = IMAGE.read_bytes()
        if hashlib.sha256(cls.data).hexdigest() != '5b0773315e923ce65b5c033b8b269d7ad396a088940a50f9cfe13ac3972d1d9c':
            raise ValueError('release digest mismatch')
        cls.image = C.create_string_buffer(cls.data)
        cls.lib = C.CDLL(find_library('LLVM-18'))
        for name in ('TargetInfo', 'TargetMC', 'Disassembler', 'AsmPrinter'):
            getattr(cls.lib, 'LLVMInitializeRISCV' + name)()
        create = cls.lib.LLVMCreateDisasmCPUFeatures
        create.argtypes = [C.c_char_p] * 3 + [C.c_void_p, C.c_int, C.c_void_p, C.c_void_p]
        create.restype = C.c_void_p
        cls.ctx = create(b'riscv32', b'generic-rv32', b'+m,+a,+c,+f', None, 0, None, None)
        if not cls.ctx:
            raise RuntimeError('RISC-V disassembler unavailable')
        cls.lib.LLVMDisasmInstruction.argtypes = [
            C.c_void_p, C.c_void_p, C.c_uint64, C.c_uint64, C.c_char_p, C.c_size_t]
        cls.lib.LLVMDisasmInstruction.restype = C.c_size_t
        cls.lib.LLVMDisasmDispose.argtypes = [C.c_void_p]

    @classmethod
    def tearDownClass(cls):
        cls.lib.LLVMDisasmDispose(cls.ctx)

    def decode(self, offset):
        buf = C.create_string_buffer(160)
        n = self.lib.LLVMDisasmInstruction(self.ctx, C.byref(self.image, offset), 4, offset, buf, len(buf))
        self.assertIn(n, (2, 4))
        return ' '.join(buf.value.decode().split())

    def test_control_line_to_pump(self):
        for pc, instruction in {
            0x2a88: 'li a3, 34', 0x2a8c: 'beq a5, a3, 140',
            0x2b2e: 'lbu s1, 2(a1)', 0x2b3a: 'andi s1, s1, 1',
            0x2b52: 'srli a2, s0, 1', 0x2b56: 'andi a2, a2, 1',
            0x2b58: 'mv a1, s1', 0x2b5c: 'jal -7734',
            0x0d26: 'lui a5, 270376', 0x0d2a: 'sb a1, 1648(a5)',
            0x0a62: 'lui s6, 270376', 0x0a7e: 'lbu a5, 1648(s6)',
            0x0a86: 'beqz a5, 100', 0x0aac: 'jal 15284',
            0x0ae0: 'jal 7560', 0x0ae6: 'jal 7418',
        }.items():
            self.assertEqual(self.decode(pc), instruction, hex(pc))
        # Replay the extracted bit mask and branch for all CDC line states.
        mask = int(self.decode(0x2b3a).split()[-1])
        skip = 0xa86 + int(self.decode(0xa86).split()[-1])
        for state, expected in enumerate([False, True, False, True]):
            pc = 0xa88 if state & mask else skip
            self.assertEqual(pc <= 0xaac < 0xae0 < skip, expected)

    def test_sync_input_routes_uart_rx(self):
        for pc, instruction in {
            0x4428: 'li a0, 1', 0x443a: 'jal 11682', 0x443e: 'beqz a0, 30',
            0x4444: 'lbu a5, 1656(a5)', 0x444c: 'bnez a5, 92',
            0x4460: 'lbu a5, 1657(a5)', 0x4468: 'bnez a5, 74',
            0x446e: 'lbu a5, 1648(a5)', 0x4476: 'beqz a5, -40',
            0x447c: 'addi s0, s0, 668', 0xab0: 'addi a0, s5, 668',
            0x4540: 'li a0, 9', 0x453e: 'li a1, 1',
        }.items():
            self.assertEqual(self.decode(pc), instruction, hex(pc))

    def test_physical_uart_default(self):
        for pc, instruction in {
            0: 'auipc gp, 127014', 4: 'addi gp, gp, -2048',
            0x4fe2: 'lui a0, 270373', 0x5000: 'lui a1, 143383',
            0x5004: 'addi a1, a1, -1480', 0x4638: 'li a0, 0', 0x463c: 'jal 13222',
            0x79ea: 'addi a0, gp, -1756', 0x75e4: 'lw a4, 64(s0)',
            0x75ec: 'sw a4, 16(sp)', 0x5974: 'divu a5, a4, a0',
        }.items():
            self.assertEqual(self.decode(pc), instruction, hex(pc))
        base = 0x23000000
        gp = base + (127014 << 12) - 2048
        data_offset = (143383 << 12) - 1480 - base
        desc_offset = data_offset + gp - 1756 - (270373 << 12)
        self.assertEqual(desc_offset + 64, 0x16b9c)
        self.assertEqual(struct.unpack_from('<IBBB', self.data, desc_offset + 64), (921600, 3, 1, 0))

    def test_normal_line_coding_returns(self):
        for pc, instruction in {
            0x2b0a: 'jal -7564', 0xda0: 'li a4, 1200', 0xda4: 'bne a5, a4, 54',
            0xdda: 'li a4, 600', 0xdde: 'bne a5, a4, 30', 0xdfc: 'li a4, 300',
            0xe00: 'bne a5, a4, 54', 0xe36: 'lw ra, 28(sp)', 0xe3c: 'ret',
        }.items():
            self.assertEqual(self.decode(pc), instruction, hex(pc))
