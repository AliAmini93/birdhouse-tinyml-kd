#!/usr/bin/env python3
"""Audit of the boot-first Birdhouse ELF (offline, read-only).

Every item is checked on the linked artefact, not on the sources:

  content    nothing of the vendor application is linked
  pdm        the replacement open and the callback guards are the only paths
  startup    constructors, board bring-up as in the observed Boot Probe, and no
             audio or model initialisation reachable before a run command
  serial     one UART transmitter; vendor console output has nowhere to go
  loops      the true control-flow cycles reachable on the capture path are
             exactly the reviewed set
  semantics  model, preprocessing and capture code equal to the original full
             build instruction by instruction
  memory     regions, buffers, model bytes
  object     the privately globalised PDM driver object keeps its code and data
  stack      partial frame sums (an inventory, not a bound)

Direct calls only: calls through function pointers and virtual tables are not
followed. Exit status: 0 = PASS, 1 = FAIL, 2 = usage error.
"""
import argparse
import collections
import hashlib
import json
import os
import re
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import postlink_audit as base  # noqa: E402

FORBIDDEN = (r"EiDevice|EiCamera|ATServer|ATParser|ei_microphone|ei_at_|webusb|debugger_init|ei_accel|ei_i2c|"
             r"flash_xip|edge_impulse_visionai|ov2640|ov7725|lis3d|xdev_out|xprintf_setup$")
EXPECTED_CTORS = {
    "_GLOBAL__sub_I__ZN2bh12RunStateNameENS_8RunStateE",  # zero-initialises the capture object
    "_GLOBAL__sub_I__ZN9__gnu_cxx9__freeresEv",           # libstdc++ emergency pool (heap only)
}
# Nothing here may be reachable before an explicit run command.
AUDIO_OR_MODEL_INIT = (r"hx_lib_audio_|hx_drv_pdm_|io_pdm_|hx_drv_i2s_|dw_i2s_|bf::PdmInitOnce|"
                       r"bh::RuntimeEnsureModel|bh::ModelInit|AllocateTensors|bh_port_pdm_start")
CAPTURE_ROOTS = [r"^bf::PdmInitOnce\(", r"^__wrap_io_pdm_rx_open$", r"^__wrap_hx_drv_pdm_register_cb$",
                 r"^bh_port_pdm_start\(", r"^bh_port_pdm_stop\(", r"::RxGuard\(", r"::ErrorGuard\(",
                 r"^pdm_rx0_(rx|err|clip)_ISR$", r"^hx_lib_audio_rx_callback$", r"::OnAudio\("]
# True cycles per function on that path, each reviewed in PDM_SAFETY_DECISION.md.
# Filled from the reviewed build; any change must be reviewed again.
REVIEWED_LOOPS_FILE = "boot_first_reviewed_loops.json"
SEMANTIC = r"tflite|flatbuffers|^mli_|birdhouse::|^bh::|TfLite|^bh_port_pdm_(start|stop|diag)|OnAudio|DiagRow"
# This application's entry point and port services; the call sites redirected to
# the PDM replacement and guard, and to the wrapped console setup; and the
# original build's de-init hook, which this build does not have (nothing but the
# never-installed error callback reaches that path, checked above).
EXPECTED_CHANGED = {"main", "bh_port_vendor_busy()", "bh_port_printf(char const*, ...)",
                    "bh_port_print_platform_info()", "board_main", "hx_drv_pdm_init", "hx_lib_audio_init",
                    "hx_lib_audio_deinit"}


# --------------------------------------------------------------------------- image
class Image:
    """Disassembly plus symbols and bytes; everything the checks look at."""

    def __init__(self, disassembly, symbols, read_bytes, data_sections=(), redisassemble=None):
        self.read_bytes = read_bytes
        self.redisassemble = redisassemble  # (start, stop) -> [(address, text)]
        self.data_sections = list(data_sections)  # (address, bytes)
        self.symbols = sorted(symbols)            # (address, size, type, name)
        self.by_name = {}
        for address, size, kind, name in self.symbols:
            self.by_name.setdefault(name, (address, size, kind))
        self._starts = [s[0] for s in self.symbols]
        parts = re.split(r"^([0-9a-f]{8}) <(.+)>:\n", disassembly, flags=re.M)
        self.functions = collections.OrderedDict()
        self.copies = collections.defaultdict(list)
        for i in range(1, len(parts), 3):
            lines = instructions(parts[i + 2])
            entry = {"start": int(parts[i], 16), "lines": lines, "name": parts[i + 1]}
            self.functions.setdefault(parts[i + 1], entry)
            self.copies[parts[i + 1]].append(entry)
        for entry in (e for group in self.copies.values() for e in group):
            entry["tables"] = {}
            for _ in range(8):  # a switch may sit inside a case decoded only on resync
                before = len(entry["tables"])
                self._decode_tables(entry)
                self._resync(entry)
                if len(entry["tables"]) == before:
                    break

    # A switch is "<bound check on rI>; ld[b|h] rN,[TABLE,rI]; add_s rN,rN,TABLE;
    # j_s [rN]". The table that follows is data, not instructions.
    def _decode_tables(self, entry):
        entry["unresolved"] = []
        lines = entry["lines"]
        removed = set()
        for i, (address, text) in enumerate(lines):
            if not re.match(r"j(_s)?(\.d)?\s+\[r\d+\]", text) or address in entry["tables"]:
                continue
            window = [t for _, t in lines[max(0, i - 24):i]]
            if not any(re.match(r"add(_s)?\s+r\d+,r\d+,0x[0-9a-f]+", t) for t in window[-2:]):
                continue  # an indirect jump through a pointer, not a table
            load = next((m for t in reversed(window)
                         for m in [re.match(r"ld([bh]?)(?:_s)?((?:\.[a-z]+)*)\s+r\d+,\[(0x[0-9a-f]+),(r\d+)\]", t)]
                         if m), None)
            if not load:
                entry["unresolved"].append(address)
                continue
            width = {"b": 1, "h": 2, "": 4}[load.group(1)]
            signed = ".x" in load.group(2)
            table, index = int(load.group(3), 16), load.group(4)
            count = None
            load_at = next(a for a, t in reversed(lines[max(0, i - 24):i]) if t == load.group(0) or t.startswith(load.group(0)))
            for _, t in lines:  # "brlo rI,K,<the load>" is how such a switch is entered
                m = re.match(r"brlo(?:\.n?t)?\s+%s,(0x[0-9a-f]+|\d+)\b.*;%x <" % (index, load_at), t)
                if m:
                    count = int(m.group(1), 0)
            for t in reversed(window if count is None else []):
                m = re.match(r"(cmp(?:_s)?|brhs|brhi|brlo|brls)(?:\.n?t)?\s+%s,(0x[0-9a-f]+|\d+)\b" % index, t)
                if m:
                    limit = int(m.group(2), 0)
                    count = limit if m.group(1) in ("brhs", "brlo") else limit + 1
                    break
            raw = self.read_bytes(table, count * width) if count and count <= 512 else None
            if raw is None:
                entry["unresolved"].append(address)
                continue
            code = {1: "b", 2: "h", 4: "i"}[width]
            values = struct.unpack("<%d%s" % (count, code if signed else code.upper()), raw)
            targets = [table + v for v in values]
            entry["tables"][address] = targets
            first_case = min([t for t in targets if t > table] or [table])
            removed.update(a for a, _ in lines if table <= a < first_case)
            entry.setdefault("table_data", []).append(tuple(values))
        if removed:
            entry["lines"] = [(a, t) for a, t in lines if a not in removed]

    # Linear decoding of table bytes can swallow the first instruction of a case:
    # decode again from every case address that is not an instruction boundary.
    def _resync(self, entry):
        if self.redisassemble is None:
            return
        pending = sorted({t for targets in entry["tables"].values() for t in targets})
        for target in pending:
            known = {a for a, _ in entry["lines"]}
            if target in known or not entry["start"] < target <= max(known, default=0) + 64:
                continue
            fresh, sync = [], target + 64
            for address, text in self.redisassemble(target, target + 64):
                if address in known:
                    sync = address
                    break
                fresh.append((address, text))
            entry["lines"] = sorted([x for x in entry["lines"] if not target <= x[0] < sync] + fresh)

    def containing(self, address):
        import bisect
        i = bisect.bisect_right(self._starts, address) - 1
        while i >= 0 and address - self.symbols[i][0] < 0x100000:
            start, size, _, name = self.symbols[i]
            if start <= address < start + max(size, 1):
                return name, address - start
            i -= 1
        return None

    # ------------------------------------------------------------ call graph
    def targets(self, name):
        """Functions entered from `name` by a direct call or tail jump."""
        out = []
        for entry in self.copies.get(name, []):
            for _, text in entry["lines"]:
                m = re.match(r"(b|bl|j|jl|br|bb)\S*\s.*;[0-9a-f]+ <(.+)>$", text)
                if m:
                    target = re.sub(r"\+0x[0-9a-f]+$", "", m.group(2))
                    if target != name:
                        out.append(target)
        return out

    def callers(self, name):
        return {f for f in self.functions if name in self.targets(f)}

    def references(self, name):
        """Functions that use the address of `name` as a value."""
        if name not in self.by_name:
            return set()
        pattern = re.compile(r"0x%x\b" % self.by_name[name][0])
        return {f for f in self.functions
                if any(pattern.search(t.split(";")[0]) for e in self.copies[f] for _, t in e["lines"])}

    def data_words(self, value):
        needle = struct.pack("<I", value)
        hits = []
        for address, blob in self.data_sections:
            offset = blob.find(needle)
            while offset >= 0:
                if offset % 4 == 0:
                    hits.append(address + offset)
                offset = blob.find(needle, offset + 1)
        return hits

    def closure(self, patterns):
        todo = [f for p in patterns for f in self.functions if re.search(p, f)]
        seen = []
        while todo:
            f = todo.pop(0)
            if f in seen or f not in self.functions:
                continue
            seen.append(f)
            todo += self.targets(f)
        return seen

    # ------------------------------------------------------------ loops
    def cycles(self, name):
        """Strongly connected components of the control-flow graph."""
        entry = self.functions[name]
        lines = entry["lines"]
        index = {a: i for i, (a, _) in enumerate(lines)}
        succ = [[] for _ in lines]
        delayed = {}
        # Zero-overhead loops: "lp END" repeats the instructions up to END with
        # no branch instruction at the bottom.
        for i, (_, text) in enumerate(lines):
            end = re.match(r"lp(ne|nz)?\s.*;([0-9a-f]+) <", text)
            if end and i + 1 < len(lines):
                body = [k for k, (a, _) in enumerate(lines) if k > i and a < int(end.group(2), 16)]
                if body:
                    succ[body[-1]].append(i + 1)
        for i, (address, text) in enumerate(lines):
            mnemonic = text.split()[0]
            plain = mnemonic.split(".")[0]
            fall, jumps = True, []
            target = re.search(r";([0-9a-f]+) <", text)
            is_call = re.match(r"(bl|jl)", plain) and not re.match(r"(blo|bls|blt|ble)(_s)?$", plain)
            if re.match(r"leave_s", plain) and "pcl" in text:
                fall = False
            elif is_call:
                pass
            elif plain.startswith("j"):
                fall = plain not in ("j", "j_s")
                jumps = entry["tables"].get(address, [])
            elif re.match(r"(b|br|bb|dbnz)", plain) and not re.match(r"(bset|bclr|bmsk|bic|btst|bxor)", plain):
                fall = plain not in ("b", "b_s")
                if target:
                    jumps = [int(target.group(1), 16)]
            edges = [index[t] for t in jumps if t in index]
            if "d" in mnemonic.split(".")[1:] and i + 1 < len(lines):  # ".d", not ".di"
                succ[i].append(i + 1)
                delayed[i + 1] = edges + ([i + 2] if fall and i + 2 < len(lines) else [])
                continue
            if i in delayed:
                succ[i] += delayed[i]
                continue
            succ[i] += edges
            if fall and i + 1 < len(lines):
                succ[i].append(i + 1)
        # Tarjan, iterative
        order, low, on, stack, found = {}, {}, set(), [], []
        for root in range(len(lines)):
            if root in order:
                continue
            work = [(root, 0)]
            while work:
                node, k = work.pop()
                if k == 0:
                    order[node] = low[node] = len(order)
                    stack.append(node)
                    on.add(node)
                if k < len(succ[node]):
                    work.append((node, k + 1))
                    nxt = succ[node][k]
                    if nxt not in order:
                        work.append((nxt, 0))
                    elif nxt in on:
                        low[node] = min(low[node], order[nxt])
                    continue
                if low[node] == order[node]:
                    component = []
                    while True:
                        member = stack.pop()
                        on.discard(member)
                        component.append(member)
                        if member == node:
                            break
                    if len(component) > 1 or node in succ[node]:
                        found.append(sorted(component))
                if work:
                    parent = work[-1][0]
                    low[parent] = min(low[parent], low[node])
        return [[lines[i][0] for i in c] for c in sorted(found)]

    # ------------------------------------------------------------ comparison
    def meanings(self, address):
        """What a 32-bit literal may stand for if it is an address: an offset
        from a symbol at or shortly before it (compilers also form "base past
        the object" addresses), or the content of anonymous constant data."""
        import bisect
        found, covered = set(), False
        i = bisect.bisect_right(self._starts, address) - 1
        while i >= 0 and address - self.symbols[i][0] < 0x400:
            start, size, _, name = self.symbols[i]
            found.add((name, address - start))
            covered = covered or start <= address < start + size
            i -= 1
        while i >= 0 and address - self.symbols[i][0] < 0x100000:
            start, size, _, name = self.symbols[i]
            if start <= address < start + size:  # inside a large object
                found.add((name, address - start))
                covered = True
            i -= 1
        if not covered and self.read_bytes(address, 1) is not None:
            text = b""
            while len(text) < 200:
                byte = self.read_bytes(address + len(text), 1)
                if byte is None or byte == b"\0":
                    break
                text += byte
            if all(32 <= c < 127 or c in (9, 10, 13) for c in text):
                found.add(("string", text))
            else:
                found.add(("bytes", self.read_bytes(address, 12)))
        return found

    def normalised(self, entry):
        """[(instruction with 32-bit literals blanked, literal values)]"""
        out = []
        for _, text in entry["lines"]:
            target = re.search(r";([0-9a-f]+) <(.+)>$", text)
            body = text.split("\t;")[0].split(" ;")[0]
            suffix = ""
            if target:
                body = re.sub(r"-?\d+\s*$", "", body).rstrip()  # the PC-relative offset
                symbol = target.group(2)
                # Branches inside the function: keep the offset, not the name.
                if symbol.split("+")[0] == entry["name"]:
                    symbol = "self+%d" % (int(target.group(1), 16) - entry["start"])
                suffix = " <%s>" % symbol
            literals = [int(v, 16) for v in re.findall(r"0x([0-9a-f]{8})\b", body)]
            out.append((re.sub(r"0x[0-9a-f]{8}\b", "#", body) + suffix, tuple(literals)))
        return out + [("table %r" % (t,), ()) for t in entry.get("table_data", [])]


def same_code(ours, entry, theirs, other):
    """Instruction by instruction. A literal that differs must be the same
    symbol and offset, or the same string, in both images."""
    a, b = ours.normalised(entry), theirs.normalised(other)
    if len(a) != len(b):
        return False
    for (text_a, lits_a), (text_b, lits_b) in zip(a, b):
        if text_a != text_b or len(lits_a) != len(lits_b):
            return False
        for x, y in zip(lits_a, lits_b):
            if x != y and not ours.meanings(x) & theirs.meanings(y):
                return False
    return True


def instructions(text):
    out = []
    for line in text.splitlines():
        m = re.match(r"^\s*([0-9a-f]+):\s+(\S.*)$", line)
        if m and not m.group(2).startswith("Address "):  # objdump range notice
            out.append((int(m.group(1), 16), m.group(2).rstrip()))
    return out


def load_image(tool, elf):
    disassembly = base.run([tool("objdump"), "-d", "-C", "--no-show-raw-insn", elf])
    symbols = []
    for line in base.run([tool("nm"), "-S", "-C", "-n", elf]).splitlines():
        m = re.match(r"^([0-9a-f]+)\s+(?:([0-9a-f]+)\s+)?(\w)\s+(.*)$", line)
        if m:
            symbols.append((int(m.group(1), 16), int(m.group(2) or "0", 16), m.group(3), m.group(4)))
    sections = base.elf_sections(tool, elf)
    blobs = []
    with open(elf, "rb") as handle:
        for s in sections:
            if s["type"] != "NOBITS":
                handle.seek(s["offset"])
                blobs.append((s["addr"], handle.read(s["size"]), s["name"]))

    def read_bytes(address, size):
        for start, blob, _ in blobs:
            if start <= address and address + size <= start + len(blob):
                return blob[address - start:address - start + size]
        return None

    def redisassemble(start, stop):
        return instructions(base.run([tool("objdump"), "-d", "-C", "--no-show-raw-insn",
                                      "--start-address=0x%x" % start, "--stop-address=0x%x" % stop, elf]))

    return Image(disassembly, symbols, read_bytes,
                 [(a, b) for a, b, n in blobs if n not in (".text", ".vector", ".ivt")], redisassemble)


# --------------------------------------------------------------------------- checks
def only(report, group, label, found, allowed):
    report.add(group, label, set(found) <= set(allowed) and bool(found), sorted(found))


def check_content(image, report):
    names = [s[3] for s in image.symbols]
    hits = sorted(n for n in names if re.search(FORBIDDEN, n) and n != "__wrap_xprintf_setup")
    report.add("content", "no vendor application, EI device, camera, IMU, XIP, WebUSB or AT symbols",
               not hits, hits[:8])


def check_pdm(image, report):
    f = image.functions
    report.add("pdm", "vendor io_pdm_rx_open is not linked",
               "io_pdm_rx_open" not in f and "__wrap_io_pdm_rx_open" in f)
    report.add("pdm", "hx_drv_pdm_init opens through the replacement",
               "__wrap_io_pdm_rx_open" in image.targets("hx_drv_pdm_init"), image.targets("hx_drv_pdm_init"))
    only(report, "pdm", "only the guard reaches the vendor callback registration",
         image.callers("hx_drv_pdm_register_cb"), {"__wrap_hx_drv_pdm_register_cb"})
    only(report, "pdm", "only the audio library registers callbacks, through the guard",
         image.callers("__wrap_hx_drv_pdm_register_cb"), {"hx_lib_audio_init"})
    for name in ("hx_drv_pdm_register_cb",):
        address = image.by_name.get(name, (0,))[0]
        report.add("pdm", "no pointer to the vendor registration is taken or stored",
                   not image.references(name) and not image.data_words(address),
                   sorted(image.references(name)))
    for name in ("hx_lib_audio_err_callback", "hx_lib_audio_rx_callback"):
        address = image.by_name.get(name, (0,))[0]
        report.add("pdm", name + " is only handed to the guarded registration",
                   image.references(name) == {"hx_lib_audio_init"} and not image.callers(name)
                   and not image.data_words(address),
                   sorted(image.references(name) | image.callers(name)))
    setters = image.callers("io_pdm_rx_ioctl")
    report.add("pdm", "driver ioctl (callback fields) is used by the PDM HAL only",
               bool(setters) and all(c.startswith("hx_drv_pdm_") for c in setters), sorted(setters))
    only(report, "pdm", "audio de-initialisation is reached from the never-installed error callback only",
         image.callers("hx_lib_audio_deinit"), {"hx_lib_audio_err_callback"})
    only(report, "pdm", "audio initialisation: the one-shot gate, or the never-installed error callback",
         image.callers("hx_lib_audio_init"), {"bf::PdmInitOnce()", "hx_lib_audio_err_callback"})
    only(report, "pdm", "audio start: the port, or the never-installed error callback",
         image.callers("hx_lib_audio_start"),
         {"bh_port_pdm_start(bh::Capture*)", "hx_lib_audio_err_callback"})
    only(report, "pdm", "PDM initialisation is called by the run command only",
         image.callers("bf::PdmInitOnce()"), {"bf::(anonymous namespace)::RunOnce()"})
    direct = image.callers("_dma_chan_enable")
    only(report, "pdm", "every DMA enable passes the diagnostic wrapper", direct, {"__wrap__dma_chan_enable"})
    # pdm_rx0_clip_ISR tests the error callback pointer but jumps through the
    # clip callback, which nothing sets. It stays unreachable only while the
    # PDM clip interrupt is never enabled.
    lines = [t for _, t in f.get("__wrap_io_pdm_rx_open", {"lines": []})["lines"]]
    sites = [i for i, t in enumerate(lines) if t.endswith("<int_enable>")]
    enablers = {c for c in image.callers("int_enable") if re.search(r"pdm|hx_lib_audio|^bf::|^bh_port_", c)}
    report.add("pdm", "PDM code enables the error interrupt only, never the clip interrupt",
               enablers == {"__wrap_io_pdm_rx_open"} and len(sites) == 1 and sites[0] > 0 and
               re.match(r"ldb(_s)?\tr0,\[r\d+,(61|0x3d)\]$", lines[sites[0] - 1]) is not None,
               sorted(enablers))
    body = " ".join(lines)
    report.add("pdm", "replacement open holds both limits (4,000,000 polls; 40,000,000 ticks)",
               bool(re.search(r"0x3d090[01]\b", body)) and bool(re.search(r"0x2625(a00|9ff)\b", body)),
               "constants in __wrap_io_pdm_rx_open")


def constructors(image):
    start = image.by_name["__CTOR_LIST__"][0]
    end = image.by_name["__CTOR_END__"][0]
    found = []
    for address in range(start, end + 4, 4):
        raw = image.read_bytes(address, 4)
        value = struct.unpack("<I", raw)[0] if raw else 0
        hit = image.containing(value)
        if hit and hit[1] == 0 and hit[0] in image.functions:
            found.append(hit[0])
    return found


def check_startup(image, probe, report):
    ctors = constructors(image)
    report.add("startup", "static constructors are the two reviewed ones", set(ctors) == EXPECTED_CTORS, ctors)
    for name in ("board_main", "board_init"):
        ours = [t for t in image.targets(name)]
        theirs = [("__wrap_xprintf_setup" if t == "xprintf_setup" else t) for t in probe.targets(name)]
        report.add("startup", name + " calls the same functions as the observed Boot Probe (console wrapped)",
                   ours == theirs and bool(ours), {"ours": len(ours), "probe": len(theirs),
                                                   "diff": sorted(set(ours) ^ set(theirs))})
    stub = [t for _, t in image.functions.get("__wrap_xprintf_setup", {"lines": []})["lines"]]
    report.add("startup", "console setup is an empty function", stub[:1] == ["j_s\t[blink]"], stub[:3])
    roots = [r"^%s$" % re.escape(c) for c in ctors] + [
        r"^board_main$", r"^bf_board_start$", r"^bf_uart_start$", r"^bf_wait_ms$", r"^bf_red$",
        r"^bf::ConsoleMarker\(", r"::Info\(\)$", r"^bf::ConsoleOptical\(", r"^bf::LedOn\("]
    for pattern in roots:
        if not any(re.search(pattern, f) for f in image.functions):
            report.add("startup", "pre-run function present: " + pattern, False)
    reached = image.closure(roots)
    bad = sorted(f for f in reached if re.search(AUDIO_OR_MODEL_INIT, f))
    report.add("startup", "constructors, bring-up, marker and identity reach no audio or model initialisation",
               not bad and len(reached) > len(roots), bad or "%d functions" % len(reached))


def check_serial(image, report):
    for name in ("xfunc_out", "outptr"):
        if name not in image.by_name:
            report.add("serial", name + " symbol present", False)
            continue
        only(report, "serial", name + " is touched by xputc only, so vendor console output is dropped",
             image.references(name), {"xputc"})
    body = [t.split("\t") for _, t in image.functions.get("_write", {"lines": []})["lines"]]
    report.add("serial", "newlib _write is the failing stub", ["mov_s", "r0,-1"] in body and len(body) <= 5,
               len(body))
    only(report, "serial", "only the application obtains the UART device",
         image.callers("hx_drv_uart_get_dev"), {"bf_uart_start"})
    writers = {f for f in image.functions
               if any("0x80014100" in t for e in image.copies[f] for _, t in e["lines"])
               and any(re.match(r"sr(_s)?\s", t) for e in image.copies[f] for _, t in e["lines"])}
    only(report, "serial", "UART1 transmit register is written by bh_try_put only", writers, {"bh_try_put"})


def loop_inventory(image):
    out = {}
    for name in image.closure(CAPTURE_ROOTS):
        cycles = image.cycles(name)
        if cycles:
            out[name] = len(cycles)
    return out


def indirect_inventory(image):
    """Register-indirect transfers (not returns) per function on that path. The
    closure follows direct calls only, so every one of these was reviewed."""
    out = {}
    for name in image.closure(CAPTURE_ROOTS):
        sites = sum(1 for _, text in image.functions[name]["lines"]
                    if re.match(r"jl?[a-z_.]*\t\[(r\d+|fp)\]", text))
        if sites:
            out[name] = sites
    return out


def check_indirect(image, reviewed, report):
    found = indirect_inventory(image)
    report.add("loops", "register-indirect transfers on the capture path equal the reviewed set",
               found == reviewed, {k: [found.get(k), reviewed.get(k)] for k in set(found) | set(reviewed)
                                   if found.get(k) != reviewed.get(k)})
    report.facts["capture_path_indirect"] = found


def check_loops(image, reviewed, report):
    found = loop_inventory(image)
    missing = [p for p in CAPTURE_ROOTS if not any(re.search(p, f) for f in image.functions)]
    report.add("loops", "every capture-path root is linked", not missing, missing)
    report.add("loops", "true cycles reachable on the capture path equal the reviewed set", found == reviewed,
               {k: [found.get(k), reviewed.get(k)] for k in set(found) ^ set(reviewed)
                | {k for k in set(found) & set(reviewed) if found[k] != reviewed[k]}})
    report.facts["capture_path_loops"] = found


def compare(image, original):
    """(common, changed, new) over function names, instruction by instruction."""
    changed, new, common = [], [], []
    for name in image.functions:
        if name not in original.functions:
            new.append(name)
            continue
        common.append(name)
        if not all(any(same_code(image, e, original, other) for other in original.copies[name])
                   for e in image.copies[name]):
            changed.append(name)
    return common, changed, new


def check_semantics(image, original, report):
    common, changed, new = compare(image, original)
    model = [n for n in common if re.search(SEMANTIC, n)]
    report.add("semantics", "model, preprocessing, runtime and PDM start/stop code equals the original build",
               len(model) > 300 and not [n for n in changed if re.search(SEMANTIC, n)]
               and not [n for n in new if re.search(SEMANTIC, n)],
               {"compared": len(model), "changed": [n[:90] for n in changed if re.search(SEMANTIC, n)][:6],
                "new": [n[:90] for n in new if re.search(SEMANTIC, n)][:6]})
    report.add("semantics", "other shared functions differ only where intended", set(changed) <= EXPECTED_CHANGED,
               {"compared": len(common), "changed": sorted(changed)[:8], "new": len(new)})


def check_memory(tool, elf, ldscript, manifest, report):
    regions = base.parse_regions(ldscript)
    secs = base.elf_sections(tool, elf)
    syms = base.elf_symbols(tool, elf)
    usage, outside = {}, []
    for s in secs:
        if not s["size"]:
            continue
        r = base.region_of(s["addr"], regions)
        if r is None or s["addr"] + s["size"] > sum(regions[r]):
            outside.append(s["name"])
            continue
        usage[r] = max(usage.get(r, 0), s["addr"] + s["size"] - regions[r][0])
    report.add("memory", "all allocated sections lie inside linker regions", not outside, outside)
    free = {r: regions[r][1] - usage.get(r, 0) for r in regions}
    report.facts["memory"] = {r: {"used": usage.get(r, 0), "length": regions[r][1], "free": free[r]}
                              for r in regions}
    report.facts["sections"] = {s["name"]: s["size"] for s in secs if s["size"]}
    policy = base.POLICY
    report.add("memory", "ICCM1 margin", free["ICCM1"] >= policy["iccm1_min_free_bytes"], free["ICCM1"])
    report.add("memory", "SYSTEM0 margin", free["SYSTEM0"] >= policy["system0_min_free_bytes"], free["SYSTEM0"])
    heap = syms["__end_heap"]["addr"] - syms["__start_heap"]["addr"]
    stack = syms["__stack_top"]["addr"] - syms["__end_heap"]["addr"]
    report.facts["heap_bytes"], report.facts["stack_bytes"] = heap, stack
    report.add("memory", "heap margin and 8 KB stack", heap >= policy["heap_min_bytes"] and stack >= 8188,
               [heap, stack])
    for label, pattern, size, region, align in (
            ("tensor arena", r"bh::\(anonymous namespace\)::g_arena$", policy["arena_bytes"], "SYSTEM0", 16),
            ("PCM buffer", r"bh::\(anonymous namespace\)::g_pcm$", policy["pcm_bytes"], "SYSTEM0", 2),
            ("feature buffer", r"bh::\(anonymous namespace\)::g_features$", policy["feature_bytes"], "SYSTEM0", 1),
            ("DMA buffer", r"^\(anonymous namespace\)::g_dma_buffer$", policy["dma_bytes"], "DCCM", 32)):
        _, s = base.find_symbol(syms, pattern)
        report.add("memory", "%s: %d bytes in %s, aligned %d" % (label, size, region, align),
                   s is not None and s["size"] == size and base.region_of(s["addr"], regions) == region
                   and s["addr"] % align == 0, s and [hex(s["addr"]), s["size"]])
    _, s = base.find_symbol(syms, r"birdhouse::g_student_final_int8_model_data$")
    blob = base.read_elf_bytes(secs, elf, s["addr"], s["size"]) if s else None
    sha = hashlib.sha256(blob).hexdigest() if blob else None
    report.facts["model_sha256_in_elf"] = sha
    report.add("memory", "model bytes in the ELF are the frozen model",
               sha == manifest["sha256"] and s["size"] == manifest["size_bytes"], sha)
    init = [x["name"] for x in secs if x["name"] in (".init_array", ".preinit_array") and x["size"]]
    report.add("memory", "no .init_array or .preinit_array", not init, init)


def object_contents(tool, path):
    """Section bytes and relocations of an object file (symbol bindings excluded)."""
    text = base.run([tool("objdump"), "-s", "-r", path])
    return [line for line in text.splitlines() if "file format" not in line]


def check_object(tool, build_dir, report):
    original = os.path.join(build_dir, "birdhouse/vendor/pdm_rx.o")
    derived = os.path.join(build_dir, "birdhouse/bf_pdm_rx_vendor.o")
    ok = os.path.isfile(original) and os.path.isfile(derived)
    report.add("object", "derived PDM object has the pinned object's section bytes and relocations",
               ok and object_contents(tool, original) == object_contents(tool, derived))
    if ok:
        report.facts["pdm_object_sha256"] = hashlib.sha256(open(original, "rb").read()).hexdigest()


STACK_CHAINS = {
    "inference": [r"^.*:int main\(\)$", r"bh::RuntimePoll\(\)", r"bh::\{anonymous\}::ProcessPcm\(",
                  r"bh::ModelInvoke\(\)", r"tflite::MicroInterpreter::Invoke\(\)",
                  r"tflite::MicroGraph::InvokeSubgraph\(",
                  r"kernels/(conv|depthwise_conv|fully_connected)\.cc:.*Eval\(", r"EvalMliQuantized"],
    "identity_print": [r"^.*:int main\(\)$", r"bf::ConsolePoll\(\)", r"Info\(\)",
                       # GCC writes a variadic function's name as ")" in .su files.
                       r"bh::RuntimePrintInfo\(\)", r"bf_board\.cc:\d+:\d+:\)$", r"bf::VPrintf\("],
}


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
        report.add("stack", "%s: partial frame sum below half of the stack (not a bound)" % name,
                   bool(frames) and total <= stack // 2, "%d of %d" % (total, stack))
        report.add("stack", "%s: frame data found for each listed function" % name, not missing, missing)
    out["verdict"] = "UNPROVEN: library, MLI, interrupt nesting and indirect frames are not included"
    report.facts["stack_chains"] = out


class Report(base.Report):
    pass


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build-dir", required=True, help="sdk_make.sh output directory")
    ap.add_argument("--original-elf", required=True, help="preserved original full build")
    ap.add_argument("--probe-elf", required=True, help="ELF of the observed Boot Probe")
    ap.add_argument("--recovery-baseline", help="opt-in recovery comparison against the installed boot-first ELF")
    ap.add_argument("--ldscript", required=True)
    ap.add_argument("--manifest", required=True)
    ap.add_argument("--toolchain-bin", required=True)
    ap.add_argument("--json-out")
    ap.add_argument("--print-loops", action="store_true", help="print the loop inventory and stop")
    args = ap.parse_args(argv)

    def tool(name):
        return os.path.join(args.toolchain_bin, "arc-elf32-" + name)

    elf = os.path.join(args.build_dir, "obj_socket_24/gnu_arcem9d_wei_r16/WEI_FW_gnu_arcem9d_wei_r16.elf")
    for path in (elf, args.original_elf, args.probe_elf, args.ldscript, args.manifest):
        if not os.path.isfile(path):
            print("missing input: " + path, file=sys.stderr)
            return 2
    image = load_image(tool, elf)
    if args.print_loops:
        for name in image.closure(CAPTURE_ROOTS):
            for cycle in image.cycles(name):
                print("%s\t%08x..%08x\t%d instructions" % (name, cycle[0], cycle[-1], len(cycle)))
        return 0
    here = os.path.dirname(os.path.abspath(__file__))
    review = json.load(open(os.path.join(here, REVIEWED_LOOPS_FILE), encoding="utf-8"))
    reviewed = review["loops"]
    manifest = json.load(open(args.manifest, encoding="utf-8"))
    report = Report()
    check_content(image, report)
    check_pdm(image, report)
    check_startup(image, load_image(tool, args.probe_elf), report)
    check_serial(image, report)
    check_loops(image, reviewed, report)
    check_indirect(image, review["indirect"], report)
    original = load_image(tool, args.original_elf)
    if args.recovery_baseline:
        import model_recovery_audit
        baseline = load_image(tool, args.recovery_baseline)
        check_semantics(baseline, original, report)
        model_recovery_audit.validate(sys.modules[__name__], image, baseline, args.recovery_baseline,
                                      tool, elf, args.ldscript, report)
    else:
        check_semantics(image, original, report)
    check_memory(tool, elf, args.ldscript, manifest, report)
    check_object(tool, args.build_dir, report)
    check_stack(args.build_dir, report)
    report.facts["elf"] = {"size_bytes": os.path.getsize(elf),
                           "sha256": hashlib.sha256(open(elf, "rb").read()).hexdigest()}
    report.facts["original_elf_sha256"] = hashlib.sha256(open(args.original_elf, "rb").read()).hexdigest()
    report.facts["probe_elf_sha256"] = hashlib.sha256(open(args.probe_elf, "rb").read()).hexdigest()
    result = {"status": "PASS" if report.ok else "FAIL", "checks": report.checks, "facts": report.facts}
    if args.json_out:
        with open(args.json_out, "w", encoding="utf-8") as handle:
            json.dump(result, handle, indent=2)
            handle.write("\n")
    failed = [c for c in report.checks if c["status"] == "FAIL"]
    print("[boot-first audit] %d checks, %d failed -> %s" % (len(report.checks), len(failed), result["status"]))
    for c in failed:
        print("  FAIL [%s] %s: %s" % (c["group"], c["check"], c["detail"][:400]))
    return 0 if report.ok else 1


if __name__ == "__main__":
    sys.exit(main())
