"""Read-only model/slot compatibility evidence. Never imports the UF2 converter.

Run with the owner's BH_PYTHON -I -B. Supply existing pinned source-text caches;
this tool neither fetches sources, generates UF2, nor accesses devices.
Resolver presence is necessary, not proof of kernel/type/version compatibility.
"""
import argparse
import ast
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import struct
import sys

OP_NAMES = {"Conv2D": "CONV_2D", "DepthwiseConv2D": "DEPTHWISE_CONV_2D",
            "FullyConnected": "FULLY_CONNECTED", "Mean": "MEAN", "Logistic": "LOGISTIC"}
SLOT_SIZE = 0x100000
MODEL_SHA = "9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55"
UF2_SHA = "0eb316e68ba5b88c407d9f2f907891bab722820077e40de8d93f167d746f9cf8"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def registrations(source):
    source = re.sub(r"/\*.*?\*/|//[^\n]*", "", source, flags=re.S)
    return set(re.findall(r"micro_op_resolver\.Add(\w+)\s*\(", source))


def profile(source, required, output_rank):
    names = registrations(source)
    indices = [int(x) for x in re.findall(r"output->dims->data\[(\d+)\]", source)]
    return {"missing_registrations": sorted(op for token, op in OP_NAMES.items()
                                          if op in required and token not in names),
            "camera_preprocessing": "yuv422p2rgb(" in source,
            "minimum_output_rank_accessed": max(indices) + 1 if indices else None,
            "output_rank_incompatible": bool(indices and max(indices) >= output_rank),
            "exact_kernel_versions_types_and_allocation": "NOT_ESTABLISHED"}


def integer_expr(node, tag):
    if isinstance(node, ast.Constant) and type(node.value) is int:
        return node.value
    if isinstance(node, ast.Name) and node.id == "tag":
        return tag
    if isinstance(node, ast.BinOp):
        a, b = integer_expr(node.left, tag), integer_expr(node.right, tag)
        for typ, operation in [(ast.Add, lambda: a + b), (ast.Sub, lambda: a - b),
                               (ast.Mult, lambda: a * b), (ast.Mod, lambda: a % b)]:
            if isinstance(node.op, typ):
                return operation()
    raise ValueError("unexpected address expression")


def converter_mapping(text, tag):
    """Interpret only the reviewed integer address-selection AST, without exec."""
    main = next(n for n in ast.parse(text).body if isinstance(n, ast.FunctionDef) and n.name == "main")
    node = next(n for n in main.body if isinstance(n, ast.If)
                and ast.unparse(n.test) == "tag == 0")
    while True:
        test = node.test
        if not (isinstance(test, ast.Compare) and len(test.ops) == 1
                and isinstance(test.ops[0], (ast.Eq, ast.LtE))):
            raise ValueError("unexpected tag condition")
        left, right = integer_expr(test.left, tag), integer_expr(test.comparators[0], tag)
        take = left == right if isinstance(test.ops[0], ast.Eq) else left <= right
        if take:
            return {n.targets[0].id: integer_expr(n.value, tag) for n in node.body
                    if isinstance(n, ast.Assign) and isinstance(n.targets[0], ast.Name)}
        if len(node.orelse) != 1 or not isinstance(node.orelse[0], ast.If):
            raise ValueError("tag unsupported")
        node = node.orelse[0]


def toy_word_order_check(text):
    """Execute ONLY a vetted pure byte-transform function on eight toy bytes.

    No real model is transformed and no converter main/import/UF2 writer runs.
    Reject I/O, imports and unrecognized calls before compiling the one function.
    """
    fn = next(n for n in ast.parse(text).body if isinstance(n, ast.FunctionDef)
              and n.name == "convert_endian")
    for n in ast.walk(fn):
        if isinstance(n, (ast.Import, ast.ImportFrom, ast.With, ast.Try, ast.Lambda)):
            raise ValueError("non-pure transform")
        if isinstance(n, ast.Call):
            allowed = isinstance(n.func, ast.Name) and n.func.id in {"len", "range", "bytes"}
            allowed = allowed or (isinstance(n.func, ast.Attribute) and n.func.attr == "to_bytes"
                                  and isinstance(n.func.value, ast.Name) and n.func.value.id == "head")
            if not allowed:
                raise ValueError("unexpected transform call")
    ns = {"__builtins__": {"len": len, "range": range, "bytes": bytes},
          "tag": 1, "family": "GROVEAI", "MODEL_MAGIC_NUM": 0x4C485400}
    exec(compile(ast.Module(body=[fn], type_ignores=[]), "vetted_byte_transform", "exec"), ns)
    toy = bytes(range(1, 9))
    return ns["convert_endian"](toy, 4) == bytes([4, 3, 2, 1, 8, 7, 6, 5])


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo", type=Path, default=Path(__file__).resolve().parents[2])
    ap.add_argument("--sources-root", type=Path, required=True)
    ap.add_argument("--sdk-root", type=Path, required=True)
    ap.add_argument("--existing-diagnostic-uf2", type=Path, required=True)
    ap.add_argument("--json-out", type=Path, required=True)
    args = ap.parse_args()
    if Path(sys.executable).resolve() != Path(os.environ["BH_PYTHON"]).resolve():
        raise SystemExit("owner interpreter required")
    repo = args.repo.resolve()
    target = args.json_out.resolve()
    if (not target.is_relative_to(repo) or target.exists() or
            target.suffix != ".json" or target.is_symlink()):
        raise SystemExit("new local JSON output required")
    checks = []

    def check(name, good):
        if not good:
            raise AssertionError(name)
        checks.append(name)

    model_path = repo / "student/final_models/5s_kd_hw08_kw02/student_final_int8.tflite"
    data = model_path.read_bytes()
    original_model_sha = digest(data)
    check("original model identity", len(data) == 59760 and original_model_sha == MODEL_SHA)
    os.environ["CUDA_VISIBLE_DEVICES"] = ""
    os.environ["TF_CPP_MIN_LOG_LEVEL"] = "3"
    spec = importlib.util.spec_from_file_location("bh_manifest", repo / "tools/himax/model_manifest.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    actual = module.build_manifest(data)
    saved = json.loads((repo / "firmware/himax_arc/birdhouse/model_manifest.json").read_text())
    check("actual flatbuffer equals every saved model-manifest field",
          all(actual[k] == saved[k] for k in actual))
    check("C array equals original flatbuffer", module.load_c_array(
        repo / "firmware/model/student_final_int8_model_data.cc") == data)
    inp, out = actual["subgraph_inputs"][0], actual["subgraph_outputs"][0]
    check("audio feature contract", inp["shape"] == [1, 40, 249, 1] and inp["type"] == "INT8"
          and inp["zero_point"] == -67 and out["shape"] == [1, 1] and out["type"] == "INT8")
    required = set(actual["operator_histogram"])
    examples = args.sources_root / "Seeed-Studio/sscma-example-vision-ai"
    profiles = {}
    for name in ["yolo", "fomo", "meter"]:
        text = (examples / "examples" / name / "tflitemicro_algo.cc").read_text()
        profiles[name] = profile(text, required, len(out["shape"]))
        check(name + " has demonstrated missing required operator",
              bool(profiles[name]["missing_registrations"]))
        check(name + " uses image preprocessing", profiles[name]["camera_preprocessing"])
    check("YOLO rank-2 output cannot satisfy rank-3 access", profiles["yolo"]["output_rank_incompatible"])
    check("FOMO rank-2 output cannot satisfy rank-4 access", profiles["fomo"]["output_rank_incompatible"])
    complete = "\n".join("micro_op_resolver.Add" + token + "();" for token in OP_NAMES)
    check("positive registration-control", not profile(complete, required, 2)["missing_registrations"])
    for token, op in OP_NAMES.items():
        changed = complete.replace("micro_op_resolver.Add" + token + "();", "")
        check("negative registration-control " + op, profile(changed, required, 2)["missing_registrations"] == [op])
    mappings = {}
    converters = {"pinned_edgeimpulse_sdk": args.sdk_root / "tools/ufconv/uf2conv.py",
                  "sscma_example": examples / "tools/ufconv/uf2conv.py",
                  "yolov5_swift": args.sources_root / "Seeed-Studio/yolov5-swift/uf2conv.py"}
    for name, path in converters.items():
        text = path.read_text()
        mappings[name] = {str(tag): converter_mapping(text, tag) for tag in range(5)}
        for tag in range(5):
            expected = 0x10000000 if tag == 0 else 0x30000000 + (tag - 1) * SLOT_SIZE
            check(name + " address tag " + str(tag), mappings[name][str(tag)]["appstartaddr"] == expected)
        check(name + " toy GROVEAI word order", toy_word_order_check(text))
    check("model meets documented less-than-1MiB transport size only", len(data) < SLOT_SIZE)
    check("actual model has no discarded partial word", len(data) % 4 == 0)
    uf2 = args.existing_diagnostic_uf2.read_bytes()
    original_uf2_sha = digest(uf2)
    check("existing diagnostic identity", original_uf2_sha == UF2_SHA and len(uf2) == 1260032)
    for i in range(2461):
        block = uf2[i * 512:(i + 1) * 512]
        header = struct.unpack_from("<8I", block)
        if header != (0x0A324655, 0x9E5D5157, 0x2000, 0x10000000 + 256 * i,
                      256, i, 2461, 0xEF32C892):
            raise AssertionError("existing full-firmware block structure")
        if struct.unpack_from("<I", block, 508)[0] != 0x0AB16F30:
            raise AssertionError("existing UF2 end magic")
    check("existing full firmware stays in firmware address domain", True)
    check("original model preserved", digest(model_path.read_bytes()) == original_model_sha)
    check("original UF2 preserved", digest(args.existing_diagnostic_uf2.read_bytes()) == original_uf2_sha)
    result = {"status": "PASS", "checks_passed": len(checks), "checks": checks,
              "model": {"sha256": original_model_sha, "bytes": len(data), "schema": actual["schema_version"],
                        "input": inp, "output": out,
                        "required_operators": sorted({(x["op"], x["version"]) for x in actual["operators"]}),
                        "node_count": len(actual["operators"])},
              "reference_profiles": profiles, "converter_mapping": mappings,
              "hypothetical_model_container_arithmetic_only": {
                  "blocks": (len(data) + 255) // 256,
                  "bytes_if_generated": ((len(data) + 255) // 256) * 512},
              "installed_factory_compatibility": "UNKNOWN",
              "inspected_reference_compatibility": "UNSUPPORTED",
              "factory_arena_allocation_or_invoke_executed": False,
              "converter_module_imported": False, "converter_main_executed": False,
              "uf2_created": False, "hardware_access": False}
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(json.dumps(result, indent=2) + "\n")
    print("PASS:", len(checks), "host-only checks; no UF2 generation or hardware access")
    return 0


if __name__ == "__main__":
    sys.exit(main())
