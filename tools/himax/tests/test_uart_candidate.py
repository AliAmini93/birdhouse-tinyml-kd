"""Recheck the reviewed UART candidate offline, including its binary layout table."""
import binascii
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import unittest

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
import package_offline as pkg
import uf2_tool

REPO = TOOLS.parents[1]
WORK = REPO / '.local-tools/port-himax/uart-recovery-20261205-OFFLINE_ONLY'
BIN = REPO / '.local-tools/toolchains/arc_gnu_ei_prebuilt_minimal_elf32_le_linux_install/bin'
TARGET = Path('obj_socket_24/gnu_arcem9d_wei_r16') / pkg.ELF_BASENAME
STEM = 'birdhouse_v1_uart_probe'
FLIP = bytes(int(f'{n:08b}'[::-1], 2) for n in range(256))


def layout(image):
    base = 0x20494
    flags, checksum, kind, count, size = struct.unpack_from('<HHBBH', image, base)
    contents = image[base + 4:base + size]
    crc = binascii.crc_hqx(contents.translate(FLIP), 0xffff)
    if (FLIP[crc & 255] << 8 | FLIP[crc >> 8]) != checksum:
        raise ValueError('layout CRC')
    if (flags, kind, count, size) != (0x103, 6, 5, 96):
        raise ValueError('unexpected single-chunk partition table')
    return list(struct.iter_unpack('<4I', contents[12:]))


class Candidate(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        out = WORK / 'package/out'
        if not out.is_dir():
            raise unittest.SkipTest('private reviewed UART package required')
        cls.elf = WORK / 'arc-a' / TARGET
        cls.image = (out / (STEM + '_output.img')).read_bytes()
        cls.uf2 = (out / (STEM + '_OFFLINE_ONLY_do_not_deploy.uf2')).read_bytes()

    def test_two_clean_builds_and_two_images(self):
        self.assertEqual(self.elf.read_bytes(), (WORK / 'arc-b' / TARGET).read_bytes())
        for run in ('run1', 'run2'):
            self.assertEqual(self.image, (WORK / 'package' / run / 'image_gen/output/output.img').read_bytes())

    def test_release_framing_and_preserved_regions(self):
        info, payload = uf2_tool.describe(self.uf2)
        self.assertTrue(all(ok for _, ok, _ in uf2_tool.firmware_checks(info)))
        self.assertEqual(self.uf2, uf2_tool.pack(self.image))
        self.assertEqual(payload, self.image + bytes(-len(self.image) % 256))
        self.assertEqual(hashlib.sha256(self.uf2).hexdigest(),
                         'ec02f2c32cb8242ccd16683e98ae066dd25ee10c3cd61ec65cfbdfa84f2e46eb')
        _, factory = uf2_tool.describe(Path(pkg.FACTORY_UF2).read_bytes())
        for start, end in [(0, 0x20000), (0x21000, 0x22000)]:
            self.assertEqual(payload[start:end], factory[start:end])

    def test_binary_layout_and_elf(self):
        parts = layout(self.image)
        self.assertEqual([(t, addr) for t, _, addr, _ in parts], [
            (1, 0), (0, 0x10000), (3, 0x20000), (0x12, 0x21000), (4, 0x22000)])
        for first, second in zip(parts, parts[1:]):
            self.assertLessEqual(first[2] + first[3], second[2])
        _, _, addr, size = parts[-1]
        self.assertEqual(addr + size, len(self.image))
        sections = pkg.elf_sections(str(BIN), str(self.elf))
        covered = pkg.verify_application_payload(self.image, [dict(addr=addr, size=size)], sections,
                                                 self.elf.read_bytes(), required_sections=pkg.BOOT_PROBE_SECTIONS)
        self.assertEqual(covered, 48084)

    def test_reject_corrupt_layout(self):
        damaged = bytearray(self.image)
        damaged[0x20494 + 21] ^= 0x40
        with self.assertRaisesRegex(ValueError, 'layout CRC'):
            layout(damaged)

    def test_linked_path(self):
        dis = subprocess.check_output([BIN / 'arc-elf32-objdump', '-d', self.elf], text=True)
        nm = subprocess.check_output([BIN / 'arc-elf32-nm', '-nC', self.elf], text=True)
        def body(name):
            return dis.split(f'<{name}>:\n', 1)[1].split('\n\n', 1)[0]
        self.assertIn('<__wrap_xprintf_setup>', body('board_main'))
        self.assertIn('0x100008c8', body('board_main'))
        self.assertIn('0xb0000044', body('main'))
        self.assertIn('0xb0000034', body('main'))
        self.assertIn('<io_uart_ioctl>', body('main'))
        self.assertIn('0x80014100', body('bh_try_put'))
        self.assertIn('sr\t', body('bh_try_put'))
        self.assertIn('0x80014114', body('bh_tx_empty'))
        self.assertIn('0x80014100', body('bh_try_get'))
        self.assertIn('0x10000', body('bh_cycle'))
        self.assertNotRegex(nm, r'(?im)\b(ei_|io_pdm|hx_drv_pdm|hx_lib_audio|ATServer|ATParser|EiCamera|lsm6|tflite|student_final)')
        self.assertNotIn('<board_delay_ms>', body('main'))
