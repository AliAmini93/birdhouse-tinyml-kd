#!/usr/bin/env python3
"""The first-capture owner plan against the frozen sources (offline).

The owner compares board replies with this text by eye, so a typo would either
waste the one attempt or let a wrong state pass. Set BH_BF_HOST to a host build
directory (.../overlay) to compare the identity block with real console output.
"""
import hashlib
import json
import math
import os
import re
import subprocess
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
DOCS = REPO / 'docs/research/birdhouse_v1_first_capture_20261207'
PLAN = (DOCS / 'WINDOWS_OWNER_CAPTURE_PLAN.md').read_text()
BUILD = 'BHF1-1a2f50dce4f6e80a'
PLATFORM = 'BIRDHOUSE INFO platform='


def text_blocks():
    return [b.splitlines() for b in re.findall(r'```text\n(.*?)```', PLAN, re.S)]


def identity_block():
    return next(b for b in text_blocks() if b[0].startswith('BIRDHOUSE INFO BEGIN'))


def source_formats():
    """Every BIRDHOUSE printf format of the three reporting sources, as regexes."""
    found = []
    for name in ('boot_first/bf_console.cc', 'birdhouse/bh_runtime.cc', 'birdhouse/bh_pdm_port.cc'):
        source = (REPO / 'firmware/himax_arc' / name).read_text()
        source = re.sub(r'"\s*\n\s*"', '', source)  # join adjacent literals
        for literal in re.findall(r'"(BIRDHOUSE [^"]*)"', source):
            pieces = re.split(r'%0?8?l?[dusx]', literal.replace('\\n', ''))
            found.append(re.compile('.*?'.join(map(re.escape, pieces))))
    return found


def source_digest():
    """The build-identity recipe of tools/himax/sdk_make.sh."""
    roots = ('firmware/himax_arc/birdhouse', 'firmware/himax_arc/boot_first', 'firmware/preprocess',
             'firmware/model', 'firmware/inference/testdata')
    names = sorted((p.relative_to(REPO).as_posix() for root in roots for p in (REPO / root).rglob('*')
                    if p.is_file() and p.suffix in ('.c', '.cc', '.h', '.mk')), key=str.encode)
    listing = ''.join('%s  %s\n' % (hashlib.sha256((REPO / n).read_bytes()).hexdigest(), n) for n in names)
    return hashlib.sha256(listing.encode()).hexdigest()


class Plan(unittest.TestCase):
    def test_sources_are_still_those_of_the_installed_build(self):
        digest = source_digest()
        self.assertEqual('BHF1-' + digest[:16], BUILD)
        self.assertIn('source_sha256=' + digest, '\n'.join(identity_block()))

    def test_identity_block_explains_the_physical_byte_count(self):
        physical = json.loads((REPO / 'docs/research/birdhouse_v1_boot_first_20261207/results/'
                               'physical_identity_20261207.json').read_text())['identity']
        boot = 'BIRDHOUSE BOOT build=%s n=%d pdm=NEVER_INITIALIZED' % (BUILD, physical['boot_counter'])
        lines = [boot] + [l.replace('stack_peak=<n>', 'stack_peak=%d' % physical['stack_peak'])
                          for l in identity_block()]
        self.assertEqual(len(identity_block()), 13)
        self.assertEqual(sum(len(l) + 2 for l in lines), physical['rx_bytes'])

    @unittest.skipUnless(os.environ.get('BH_BF_HOST'), 'set BH_BF_HOST')
    def test_identity_block_is_what_the_console_prints(self):
        exe = Path(os.environ['BH_BF_HOST']).resolve() / 'test_boot_first'
        output = subprocess.run([str(exe)], capture_output=True, text=True, timeout=300, check=True).stdout
        block = output[output.index('BIRDHOUSE INFO BEGIN'):]
        printed = block[:block.index('BIRDHOUSE INFO END proto=bf1') + 28].splitlines()
        digest = source_digest()
        printed = [l.replace('BHF1-HOSTTEST', BUILD).replace('host-test-build', digest) for l in printed]
        self.assertEqual([l for l in printed if not l.startswith(PLATFORM)],
                         [l for l in identity_block() if not l.startswith(PLATFORM)])

    def test_every_expected_line_has_a_source_format(self):
        formats = source_formats()
        lines = [l for b in text_blocks() for l in b if l != identity_block()[6]]
        self.assertGreater(len(lines), 30)
        for line in lines:
            concrete = re.sub(r'(\b[A-Z_-]+)(\|[A-Z_-]+)+', r'\1', line)
            concrete = re.sub(r'<(n|hex|name)>', '1', concrete)
            self.assertTrue(any(f.fullmatch(concrete) for f in formats), line)
        board = (REPO / 'firmware/himax_arc/boot_first/bf_board.cc').read_text()
        self.assertIn(identity_block()[6].split(' stack_size=')[0], board)

    def test_only_the_reviewed_commands_in_order(self):
        sent = re.findall(r'\*\*Send\*\* `(AT\+[^`]+)`', PLAN)
        self.assertEqual(sent, ['AT+BIRDINFO?', 'AT+BIRDDMA=1', 'AT+BIRDRUN=1', 'AT+BIRDDMA?',
                                'AT+BIRDINFO?'])

    def test_threshold_and_observation_constants(self):
        constants = (REPO / 'firmware/model/model_constants.h').read_text()
        threshold = float(re.search(r'kModelBirdThreshold\s*=\s*([0-9.]+)f', constants).group(1))
        self.assertEqual(math.ceil(threshold * 256) - 128, 45)
        diag = (REPO / 'firmware/himax_arc/birdhouse/bh_pdm_diag.h').read_text()
        self.assertIn('kBhPdmDiagSamples = 32;', diag)
        self.assertIn('kBhPdmDiagStepUs = 16000;', diag)

    def test_terminal_settings_override_the_unsafe_defaults(self):
        ini = dict(l.split('=', 1) for l in re.search(r'```ini\n(.*?)```', PLAN, re.S).group(1).splitlines())
        for key, value in (('BaudRate', '921600'), ('FlowCtrl', 'none'), ('FlowCtrlDTR', '1'),
                           ('FlowCtrlRTS', '0'), ('AutoComPortReconnect', 'off'), ('LocalEcho', 'off')):
            self.assertEqual(ini[key], value, key)

    def test_status_never_claims_authority_or_a_capture(self):
        summary = json.loads((DOCS / 'results/summary.json').read_text())
        self.assertEqual(summary['status'], 'FIRST_CAPTURE_PLAN_READY_FOR_SEPARATE_OWNER_APPROVAL')
        for key in ('capture_authorised', 'capture_performed', 'cleared_to_execute'):
            self.assertIs(summary[key], False, key)


if __name__ == '__main__':
    unittest.main()
