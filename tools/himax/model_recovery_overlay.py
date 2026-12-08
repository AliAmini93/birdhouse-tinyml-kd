"""Generate private translation units for the opt-in pinned SDK recovery build.

Offsets are one-based in hash-verified input files. Only first-party additions
are distributed. The SDK checkout is read-only. Source names remain relative
and stable across independent builds.
"""
import argparse
import hashlib
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
PROFILE = ROOT / 'firmware/himax_arc/model_recovery'
PINS = {
    'kernels/depthwise_conv.cc': 'd90667e046b83a538402e8e12931c3a1f8cc3874cf33f79254ebba6b73c690d8',
    'micro_interpreter.cc': '7e0aad1be6e0d5a48ad8167290d09157c613f96677f430b6c7589092adfa96f6',
    'micro_graph.cc': '3d044ead3439d2c5710d0f7a34e9692efd3c11187286bcc756226ce1d9e7c868',
    'single_arena_buffer_allocator.cc': '0503372c04e661e439a09cdfb01dbf0f527e3c9163b6d15608fd9908eab8742f',
    'micro_allocator.cc': '9ad55f57c50d3dedcbdc16be44a67f820704e2ee98c3307a5a4728a8ecbe4501',
    'micro_context.cc': 'bce5f54e091bd8679d0e2ebde10be06d2e2b6390ee12209bbbad883df0bdcd9f',
}

def derived(name, source):
    if hashlib.sha256(source).hexdigest() != PINS[name]:
        raise ValueError(f'SDK input differs from reviewed pin: {name}')
    lines = source.decode().splitlines(keepends=True)
    def before(n, code):
        lines[n-1] = code + '\n' + lines[n-1]
    def stage(n, label, node=None):
        arg = '' if node is None else ', ' + node
        before(n, f'  recovery::Stage("{label}"{arg});')
    header = 'diagnostic.h'
    if name == 'kernels/depthwise_conv.cc':
        header = 'temps.h'
        # Own both independent groups of four handles until their scope exits,
        # including the helper's quantized fallback and every ENSURE return.
        for n in (647, 648, 649):
            lines[n-1] = lines[n-1].replace('const TfLiteTensor*', 'TfLiteTensor*')
        for n in (611, 650):
            before(n, '  recovery::DepthwiseTemps temps{micro_context, {input, filter, bias, output}};\n'
                      '  if (!input || !filter || !bias || !output) return kTfLiteError;')
        for n in range(622, 626):
            lines[n-1] = ''
    elif name == 'micro_interpreter.cc':
        stage(197, 'START')
        stage(114, 'REGISTRATION_PARSE', 'i')
        for n, label in ((231, 'PLAN'), (239, 'INPUT'), (261, 'OUTPUT'), (281, 'RESET')):
            stage(n, label)
    elif name == 'micro_graph.cc':
        stage(63, 'INIT', 'i')
        stage(104, 'PREPARE', 'i')
        before(107, '          recovery::Error("KERNEL_PREPARE", -1, -1, prepare_status);')
        stage(116, 'PREPARE_CLEANUP', 'i')
        before(183, '    if (invoke_status != kTfLiteOk) recovery::InvokeError(i, invoke_status);')
        # The pinned graph discards this status. Propagate its original value.
        lines[115] = lines[115].replace('allocator_->FinishPrepareNodeAllocations(/*node_id=*/i);',
                                        'TF_LITE_ENSURE_STATUS(allocator_->FinishPrepareNodeAllocations(i));')
    elif name == 'micro_context.cc':
        before(125, '  recovery::KernelMessage(format, args);')
    elif name == 'single_arena_buffer_allocator.cc':
        lines[55] = lines[55].replace('return new', 'auto* arena = new')
        before(57, '  recovery::Bind(arena);\n  return arena;')
        for n, label in ((91, 'RESIZE_STATE'), (100, 'RESIZE_SPACE'), (119, 'TAIL_SPACE'), (134, 'TEMP_SPACE')):
            before(n, f'    recovery::Error("{label}", size, alignment);')
        before(163, '    recovery::Error("TEMP_BUFFERS_OUTSTANDING", -1, -1, temp_buffer_count_);')
    elif name == 'micro_allocator.cc':
        before(525, '  recovery::Scratch(bytes);')
        before(528, '    recovery::Error("SCRATCH_LIMIT", bytes, -1, current_node_request_count);')
    return f'#include "firmware/himax_arc/model_recovery/{header}"\n#line 1 "{name}"\n' + ''.join(lines)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('micro', type=Path)
    parser.add_argument('out', type=Path)
    args = parser.parse_args()
    if not args.out.resolve().is_relative_to(ROOT / '.local-tools/port-himax'):
        parser.error('output must be a private build directory')
    args.out.mkdir(parents=True, exist_ok=True)
    for name in PINS:
        dest = args.out / Path(name).name
        content = derived(name, (args.micro / name).read_bytes())
        if not dest.exists() or dest.read_text() != content:
            dest.write_text(content)
    for name, folder in [('bf_console', 'boot_first'), ('bh_model', 'birdhouse')]:
        src = PROFILE.parent / folder / (name + '.cc')
        result = subprocess.run(['patch', '--batch', '--fuzz=0', '-s', '-o', '-', str(src),
                                 str(PROFILE / (name + '.patch'))], capture_output=True, check=True)
        dest = args.out / src.name
        if not dest.exists() or dest.read_bytes() != result.stdout:
            dest.write_bytes(result.stdout)

if __name__ == '__main__':
    main()
