# Offline build validation

2026-12-07. Every result below is a PC or binary result. **None is a hardware result, and ARC inference is not verified offline.**

## Candidate

One file. Not deployed; packaging success is not permission to deploy.

| Item | Value |
|---|---|
| UF2 (private, `OFFLINE_ONLY`) | `.local-tools/port-himax/model-init-fable52-20261207-OFFLINE_ONLY/package-c1/out/birdhouse_v1_model_init_OFFLINE_ONLY_do_not_deploy.uf2` |
| UF2 | 853,504 bytes, 1,667 blocks, SHA-256 `e3359a3f1e111a2716f662af9173bb6ed41e626be9a61176023cae2870298b42` |
| Addresses / family | `0x10000000`–`0x10068300`, `0xef32c892` |
| Image | 426,512 bytes, SHA-256 `2d970291990b726ba555add88e8310df98d8c931801b64681f6903a5207e10aa` |
| ELF | 955,664 bytes, SHA-256 `381b396b6ec31d0b9ddbc6933db78ee156d2c9b456d4644b8abe888230e41e2c` |
| Build identity | `BHF1-2bd9272eea95ad35`, source SHA-256 `2bd9272eea95ad35c4feaf5c444d8d873114fc40d869c6cbf59c1df5a361fbaa` |
| Model in the ELF | 59,760 bytes, SHA-256 `9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55` |

The identity is a hash of the first-party sources, now including `firmware/himax_arc/model_init`. It differs from the installed build's `BHF1-1a2f50dce4f6e80a`.

## Reproducibility

- Two clean builds in separate new directories (`arc-c1`, `arc-c2`): identical ELF.
- Each ELF packaged in its own bubblewrap sandbox run (`package-c1`, `package-c2`; the packager also generates twice per run): identical image and UF2.

## Earlier build modes are unaffected

The profile is opt-in (`BH_MODEL_INIT=1`). Rebuilt from the current sources with the changed wrapper, each earlier mode gives its preserved ELF byte for byte:

| Mode | ELF SHA-256 | Equal to preserved |
|---|---|---|
| Original full application | `3e350b17…b41eee` | yes |
| Boot Probe | `18a84419…d87bdb` | yes |
| UART probe | `86b8c91d…5864a5` | yes |
| Boot-first (installed) | `279314a6…2a0e63` | yes |

The changed packager turns the rebuilt boot-first ELF into the installed UF2 byte for byte (`e1cf6794…988e58`, 958,464 bytes, 43 of 43 checks).

## Binary audit: 175 of 175

`tools/himax/model_init_audit.py` on the clean build. It runs the boot-first audit's checks unchanged, except that audit's comparison with the original full build, which this profile changes on purpose and which is replaced by the stricter groups marked *new*.

| Group | Checks | What |
|---|---|---|
| content, pdm, startup, serial, object | 27 | As for the installed build: no vendor application code; one guarded path to PDM initialisation and callback registration; both wait limits; two reviewed constructors; start-up equal to the observed Boot Probe; one transmitter; vendor console output dropped |
| loops (capture path) | 3 | Cycles and register-indirect transfers on the capture path equal the earlier reviewed set: the capture loop set did not change |
| memory | 10 | See below |
| stack | 4 | The earlier chains, unchanged |
| delta *new* | 8 | Against the installed image: changed 6, added 85, removed 104 are exactly the reviewed lists; 1,139 shared functions equal instruction by instruction; three boot-first functions differ only in the interposed call; the comparison base is the installed ELF |
| original *new* | 1 | 265 shared model, preprocessing, runtime and capture functions equal the original full build, except the reviewed wrapper |
| operators *new* | 88 | `verify_tflm_ops.py` unchanged for compatibility, compiler macro state, and the MEAN and LOGISTIC objects (76); each of the three first-party kernels is linked, handed out by its registration only, requested by the bring-up only, and not a stub (12) |
| kernels *new* | 4 | No `mli_` function, no vendor ARC kernel variant, only the MEAN and LOGISTIC registrations of the SDK, no reference to either scratch bank |
| gate *new* | 12 | Each interposed function is called by its gate only; each gate from one reviewed place |
| model-only *new* | 7 | Self-test: 233 functions, none audio, PDM or DMA. Kernels and all of TFLite Micro: 470, none. Capture path (102) and interrupt path (42) reach no function of the profile. Interrupt code reaches no transmitter. LED and identity interposers reach no audio or model initialisation |
| loops (new code) *new* | 3 | Cycles (8 functions) and register-indirect transfers (9 functions) of every changed or added function equal the reviewed inventory, each cycle with a stated bound |
| stack-model *new* | 8 | Frame sums of the new chains: self-test inference 512, capture inference 468, bring-up 728, diagnostic print 752 bytes of 8,188. **An inventory, not a bound** |

The audit follows direct calls. Calls through pointers are not followed; for that reason every kernel and every function of the new objects is a starting point of its own.

The macro state the compiler sees is identical to the installed build's (same dump, byte for byte).

### Memory and layout

| Region | Used | Free | Note |
|---|---|---|---|
| ICCM1 (code) | 141,272 | 186,408 | `.text` 139,128 bytes |
| SYSTEM0 | 572,488 | 867,256 | installed build: 571,772 used |
| DCCM | 52,496 | 201,456 (heap) | stack 8,188 bytes |
| XCCM, YCCM | 32,768 each | 0 | scratch banks placed by the vendor linker script; no code refers to them |

All allocated sections lie inside their linker regions. Tensor arena: 262,144 bytes in SYSTEM0, aligned 16, unchanged. PCM buffer 160,000 bytes, feature buffer 9,960 bytes, DMA buffer 16,384 bytes aligned 32, all unchanged. No `.init_array`. The model bytes in the ELF are the frozen model.

## Packaging: 44 of 44, both runs

Stored sections and their destinations verified byte for byte in the image descriptors; loader regions `0x0`–`0x20000` and the loader configuration at `0x21000` identical to the pinned factory image; application at `0x22000` in 5 chunks; partitions do not overlap; image ends below the configuration area; header marks; UF2 family, flags, base and contiguity (a separate `uf2_tool.py info` pass: 9 of 9); boot-first identity, gate strings, build id and model hash present; model-init guard, diagnostic and verdict strings present; vendor and probe markers absent.

**One packaging check was adapted, and the first attempt was refused.** The packager required seven stored ELF sections. The seventh, `.rodata_in_data` (16 bytes in the installed image), is an input section of the MLI library's helper object and of nothing else (linker map of the installed build). An image without MLI cannot have it. For this profile the packager now requires that the section is **absent** and that exactly the remaining six are stored and verified. The refused runs are kept in `package-c1-refused-section-set` and `package-c2-refused-section-set`.

The image is shorter than the installed one (`0x68300` against `0x75000`). Its partition table does not refer to anything beyond its own end. What the flash holds above that address after a transfer was not evaluated.

## PC tests

`make -C firmware/himax_arc/tests`, always into this work's own output directory. Each row was run normally and with AddressSanitizer and UndefinedBehaviorSanitizer.

| Run | Suites | Checks | Result |
|---|---|---|---|
| Existing tests, earlier profile (`run-all`): diagnostics, capture, PDM port, PDM observer, runtime, console, preprocessing, boot-first, inference with 28 reference vectors | 9 | 2,014 | pass |
| Negative control, vendor operator configuration | 1 | 1 | blocked at `Invoke`, as required |
| Reproduction of the board failure (`BACKEND=arcmock run-arc`) | 1 | 3 | fails as described |
| New profile, PC kernel selection (`PROFILE=modelfix run-modelfix`): guard 456, gate 171 | 2 | 627 | pass |
| New profile, board kernel selection with mock MLI (`BACKEND=arcmock`): guard 428, gate 171 | 2 | 599 | pass |

Guard test content: the frozen graph; bring-up and 28 reference vectors exact; agreement of the SDK's portable kernels and the first-party kernels; the vendor kernels under the guard (`TEMP_LEAK` at node 1) and the what-if of the second defect; a leak injected at each operator kind; operand type and rank mutations; a missing bias tensor; `Prepare` error; `Init` without data; `Invoke` error; self-test lock; injected arena refusals; the arena-size sweep.

### Sanitizer reports

No report names first-party code. Reports appear in two places, both in SDK code and both expected:

- **Reproduction of the board failure:** the store through an unset pointer at `micro_allocator.cc:108`. This is the defect.
- **Injected arena refusals:** the test forces the arena to refuse a request that would have fitted, in child processes, and counts what the SDK does with the null result. Of 66 persistent and 277 temporary request positions, 41 and 122 end in an SDK fault. This cannot happen in the firmware, where the arena refuses only when it is really short and the guard does not start the SDK that short: over 1,406 real arena sizes below the requirement there is **no** fault and no report.

## Tool tests

| Test | Result |
|---|---|
| `tools/himax/tests/test_model_init.py`: 10 on the sources, 21 on the built binary and 7 on the operator layer (mostly mutated images that the audit must reject), 5 on the owner plan (its expected lines against the console's real output and the built identity) | 43 pass |
| `test_boot_first.py` on the rebuilt boot-first image | 46 pass |
| `test_first_capture_plan.py`, `test_offline_tools.py`, `test_pdm_quiescence.py`, `test_uart_candidate.py`, `test_uart_release.py` | 8, 11 (1 skipped), 4, 5 (1 skipped) pass |
| `node --test tools/himax/tests/*.js` | 17 pass |

Not run: `test_deployment_barriers.py` and `test_pdm_safety.py`. Both need the ELF of the 2026-11 candidate (`.local-tools/port-himax/bh-codex-validated/bh-candidate/…`, SHA-256 `8a280fa4…7142f`), which is not among the artifacts copied for this work. They do not cover anything changed here.

## Session

| | |
|---|---|
| Requested by the launcher | `claude --model claude-fable-5-2 --effort xhigh --permission-mode auto`, interactive |
| Local evidence | Environment `CLAUDE_CODE_EFFORT_LEVEL=xhigh`; the session metadata of Claude Code 2.1.337 records model `claude-fable-5-2` on every assistant turn, effort `xhigh` and permission mode `auto`; no other model identifier appears and no fallback was observed |
| Actual backend | Cannot be verified from the client: unknown |

## Limits

- The UART, timer, PDM, DMA and interrupt behaviour in PC tests is a fake. The MLI library in the board-selection tests is a mock; the first-party kernels make no call into it.
- The PC is a 64-bit machine. Arena figures and structure sizes on the board differ; the diagnostic line prints the board's.
- Stack depth is an inventory of frame sizes, not a bound. Timing, the ARC arithmetic and every physical interface are unmeasured.
- The audit rests on disassembly and on the reviewed lists in `tools/himax/model_init_reviewed.json`.

## Reproduce

```text
tools/himax/sdk_make.sh <new-out> BH_MODEL_INIT=1 -j8
tools/himax/sdk_make.sh <out> BH_MODEL_INIT=1 bh_tflm_config
python tools/himax/model_init_audit.py --build-dir <out> --installed-elf ... --original-elf ... --probe-elf ... --ldscript ... --manifest ... --toolchain-bin ... --kernel-src ... --macros <out>/birdhouse/tflm_config.macros
python tools/himax/package_offline.py --elf ... --work <new dir> --toolchain-bin ... --manifest ... --model-init <build-id>
make -C firmware/himax_arc/tests BUILD=<dir> PROFILE=modelfix run-modelfix                  # also BACKEND=arcmock, SAN=1
make -C firmware/himax_arc/tests BUILD=<dir> BACKEND=arcmock run-arc
BH_MI_BUILD=<out> BH_MI_MACROS=<out>/birdhouse/tflm_config.macros BH_MI_HOST=<dir>/overlay-modelfix python tools/himax/tests/test_model_init.py
```
