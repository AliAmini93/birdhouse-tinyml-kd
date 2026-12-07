#!/usr/bin/env python3
"""Provenance and negative controls of the boot-first application (offline).

Source tests always run. Binary tests need a build and the preserved reference
ELFs; set BH_BF_BUILD to an sdk_make.sh BH_BOOT_FIRST=1 output directory.
"""
import copy
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'tools/himax'))
import boot_first_audit as audit  # noqa: E402

BF = REPO / 'firmware/himax_arc/boot_first'
MODEL_SHA = '9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55'
TOOLS_BIN = REPO / '.local-tools/toolchains/arc_gnu_ei_prebuilt_minimal_elf32_le_linux_install/bin'
PORT = REPO / '.local-tools/port-himax'
ORIGINAL = PORT / ('pdm-quiescence-diagnostic-20261113-OFFLINE_ONLY/arc/obj_socket_24/gnu_arcem9d_wei_r16/'
                   'WEI_FW_gnu_arcem9d_wei_r16.elf')
PROBE = PORT / ('postflash-20261205-OFFLINE_ONLY/arc-final/obj_socket_24/gnu_arcem9d_wei_r16/'
                'WEI_FW_gnu_arcem9d_wei_r16.elf')


def body(text, signature):
    """Source of one function, braces balanced."""
    start = text.index(signature)
    depth, i = 0, text.index('{', start)
    while True:
        depth += {'{': 1, '}': -1}.get(text[i], 0)
        i += 1
        if depth == 0:
            return text[start:i]


def tool(name):
    return str(TOOLS_BIN / ('arc-elf32-' + name))


class Sources(unittest.TestCase):
    def test_uart_functions_equal_the_uart_probe(self):
        ours = (BF / 'bf_uart_hw.c').read_text()
        theirs = (REPO / 'firmware/himax_arc/uart_probe/board.c').read_text()
        for signature in ('static bool configure_uart(void)', 'bool bh_tx_empty(void)',
                          'int bh_try_put(uint8_t byte)', 'int bh_try_get(uint8_t *byte)'):
            self.assertEqual(body(ours, signature), body(theirs, signature), signature)

    def test_unproven_transport_is_stated(self):
        text = (BF / 'bf_uart_hw.c').read_text()
        self.assertIn('was never deployed', text)
        self.assertIn('NOT been observed on hardware', text)

    def test_dma_diagnostic_reads_equal_the_original_glue(self):
        ours = (BF / 'bf_board.cc').read_text()
        theirs = (REPO / 'firmware/himax_arc/birdhouse/bh_arc_glue.cc').read_text()
        for signature in ('BhPdmDmaStatus bh_port_pdm_diag_read_status()',
                          'uint32_t bh_port_pdm_diag_read_word(const uint32_t* word)',
                          'uint32_t bh_port_irq_save()', 'void bh_port_irq_restore(uint32_t state)'):
            self.assertEqual(body(ours, signature), body(theirs, signature), signature)

    def test_model_array_and_identity_text_match_the_frozen_artifacts(self):
        source = (REPO / 'firmware/model/student_final_int8_model_data.cc').read_text()
        array = source[source.index('{') :source.rindex('}')]
        values = bytes(int(v, 16) for v in re.findall(r'0x([0-9a-fA-F]{2})\b', array))
        self.assertEqual(len(values), 59760)
        self.assertEqual(hashlib.sha256(values).hexdigest(), MODEL_SHA)
        manifest = json.loads((REPO / 'firmware/himax_arc/birdhouse/model_manifest.json').read_text())
        self.assertEqual((manifest['sha256'], manifest['size_bytes']), (MODEL_SHA, 59760))
        self.assertIn(MODEL_SHA, (BF / 'bf_console.h').read_text())
        console = (BF / 'bf_console.cc').read_text().replace('"\n      "', '')
        self.assertIn('ops=CONV_2D:3,DEPTHWISE_CONV_2D:3,FULLY_CONNECTED:4,LOGISTIC:2,MEAN:2 '
                      '"\n      "nodes=15', (BF / 'bf_console.cc').read_text())
        for text in ('in_scale=0.0200184378772974 in_zp=-67 in_index=0',
                     'out_scale=0.00390625 out_zp=-128 out_index=42'):
            self.assertIn(text, console)

    def test_new_sources_are_not_ignored(self):
        for path in sorted(BF.iterdir()):
            code = subprocess.run(['git', '-C', str(REPO), 'check-ignore', '-q', str(path)]).returncode
            self.assertEqual(code, 1, 'ignored by git: ' + path.name)

    def test_wrapper_mode_rejects_other_targets(self):
        script = str(REPO / 'tools/himax/sdk_make.sh')
        with tempfile.TemporaryDirectory() as scratch:
            out = os.path.join(scratch, 'unused')
            for extra in ('flash', 'clean', 'APPL_OBJS=x', 'BH_UART_PROBE=1', 'BH_BOOT_PROBE=1'):
                result = subprocess.run([script, out, 'BH_BOOT_FIRST=1', extra], capture_output=True, timeout=60)
                self.assertNotEqual(result.returncode, 0, extra)
            self.assertFalse(os.path.exists(os.path.join(out, 'obj_socket_24')))


class PackageContent(unittest.TestCase):
    def test_identity_and_absent_markers(self):
        import package_offline as pkg
        manifest = {'sha256': MODEL_SHA}
        build = 'BHF1-0123456789abcdef'
        good = b'\0'.join((b'BIRDHOUSE INFO BEGIN proto=bf1', b'BIRDHOUSE INFO END proto=bf1',
                           b'BIRDHOUSE BOOT build=%s', b'BIRDHOUSE GATE refused=%s', build.encode(),
                           MODEL_SHA.encode()))
        ok = lambda app, ident=build: all(x for _, x in pkg.boot_first_checks(app, ident, manifest))
        self.assertTrue(ok(good))
        self.assertFalse(ok(good, 'BHF1-fedcba9876543210'), 'another build')
        self.assertFalse(ok(good, 'BHF1-HOSTTEST'), 'malformed id')
        self.assertFalse(ok(good.replace(MODEL_SHA.encode(), b'0' * 64)), 'another model')
        self.assertFalse(ok(good.replace(b'GATE refused=', b'')), 'no gate')
        for marker in (b'BHBOOT-261205', b'BH-UART-261205', b'Edge Impulse firmware for Seeed'):
            self.assertFalse(ok(good + marker), marker)


class ControlFlow(unittest.TestCase):
    """The cycle finder on hand-written listings."""

    def image(self, listing, data=b''):
        return audit.Image('00001000 <f>:\n' + listing, [(0x1000, 64, 'T', 'f')],
                           lambda a, n: data[a - 0x1008:a - 0x1008 + n] if a >= 0x1008 and data else None)

    def test_backward_branch_without_a_cycle(self):
        img = self.image('1000:\tb_s\t8\t;1008 <f+0x8>\n1004:\tj_s\t[blink]\n1008:\tb_s\t-4\t;1004 <f+0x4>\n')
        self.assertEqual(img.cycles('f'), [])

    def test_conditional_loop(self):
        img = self.image('1000:\tadd_s\tr0,r0,1\n1002:\tbrne_s\tr0,0,-2\t;1000 <f>\n1004:\tj_s\t[blink]\n')
        self.assertEqual(img.cycles('f'), [[0x1000, 0x1002]])

    def test_uncached_suffix_is_not_a_delay_slot(self):
        img = self.image('1000:\tst.di\tr0,[r1]\n1004:\tj_s\t[blink]\n1006:\tb_s\t-6\t;1000 <f>\n')
        self.assertEqual(img.cycles('f'), [])

    def test_delay_slot_branch_still_loops(self):
        img = self.image('1000:\tadd_s\tr0,r0,1\n1002:\tbne_s.d\t-2\t;1000 <f>\n1004:\tadd_s\tr1,r1,1\n'
                         '1006:\tj_s\t[blink]\n')
        self.assertEqual(img.cycles('f'), [[0x1000, 0x1002, 0x1004]])

    def test_zero_overhead_loop(self):
        img = self.image('1000:\tlp\t12\t;100c <f+0xc>\n1004:\tadd_s\tr0,r0,1\n1008:\tadd_s\tr1,r1,1\n'
                         '100c:\tj_s\t[blink]\n')
        self.assertEqual(img.cycles('f'), [[0x1004, 0x1008]])


@unittest.skipUnless(os.environ.get('BH_BF_BUILD'), 'set BH_BF_BUILD to a boot-first build directory')
class Binary(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = Path(os.environ['BH_BF_BUILD']).resolve()
        cls.elf = cls.build / 'obj_socket_24/gnu_arcem9d_wei_r16/WEI_FW_gnu_arcem9d_wei_r16.elf'
        cls.image = audit.load_image(tool, str(cls.elf))
        cls.original = audit.load_image(tool, str(ORIGINAL))
        cls.probe = audit.load_image(tool, str(PROBE))
        cls.reviewed = json.loads((REPO / 'tools/himax/boot_first_reviewed_loops.json').read_text())['loops']

    def failures(self, check, *arguments):
        report = audit.Report()
        check(*arguments, report)
        return [c['check'] for c in report.checks if c['status'] == 'FAIL']

    def mutated(self, function, instruction=None, replace=None):
        """A copy of the image with one added or one rewritten instruction."""
        image = copy.deepcopy(self.image)
        names = [n for n in image.functions if re.search(function, n)]
        self.assertTrue(names, function)
        entry = image.functions[names[0]]
        if instruction is not None:
            target = re.fullmatch(r'call (.+)', instruction)
            if target:
                address = image.by_name[target.group(1)][0]
                instruction = 'bl\t0\t;%08x <%s>' % (address, target.group(1))
            entry['lines'].insert(0, (entry['start'] - 2, instruction))
        else:
            for index, (address, text) in enumerate(entry['lines']):
                new = replace(text)
                if new != text:
                    entry['lines'][index] = (address, new)
                    return image
            self.fail('nothing to replace in ' + names[0])
        return image

    def test_unmodified_image_passes(self):
        for check, args in ((audit.check_content, (self.image,)), (audit.check_pdm, (self.image,)),
                            (audit.check_startup, (self.image, self.probe)),
                            (audit.check_serial, (self.image,)),
                            (audit.check_loops, (self.image, self.reviewed)),
                            (audit.check_semantics, (self.image, self.original))):
            self.assertEqual(self.failures(check, *args), [], check.__name__)

    def test_the_original_application_is_rejected(self):
        self.assertTrue(self.failures(audit.check_content, self.original))
        self.assertIn('vendor io_pdm_rx_open is not linked', self.failures(audit.check_pdm, self.original))

    def test_second_callback_registration_path(self):
        image = self.mutated(r'^bh_port_pdm_start\(', 'call hx_drv_pdm_register_cb')
        self.assertIn('only the guard reaches the vendor callback registration',
                      self.failures(audit.check_pdm, image))

    def test_second_audio_initialisation_path(self):
        image = self.mutated(r'::OnAudio\(', 'call hx_lib_audio_init')
        self.assertIn('audio initialisation: the one-shot gate, or the never-installed error callback',
                      self.failures(audit.check_pdm, image))

    def test_installed_vendor_error_callback(self):
        address = self.image.by_name['hx_lib_audio_err_callback'][0]
        image = self.mutated(r'::OnAudio\(', 'mov_s\tr0,0x%x' % address)
        self.assertIn('hx_lib_audio_err_callback is only handed to the guarded registration',
                      self.failures(audit.check_pdm, image))

    def test_clip_interrupt_enabled(self):
        check = 'PDM code enables the error interrupt only, never the clip interrupt'
        image = self.mutated('^hx_drv_pdm_init$', 'call int_enable')
        self.assertIn(check, self.failures(audit.check_pdm, image))
        # The byte loaded just before the call (the same load also feeds the
        # earlier handler install, which must not be what is changed here).
        image = copy.deepcopy(self.image)
        lines = image.functions['__wrap_io_pdm_rx_open']['lines']
        site = next(i for i, (_, t) in enumerate(lines) if t.endswith('<int_enable>')) - 1
        self.assertIn(',61]', lines[site][1])
        lines[site] = (lines[site][0], lines[site][1].replace(',61]', ',62]'))
        self.assertIn(check, self.failures(audit.check_pdm, image))

    def test_removed_ready_limit(self):
        image = self.mutated('^__wrap_io_pdm_rx_open$', replace=lambda t: t.replace('0x3d0901', '0xffffffff'))
        self.assertIn('replacement open holds both limits (4,000,000 polls; 40,000,000 ticks)',
                      self.failures(audit.check_pdm, image))

    def test_identity_that_touches_audio(self):
        image = self.mutated(r'::Info\(\)$', 'call hx_lib_audio_init')
        self.assertIn('constructors, bring-up, marker and identity reach no audio or model initialisation',
                      self.failures(audit.check_startup, image, self.probe))

    def test_second_transmitter(self):
        image = self.mutated('^bf_red$', 'sr\tr0,[0x80014100]')
        self.assertIn('UART1 transmit register is written by bh_try_put only',
                      self.failures(audit.check_serial, image))

    def test_vendor_console_given_an_output(self):
        address = self.image.by_name['xfunc_out'][0]
        image = self.mutated('^bf_red$', 'st\tr0,[0x%x]' % address)
        self.assertTrue(any('xfunc_out' in f for f in self.failures(audit.check_serial, image)))

    def test_new_wait_loop_on_the_capture_path(self):
        image = copy.deepcopy(self.image)
        entry = image.functions['hx_lib_audio_stop']
        first = entry['start']
        entry['lines'].insert(0, (first - 2, 'breq_s\tr0,0,0\t;%x <hx_lib_audio_stop>' % (first - 2)))
        self.assertIn('true cycles reachable on the capture path equal the reviewed set',
                      self.failures(audit.check_loops, image, self.reviewed))

    def test_new_indirect_call_on_the_capture_path(self):
        reviewed = json.loads((REPO / 'tools/himax/boot_first_reviewed_loops.json').read_text())['indirect']
        self.assertEqual(self.failures(audit.check_indirect, self.image, reviewed), [])
        image = self.mutated('^hx_lib_audio_stop$', 'jl_s\t[r0]')
        self.assertTrue(self.failures(audit.check_indirect, image, reviewed))

    def test_changed_model_arithmetic(self):
        name = r'MultiplyByQuantizedMultiplier\(long, long, int\)'
        image = self.mutated(name, replace=lambda t: t.replace('asl', 'asr'))
        self.assertTrue(self.failures(audit.check_semantics, image, self.original))

    def test_changed_numeric_constant_in_a_kernel(self):
        image = self.mutated('^mli_krn_conv2d_nhwc_sa8_sa8_sa32_k1x1_nopad$',
                             replace=lambda t: re.sub(r'0x[0-9a-f]{8}', '0x7fffffff', t, count=1))
        self.assertTrue(self.failures(audit.check_semantics, image, self.original))

    def test_additional_constructor(self):
        image = copy.deepcopy(self.image)
        start = image.by_name['__CTOR_LIST__'][0]
        extra = struct.pack('<I', image.by_name['hx_lib_audio_init'][0])
        read = image.read_bytes
        image.read_bytes = lambda a, n: extra if (a, n) == (start + 4, 4) else read(a, n)
        failed = self.failures(audit.check_startup, image, self.probe)
        self.assertIn('static constructors are the two reviewed ones', failed)

    def test_one_flipped_model_byte(self):
        manifest = json.loads((REPO / 'firmware/himax_arc/birdhouse/model_manifest.json').read_text())
        ld = (REPO / '.local-tools/source/firmware-seeed-grove-vision-ai/Synopsys_PA8535_EM9D_DFSS_SDK_3.3/'
              'app/scenario_app/edge_impulse_visionai/edge_impulse_visionai.ld')
        sections = audit.base.elf_sections(tool, str(self.elf))
        address = self.image.by_name['birdhouse::g_student_final_int8_model_data'][0]
        section = next(s for s in sections if s['addr'] <= address < s['addr'] + s['size'])
        with tempfile.TemporaryDirectory() as scratch:
            broken = Path(scratch) / 'broken.elf'
            shutil.copyfile(self.elf, broken)
            with open(broken, 'r+b') as handle:
                handle.seek(section['offset'] + address - section['addr'] + 1000)
                byte = handle.read(1)
                handle.seek(-1, 1)
                handle.write(bytes([byte[0] ^ 1]))
            for elf, expected in ((self.elf, []), (broken, ['model bytes in the ELF are the frozen model'])):
                self.assertEqual(self.failures(
                    lambda r, e=elf: audit.check_memory(tool, str(e), str(ld), manifest, r)), expected)


@unittest.skipUnless(os.environ.get('BH_BF_HOST'), 'set BH_BF_HOST to a built host-test directory (.../overlay)')
class RemovedSafeguards(unittest.TestCase):
    """Each safeguard is removed from a copy of one source file; the behaviour
    tests, relinked with it, must fail. Nothing in the repository is changed."""

    @classmethod
    def setUpClass(cls):
        cls.host = Path(os.environ['BH_BF_HOST']).resolve()
        ei = (REPO / '.local-tools/source/firmware-seeed-grove-vision-ai/Synopsys_PA8535_EM9D_DFSS_SDK_3.3/'
              'app/scenario_app/edge_impulse_visionai/ei-model')
        cls.flags = ['-std=c++11', '-O1', '-w', '-DTF_LITE_STATIC_MEMORY', '-DBIRDHOUSE_HOST_BUILD=1',
                     '-I' + str(REPO / 'firmware/himax_arc/birdhouse/tflm_overlay'), '-isystem', str(ei),
                     '-isystem', str(ei.parent), '-I' + str(REPO)]
        r = cls.host / 'repo/firmware'
        cls.objects = [r / (n + '.o') for n in (
            'himax_arc/tests/test_boot_first', 'himax_arc/tests/bf_fake_pdm', 'himax_arc/tests/fake_aud_lib',
            'himax_arc/boot_first/bf_transport', 'himax_arc/boot_first/bf_console',
            'himax_arc/boot_first/bf_pdm_guard', 'himax_arc/birdhouse/bh_capture', 'himax_arc/birdhouse/bh_diag',
            'himax_arc/birdhouse/bh_pdm_port', 'himax_arc/birdhouse/bh_runtime', 'preprocess/audio_preprocess',
            'preprocess/mel_filterbank', 'model/student_final_int8_model_data', 'himax_arc/birdhouse/bh_model')]
        for path in cls.objects + [cls.host / 'libtflm.a']:
            assert path.is_file(), 'build the host tests first: %s' % path

    def run_with(self, source, old, new, scratch):
        path = BF / source
        text = path.read_text()
        self.assertEqual(text.count(old), 1, '%s: %r' % (source, old))
        mutated = Path(scratch) / source
        mutated.write_text(text.replace(old, new))
        obj = Path(scratch) / (mutated.stem + '.o')
        subprocess.run(['g++', *self.flags, '-I' + str(BF), '-c', str(mutated), '-o', str(obj)],
                       check=True, capture_output=True, timeout=120)
        objects = [obj if o.name == obj.name else o for o in self.objects]
        self.assertIn(obj, objects)
        exe = Path(scratch) / 'mutant'
        subprocess.run(['g++', '-o', str(exe), *map(str, objects), str(self.host / 'libtflm.a'), '-lm'],
                       check=True, capture_output=True, timeout=120)
        try:
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
        except subprocess.TimeoutExpired:
            return None

    def check(self, source, old, new, case):
        with tempfile.TemporaryDirectory() as scratch:
            result = self.run_with(source, old, new, scratch)
        self.assertIsNotNone(result, 'mutant did not finish')
        self.assertNotEqual(result.returncode, 0, 'survived: %r -> %r' % (old, new))
        failed_in, current = set(), None
        for line in result.stdout.splitlines() + result.stderr.splitlines():
            if line.startswith('[case] '):
                current = line[7:]
            elif 'CHECK FAILED' in line:
                failed_in.add(current)
        if result.returncode > 0:
            self.assertTrue(any(c and case in c for c in failed_in), (case, sorted(filter(None, failed_in))))

    def test_unmodified_sources_pass(self):
        with tempfile.TemporaryDirectory() as scratch:
            result = self.run_with('bf_pdm_guard.cc', 'namespace bf {\nnamespace {\n',
                                   'namespace bf {\nnamespace {\n', scratch)
        self.assertEqual(result.returncode, 0, result.stdout[-2000:])

    def test_late_completion_reaches_the_rearming_callback(self):
        self.check('bf_pdm_guard.cc', ' || bh_port_pdm_faulted()', '', 'late completion')

    def test_vendor_error_callback_installed(self):
        # The one-shot check then refuses the driver: no run starts at all.
        self.check('bf_pdm_guard.cc', 'guarded.pdm_err_cb = bf::ErrorGuard;', '', 'complete gated run')

    def test_error_interrupt_does_not_fail_the_capture(self):
        self.check('bf_pdm_guard.cc', 'bh_port_on_pdm_reinit();  // fails an attached capture permanently', '',
                   'PDM error interrupt')

    def test_ready_wait_without_time_limit(self):
        self.check('bf_pdm_guard.cc', 'if (ticks >= bf::kPdmReadyTickLimit) break;', '', 'time limit')

    def test_failed_driver_left_open(self):
        self.check('bf_pdm_guard.cc', 'pdm_rx_handles[0] != nullptr) io_pdm_rx_close(0);',
                   'false) io_pdm_rx_close(0);', 'library failure after open')

    def test_table_not_checked(self):
        self.check('bf_pdm_guard.cc', 'if (!TableMatches() || pdm_rx_handles[0] != nullptr) {',
                   'if (false) {', 'unexpected driver table')

    def test_run_without_identity(self):
        self.check('bf_console.cc', 'if (!g_gate.identity_served) {\n    refused', 'if (false) {\n    refused',
                   'capture gate')

    def test_run_without_arming(self):
        self.check('bf_console.cc', '} else if (!g_gate.armed) {', '} else if (false) {', 'capture gate')

    def test_second_attempt_allowed(self):
        self.check('bf_console.cc', 'g_gate.run_attempted || Active()', 'Active()', 'ready bit stuck')

    def test_arm_before_identity(self):
        self.check('bf_console.cc', 'if (!g_gate.identity_served) {\n    rc = -3;\n  } else if (ok) {',
                   'if (ok) {', 'capture gate')

    def test_identity_counted_despite_transmit_failure(self):
        self.check('bf_console.cc', 'if (!TxFaulted() && TxTruncatedLines() == cut_before) g_gate',
                   'g_gate', 'transmit fails')

    def test_identity_that_initialises_the_pdm(self):
        self.check('bf_console.cc', '  const uint32_t cut_before = TxTruncatedLines();\n',
                   '  const uint32_t cut_before = TxTruncatedLines();\n  PdmInitOnce();\n', 'identity request')

    def test_transmit_fault_not_sticky(self):
        self.check('bf_transport.cc', 'if (g_tx_fault) return false;\n  for (size_t i',
                   'for (size_t i', 'transmit expands newlines')

    def test_receive_gap_not_marked(self):
        self.check('bf_transport.cc', 'bad || g_gap ? kBadByte : 0', 'bad ? kBadByte : 0', 'receive overflow')

    def test_changed_threshold_does_not_compile(self):
        with tempfile.TemporaryDirectory() as scratch:
            with self.assertRaises(subprocess.CalledProcessError) as caught:
                self.run_with('bf_console.cc', 'birdhouse::kModelBirdThreshold == 0.673462986946106f',
                              'birdhouse::kModelBirdThreshold == 0.5f', scratch)
        self.assertIn(b'identity text disagrees', caught.exception.stderr)


def owner_plan():
    """Build id and expected identity lines of the published owner command."""
    text = (REPO / 'docs/research/birdhouse_v1_boot_first_20261207/NEXT_OWNER_TEST.md').read_text()
    command = re.search(r'```powershell\n([^\n]+)', text).group(1)
    need = re.search(r'\$need=@\((.*?)\); \$miss=', command).group(1)
    return re.search(r"\$id='([^']+)'", command).group(1), re.findall(r"'([^']*)'", need)


class OwnerPlan(unittest.TestCase):
    @unittest.skipUnless(os.environ.get('BH_BF_HOST'), 'set BH_BF_HOST')
    def test_expected_lines_are_what_the_console_prints(self):
        exe = Path(os.environ['BH_BF_HOST']).resolve() / 'test_boot_first'
        output = subprocess.run([str(exe)], capture_output=True, text=True, timeout=300, check=True).stdout
        block = output[output.index('BIRDHOUSE INFO BEGIN'):]
        printed = block[:block.index('BIRDHOUSE INFO END proto=bf1') + 28].splitlines()
        build, expected = owner_plan()
        digest = next(l for l in expected if ' source_sha256=' in l).split('source_sha256=')[1]
        # The host build has its own build name and platform line only.
        printed = [l.replace('BHF1-HOSTTEST', build).replace('host-test-build', digest)
                   for l in printed if not l.startswith('BIRDHOUSE INFO platform=')]
        self.assertEqual(printed, expected)

    @unittest.skipUnless(os.environ.get('BH_BF_BUILD'), 'set BH_BF_BUILD')
    def test_published_identity_is_the_built_one(self):
        header = (Path(os.environ['BH_BF_BUILD']) / 'birdhouse/bf_build_id.h').read_text()
        built = dict(re.findall(r'#define (BF_\w+) "([^"]+)"', header))
        build, expected = owner_plan()
        self.assertEqual(build, built['BF_BUILD_ID'])
        self.assertIn('BIRDHOUSE INFO build=%s profile=boot-first source_sha256=%s'
                      % (build, built['BF_SOURCE_SHA256']), expected)


if __name__ == '__main__':
    unittest.main()
