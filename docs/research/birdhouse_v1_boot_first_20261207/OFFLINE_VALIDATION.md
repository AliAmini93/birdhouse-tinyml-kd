# Offline validation

2026-12-07. Every result below is a host or binary result. **None is a hardware result.**

## Candidate

| Item | Value |
|---|---|
| UF2 (private, `OFFLINE_ONLY`) | `.local-tools/port-himax/boot-first-20261207-OFFLINE_ONLY/package-s1/out/birdhouse_v1_boot_first_OFFLINE_ONLY_do_not_deploy.uf2` |
| UF2 | 958,464 bytes, 1,872 blocks, SHA-256 `e1cf67947e65a2676dfcddaaeffb149c962781884934ef9dacf6073b84988e58` |
| Addresses / family | `0x10000000`–`0x10075000`, `0xef32c892` |
| Image | 479,136 bytes, SHA-256 `d0bd90cddee33cd6564c1eeaa1eba0b6d256b8d6ca750165ee1cdc69e8a03e02` |
| ELF | SHA-256 `279314a6b394597a14c19d5ee37a101350a7ddc218e1fdba09cbe0be532a0e63` |
| Build identity | `BHF1-1a2f50dce4f6e80a`, source SHA-256 `1a2f50dce4f6e80a14300346f0c3257e84f18477c2306cd2a20c8d4abb0d28da` |

`package-r1`, `package-r2` in the same work directory are superseded intermediates and are marked so.

## Reproducibility

- Two clean builds in separate new directories: identical ELF.
- Each ELF packaged separately in the existing bubblewrap sandbox (the packager itself generates twice per run): identical image and UF2.

## Earlier build modes unaffected

Rebuilt from the same sources with the changed wrapper, each ELF is byte-identical to its preserved one: original full application `3e350b17…41eee`, Boot Probe `18a84419…87bdb`, UART probe `86b8c91d…864a5`.

## Packaging checks — 43 of 43, both runs

Stored sections and destinations verified byte for byte in the image descriptors; loader and loader-configuration regions identical to the pinned factory image; application at `0x22000` in 6 chunks; image ends below the configuration area; header CRCs; UF2 family, flags, base, contiguity (a separate `uf2_tool.py info` pass: 9 of 9); boot-first identity and gate strings present, vendor and probe markers absent.

`.gcc_except_table` (96 bytes) is not stored by the vendor generator, exactly as in vendor builds. The packager gained a `--boot-first <build-id>` content check; other modes are unchanged.

## Binary audit — 46 of 46, both builds (`tools/himax/boot_first_audit.py`)

| Group | What is checked |
|---|---|
| content | no vendor application symbols |
| pdm | replacement open and guards are the only paths; error interrupt only; both ready limits |
| startup | the two known constructors; `board_main`/`board_init` call what the Boot Probe called; no audio or model initialisation reachable before a run |
| serial | one transmitter; vendor console output goes nowhere |
| loops | reviewed set of cycles and of indirect transfers on the capture path |
| semantics | model, preprocessing, runtime and PDM start/stop code equal to the original full build; other shared functions differ only where intended |
| memory | regions, buffer sizes and alignment, frozen model bytes |
| object | derived vendor PDM object keeps its code and data |
| stack | partial frame sums (inventory only) |

It replaces `postlink_audit.py` for this image, because that script requires the vendor application's hooks and call chain.

Operator and tensor contract (`verify_tflm_ops.py`): **83 of 83** on both builds.

## Memory

| Region | Used | Free |
|---|---:|---:|
| ICCM1 (code) | 193,340 | 134,340 |
| SYSTEM0 (data, arena, audio) | 571,772 | 867,972 |
| DCCM (bss, heap, stack) | 52,240 | 201,712 (heap) |

Stack 8 KB (8,188 usable). Tensor arena 262,144 B, PCM 160,000 B, features 9,960 B, DMA buffer 16,384 B; all static for the whole run, so no buffer is released while DMA could still write it. Stack use is **unproven** ([details](BOOT_FIRST_IMPLEMENTATION.md#what-is-not-proven)).

## Host tests (final sources)

Native suites, normal and ASan+UBSan, **2,014 checks, 0 failed in each**:

| diag | capture | pdm_port | pdm_diag | runtime | console | preprocess | boot_first | tflm_inference |
|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| 71 | 281 | 95 | 266 | 466 | 40 | 21 | 188 | 586 |

The vendor-configuration operator negative control is blocked as expected.

Tool tests: Python **84** (boot_first 46, offline_tools 11, deployment_barriers 10, uart_candidate 5, uart_release 4, pdm_safety 4, pdm_quiescence 4); JavaScript **17** (previous listener 6, the two new PowerShell lines 11). All pass. The `console` suite and the 2026-11-13 PDM tests exercise the original application's sources, which remain unchanged apart from one added counter function.

## Negative controls (in the boot-first tests)

- **Binary mutations (15), each rejected by the audit:** the original application; second callback registration; second audio initialisation; installed vendor error callback; clip interrupt enabled; removed ready limit; identity reaching audio; second UART writer; vendor console given an output; new wait loop; new indirect call; changed model arithmetic; changed kernel constant; extra constructor; one flipped model byte.
- **Safeguards removed from the source (15), each failing a behaviour test or the build:** late-completion guard; vendor error callback replacement; error-to-capture failure; ready time limit; close of a failed driver; driver table check; identity before run; arm before run; one attempt only; identity before arm; identity not counted after transmit failure; identity touching PDM; sticky transmit fault; receive-gap marking; changed threshold text.
- **Other:** control-flow finder on hand-written listings; package content rejects another build or model; the expected lines of the owner command equal what the console code prints; wrapper rejects other make targets.

## Limits

- The PDM, DMA, interrupt and UART behaviour in host tests is a fake. Equivalence of the replacement open to the vendor function rests on disassembly.
- The audit follows direct calls; indirect transfers are reviewed on the capture path only.
- The PowerShell lines were translated and run against a fake port. No PowerShell exists on this host; Windows parsing and driver behaviour are untested.
- ARC MLI numerics, timing, microphone, stack depth and every physical interface are unmeasured.

## Reproduce

```text
tools/himax/sdk_make.sh <new-out> BH_BOOT_FIRST=1 -j8
python tools/himax/boot_first_audit.py --build-dir <out> --original-elf ... --probe-elf ... --ldscript ... --manifest ... --toolchain-bin ...
python tools/himax/package_offline.py --elf ... --work <new dir> --toolchain-bin ... --manifest ... --boot-first <build-id>
make -C firmware/himax_arc/tests run-all            # also with SAN=1
BH_BF_BUILD=<out> BH_BF_HOST=<host-build>/overlay python tools/himax/tests/test_boot_first.py
node --test tools/himax/tests/*.js
```
