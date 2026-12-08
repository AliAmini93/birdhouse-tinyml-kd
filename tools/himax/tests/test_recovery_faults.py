"""Private, native mutation controls for the published recovery profile."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
TESTS = ROOT / 'firmware/himax_arc/tests'
PROFILE = ROOT / 'firmware/himax_arc/model_recovery'


@unittest.skipUnless(os.environ.get('BH_RECOVERY_WORK'), 'requires an offline recovery and native build')
class NativeFaults(unittest.TestCase):
    def exercise(self, source, needle, replacement, expected, *fields):
        work = Path(os.environ['BH_RECOVERY_WORK']).resolve()
        gen = work / 'arc-1/birdhouse/recovery'
        lib = work / 'host/overlay'
        mr = lib / 'model_recovery'
        # Replace just one object of the normal test binary with a private mutant.
        sdk = next((ROOT / '.local-tools/source/firmware-seeed-grove-vision-ai').glob('Synopsys*SDK*'))
        ei = sdk / 'app/scenario_app/edge_impulse_visionai/ei-model'
        original = (gen / source) if (gen / source).exists() else (PROFILE / source)
        with tempfile.TemporaryDirectory(dir=work) as tmp:
            d = Path(tmp)
            body = original.read_text()
            self.assertEqual(body.count(needle), 1)
            (d / source).write_text(body.replace(needle, replacement))
            mutant = d / original.with_suffix('.o').name
            subprocess.run(['g++', '-std=c++11', '-O2', '-DTF_LITE_STATIC_MEMORY',
                            '-DBIRDHOUSE_HOST_BUILD=1', '-I' + str(ROOT / 'firmware/himax_arc/birdhouse/tflm_overlay'),
                            '-I' + str(ei), '-I' + str(ROOT), '-c', d / source, '-o', mutant], check=True)
            # Ask make for the normal link line in this checkout, using the same
            # object order and definitions. The test binary itself stays untouched.
            lines = subprocess.check_output(['make', '-s', '-n', '-W', str(mr / 'gate.o'),
                '-C', TESTS, '-f', 'Makefile', '-f', 'model_recovery.mk',
                'BUILD=' + str(work / 'host'), 'GEN=' + str(gen), str(mr / 'check')], text=True)
            link = next(l.split() for l in lines.splitlines() if ' -o ' + str(mr / 'check') + ' ' in l)
            link[link.index(str(mr / 'check'))] = str(d / 'check')
            link[link.index(str(mr / mutant.name))] = str(mutant)
            subprocess.run(link, check=True)
            output = subprocess.run([d / 'check', expected], check=True, capture_output=True,
                                    text=True, timeout=30).stdout
            for field in fields:
                self.assertIn(field, output)
            self.assertNotIn('MODELTEST PASS', output)

    def test_registration(self):
        self.exercise('bh_model.cc', 'status[1] = resolver.AddDepthwiseConv2D()',
                      'status[1] = resolver.AddConv2D()', 'stage=RESOLVER',
                      'reason=ADD_BUILTIN', 'conv=0 depthwise=1', 'invokes=0')

    def test_prepare(self):
        self.exercise('micro_graph.cc', 'if (prepare_status != kTfLiteOk)',
                      'if (i == 1) prepare_status = kTfLiteError;\n        if (prepare_status != kTfLiteOk)',
                      'stage=PREPARE node=1', 'op=DEPTHWISE_CONV_2D version=3', 'reason=KERNEL_PREPARE')

    def test_invoke(self):
        self.exercise('micro_graph.cc', 'if (invoke_status != kTfLiteOk) recovery::InvokeError',
                      'if (i == 2) invoke_status = kTfLiteError;\n    if (invoke_status != kTfLiteOk) recovery::InvokeError',
                      'stage=INVOKE node=2', 'reason=KERNEL_INVOKE', 'step=1 invokes=0')

    def test_numeric(self):
        self.exercise('bh_model.cc', 'g_last_output = out->data.int8[0]', 'g_last_output = 127',
                      'stage=NUMERIC', 'step=1 invokes=1')

    def test_fixture(self):
        self.exercise('gate.cc', '0x1699e7d0', '0x1699e7d1', 'stage=FIXTURE_CRC', 'step=1 invokes=1')

if __name__ == '__main__':
    unittest.main()
