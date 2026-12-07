#!/usr/bin/env python3
"""Provenance and negative controls of the model-init recovery profile (offline).

Source tests always run. Binary tests need a build and the preserved reference
ELFs: set BH_MI_BUILD to an sdk_make.sh BH_MODEL_INIT=1 output directory, and
BH_MI_MACROS to the macro dump of the profile (bh_tflm_config) for the operator
tests. The owner-plan tests also need BH_MI_HOST, a built host-test directory
(.../overlay-modelfix or .../overlay-arcmock-modelfix).
"""
import copy
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'tools/himax'))
import boot_first_audit as bf  # noqa: E402
import model_init_audit as audit  # noqa: E402

MI = REPO / 'firmware/himax_arc/model_init'
DOCS = REPO / 'docs/research/birdhouse_v1_model_init_fable52_20261207'
MODEL_SHA = '9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55'
TOOLS_BIN = REPO / '.local-tools/toolchains/arc_gnu_ei_prebuilt_minimal_elf32_le_linux_install/bin'
PORT = REPO / '.local-tools/port-himax'
ELF = 'obj_socket_24/gnu_arcem9d_wei_r16/WEI_FW_gnu_arcem9d_wei_r16.elf'
INSTALLED = PORT / 'boot-first-20261207-OFFLINE_ONLY/arc-s1' / ELF
ORIGINAL = PORT / 'pdm-quiescence-diagnostic-20261113-OFFLINE_ONLY/arc' / ELF
PROBE = PORT / 'postflash-20261205-OFFLINE_ONLY/arc-final' / ELF
KERNEL_SRC = REPO / ('.local-tools/source/firmware-seeed-grove-vision-ai/Synopsys_PA8535_EM9D_DFSS_SDK_3.3/app/'
                     'scenario_app/edge_impulse_visionai/ei-model/edge-impulse-sdk/tensorflow/lite/micro/kernels')
REVIEWED = json.loads((REPO / 'tools/himax' / audit.REVIEWED_FILE).read_text())

SELFTEST_ALL = '__wrap__ZN2bh23RuntimeSelfTestModelAllEv'
LED = '__wrap__ZN2bf5LedOnENS_7OpticalEm'
CONV_EVAL = r'bh::mi::\(anonymous namespace\)::ConvEval\('


def tool(name):
    return str(TOOLS_BIN / ('arc-elf32-' + name))


def firmware_view(text):
    """The source without what only a host build compiles."""
    out, stack = [], []  # [host-only block, past its #else]
    for line in text.splitlines():
        stripped = line.strip()
        if stripped.startswith('#if'):
            stack.append([stripped == '#if defined(BIRDHOUSE_HOST_BUILD)', False])
        elif stripped.startswith('#else') and stack:
            stack[-1][1] = True
        elif stripped.startswith('#endif') and stack:
            stack.pop()
        elif not any(host and not past_else for host, past_else in stack):
            out.append(line)
    return '\n'.join(out)


class Sources(unittest.TestCase):
    def test_operator_contract_equals_the_manifest(self):
        text = (MI / 'mi_model.cc').read_text()
        table = text[text.index('const Contract kContract[kKinds] = {'):]
        table = table[:table.index('};')]
        entries = re.findall(r'\{tflite::BuiltinOperator_(\w+), (\d+), "(\w+)", tflite::Parse\w+\}', table)
        self.assertEqual(len(entries), 5)
        for code, _, name in entries:
            self.assertEqual(code, name)
        manifest = json.loads((REPO / 'firmware/himax_arc/birdhouse/model_manifest.json').read_text())
        self.assertEqual(manifest['sha256'], MODEL_SHA)
        used = {(op['op'], op['version']) for op in manifest['operators']}
        self.assertEqual({(name, int(version)) for _, version, name in entries}, used)
        limit = int(re.search(r'const int kMaxNodes = (\d+);', text).group(1))
        self.assertEqual(len(manifest['operators']), 15)
        self.assertLessEqual(len(manifest['operators']), limit)

    def test_link_names_agree(self):
        make = (MI / 'model_init.mk').read_text()
        wrapped = re.findall(r'^LINK_OPT \+= -Wl,--wrap=(\S+)$', make, flags=re.M)
        self.assertEqual(sorted('__wrap_' + name for name in wrapped), sorted(audit.WRAPS))
        gate = (MI / 'mi_gate.cc').read_text()
        defined = re.findall(r'#define MI_SYM_\w+ "(\w+)"', gate)
        host_only = {'_ZN2bf5LedOnENS_7OpticalEj'}
        self.assertEqual(sorted(set(defined) - host_only), sorted(wrapped))
        if os.path.isfile(tool('c++filt')):
            for name in wrapped:
                plain = subprocess.run([tool('c++filt'), name], capture_output=True, text=True, check=True).stdout
                self.assertEqual(plain.strip(), audit.WRAPS['__wrap_' + name])

    def test_replaced_object_and_link_position(self):
        make = (MI / 'model_init.mk').read_text()
        self.assertIn('bh_model.o', make)
        self.assertRegex(make, r'override SCENARIO_APP_OBJS := \$\(SCENARIO_APP_OBJS\) \$\(MI_MODEL_OBJS\)')

    def test_new_sources_are_not_ignored(self):
        paths = sorted(MI.iterdir()) + [REPO / 'tools/himax/model_init_audit.py',
                                        REPO / 'tools/himax' / audit.REVIEWED_FILE, Path(__file__)]
        for path in paths:
            code = subprocess.run(['git', '-C', str(REPO), 'check-ignore', '-q', str(path)]).returncode
            self.assertEqual(code, 1, 'ignored by git: ' + path.name)

    def test_wrapper_mode_rejects_other_targets(self):
        script = str(REPO / 'tools/himax/sdk_make.sh')
        with tempfile.TemporaryDirectory() as scratch:
            out = os.path.join(scratch, 'unused')
            for extra in ('flash', 'clean', 'APPL_OBJS=x', 'BH_UART_PROBE=1', 'BH_BOOT_PROBE=1', 'BH_BOOT_FIRST=1',
                          'BH_LINK=0', 'BH_TFLM_OVERLAY=0', 'BH_STACK_USAGE=0', 'LINK_OPT=x'):
                result = subprocess.run([script, out, 'BH_MODEL_INIT=1', extra], capture_output=True, timeout=60)
                self.assertNotEqual(result.returncode, 0, extra)
            self.assertFalse(os.path.exists(os.path.join(out, 'obj_socket_24')))

    def test_self_test_is_exact(self):
        self.assertIn('const int kSelfTestTolerance = 0;', (MI / 'mi_gate.h').read_text())

    def test_firmware_registers_no_vendor_convolution_or_scratch(self):
        for name in ('mi_model.cc', 'mi_kernels.cc', 'mi_gate.cc'):
            text = (MI / name).read_text()
            firmware = firmware_view(text)
            self.assertNotIn('ModelTest', firmware, name)
            self.assertNotIn('g_test_', firmware, name)
            for word in ('Register_CONV_2D', 'Register_DEPTHWISE_CONV_2D', 'Register_FULLY_CONNECTED', 'mli_',
                         'scratch_buf', 'arc_scratch'):
                self.assertNotIn(word, firmware, name + ': ' + word)
        self.assertIn('Register_CONV_2D', (MI / 'mi_model.cc').read_text(), 'the host-only what-if is gone')

    def test_no_arena_enlargement_or_threshold_change(self):
        config = (REPO / 'firmware/himax_arc/birdhouse/bh_config.h').read_text()
        self.assertRegex(config, r'constexpr size_t kArenaBytes = 256 \* 1024;')
        status = subprocess.run(['git', '-C', str(REPO), 'status', '--porcelain', '--',
                                 'firmware/himax_arc/birdhouse', 'firmware/himax_arc/boot_first', 'firmware/model'],
                                capture_output=True, text=True, check=True).stdout
        self.assertEqual(status, '', 'earlier firmware sources are modified')
        base = subprocess.run(['git', '-C', str(REPO), 'diff', '--stat', '4c51357c6e9d914dd3e7aef5014d4c6c69d76efd',
                               '--', 'firmware/himax_arc/birdhouse', 'firmware/himax_arc/boot_first',
                               'firmware/model'], capture_output=True, text=True, check=True).stdout
        self.assertEqual(base, '', 'earlier firmware sources differ from the frozen failure commit')

    def test_reviewed_lists_are_consistent(self):
        touched = set(REVIEWED['changed']) | set(REVIEWED['added'])
        self.assertTrue(set(REVIEWED['retargeted']) <= set(REVIEWED['changed']))
        self.assertTrue(set(REVIEWED['loops']) <= touched)
        self.assertTrue(set(REVIEWED['indirect']) <= touched)
        self.assertEqual(set(REVIEWED['loops']), set(REVIEWED['bounds']))
        self.assertEqual(set(REVIEWED['indirect']), set(REVIEWED['indirect_notes']))
        self.assertTrue(set(audit.WRAPS) <= set(REVIEWED['added']))
        self.assertFalse([n for n in REVIEWED['added'] if re.search(audit.VENDOR_KERNEL, n)])
        self.assertTrue([n for n in REVIEWED['removed'] if n.startswith('mli_krn_')])

    def test_package_content(self):
        import package_offline as pkg
        good = b'\0'.join((b'BIRDHOUSE MODELTEST verdict=%s', b'BIRDHOUSE MODELDIAG stage=%s',
                           b'BIRDHOUSE MODELDIAG arena size=%lu',
                           b'BIRDHOUSE INFO guard=model-init kernels=reference stage=%s'))
        ok = lambda app: all(x for _, x in pkg.model_init_checks(app))
        self.assertTrue(ok(good))
        self.assertFalse(ok(good.replace(b'MODELTEST', b'')))
        self.assertFalse(ok(good.replace(b'kernels=reference', b'kernels=vendor')))
        self.assertFalse(ok(b'BIRDHOUSE INFO BEGIN proto=bf1'), 'the installed image is not this profile')


@unittest.skipUnless(os.environ.get('BH_MI_BUILD'), 'set BH_MI_BUILD to a model-init build directory')
class Binary(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = Path(os.environ['BH_MI_BUILD']).resolve()
        cls.image = bf.load_image(tool, str(cls.build / ELF))
        cls.installed = bf.load_image(tool, str(INSTALLED))
        cls.original = bf.load_image(tool, str(ORIGINAL))
        cls.profile = audit.profile_functions(tool, str(cls.build), cls.image)

    def failures(self, check, *arguments):
        report = bf.Report()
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
            return image
        for index, (address, text) in enumerate(entry['lines']):
            new = replace(text)
            if new != text:
                entry['lines'][index] = (address, new)
                return image
        self.fail('nothing to replace in ' + names[0])

    def model_only(self, image):
        return self.failures(audit.check_model_only, image, self.profile)

    def test_unmodified_image_passes(self):
        for check, args in ((audit.check_delta, (self.image, self.installed, REVIEWED)),
                            (audit.check_original, (self.image, self.original, REVIEWED)),
                            (audit.check_kernels, (self.image,)), (audit.check_gate, (self.image,)),
                            (audit.check_model_only, (self.image, self.profile)),
                            (audit.check_new_loops, (self.image, REVIEWED))):
            self.assertEqual(self.failures(check, *args), [], check.__name__)

    def test_the_installed_image_is_rejected(self):
        self.assertTrue(self.failures(audit.check_kernels, self.installed))
        self.assertTrue(self.failures(audit.check_gate, self.installed))
        self.assertTrue(self.failures(audit.check_delta, self.installed, self.installed, REVIEWED))

    def test_host_hooks_are_not_in_the_firmware(self):
        names = [s[3] for s in self.image.symbols if re.search(r'ModelTest[A-Z]|GateTestReset|g_test_', s[3])]
        self.assertEqual(names, [])

    def test_self_test_that_starts_audio(self):
        image = self.mutated('^%s$' % SELFTEST_ALL, 'call hx_lib_audio_init')
        self.assertIn('the self-test commands reach no audio, PDM or DMA function', self.model_only(image))

    def test_kernel_that_touches_the_pdm(self):
        image = self.mutated(CONV_EVAL, 'call hx_drv_pdm_init')
        self.assertIn('wrapper, gate, kernels and every TFLite Micro function reach no audio, PDM or DMA function',
                      self.model_only(image))

    def test_interrupt_that_enters_the_profile(self):
        image = self.mutated(r'::RxGuard\(', 'call bh::mi::ModelDiagPrint()')
        failed = self.model_only(image)
        self.assertIn('the interrupt path reaches no function of this profile', failed)
        self.assertIn('the capture path reaches no function of this profile', failed)

    def test_interrupt_that_prints(self):
        image = self.mutated(r'::RxGuard\(', 'call bh_port_printf(char const*, ...)')
        self.assertIn('interrupt code reaches no transmit function', self.model_only(image))

    def test_identity_that_brings_the_model_up(self):
        image = self.mutated('^__wrap__ZN2bh16RuntimePrintInfoEv$', 'call bh::RuntimeEnsureModel()')
        self.assertIn('the LED and identity interposers reach no audio or model initialisation',
                      self.model_only(image))

    def test_led_that_brings_the_model_up(self):
        image = self.mutated('^%s$' % LED, 'call bh::RuntimeEnsureModel()')
        self.assertIn('the LED and identity interposers reach no audio or model initialisation',
                      self.model_only(image))

    def test_self_test_that_bypasses_the_gate(self):
        image = self.mutated(r'^bf::ConsolePoll\(\)$', 'call bh::RuntimeSelfTestModelAll()')
        self.assertIn('only the gate calls bh::RuntimeSelfTestModelAll()', self.failures(audit.check_gate, image))
        self.assertIn('bf::ConsolePoll() differs from the installed image only in the interposed call',
                      self.failures(audit.check_delta, image, self.installed, REVIEWED))

    def test_gate_called_from_another_place(self):
        image = self.mutated(r'^bh::RuntimePoll\(\)$', 'call ' + SELFTEST_ALL)
        self.assertIn('the gate for bh::RuntimeSelfTestModelAll() is called from the reviewed place',
                      self.failures(audit.check_gate, image))

    def test_linked_mli_kernel(self):
        image = copy.deepcopy(self.image)
        entry = dict(image.functions['bf_red'], name='mli_krn_conv2d_nhwc_sa8_sa8_sa32')
        image.functions[entry['name']] = entry
        image.copies[entry['name']] = [entry]
        self.assertIn('no MLI function and no vendor ARC kernel variant is linked',
                      self.failures(audit.check_kernels, image))

    def test_linked_vendor_registration(self):
        image = copy.deepcopy(self.image)
        entry = dict(image.functions['bf_red'], name='tflite::Register_CONV_2D()')
        image.functions[entry['name']] = entry
        image.copies[entry['name']] = [entry]
        self.assertIn('the only SDK kernel registrations linked are MEAN and LOGISTIC',
                      self.failures(audit.check_kernels, image))

    def test_code_that_uses_a_scratch_bank(self):
        address = self.image.by_name[audit.SCRATCH_BANKS[0]][0]
        image = self.mutated(CONV_EVAL, 'mov\tr0,0x%x' % address)
        self.assertIn('no code refers to scratch_mem_x', self.failures(audit.check_kernels, image))

    def test_new_loop_in_a_kernel(self):
        image = copy.deepcopy(self.image)
        name = next(n for n in image.functions if re.search(r'bh::mi::\(anonymous namespace\)::ConvPrepare\(', n))
        entry = image.functions[name]
        first = entry['start']
        entry['lines'].insert(0, (first - 2, 'breq_s\tr0,0,0\t;%x <%s>' % (first - 2, name)))
        self.assertIn('cycles of the changed and added functions equal the reviewed inventory',
                      self.failures(audit.check_new_loops, image, REVIEWED))

    def test_new_indirect_call_in_the_wrapper(self):
        image = self.mutated(r'^bh::ModelInvoke\(\)$', 'jl_s\t[r0]')
        self.assertIn('register-indirect transfers of the changed and added functions equal the reviewed inventory',
                      self.failures(audit.check_new_loops, image, REVIEWED))

    def test_changed_arithmetic_in_shared_code(self):
        image = self.mutated(r'MultiplyByQuantizedMultiplier\(long, long, int\)',
                             replace=lambda t: t.replace('asl', 'asr'))
        self.assertIn('functions changed against the installed image are the reviewed list',
                      self.failures(audit.check_delta, image, self.installed, REVIEWED))
        self.assertTrue(self.failures(audit.check_original, image, self.original, REVIEWED))

    def test_changed_capture_code(self):
        image = self.mutated(r'bh::Capture::OnBlocks\(', replace=lambda t: t.replace('add', 'sub', 1))
        self.assertIn('functions changed against the installed image are the reviewed list',
                      self.failures(audit.check_delta, image, self.installed, REVIEWED))

    def test_changed_console_beyond_the_interposed_call(self):
        image = self.mutated(r'^bf::ConsolePoll\(\)$', replace=lambda t: t.replace('mov_s', 'add_s', 1))
        self.assertIn('bf::ConsolePoll() differs from the installed image only in the interposed call',
                      self.failures(audit.check_delta, image, self.installed, REVIEWED))

    def test_another_function_added(self):
        image = copy.deepcopy(self.image)
        entry = dict(image.functions['bf_red'], name='bh::mi::Extra()')
        image.functions[entry['name']] = entry
        image.copies[entry['name']] = [entry]
        self.assertIn('functions added against the installed image are the reviewed list',
                      self.failures(audit.check_delta, image, self.installed, REVIEWED))

    def test_another_comparison_base(self):
        self.assertTrue(self.failures(audit.check_delta, self.image, self.original, REVIEWED))


@unittest.skipUnless(os.environ.get('BH_MI_BUILD') and os.environ.get('BH_MI_MACROS'),
                     'set BH_MI_BUILD and BH_MI_MACROS (macro dump of the profile)')
class Operators(unittest.TestCase):
    CONV = audit.FIRST_PARTY['CONV_2D'][1]

    @classmethod
    def setUpClass(cls):
        cls.build = Path(os.environ['BH_MI_BUILD']).resolve()
        cls.elf = cls.build / ELF
        cls.image = bf.load_image(tool, str(cls.elf))
        cls.manifest = json.loads((REPO / 'firmware/himax_arc/birdhouse/model_manifest.json').read_text())
        cls.macros = Path(os.environ['BH_MI_MACROS']).resolve()

    def failures(self, image=None, manifest=None, macros=None):
        report = bf.Report()
        audit.check_operators(image or self.image, manifest or self.manifest, str(KERNEL_SRC),
                              str(macros or self.macros), str(self.elf.parent), str(self.elf), str(TOOLS_BIN),
                              report)
        return [c['check'] for c in report.checks if c['status'] == 'FAIL']

    def test_unmodified_build_passes(self):
        self.assertEqual(self.failures(), [])

    def test_stubbed_first_party_kernel(self):
        image = copy.deepcopy(self.image)
        entry = image.functions[self.CONV]
        entry['lines'] = [(entry['start'], 'mov_s\tr0,1'), (entry['start'] + 2, 'j_s\t[blink]')]
        entry['tables'] = {}
        self.assertIn('CONV_2D: Eval is not a stub (loops over the tensors, SDK fixed-point rounding)',
                      self.failures(image))

    def test_kernel_handed_out_elsewhere(self):
        image = copy.deepcopy(self.image)
        entry = image.functions['bf_red']
        entry['lines'].insert(0, (entry['start'] - 4, 'mov\tr0,0x%x' % image.by_name[self.CONV][0]))
        self.assertIn('CONV_2D: Eval is handed out by its registration only', self.failures(image))

    def test_operator_outside_the_contract(self):
        manifest = copy.deepcopy(self.manifest)
        manifest['operators'][14]['op'] = 'SOFTMAX'
        self.assertIn('every operator of the model is first-party here or kept from the SDK',
                      self.failures(manifest=manifest))

    def test_dilated_convolution(self):
        manifest = copy.deepcopy(self.manifest)
        options = next(v for v in manifest['operators'][0].values() if isinstance(v, dict) and 'dilationWFactor' in v)
        options['dilationWFactor'] = 2
        self.assertTrue(self.failures(manifest=manifest))

    def test_disabled_data_type(self):
        with tempfile.TemporaryDirectory() as scratch:
            macros = Path(scratch) / 'macros'
            macros.write_text(self.macros.read_text() + '#define EI_TFLITE_DISABLE_CONV_2D_IN_I8 1\n')
            self.assertIn('configuration: CONV_2D: EI_TFLITE_DISABLE_CONV_2D_IN_I8 is not set',
                          self.failures(macros=macros))

    def test_stripped_reference_code(self):
        with tempfile.TemporaryDirectory() as scratch:
            macros = Path(scratch) / 'macros'
            macros.write_text(self.macros.read_text() + '#define TF_LITE_STRIP_REFERENCE_IMPL 1\n')
            self.assertTrue(self.failures(macros=macros))


def expected_block(name):
    """Lines of the fenced block that follows `<!-- expected:NAME -->` in the owner plan."""
    text = (DOCS / 'NEXT_OWNER_TEST.md').read_text()
    block = text[text.index('<!-- expected:%s -->' % name):]
    block = block[block.index('```text\n') + 8:]
    return block[:block.index('```')].splitlines()


def matches(expected, printed):
    """`<n>` in an expected line stands for one unsigned number."""
    pattern = re.escape(expected).replace(re.escape('<n>'), r'\d+')
    return re.fullmatch(pattern, printed) is not None


@unittest.skipUnless(DOCS.joinpath('NEXT_OWNER_TEST.md').is_file(), 'the owner plan is not written yet')
class OwnerPlan(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.output = None
        if os.environ.get('BH_MI_HOST'):
            exe = Path(os.environ['BH_MI_HOST']).resolve() / 'test_model_gate'
            cls.output = subprocess.run([str(exe)], capture_output=True, text=True, timeout=600,
                                        check=True).stdout
        cls.built = None
        if os.environ.get('BH_MI_BUILD'):
            header = (Path(os.environ['BH_MI_BUILD']) / 'birdhouse/bf_build_id.h').read_text()
            cls.built = dict(re.findall(r'#define (BF_\w+) "([^"]+)"', header))

    def frames(self):
        """Identity replies printed by the host test, in order."""
        parts = self.output.split('BIRDHOUSE INFO BEGIN proto=bf1\n')[1:]
        return [['BIRDHOUSE INFO BEGIN proto=bf1'] +
                part[:part.index('BIRDHOUSE INFO END proto=bf1') + 28].splitlines() for part in parts]

    def compare_identity(self, expected, printed):
        build = next(l for l in expected if ' source_sha256=' in l)
        name, digest = re.search(r'build=(\S+) profile=boot-first source_sha256=(\S+)', build).groups()
        # The host build has its own build name and platform line only.
        printed = [l.replace('BHF1-HOSTTEST', name).replace('host-test-build', digest)
                   for l in printed if not l.startswith('BIRDHOUSE INFO platform=')]
        platform = [l for l in expected if l.startswith('BIRDHOUSE INFO platform=')]
        self.assertEqual(len(platform), 1)
        rest = [l for l in expected if not l.startswith('BIRDHOUSE INFO platform=')]
        self.assertEqual(len(rest), len(printed))
        for want, got in zip(rest, printed):
            self.assertTrue(matches(want, got), '%r != %r' % (want, got))

    @unittest.skipUnless(os.environ.get('BH_MI_HOST'), 'set BH_MI_HOST')
    def test_identity_lines_are_what_the_console_prints(self):
        frames = self.frames()
        self.compare_identity(expected_block('identity'), frames[0])
        self.compare_identity(expected_block('identity-after'), frames[1])

    @unittest.skipUnless(os.environ.get('BH_MI_HOST'), 'set BH_MI_HOST')
    def test_self_test_lines_are_what_the_console_prints(self):
        start = self.output.index('[case] AT+BIRDSELFTEST: bring-up, eight frozen inputs, exact outputs, PASS\n')
        block = self.output[self.output.index('\n', start) + 1:]
        printed = block[:block.index('[case]')].splitlines()
        expected = expected_block('selftest')
        self.assertEqual(len(expected), len(printed))
        for want, got in zip(expected, printed):
            self.assertTrue(matches(want, got), '%r != %r' % (want, got))
        self.assertEqual(sum('verdict=EXACT' in l and ' step=' in l for l in expected), 8)
        self.assertIn('max_abs_diff=0 tolerance=0', expected[-1])

    @unittest.skipUnless(os.environ.get('BH_MI_BUILD'), 'set BH_MI_BUILD')
    def test_published_identity_is_the_built_one(self):
        for name in ('identity', 'identity-after'):
            expected = expected_block(name)
            self.assertIn('BIRDHOUSE INFO build=%s profile=boot-first source_sha256=%s'
                          % (self.built['BF_BUILD_ID'], self.built['BF_SOURCE_SHA256']), expected)
        summary = json.loads((DOCS / 'results/summary.json').read_text())
        self.assertEqual(summary['candidate']['build_id'], self.built['BF_BUILD_ID'])

    @unittest.skipUnless(os.environ.get('BH_MI_BUILD'), 'set BH_MI_BUILD')
    def test_published_platform_line_is_the_linked_one(self):
        image = bf.load_image(tool, str(Path(os.environ['BH_MI_BUILD']) / ELF))
        heap = image.by_name['_e_heap'][0] - image.by_name['_f_heap'][0]
        stack = image.by_name['_e_stack'][0] - image.by_name['_e_heap'][0]
        line = ('BIRDHOUSE INFO platform=himax-boot-first stack_size=%d stack_painted=1 stack_peak=<n> '
                'heap_size=%d' % (stack, heap))
        for name in ('identity', 'identity-after'):
            self.assertIn(line, expected_block(name))

    def test_plan_names_no_capture_command(self):
        text = (DOCS / 'NEXT_OWNER_TEST.md').read_text()
        sent = re.findall(r'\*\*Send\*\* `([^`]+)`', text)
        self.assertEqual(sent, ['AT+BIRDINFO?', 'AT+BIRDSELFTEST', 'AT+BIRDINFO?'])
        for script in ('```powershell', 'System.IO.Ports', 'New-Object'):
            self.assertNotIn(script, text)


if __name__ == '__main__':
    unittest.main()
