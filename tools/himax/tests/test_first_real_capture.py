#!/usr/bin/env python3
"""The post-self-test capture protocol against the frozen sources (offline).

The owner compares board replies with the protocol text by eye, and gets one
attempt. A wrong expected line would either waste it or let a wrong state pass.

Always: sources, documents and summary.

BH_FRC_HOST=<dir>       a host build directory holding test_first_real_capture
                        (.../overlay-modelfix, or an arcmock or sanitizer
                        variant). The program is run once; the expected blocks
                        of the protocol are compared with what it prints.
BH_FRC_REFERENCE=1      with BH_FRC_HOST: rebuild the synthetic audio by rule,
                        and compare features and outputs with librosa and the
                        TensorFlow reference kernels. Needs numpy, librosa and
                        tensorflow in the running interpreter.

Nothing here talks to a board, a serial port or a microphone.
"""
import hashlib
import json
import math
import os
import re
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
DOCS = REPO / 'docs/research/birdhouse_v1_first_real_audio_capture_20261208'
EARLIER = REPO / 'docs/research/birdhouse_v1_model_init_fable52_20261207'
PLAN = DOCS / 'NEXT_OWNER_CAPTURE.md'
BUILD = 'BHF1-2bd9272eea95ad35'
DIGEST = '2bd9272eea95ad35c4feaf5c444d8d873114fc40d869c6cbf59c1df5a361fbaa'
BOARD_ARENA_USED = '147404'          # owner-reported on 2026-12-08
STEP8_FEATURE_CRC = '0605df04'       # the synthetic input the self-test leaves behind
SILENCE_FEATURE_CRC = '82645b85'     # 9,960 features at the lowest value
PLATFORM = 'BIRDHOUSE INFO platform='
PRIVATE = REPO / '.local-tools/port-himax/model-init-fable52-20261207-OFFLINE_ONLY'
DOCUMENTS = ('BASELINE_AND_READINESS.md', 'POST_SELFTEST_CAPTURE_CONTRACT.md', 'OFFLINE_VALIDATION.md',
             'NEXT_OWNER_CAPTURE.md', 'RESULT_INTERPRETATION.md', 'results/summary.json')
BLOCKS = ('identity-before', 'arm', 'run', 'report', 'dma', 'identity-after')
PLACEHOLDERS = (('<n>', r'\d+', '1'), ('<i>', r'-?\d+', '-1'), ('<hex>', r'[0-9a-f]+', '1f'))
MELS, FRAMES, SAMPLES = 40, 249, 80000


def expected_block(name, path=PLAN):
    """Lines of the fenced block that follows `<!-- expected:NAME -->`."""
    text = path.read_text()
    block = text[text.index('<!-- expected:%s -->' % name):]
    block = block[block.index('```text\n') + 8:]
    return block[:block.index('```')].splitlines()


def pattern(expected):
    """An expected line as a regular expression; see the protocol for the placeholders."""
    out = re.escape(expected)
    for token, regex, _ in PLACEHOLDERS:
        out = out.replace(re.escape(token), regex)
    return re.sub(r'<((?:[A-Z_\\-]+\\\|)+[A-Z_\\-]+)>', lambda m: '(?:%s)' % m.group(1).replace('\\|', '|'), out)


def matches(expected, printed):
    return re.fullmatch(pattern(expected), printed) is not None


def concrete(expected):
    """One line the expected text allows."""
    for token, _, sample in PLACEHOLDERS:
        expected = expected.replace(token, sample)
    return re.sub(r'<([A-Z_-]+)(?:\|[A-Z_-]+)+>', r'\1', expected)


def source_formats():
    """Every BIRDHOUSE printf format of the reporting sources, as regular expressions."""
    found = []
    for name in ('boot_first/bf_console.cc', 'boot_first/bf_board.cc', 'birdhouse/bh_runtime.cc',
                 'birdhouse/bh_pdm_port.cc', 'model_init/mi_gate.cc', 'model_init/mi_model.cc'):
        source = (REPO / 'firmware/himax_arc' / name).read_text()
        source = re.sub(r'"\s*\n\s*"', '', source)  # join adjacent literals
        for literal in re.findall(r'"(BIRDHOUSE [^"]*)"', source):
            pieces = re.split(r'%0?8?l?[dusx]', literal.replace('\\n', ''))
            found.append(re.compile('.*?'.join(map(re.escape, pieces))))
    return found


def source_digest():
    """The build-identity recipe of tools/himax/sdk_make.sh with BH_MODEL_INIT=1."""
    roots = ('firmware/himax_arc/birdhouse', 'firmware/himax_arc/boot_first', 'firmware/preprocess',
             'firmware/model', 'firmware/inference/testdata', 'firmware/himax_arc/model_init')
    names = sorted((p.relative_to(REPO).as_posix() for root in roots for p in (REPO / root).rglob('*')
                    if p.is_file() and p.suffix in ('.c', '.cc', '.h', '.mk')), key=str.encode)
    listing = ''.join('%s  %s\n' % (hashlib.sha256((REPO / n).read_bytes()).hexdigest(), n) for n in names)
    return hashlib.sha256(listing.encode()).hexdigest()


def c_array(path, name, number):
    text = (REPO / path).read_text()
    body = text[text.index('{', text.index(name)) + 1:text.index('};')]
    return re.findall(number, body)


def reference_input():
    return [int(v) for v in c_array('firmware/preprocess/testdata/reference_input_int8.h',
                                    'kReferenceInputInt8', r'-?\d+')]


def constant(header, name):
    text = (REPO / header).read_text()
    return int(re.search(r'\b%s\s*=\s*(\d+)' % name, text).group(1))


class Sources(unittest.TestCase):
    def test_sources_are_still_those_of_the_running_build(self):
        digest = source_digest()
        self.assertEqual(digest, DIGEST)
        self.assertEqual('BHF1-' + digest[:16], BUILD)
        for name in ('identity-before', 'identity-after'):
            self.assertIn('BIRDHOUSE INFO build=%s profile=boot-first source_sha256=%s' % (BUILD, digest),
                          expected_block(name))

    def test_the_test_added_here_is_outside_the_build_identity(self):
        # A host test may be added without changing what the board reports.
        self.assertTrue((REPO / 'firmware/himax_arc/tests/test_first_real_capture.cc').is_file())
        self.assertNotIn('firmware/himax_arc/tests', (REPO / 'tools/himax/sdk_make.sh').read_text()
                         .split('ID_DIRS=(')[1].split('SOURCE_SHA=')[0])

    def test_every_expected_line_has_a_source_format(self):
        formats = source_formats()
        lines = [line for name in BLOCKS for line in expected_block(name)]
        self.assertEqual(len(lines), 14 + 1 + 2 + 6 + 5 + 14)
        for line in lines:
            self.assertTrue(any(f.fullmatch(concrete(line)) for f in formats), line)

    def test_counts_in_the_report_follow_from_the_configuration(self):
        config = 'firmware/himax_arc/birdhouse/bh_config.h'
        frames = constant(config, 'kDmaBlockBytes') // 4
        per_callback = constant(config, 'kDmaCallbackBlocks')
        settle = constant(config, 'kSettleBlocks')
        used = math.ceil(SAMPLES / frames)
        callbacks = math.ceil((used + settle) / per_callback)
        blocks = callbacks * per_callback
        interval = per_callback * frames * 1000000 // constant(config, 'kSampleRateHz')
        capture = expected_block('report')[1]
        self.assertEqual(capture, 'BIRDHOUSE CAPTURE seq=9 samples=%d callbacks=%d blocks=%d settle=%d used=%d '
                         'late=%d inactive=0 per_cb=%d..%d fifo=0' % (SAMPLES, callbacks, blocks, settle, used,
                                                                    blocks - settle - used, per_callback,
                                                                    per_callback))
        timing = expected_block('report')[2]
        self.assertIn('intervals=%d ' % (callbacks - 1), timing)
        self.assertIn('nominal_us=%d ' % interval, timing)
        self.assertTrue(timing.endswith('nominal_span_us=%d' % ((callbacks - 1) * interval)))
        self.assertEqual(constant(config, 'kCaptureDeadlineUs'), 8000000)
        self.assertEqual(constant(config, 'kIntervalToleranceUs'), 16000)
        diag = 'firmware/himax_arc/birdhouse/bh_pdm_diag.h'
        self.assertEqual(constant(diag, 'kBhPdmDiagSamples') * constant(diag, 'kBhPdmDiagStepUs'), 512000)
        self.assertEqual(constant(diag, 'kBhPdmDiagSamples') + 2 + 2, 36)  # rows plus two header lines

    def test_threshold_and_probability_examples(self):
        constants = (REPO / 'firmware/model/model_constants.h').read_text()
        threshold = float(re.search(r'kModelBirdThreshold\s*=\s*([0-9.]+)f', constants).group(1))
        self.assertEqual(math.ceil(threshold * 256) - 128, 45)
        text = (DOCS / 'RESULT_INTERPRETATION.md').read_text()
        for q, p in ((116, 9531), (45, 6757), (44, 6718), (-128, 0)):
            self.assertEqual((q + 128) * 10000 // 256, p)
            self.assertIn('%s gives %d' % (str(q).replace('-', '−'), p), text)

    def test_the_two_checksums_named_in_the_documents(self):
        frozen = bytes(v & 0xFF for v in reference_input())
        self.assertEqual(len(frozen), MELS * FRAMES)
        self.assertEqual('%08x' % zlib.crc32(frozen), STEP8_FEATURE_CRC)
        self.assertEqual('%08x' % zlib.crc32(bytes([0x80]) * (MELS * FRAMES)), SILENCE_FEATURE_CRC)
        for name in ('POST_SELFTEST_CAPTURE_CONTRACT.md', 'RESULT_INTERPRETATION.md'):
            self.assertIn(STEP8_FEATURE_CRC, (DOCS / name).read_text())
        self.assertIn(SILENCE_FEATURE_CRC, (DOCS / 'RESULT_INTERPRETATION.md').read_text())
        physical = json.loads((EARLIER / 'results/physical_model_only_20261208.json').read_text())
        self.assertIn(STEP8_FEATURE_CRC, json.dumps(physical))  # the board printed it for step 8

    def test_gate_order_and_one_attempt(self):
        console = (REPO / 'firmware/himax_arc/boot_first/bf_console.cc').read_text()
        run = console[console.index('void RunOnce()'):console.index('void DmaArm(')]
        order = [run.index(word) for word in ('"identity_required"', '"arm_required"', '"run_already_used"',
                                              '"tx_fault"', 'g_gate.run_attempted = true', '"model_init"',
                                              '"pdm_init"')]
        self.assertEqual(order, sorted(order))
        runtime = (REPO / 'firmware/himax_arc/birdhouse/bh_runtime.cc').read_text()
        begin = runtime[runtime.index('void BeginResult('):]
        begin = begin[:begin.index('\n}\n')]
        for statement in ('g_last = RunResult();', 'g_last.seq = ++g_seq;', 'g_pcm_valid_samples = 0;',
                          'g_features_valid = false;'):
            self.assertIn(statement, begin)
        ensure = runtime[runtime.index('ModelStatus RuntimeEnsureModel() {'):]
        self.assertIn('if (ModelReady()) return kModelOk;', ensure[:ensure.index('\n}\n')])


REVIEWED_COMMANDS = ['AT+BIRDINFO?', 'AT+BIRDDMA=1', 'AT+BIRDRUN=1', 'AT+BIRDDMA?', 'AT+BIRDINFO?']
FORBIDDEN = ('BIRDSELFTEST', 'BIRDSTOP', 'BIRDPCM', 'BIRDFEAT', 'BIRDSYNTH', 'BIRDLAST', 'BIRDPDM',
             '```powershell', '```ps1', '```bat', '```sh', 'System.IO.Ports', 'New-Object', 'Start-Job',
             'Invoke-Expression', 'EncodedCommand', 'Set-MpPreference', 'Add-MpPreference',
             'uf2conv', 'GROVEAI', 'while (', 'foreach', 'Start-Sleep')


def plan_violations(text):
    """What makes a protocol text unacceptable; empty for an acceptable one."""
    found = []
    if re.findall(r'\*\*Send\*\* `([^`]+)`', text) != REVIEWED_COMMANDS:
        found.append('commands sent, or their order')
    if set(re.findall(r'AT\+BIRD[A-Z]*[?=]?\d?', text)) != set(REVIEWED_COMMANDS):
        found.append('a command is named that is not sent')
    found += [word for word in FORBIDDEN if word in text]
    if set(re.findall(r'```(\w*)\n', text)) - {''} != {'text'}:
        found.append('a fenced block that is not plain text')
    if text.count('AT+BIRDRUN=1') != 2:
        found.append('the run command is named other than twice: once in Gate 6, once as step 4')
    return found


def block_mismatches(expected, printed):
    """Expected lines that the printed ones do not satisfy, as text; empty if all do."""
    if len(expected) != len(printed):
        return ['%d lines expected, %d printed' % (len(expected), len(printed))]
    return ['%r != %r' % (want, got) for want, got in zip(expected, printed) if not matches(want, got)]


class Protocol(unittest.TestCase):
    def test_only_the_reviewed_commands_in_order_and_no_script(self):
        self.assertEqual(plan_violations(PLAN.read_text()), [])

    def test_a_forbidden_command_or_a_script_would_be_caught(self):
        text = PLAN.read_text()
        for addition in ('| 9 | **Send** `AT+BIRDRUN=1` | again |', '| 9 | **Send** `AT+BIRDSELFTEST` | |',
                         'then send `AT+BIRDSTOP`', 'dump with `AT+BIRDPCM=0,80000`', '`AT+BIRDFEAT=0,9960`',
                         '`AT+BIRDSYNTH=2`', '`AT+BIRDLAST?`', '```powershell\n$p.Open()\n```',
                         'Add-MpPreference -ExclusionPath', 'retry with `AT+BIRDRUN=1`'):
            self.assertNotEqual(plan_violations(text + '\n' + addition + '\n'), [], addition)
        swapped = text.replace('**Send** `AT+BIRDDMA=1`', '**Send** `AT+BIRDRUN=1`', 1)
        self.assertNotEqual(plan_violations(swapped), [])

    def test_it_is_inactive_and_gated(self):
        text = PLAN.read_text()
        self.assertIn('**INACTIVE. Nothing here has been run on hardware, and this document authorises nothing.**',
                      text)
        gates = re.findall(r'^### Gate (\d) — (.+)$', text, re.M)
        self.assertEqual([g for g, _ in gates], ['1', '2', '3', '4', '5', '6'])
        for word in ('security', 'serial client', 'risks', 'state', 'consent', 'one capture'):
            self.assertTrue(any(word in title for _, title in gates), word)
        self.assertLess(text.index('### Gate 6'), text.index('## Steps'))
        for rule in ('Antivirus alert at any time', '**Disconnect power at once.**', '**Do not send again**',
                     'They are **not** times after which a reset', 'Owner decision A', 'Owner decision B'):
            self.assertIn(rule, text)

    def test_identity_before_is_the_state_reported_on_20261208(self):
        reported = expected_block('identity-after', EARLIER / 'NEXT_OWNER_TEST.md')
        before = expected_block('identity-before')
        self.assertEqual(len(before), 14)
        self.assertEqual([l.replace('arena_used=<n>', 'arena_used=' + BOARD_ARENA_USED) for l in reported], before)
        final = json.dumps(json.loads((EARLIER / 'results/physical_model_only_20261208.json').read_text()))
        self.assertIn(BOARD_ARENA_USED, final)

    def test_identity_after_differs_only_where_the_capture_changes_it(self):
        before, after = expected_block('identity-before'), expected_block('identity-after')
        changed = [(b, a) for b, a in zip(before, after) if b != a]
        self.assertEqual(len(before), len(after))
        self.assertEqual(changed, [
            ('BIRDHOUSE INFO version=birdhouse-himax-0.1 state=DONE pending=0 seq=8',
             'BIRDHOUSE INFO version=birdhouse-himax-0.1 state=DONE pending=0 seq=9'),
            ('BIRDHOUSE INFO model_bytes=59760 model_crc=7ae54f96 ready=1 arena_size=262144 arena_used=147404 invokes=8',
             'BIRDHOUSE INFO model_bytes=59760 model_crc=7ae54f96 ready=1 arena_size=262144 arena_used=147404 invokes=9'),
            ('BIRDHOUSE INFO pdm_faulted=0 detached_callbacks=0 pcm_valid_samples=0 features_valid=1',
             'BIRDHOUSE INFO pdm_faulted=1 detached_callbacks=<n> pcm_valid_samples=80000 features_valid=1'),
            ('BIRDHOUSE INFO guard=model-init kernels=reference stage=READY locked=0 selftest=PASS invokes_ok=8',
             'BIRDHOUSE INFO guard=model-init kernels=reference stage=READY locked=0 selftest=PASS invokes_ok=9'),
            ('BIRDHOUSE INFO pdm=NEVER_INITIALIZED pdm_open_calls=0 capture=GATED armed=0 run_attempted=0 rx_lost=0',
             'BIRDHOUSE INFO pdm=QUARANTINED pdm_open_calls=1 capture=GATED armed=1 run_attempted=1 rx_lost=0'),
        ])

    def test_report_and_run_blocks_fit_this_state(self):
        run, report = expected_block('run'), expected_block('report')
        self.assertEqual(len(run), 2)
        self.assertFalse(any('MODEL' in line for line in run))
        self.assertEqual(len(report), 6)
        self.assertTrue(all(' seq=9 ' in line for line in report))
        self.assertTrue(report[0].startswith('BIRDHOUSE RESULT seq=9 source=MIC state=DONE '))
        self.assertTrue(report[-1].startswith('BIRDHOUSE COMPUTE seq=9 ')
                        and report[-1].endswith('arena_used=' + BOARD_ARENA_USED))
        self.assertNotIn('seq=1 ', '\n'.join(report))


class Documents(unittest.TestCase):
    def test_all_six_exist_and_their_links_resolve(self):
        for name in DOCUMENTS:
            self.assertTrue((DOCS / name).is_file(), name)
        for name in DOCUMENTS[:-1]:
            text = (DOCS / name).read_text()
            for target in re.findall(r'\]\(([^)#]+)(?:#[^)]*)?\)', text):
                if not target.startswith('http'):
                    self.assertTrue((DOCS / name).parent.joinpath(target).resolve().exists(), (name, target))
            for target, anchor in re.findall(r'\]\(([^)#]*)#([^)]+)\)', text):
                linked = ((DOCS / name).parent / target).resolve() if target else DOCS / name
                slugs = [re.sub(r'[^a-z0-9 \-]', '', h.lower()).replace(' ', '-')
                         for h in re.findall(r'^#+ (.+)$', linked.read_text(), re.M)]
                self.assertIn(anchor, slugs, (name, target, anchor))

    def test_nothing_private_is_published(self):
        for name in DOCUMENTS:
            text = (DOCS / name).read_text()
            for private in (r'/home/', r'/mnt/', r'/media/', r'\bCOM\d+\b', r'[\w.]+@[\w.]+\.\w+', r'VID_', r'PID_',
                            r'\\\\\.\\', r'[0-9A-Fa-f]{4}:[0-9A-Fa-f]{4}'):
                self.assertIsNone(re.search(private, text), (name, private))

    def test_summary_claims_no_authority_and_no_capture(self):
        summary = json.loads((DOCS / 'results/summary.json').read_text())
        self.assertEqual(summary['status'], 'CAPTURE_PROTOCOL_OFFLINE_READY_FOR_OWNER_REVIEW')
        for key in ('capture_authorised', 'capture_performed', 'device_accessed', 'firmware_changed',
                    'new_firmware_image', 'cleared_to_execute', 'host_security_cleared'):
            self.assertIs(summary[key], False, key)
        self.assertEqual(summary['candidate']['build_id'], BUILD)
        self.assertEqual(summary['candidate']['source_sha256'], DIGEST)
        self.assertEqual(len(summary['owner_gates']), 6)
        self.assertTrue(all(gate['satisfied_by_this_review'] is False for gate in summary['owner_gates']))
        self.assertEqual(summary['protocol']['commands_in_order'],
                         re.findall(r'\*\*Send\*\* `([^`]+)`', PLAN.read_text()))

    @unittest.skipUnless((PRIVATE / 'package-c1/out').is_dir(), 'the preserved private candidate is not here')
    def test_preserved_candidate_is_the_one_named(self):
        summary = json.loads((DOCS / 'results/summary.json').read_text())['candidate']
        uf2 = PRIVATE / 'package-c1/out/birdhouse_v1_model_init_OFFLINE_ONLY_do_not_deploy.uf2'
        elf = PRIVATE / 'arc-c1/obj_socket_24/gnu_arcem9d_wei_r16/WEI_FW_gnu_arcem9d_wei_r16.elf'
        self.assertEqual(uf2.stat().st_size, summary['uf2_bytes'])
        self.assertEqual(hashlib.sha256(uf2.read_bytes()).hexdigest(), summary['uf2_sha256'])
        self.assertEqual(hashlib.sha256(elf.read_bytes()).hexdigest(), summary['elf_sha256'])
        header = (PRIVATE / 'arc-c1/birdhouse/bf_build_id.h').read_text()
        self.assertEqual(dict(re.findall(r'#define (BF_\w+) "([^"]+)"', header)),
                         {'BF_BUILD_ID': BUILD, 'BF_SOURCE_SHA256': DIGEST})


@unittest.skipUnless(os.environ.get('BH_FRC_HOST'), 'set BH_FRC_HOST')
class Host(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        exe = Path(os.environ['BH_FRC_HOST']).resolve() / 'test_first_real_capture'
        cls.vectors = tempfile.TemporaryDirectory()
        env = dict(os.environ, BH_FRC_VECTOR_DIR=cls.vectors.name)
        cls.output = subprocess.run([str(exe)], capture_output=True, text=True, timeout=900, check=True,
                                    env=env).stdout
        cls.transcripts = {name: body.splitlines() for name, body in
                           re.findall(r'^TRANSCRIPT (\S+) BEGIN\n(.*?)^TRANSCRIPT \1 END', cls.output, re.M | re.S)}

    @classmethod
    def tearDownClass(cls):
        cls.vectors.cleanup()

    def as_board(self, printed):
        """Host lines with the three things only a host build prints replaced."""
        host_arena = re.search(r'arena_used=(\d+)', '\n'.join(self.transcripts['identity-before'])).group(1)
        self.assertNotEqual(host_arena, BOARD_ARENA_USED)  # so the substitution below is visible
        return [l.replace('BHF1-HOSTTEST', BUILD).replace('host-test-build', DIGEST)
                .replace('arena_used=' + host_arena, 'arena_used=' + BOARD_ARENA_USED)
                for l in printed if not l.startswith(PLATFORM)]

    def compare(self, name, printed=None, expected=None):
        expected = [l for l in (expected or expected_block(name)) if not l.startswith(PLATFORM)]
        printed = self.as_board(self.transcripts[name] if printed is None else printed)
        return block_mismatches(expected, printed)

    def test_the_host_test_passes(self):
        summary = json.loads(re.search(r'^SUMMARY (\{.*\})$', self.output, re.M).group(1))
        self.assertEqual(summary['status'], 'PASS')
        self.assertEqual(summary['checks_failed'], 0)
        published = json.loads((DOCS / 'results/summary.json').read_text())['offline_checks']['host_test']
        self.assertEqual(summary['checks_passed'], published['checks_per_run'])

    def test_expected_blocks_are_what_the_console_prints(self):
        for name in ('identity-before', 'arm', 'run', 'report', 'identity-after'):
            self.assertEqual(self.compare(name), [], name)
        self.assertEqual(sum(l.startswith(PLATFORM) for l in expected_block('identity-before')), 1)

    def test_a_wrong_expected_line_would_be_caught(self):
        # The historical plan's values, a stale result, a repeated bring-up, a wrong count: each must fail.
        for name, old, new in (('report', 'seq=9 source=MIC', 'seq=1 source=MIC'),
                               ('report', 'source=MIC', 'source=REFERENCE'),
                               ('report', 'callbacks=41', 'callbacks=40'),
                               ('report', 'samples=80000', 'samples=79999'),
                               ('report', 'thr_q=45', 'thr_q=44'),
                               ('report', 'arena_used=147404', 'arena_used=147400'),
                               ('identity-before', 'seq=8', 'seq=0'),
                               ('identity-before', 'selftest=PASS', 'selftest=NOT_RUN'),
                               ('identity-before', 'features_valid=1', 'features_valid=0'),
                               ('identity-after', 'invokes=9', 'invokes=1'),
                               ('identity-after', 'invokes_ok=9', 'invokes_ok=8'),
                               ('identity-after', 'pdm=QUARANTINED', 'pdm=READY'),
                               ('identity-after', 'pcm_valid_samples=80000', 'pcm_valid_samples=0'),
                               ('run', 'queued=1 rc=0', 'queued=0 rc=-5'),
                               ('arm', 'arm_rc=0', 'arm_rc=-1')):
            block = expected_block(name)
            mutated = [line.replace(old, new) for line in block]
            self.assertNotEqual(mutated, block, (name, old))
            self.assertNotEqual(self.compare(name, expected=mutated), [], (name, old, new))
        with_model_line = ['BIRDHOUSE MODEL status=OK arena_size=262144 arena_used=147404'] + expected_block('run')
        self.assertNotEqual(self.compare('run', expected=with_model_line), [])
        # The reply of a refused run and a failed report do not pass as the expected ones.
        self.assertNotEqual(self.compare('run', printed=self.transcripts['refused-pdm-init']), [])
        self.assertNotEqual(self.compare('report', printed=self.transcripts['failed-timeout']), [])
        self.assertNotEqual(self.compare('report', printed=self.transcripts['failed-invoke']), [])

    def test_shutdown_observation_block(self):
        printed, expected = self.transcripts['dma'], expected_block('dma')
        self.assertEqual(len(printed), 36)
        self.assertEqual(self.compare('dma', printed[:4] + printed[4:5]), [])
        self.assertEqual(printed[1], expected[1])
        for row, line in enumerate(printed[4:], start=2):
            self.assertTrue(matches(expected[4], line), line)
            self.assertIn('row=%d phase=2 ' % row, line)
        self.assertIn(' us=512000 ', printed[-1])

    def test_failed_and_refused_replies_have_the_documented_shape(self):
        for name, lines in (('failed-pdm-start', 5), ('failed-timeout', 5), ('failed-error-interrupt', 5),
                            ('failed-pdm-stop', 5), ('failed-invoke', 8), ('refused-pdm-init', 3),
                            ('withheld-clock', 6), ('degenerate-silence', 6)):
            printed = self.transcripts[name]
            self.assertEqual(len(printed), lines, name)
            text = '\n'.join(printed)
            self.assertNotIn('source=REFERENCE', text)
            self.assertNotIn('seq=8', text)
            self.assertNotIn(STEP8_FEATURE_CRC, text)
            if name.startswith('failed'):
                self.assertNotIn('BIRDHOUSE PCM ', text)
                self.assertNotIn('decision=', text)
                self.assertTrue(printed[-1].startswith('BIRDHOUSE COMPUTE seq=9 '))
        self.assertIn('feature_crc=' + SILENCE_FEATURE_CRC, '\n'.join(self.transcripts['degenerate-silence']))
        self.assertIn(' out_q=-100 ', self.transcripts['degenerate-silence'][0])

    def vector_lines(self):
        return [dict(field.split('=', 1) for field in line.split()[1:])
                for line in self.output.splitlines() if line.startswith('VECTOR ')]

    def test_each_stimulus_left_its_own_fresh_features(self):
        vectors = self.vector_lines()
        self.assertEqual([v['name'] for v in vectors],
                         ['tones', 'noise', 'chirp', 'reference_clip_int16', 'silence', 'constant_100'])
        crcs = [v['feature_crc'] for v in vectors]
        self.assertEqual(len(set(crcs)), len(crcs))
        self.assertNotIn(STEP8_FEATURE_CRC, crcs)
        self.assertNotIn('00000000', crcs)
        for v in vectors:
            stored = Path(self.vectors.name, v['name'] + '.features.i8').read_bytes()
            self.assertEqual('%08x' % zlib.crc32(stored), v['feature_crc'])

    @unittest.skipUnless(os.environ.get('BH_FRC_REFERENCE') == '1', 'set BH_FRC_REFERENCE=1')
    def test_features_and_outputs_against_librosa_and_tensorflow(self):
        os.environ.setdefault('TF_CPP_MIN_LOG_LEVEL', '3')
        os.environ.setdefault('CUDA_VISIBLE_DEVICES', '')
        import librosa
        import numpy as np
        import tensorflow as tf
        import sys
        sys.path.insert(0, str(REPO / 'tools/himax'))
        from model_manifest import load_c_array

        def features(pcm_float):
            # student/train_student_5s_hardlabel_baseline.py extract_logmel, then the frozen quantisation.
            mel = librosa.feature.melspectrogram(y=pcm_float.astype(np.float32), sr=16000, n_fft=512,
                                                 win_length=400, hop_length=320, n_mels=MELS, fmin=50.0,
                                                 fmax=8000.0, power=2.0, center=False)
            logmel = np.log(mel + 1e-6).astype(np.float32)
            self.assertEqual(logmel.shape, (MELS, FRAMES))
            normalised = ((logmel - np.float32(-9.193479537963867)) / np.float32(3.789201021194458))
            quantised = np.round(normalised.astype(np.float32) / 0.0200184378772974 + (-67))
            return np.clip(quantised, -128, 127).astype(np.int8).reshape(-1)

        def frozen_rule(a, b):
            # firmware/preprocess/testdata/preprocess_parity_report.txt, unchanged.
            diff = np.abs(a.astype(np.int32) - b.astype(np.int32))
            return (int((diff != 0).sum()), int(diff.max()),
                    bool(diff.mean() <= 2 and (diff <= 2).mean() * 100 >= 95))

        clip = np.array([float(v) for v in c_array('firmware/preprocess/testdata/reference_pcm_float32.h',
                                                   'kReferencePcmFloat32[', r'(-?\d\.\d+e[+-]\d+)f')],
                        dtype=np.float32)
        self.assertEqual(len(clip), SAMPLES)
        frozen = np.array(reference_input(), dtype=np.int8)
        # The Python pipeline used here is the one that made the frozen reference.
        self.assertEqual(frozen_rule(features(clip), frozen), (0, 0, True))

        index = np.arange(SAMPLES, dtype=np.int64)

        def stimulus(name):
            if name == 'silence':
                return np.zeros(SAMPLES, np.int16)
            if name == 'constant_100':
                return np.full(SAMPLES, 100, np.int16)
            if name == 'noise':
                out, state = np.empty(SAMPLES, np.int16), 0x1234ABCD
                for k in range(SAMPLES):
                    state = (state * 1664525 + 1013904223) & 0xFFFFFFFF
                    out[k] = (state >> 19) - 4096
                return out
            if name == 'tones':
                a, b = index % 16, index % 5
                return ((np.where(a < 8, a, 16 - a) * 2000 - 8000)
                        + (np.where(b < 3, b, 5 - b) * 3000 - 3000)).astype(np.int16)
            if name == 'chirp':
                step = index // 4000
                half = np.where(step >= 19, 2, 40 - 2 * step)
                return np.where((index // half) % 2 == 0, 6000, -6000).astype(np.int16)
            self.assertEqual(name, 'reference_clip_int16')
            scaled = clip.astype(np.float64) * 32768.0
            return np.clip(np.where(scaled >= 0, np.floor(scaled + 0.5), np.ceil(scaled - 0.5)),
                           -32768, 32767).astype(np.int16)

        model = load_c_array(str(REPO / 'firmware/model/student_final_int8_model_data.cc'))
        self.assertEqual(hashlib.sha256(model).hexdigest(),
                         '9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55')
        interpreter = tf.lite.Interpreter(
            model_content=model, experimental_op_resolver_type=tf.lite.experimental.OpResolverType.BUILTIN_REF)
        interpreter.allocate_tensors()

        def invoke(feature_bytes):
            interpreter.set_tensor(interpreter.get_input_details()[0]['index'],
                                   feature_bytes.reshape(1, MELS, FRAMES, 1))
            interpreter.invoke()
            return int(interpreter.get_tensor(interpreter.get_output_details()[0]['index']).reshape(-1)[0])

        rows = []
        for v in self.vector_lines():
            pcm = stimulus(v['name'])
            # Both sides built the same audio.
            self.assertEqual('%08x' % zlib.crc32(pcm.astype('<i2').tobytes()), v['pcm_crc'], v['name'])
            stored = np.fromfile(Path(self.vectors.name, v['name'] + '.features.i8'), dtype=np.int8)
            mismatches, largest, accepted = frozen_rule(features(pcm.astype(np.float32) / np.float32(32768.0)),
                                                        stored)
            self.assertTrue(accepted, v['name'])
            # The output of the firmware path equals the TensorFlow reference kernels, tolerance 0.
            self.assertEqual(invoke(stored), int(v['out_q']), v['name'])
            self.assertEqual(v['decision'], 'BIRD' if int(v['out_q']) >= 45 else 'NON-BIRD')
            rows.append((v['name'], mismatches, largest, int(v['out_q'])))
        print('\nREFERENCE librosa=%s tensorflow=%s %s' % (librosa.__version__, tf.__version__, rows))
        published = json.loads((DOCS / 'results/summary.json').read_text())['offline_checks']['reference_check']
        self.assertEqual([list(r) for r in rows], published['stimuli'])


if __name__ == '__main__':
    unittest.main()
