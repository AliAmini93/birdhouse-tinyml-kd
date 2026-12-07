#!/usr/bin/env python3
"""Audit of the model-init recovery ELF (offline, read-only).

The image is the boot-first application plus firmware/himax_arc/model_init.
Every check of boot_first_audit.py is run unchanged, except its comparison
with the original full build: this profile changes the model wrapper and three
kernels on purpose. In place of that comparison:

  delta       function by function against the installed boot-first image: the
              changed, added and removed functions are exactly the reviewed
              lists in model_init_reviewed.json; every other function is equal
              instruction by instruction; the three changed boot-first
              functions differ only in the interposed call
  original    shared model, preprocessing, runtime and capture functions still
              equal the original full build, except the reviewed wrapper
  operators   verify_tflm_ops.py, unchanged, for the model's compatibility, the
              compiler's macro state and the two kernels that stay the SDK's
              (MEAN, LOGISTIC); for the three first-party kernels: registered
              once, Eval linked, not a stub, and doing the SDK's fixed-point
              arithmetic
  kernels     no MLI function, no vendor ARC kernel variant, and no code uses
              the XY scratch banks
  gate        the four interposed calls pass the gate and nothing else reaches
              the functions behind it
  model-only  the self-test, the wrapper and every kernel reach no audio, PDM
              or DMA function; the capture and interrupt paths reach no code of
              this profile; interrupt code reaches no transmitter
  loops       cycles and register-indirect transfers of the changed and added
              functions equal the reviewed inventory
  stack       partial frame sums of the new call chains (an inventory, not a
              bound)

Direct calls only: calls through function pointers and virtual tables are not
followed, which is why every kernel and every function of the new objects is
used as a starting point of its own. Exit status: 0 = PASS, 1 = FAIL,
2 = usage error.
"""
import argparse
import hashlib
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import boot_first_audit as bf  # noqa: E402
import verify_tflm_ops as ops  # noqa: E402

base = bf.base

REVIEWED_FILE = "model_init_reviewed.json"
ELF_PATH = "obj_socket_24/gnu_arcem9d_wei_r16/WEI_FW_gnu_arcem9d_wei_r16.elf"
PROFILE_OBJECTS = ("mi_model.o", "mi_kernels.o", "mi_gate.o")
OBJECT_DIR = "birdhouse/firmware/himax_arc/model_init"

# Link names of the interposed functions (model_init.mk) and what they wrap.
WRAPS = {
    "__wrap__ZN2bh23RuntimeSelfTestModelAllEv": "bh::RuntimeSelfTestModelAll()",
    "__wrap__ZN2bh20RuntimeSelfTestModelEi": "bh::RuntimeSelfTestModel(int)",
    "__wrap__ZN2bh16RuntimePrintInfoEv": "bh::RuntimePrintInfo()",
    "__wrap__ZN2bf5LedOnENS_7OpticalEm": "bf::LedOn(bf::Optical, unsigned long)",
}
SELFTEST_WRAPS = ("__wrap__ZN2bh23RuntimeSelfTestModelAllEv", "__wrap__ZN2bh20RuntimeSelfTestModelEi")
# Callers of each wrapper, and of the function behind it (the wrapper, plus the
# one call inside the runtime that the linker does not redirect).
WRAP_CALLERS = {
    "__wrap__ZN2bh23RuntimeSelfTestModelAllEv": {"bf::ConsolePoll()"},
    "__wrap__ZN2bh20RuntimeSelfTestModelEi": {"bf::ConsolePoll()"},
    "__wrap__ZN2bh16RuntimePrintInfoEv": {"bf::(anonymous namespace)::Info()"},
    "__wrap__ZN2bf5LedOnENS_7OpticalEm": {"main"},
}
REAL_CALLERS_EXTRA = {"bh::RuntimeSelfTestModel(int)": {"bh::RuntimeSelfTestModelAll()"}}

AUDIO = (r"hx_lib_audio_|hx_drv_pdm_|io_pdm_|hx_drv_i2s_|dw_i2s_|bf::PdmInitOnce|bh_port_pdm_(start|stop)|"
         r"_dma_chan|pdm_rx0_|^dmac_")
ISR_ROOTS = [r"::RxGuard\(", r"::ErrorGuard\(", r"^pdm_rx0_(rx|err|clip)_ISR$", r"^hx_lib_audio_rx_callback$",
             r"::OnAudio\("]
TRANSMIT = {"bh_port_printf(char const*, ...)", "bf::VPrintf(char const*, char*)", "bf::TxWrite(char const*, unsigned int)",
            "bh_try_put"}
VENDOR_KERNEL = r"^mli_|EvalMli|arc_scratch|::ops::micro::|scratch_buf"
REGISTRATIONS = {"tflite::Register_MEAN()", "tflite::Register_LOGISTIC()"}
SCRATCH_BANKS = ("tflite::ops::micro::(anonymous namespace)::scratch_mem_x",
                 "tflite::ops::micro::(anonymous namespace)::scratch_mem_y")

# Operators whose kernel is first-party in this profile: registration, Eval.
FIRST_PARTY = {
    "CONV_2D": ("bh::mi::ReferenceConv2D()", "bh::mi::(anonymous namespace)::ConvEval(TfLiteContext*, TfLiteNode*)"),
    "DEPTHWISE_CONV_2D": ("bh::mi::ReferenceDepthwiseConv2D()",
                          "bh::mi::(anonymous namespace)::DepthwiseEval(TfLiteContext*, TfLiteNode*)"),
    "FULLY_CONNECTED": ("bh::mi::ReferenceFullyConnected()",
                        "bh::mi::(anonymous namespace)::FullyConnectedEval(TfLiteContext*, TfLiteNode*)"),
}
ARITHMETIC = "tflite::MultiplyByQuantizedMultiplier(long, long, int)"
BRING_UP_ENTRY = "bh::ModelInit(unsigned char const*, unsigned int, unsigned char*, unsigned int)"

MAIN = r"^.*:int main\(\)$"
SELFTEST = [MAIN, r"bf::ConsolePoll\(\)", r"bh::mi::WrapSelfTestAll\(\)", r"bh::RuntimeSelfTestModelAll\(\)",
            r"bh::RuntimeSelfTestModel\(int\)"]
INVOKE = [r"bh::ModelInvoke\(\)", r"tflite::MicroInterpreter::Invoke\(\)", r"tflite::MicroGraph::InvokeSubgraph\(",
          r"bh::\{anonymous\}::NodeInvoke\(", r"bh::mi::\{anonymous\}::(Conv|Depthwise|FullyConnected)Eval\("]
BRING_UP = SELFTEST + [r"bh::RuntimeEnsureModel\(\)", r"bh::ModelInit\("]
STACK_CHAINS = {
    "selftest_inference": SELFTEST + INVOKE,
    "capture_inference": [MAIN, r"bh::RuntimePoll\(\)", r"bh::\{anonymous\}::ProcessPcm\("] + INVOKE,
    "bring_up": BRING_UP + [
        r"tflite::MicroInterpreter::AllocateTensors\(", r"tflite::MicroGraph::PrepareSubgraphs\(",
        r"bh::\{anonymous\}::NodePrepare\(", r"bh::mi::\{anonymous\}::(Conv|Depthwise|FullyConnected)Prepare\(",
        r"tflite::(Conv|DepthwiseConv)Prepare\(", r"tflite::CalculateOpData(Conv|DepthwiseConv)\(",
        r"tflite::PopulateConvolutionQuantizationParams\("],
    # GCC writes a variadic function's name as ")" in .su files.
    "diagnostic_print": BRING_UP + [r"bh::mi::ModelDiagPrint\(\)", r"bf_board\.cc:\d+:\d+:\)$", r"bf::VPrintf\("],
}


def exact(names):
    return [r"^%s$" % re.escape(n) for n in names]


def profile_functions(tool, build_dir, image):
    """Functions defined by the objects of this profile that are in the image."""
    names = set()
    for obj in PROFILE_OBJECTS:
        path = os.path.join(build_dir, OBJECT_DIR, obj)
        if not os.path.isfile(path):
            return None
        for line in base.run([tool("nm"), "--defined-only", "-C", path]).splitlines():
            m = re.match(r"^[0-9a-f]+\s+(\w)\s+(.*)$", line)
            if m and m.group(1) in "TtWw":
                names.add(m.group(2))
    return sorted(n for n in names if n in image.functions)


def inventory(image, names):
    loops, indirect = {}, {}
    for name in names:
        if name not in image.functions:
            continue
        cycles = image.cycles(name)
        if cycles:
            loops[name] = len(cycles)
        sites = sum(1 for _, text in image.functions[name]["lines"]
                    if re.match(r"jl?[a-z_.]*\t\[(r\d+|fp)\]", text))
        if sites:
            indirect[name] = sites
    return loops, indirect


def delta(image, installed):
    common, changed, added = bf.compare(image, installed)
    removed = [n for n in installed.functions if n not in image.functions]
    return common, sorted(changed), sorted(added), sorted(removed)


def differing(found, expected):
    found, expected = set(found), set(expected)
    return {"unexpected": sorted(found - expected)[:8], "missing": sorted(expected - found)[:8]}


def retargeted_only(image, installed, name):
    """True if `name` differs from the installed image in nothing but calls
    that now enter an interposer instead of the function it wraps."""
    if name not in image.functions or name not in installed.functions:
        return False
    ours = image.normalised(image.functions[name])
    theirs = installed.normalised(installed.functions[name])
    if len(ours) != len(theirs):
        return False
    redirected = 0
    for (text_a, lits_a), (text_b, lits_b) in zip(ours, theirs):
        for wrap, real in WRAPS.items():
            if text_a.endswith(" <%s>" % wrap):
                text_a = text_a[:-len(wrap) - 3] + " <%s>" % real
                redirected += 1
        if text_a != text_b or len(lits_a) != len(lits_b):
            return False
        for x, y in zip(lits_a, lits_b):
            if x != y and not image.meanings(x) & installed.meanings(y):
                return False
    return redirected > 0


def check_delta(image, installed, reviewed, report):
    common, changed, added, removed = delta(image, installed)
    for name in reviewed["retargeted"]:
        report.add("delta", "%s differs from the installed image only in the interposed call" % name,
                   retargeted_only(image, installed, name))
    for label, found in (("changed", changed), ("added", added), ("removed", removed)):
        report.add("delta", "functions %s against the installed image are the reviewed list" % label,
                   found == sorted(reviewed[label]) and bool(found), differing(found, reviewed[label]))
    report.add("delta", "every other function equals the installed image instruction by instruction",
               len(common) - len(changed) > 1000, "%d equal of %d shared" % (len(common) - len(changed), len(common)))
    report.facts["delta"] = {"shared": len(common), "equal": len(common) - len(changed), "changed": len(changed),
                             "added": len(added), "removed": len(removed)}


def check_original(image, original, reviewed, report):
    common, changed, new = bf.compare(image, original)
    semantic = [n for n in common if re.search(bf.SEMANTIC, n)]
    bad_changed = [n for n in changed if re.search(bf.SEMANTIC, n) and n not in reviewed["changed"]]
    bad_new = [n for n in new if re.search(bf.SEMANTIC, n) and n not in reviewed["added"]]
    report.add("original", "shared model, preprocessing, runtime and capture code equals the original full build, "
               "except the reviewed wrapper functions",
               len(semantic) > 250 and not bad_changed and not bad_new,
               {"compared": len(semantic), "changed": [n[:90] for n in bad_changed][:6],
                "new": [n[:90] for n in bad_new][:6]})


def check_operators(image, manifest, kernel_src, macros, obj_root, elf, toolchain_bin, report):
    used = sorted({op["op"] for op in manifest["operators"]})
    report.add("operators", "every operator of the model is first-party here or kept from the SDK",
               set(used) == set(FIRST_PARTY) | {"MEAN", "LOGISTIC"}, used)
    inner = ops.Report()
    ops.check_compatibility(manifest, inner, arc_backend=True)
    ops.check_configuration(manifest, ops.discover_gates(kernel_src), ops.read_macros(macros), inner,
                            expect_arc=True)
    kept = dict(manifest, operators=[op for op in manifest["operators"] if op["op"] not in FIRST_PARTY])
    ops.check_objects(kept, obj_root, elf, toolchain_bin, inner)
    report.add("operators", "verify_tflm_ops.py ran its three layers", len(inner.checks) > 10, len(inner.checks))
    for c in inner.checks:
        report.add("operators", "%s: %s" % (c["layer"], c["check"]), c["status"] == "PASS", c["detail"])
    for name, (registration, evaluate) in sorted(FIRST_PARTY.items()):
        linked = registration in image.functions and evaluate in image.functions
        report.add("operators", "%s: first-party registration and Eval are linked" % name, linked)
        if not linked:
            continue
        report.add("operators", "%s: Eval is handed out by its registration only" % name,
                   image.references(evaluate) == {registration} and not image.callers(evaluate)
                   and not image.data_words(image.by_name[evaluate][0]), sorted(image.references(evaluate)))
        report.add("operators", "%s: the registration is requested by the bring-up only" % name,
                   image.callers(registration) == {BRING_UP_ENTRY} and not image.references(registration),
                   sorted(image.callers(registration)))
        size = image.by_name[evaluate][1]
        report.add("operators", "%s: Eval is not a stub (loops over the tensors, SDK fixed-point rounding)" % name,
                   size >= 256 and bool(image.cycles(evaluate)) and ARITHMETIC in image.targets(evaluate),
                   "size=%d cycles=%d" % (size, len(image.cycles(evaluate))))


def check_kernels(image, report):
    vendor = sorted(n for n in image.functions if re.search(VENDOR_KERNEL, n))
    report.add("kernels", "no MLI function and no vendor ARC kernel variant is linked", not vendor, vendor[:8])
    registrations = {n for n in image.functions if re.match(r"tflite::Register_", n)}
    report.add("kernels", "the only SDK kernel registrations linked are MEAN and LOGISTIC",
               registrations == REGISTRATIONS, sorted(registrations))
    for name in SCRATCH_BANKS:
        users = sorted(image.references(name)) if name in image.by_name else []
        report.add("kernels", "no code refers to " + name.rsplit("::", 1)[-1], not users, users)


def check_gate(image, report):
    for wrap, real in WRAPS.items():
        present = wrap in image.functions and real in image.functions
        report.add("gate", "interposer and wrapped function are linked: " + real, present)
        if not present:
            continue
        expected = {wrap} | REAL_CALLERS_EXTRA.get(real, set())
        report.add("gate", "only the gate calls " + real,
                   image.callers(real) == expected and not image.references(real)
                   and not image.data_words(image.by_name[real][0]), sorted(image.callers(real)))
        report.add("gate", "the gate for %s is called from the reviewed place" % real,
                   image.callers(wrap) == WRAP_CALLERS[wrap] and not image.references(wrap)
                   and not image.data_words(image.by_name[wrap][0]), sorted(image.callers(wrap)))


def check_model_only(image, profile, report):
    report.add("model-only", "the objects of this profile contribute functions", bool(profile),
               len(profile or []))
    profile = profile or []
    reached = image.closure(exact(SELFTEST_WRAPS))
    bad = sorted(f for f in reached if re.search(AUDIO, f))
    report.add("model-only", "the self-test commands reach no audio, PDM or DMA function",
               not bad and len(reached) > 50, bad or "%d functions" % len(reached))
    reached = image.closure(exact(profile) + [r"tflite::", r"^TfLite", r"flatbuffers::"])
    bad = sorted(f for f in reached if re.search(AUDIO, f))
    report.add("model-only", "wrapper, gate, kernels and every TFLite Micro function reach no audio, PDM or DMA "
               "function", not bad and len(reached) > 200, bad or "%d functions" % len(reached))
    for label, roots in (("capture path", bf.CAPTURE_ROOTS), ("interrupt path", ISR_ROOTS)):
        reached = image.closure(roots)
        bad = sorted(f for f in reached if f in profile or f in WRAPS)
        report.add("model-only", "the %s reaches no function of this profile" % label,
                   not bad and bool(reached), bad or "%d functions" % len(reached))
    bad = sorted(f for f in image.closure(ISR_ROOTS) if f in TRANSMIT)
    report.add("model-only", "interrupt code reaches no transmit function", not bad, bad)
    pre = image.closure(exact(["__wrap__ZN2bf5LedOnENS_7OpticalEm", "__wrap__ZN2bh16RuntimePrintInfoEv"]))
    bad = sorted(f for f in pre if re.search(bf.AUDIO_OR_MODEL_INIT, f))
    report.add("model-only", "the LED and identity interposers reach no audio or model initialisation",
               not bad and len(pre) >= 2, bad or "%d functions" % len(pre))


def check_new_loops(image, reviewed, report):
    names = reviewed["changed"] + reviewed["added"]
    loops, indirect = inventory(image, names)
    for label, found, expected in (("cycles", loops, reviewed["loops"]),
                                   ("register-indirect transfers", indirect, reviewed["indirect"])):
        report.add("loops", "%s of the changed and added functions equal the reviewed inventory" % label,
                   found == expected, {k: [found.get(k), expected.get(k)] for k in set(found) | set(expected)
                                       if found.get(k) != expected.get(k)})
    missing = sorted(set(reviewed["loops"]) - set(reviewed["bounds"]))
    report.add("loops", "every reviewed cycle has a stated bound", not missing, missing)
    report.facts["new_function_loops"] = loops
    report.facts["new_function_indirect"] = indirect


def check_stack(build_dir, report):
    entries = base.load_stack_usage([build_dir])
    stack = report.facts.get("stack_bytes", 8188)
    out = {}
    for name, chain in STACK_CHAINS.items():
        frames, missing = [], []
        for pattern in chain:
            sizes = [size for fn, size in entries if re.search(pattern, fn)]
            if sizes:
                frames.append([pattern, max(sizes)])
            else:
                missing.append(pattern)
        total = sum(size for _, size in frames)
        out[name] = {"frames": frames, "partial_total": total, "no_frame_data": missing}
        report.add("stack-model", "%s: partial frame sum below a quarter of the stack (not a bound)" % name,
                   bool(frames) and total <= stack // 4, "%d of %d" % (total, stack))
        report.add("stack-model", "%s: frame data found for each listed function" % name, not missing, missing)
    out["verdict"] = ("UNPROVEN: library frames, interrupt nesting and frames entered through pointers other "
                      "than the listed kernels are not included")
    report.facts["model_stack_chains"] = out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build-dir", required=True, help="sdk_make.sh output directory (BH_MODEL_INIT=1)")
    ap.add_argument("--installed-elf", required=True, help="preserved ELF of the installed boot-first image")
    ap.add_argument("--original-elf", required=True, help="preserved original full build")
    ap.add_argument("--probe-elf", required=True, help="ELF of the observed Boot Probe")
    ap.add_argument("--ldscript", required=True)
    ap.add_argument("--manifest", required=True)
    ap.add_argument("--toolchain-bin", required=True)
    ap.add_argument("--kernel-src", required=True, help="SDK TFLite Micro kernels source directory")
    ap.add_argument("--macros", required=True,
                    help="macro dump of this profile (sdk_make.sh <dir> BH_MODEL_INIT=1 bh_tflm_config)")
    ap.add_argument("--json-out")
    ap.add_argument("--print-delta", action="store_true",
                    help="print the function delta and the loop inventory as JSON and stop")
    args = ap.parse_args(argv)

    def tool(name):
        return os.path.join(args.toolchain_bin, "arc-elf32-" + name)

    elf = os.path.join(args.build_dir, ELF_PATH)
    for path in (elf, args.installed_elf, args.original_elf, args.probe_elf, args.ldscript, args.manifest,
                 args.macros):
        if not os.path.isfile(path):
            print("missing input: " + path, file=sys.stderr)
            return 2
    if not os.path.isdir(args.kernel_src):
        print("missing input: " + args.kernel_src, file=sys.stderr)
        return 2
    image = bf.load_image(tool, elf)
    installed = bf.load_image(tool, args.installed_elf)
    if args.print_delta:
        _, changed, added, removed = delta(image, installed)
        loops, indirect = inventory(image, changed + added)
        json.dump({"changed": changed, "added": added, "removed": removed, "loops": loops,
                   "indirect": indirect}, sys.stdout, indent=2)
        sys.stdout.write("\n")
        return 0
    here = os.path.dirname(os.path.abspath(__file__))
    reviewed = json.load(open(os.path.join(here, REVIEWED_FILE), encoding="utf-8"))
    capture_review = json.load(open(os.path.join(here, bf.REVIEWED_LOOPS_FILE), encoding="utf-8"))
    manifest = json.load(open(args.manifest, encoding="utf-8"))
    report = bf.Report()
    # The boot-first checks, unchanged.
    bf.check_content(image, report)
    bf.check_pdm(image, report)
    bf.check_startup(image, bf.load_image(tool, args.probe_elf), report)
    bf.check_serial(image, report)
    bf.check_loops(image, capture_review["loops"], report)
    bf.check_indirect(image, capture_review["indirect"], report)
    bf.check_memory(tool, elf, args.ldscript, manifest, report)
    bf.check_object(tool, args.build_dir, report)
    # This profile.
    check_delta(image, installed, reviewed, report)
    check_original(image, bf.load_image(tool, args.original_elf), reviewed, report)
    check_operators(image, manifest, args.kernel_src, args.macros, os.path.dirname(elf), elf,
                    args.toolchain_bin, report)
    check_kernels(image, report)
    check_gate(image, report)
    check_model_only(image, profile_functions(tool, args.build_dir, image), report)
    check_new_loops(image, reviewed, report)
    bf.check_stack(args.build_dir, report)
    report.facts["boot_first_stack_chains"] = report.facts.pop("stack_chains")
    check_stack(args.build_dir, report)
    installed_sha = hashlib.sha256(open(args.installed_elf, "rb").read()).hexdigest()
    report.add("delta", "the comparison base is the reviewed installed boot-first ELF",
               installed_sha == reviewed["installed_elf_sha256"], installed_sha)
    report.facts["elf"] = {"size_bytes": os.path.getsize(elf),
                           "sha256": hashlib.sha256(open(elf, "rb").read()).hexdigest()}
    report.facts["macros_sha256"] = hashlib.sha256(open(args.macros, "rb").read()).hexdigest()
    for label, path in (("installed", args.installed_elf), ("original", args.original_elf),
                        ("probe", args.probe_elf)):
        report.facts[label + "_elf_sha256"] = hashlib.sha256(open(path, "rb").read()).hexdigest()
    result = {"status": "PASS" if report.ok else "FAIL", "checks": report.checks, "facts": report.facts}
    if args.json_out:
        with open(args.json_out, "w", encoding="utf-8") as handle:
            json.dump(result, handle, indent=2)
            handle.write("\n")
    failed = [c for c in report.checks if c["status"] == "FAIL"]
    print("[model-init audit] %d checks, %d failed -> %s" % (len(report.checks), len(failed), result["status"]))
    for c in failed:
        print("  FAIL [%s] %s: %s" % (c["group"], c["check"], c["detail"][:400]))
    return 0 if report.ok else 1


if __name__ == "__main__":
    sys.exit(main())
