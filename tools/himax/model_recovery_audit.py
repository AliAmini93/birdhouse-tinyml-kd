"""Extra contracts of the full model recovery profile, relative to physical identity ELF."""
import hashlib
import json
from pathlib import Path
import re

BASELINE = '279314a6b394597a14c19d5ee37a101350a7ddc218e1fdba09cbe0be532a0e63'

def code_digest(image, names):
    # Include every local copy, even when separate kernels have identical C++ names.
    h = hashlib.sha256()
    for start, size, kind, name in image.symbols:
        if name in names and kind in 'TtWw' and size:
            h.update(name.encode() + b'\0' + image.read_bytes(start, size))
    return h.hexdigest()

def validate(audit, image, old, baseline_path, tool, elf, script, report):
    pin = hashlib.sha256(Path(baseline_path).read_bytes()).hexdigest()
    report.add('recovery', 'unmodified physical-identity reference ELF', pin == BASELINE, pin)
    reviewed = json.loads(Path(__file__).with_name('model_recovery_review.json').read_text())
    common, changed, new = audit.compare(image, old)
    delta = dict(changed=sorted(changed), new=sorted(new),
                 removed=sorted(set(old.functions) - set(image.functions)))
    report.add('recovery', 'every change to the prior linked function inventory is reviewed',
               len(common) > 500 and all(delta[k] == reviewed[k] for k in delta),
               {k: len(v) for k, v in delta.items()})
    digest = code_digest(image, set(changed + new))
    report.add('recovery', 'exact linked code for the reviewed changes including all Prepare copies',
               digest == reviewed['changed_code_sha256'], digest)
    # In addition to the pre-existing startup/IRQ/capture checks, inspect the
    # newly reachable model-only command and all reporting hook call sites.
    roots = [r'^recovery::Handle\(']
    reached = image.closure(roots)
    forbidden = r'PdmInitOnce|hx_lib_audio_|hx_drv_pdm_|io_pdm_|RuntimeRequestRuns|bh_port_pdm_(start|stop|diag_arm)|_dma_chan_enable'
    report.add('recovery', 'model-only command reaches the real fixture and no PDM/DMA start',
               'bh::RuntimeSelfTestModel(int)' in reached and not any(re.search(forbidden, x) for x in reached),
               len(reached))
    isrs = image.closure([r'^pdm_rx0_(rx|err|clip)_ISR$', r'::(RxGuard|ErrorGuard)\(',
                          r'^hx_lib_audio_(rx|err)_callback$'])
    report.add('recovery', 'audio interrupt paths never reach recovery instrumentation or UART transmit',
               not any(re.search(r'^recovery::|bh_try_put|bh_port_printf', x) for x in isrs), len(isrs))
    hooks = image.closure([r'^recovery::(Error|Stage|KernelMessage|InvokeError|Scratch|Bind)\('])
    report.add('recovery', 'allocator and kernel hooks only retain bounded data',
               len(hooks) > 6 and not any(re.search(r'printf|DebugLog|bh_try_put|malloc|operator new', x)
                                           for x in hooks), len(hooks))
    syms = audit.base.elf_symbols(tool, elf)
    regions = audit.base.parse_regions(script)
    intervals = []
    for pattern, region, minimum_alignment in (
        (r'::g_arena$', 'SYSTEM0', 16), (r'::g_pcm$', 'SYSTEM0', 2),
        (r'::g_features$', 'SYSTEM0', 1), (r'::g_dma_buffer$', 'DCCM', 32),
        (r'::g_student_final_int8_model_data$', 'SYSTEM0', 16),
        (r'::scratch_mem_x$', 'XCCM', 4), (r'::scratch_mem_y$', 'YCCM', 4)):
        name, symbol = audit.base.find_symbol(syms, pattern)
        ok = bool(symbol and symbol['size'] and symbol['addr'] % minimum_alignment == 0
                  and audit.base.region_of(symbol['addr'], regions) == region)
        if ok:
            intervals.append((symbol['addr'], symbol['addr'] + symbol['size']))
            if 'scratch_mem' in pattern:
                ok = symbol['size'] == 32768
        report.add('recovery', 'storage and alignment of ' + pattern, ok, region)
    intervals.sort()
    report.add('recovery', 'all seven lifetime-static buffers occupy disjoint intervals',
               len(intervals) == 7 and all(a[1] <= b[0] for a, b in zip(intervals, intervals[1:])))
