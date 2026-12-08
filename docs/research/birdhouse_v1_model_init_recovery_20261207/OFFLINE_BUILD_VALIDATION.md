# Offline build and validation

**Candidate BHF1-977aa1737ea7371c.** Two clean ARC builds produced the same ELF. Two independently sandboxed package work directories produced the same full UF2. Only the package-A copy is proposed for review. The date in the research directory identifies the physical incident.

| Item | Bytes | SHA-256 |
|---|---:|---|
| Full recovery ELF, both builds | 1035068 | `b387beb7cdeefb39d5ee580c463e48f74d606d7228a4c6e6ce7f5db97509f776` |
| Loader and recovery image, both packages | 482496 | `22f8d2736fe4c1fb71fe0759b3e0f28e502ba7f4e077c8b73e92c66c8406c8f9` |
| Full UF2, both packages | 965120 | `6427ad27747870d574d891db31a8246c4d0990876a43fa125eeda2a61a9a39e5` |

**Private review copy** — `.local-tools/port-himax/model-init-20261207-OFFLINE_ONLY/package-A/out/birdhouse_v1_boot_first_OFFLINE_ONLY_do_not_deploy.uf2`. Build source signature `977aa1737ea7371cdc045db8e30e8e15259c5f7b606d32e8180a0c3ae0304aac`. Each UF2 contains 1885 numbered 512-byte blocks, family `0xef32c892`, flag `0x2000`, 256-byte payloads, and contiguous addresses from `0x10000000` up to exclusive end `0x10075d00`. Concatenated payload is the exact image followed by 64 zeros. The six application chunks begin at image offset `0x22000`. The two loader regions and configuration compare equal to the pinned factory reference. The checks read the actual descriptor header CRCs, section destinations, lengths and stored ELF bytes.

The existing packaging sandbox ran its generator twice in each work directory with read-only root, private writable work area, no devices, no network and no host media. The outer sandbox initially prevented creating that namespace. The approved native invocation retained all of the packager's inner isolation. No deployment command was run. Historical reference ELF SHA-256 `279314a6b394597a14c19d5ee37a101350a7ddc218e1fdba09cbe0be532a0e63` matched both the retained physical-identity build and a fresh legacy-profile regression. The original corresponding map has SHA-256 `b19d53093bfaf3ce1c73eddb53511f4f07fe20fc6950090f037437990d581dcb`.

| Preserved UF2 | Bytes | Verified SHA-256 |
|---|---:|---|
| Physical identity, boot-first package-s1 | 958464 | `e1cf67947e65a2676dfcddaaeffb149c962781884934ef9dacf6073b84988e58` |
| PDM quiescence diagnostic | 1260032 | `0eb316e68ba5b88c407d9f2f907891bab722820077e40de8d93f167d746f9cf8` |
| Boot probe | 385024 | `fec1740a5138a28c8d9adb6a079cd80dbba31d6a3f76a143076700026489e9e6` |
| UART probe | 385536 | `ec02f2c32cb8242ccd16683e98ae066dd25ee10c3cd61ec65cfbdfa84f2e46eb` |

## Linker, initialization and stack

| Region | Prior used | Candidate used | Candidate free |
|---|---:|---:|---:|
| ICCM1 | 193340 | 195636 | 132044 |
| SYSTEM0 | 571772 | 572844 | 866900 |
| DCCM | 52240 | 52496 | 201456 available for heap |
| XCCM and YCCM, each | 32768 | 32768 | 0 |

The model is 16-aligned in SYSTEM0 read-only data. The arena (262144), independent PCM buffer (160000) and feature buffer (9960) occupy SYSTEM0. The DMA buffer (16384) is 32-aligned in DCCM. Seven static buffers including the two MLI banks were checked for distinct intervals. The firmware loader stores initialized vectors, code, read-only data, data and small data, including any noinit input sections the linker groups with stored small data. The runtime BSS is in DCCM. The all-zero 432112-byte `.tensor_arena` output section is omitted from the image. Explicit initialization covers the actual tensor arena at model use. PCM and synthetic features have their existing validity/write-before-use rules. X/Y work buffers are reused; the 8-byte Z section is alignment, with zero configured Z scratch. The generator also omits a nonzero 108-byte `.gcc_except_table` under the same known packaging exception as the prior 96 bytes. C++ exception unwinding is unqualified.

The usable stack is 8188 bytes. Selected compiler frame sizes in bytes are model-test handler 36, AllocateTensors 32, PrepareSubgraphs 44, depthwise Prepare 188, per-channel MLI scale conversion 36, four-tensor scope destructor 68, CommitStaticMemoryPlan 88, diagnostic Print 24, kernel expression capture 12, and VPrintf 396. The audit's partial frame sums are 520 for identity and 1660 for the capture inference chain. Library and indirect frames, interrupt nesting and target peak on the new test remain unmeasured. The physical 940-byte high-water observation was made on the old identity path.

## Test evidence

Counts below describe separate suites and controls. They overlap in coverage.

| Check | Result and scope |
|---|---|
| Existing normal and ASan/UBSan native suites | 2014 assertions each across diagnostic, capture, PDM port and observer, runtime, console, preprocessing, boot-first and TFLM inference. Standalone sanitized completion allowed LeakSanitizer to run outside the traced sandbox. |
| Recovery A/B, Prepare-only, reference fixtures, short arena and sticky TX | 84 assertions in the normal run, 80 in the sanitizer run. Four additional assertions about gate/counter state were added to the normal controls. Native reference outputs matched all eight expected integers exactly. |
| Bounded message capture | Eight further normal and eight ASan/UBSan assertions. Checked first-error retention, clipped and sanitized expression, suppressed path, out-of-scope messages, bounded output and zero PDM activity. Native sanitized scope test completed with leak detection enabled. |
| Recovery fault injections | Five separately compiled host mutants for failed registration, node Prepare, node Invoke, numeric result and fixture CRC. Each reached its intended failure, prevented repeat invocation and left PDM untouched. An additional harness mutation removing the node-1 observation was rejected by the witness assertion. |
| Historical operator negative control | One native test confirmed the disabled vendor configuration blocks inference as expected. |
| Tool regression | 88 Python cases completed in discovery, where a separate quiescence class initially lacked its required private work directory. Its four tests passed in isolation with that directory set. Includes the existing 15 binary and 15 source mutation controls. Node's runner reported two test files passed. Windows-native parsing and serial behavior remain untested. |
| Frozen model and operator contracts | Manifest regenerated and compared. Exact FlatBuffer bytes, SHA-256, CRC, tensor I/O and thresholds checked. All 83 operator checks passed for each ELF. |
| ELF and call graph | 60 checks passed per build, including the 46 original contracts and 14 recovery checks. |
| Package structure and content | 43 checks passed for each package, plus nine independent UF2 structural checks and image/payload equality. |

The old linked-function inventory was compared against the exact preserved ELF. Fifteen changed symbol names, twenty new and one superseded compiler clone were reviewed. The audit pins the resulting code digest including separate local Prepare copies. It checks paths from the model-only command to the fixture and the absence of direct-call paths to PDM init, DMA enable, arm or capture scheduling. ISR closure and allocator-hook closure are checked separately. Startup, guarded capture/stop loops and reviewed indirect edges retain the earlier checks. The command's new loops are bounded by eight steps, five registrations, four released tensors and 63 expression bytes. The SDK's graph loops use the frozen bounded subgraph. No global UART sink or vendor console owner was installed. Hooks only record data in scoped state. Main-context printing uses the existing 384-byte formatting buffer, at most 65536 status polls per byte, 128-entry RX ring and maximum 32 bytes per RX pump. Formatting uses fixed strings. Error expressions are copied without paths or addresses. RX pumping cannot recursively dispatch a line. Line truncation and sticky transmit faults prevent opening the capture gate. An incomplete final UART report cannot establish success. [Reviewed symbol inventory](../../../tools/himax/model_recovery_review.json) · [ELF checks](../../../tools/himax/model_recovery_audit.py)

## Reproduction inputs and limits

The recovery wrapper gets the fixed research interpreter from the launcher's `BH_PYTHON` environment variable. A final configuration-only invocation through this public wrapper reproduced all eight private generated translation units, the build identity header and the full macro dump byte for byte.

The existing wrapper selects `BH_MODEL_RECOVERY=1` under its private model-init build root and the existing ARC toolchain. Builds used separate `arc-1` and `arc-2` directories; each used the pinned SDK at `9dc2370d4dc269dc4bcafcf0354b8f745d08801f`. The SDK checkout was clean upon final inspection. The host harness takes `GEN=<private ARC build>/birdhouse/recovery` and `BUILD=<private host build>` with `Makefile` followed by `model_recovery.mk`. Targets are `prepare-ab`, `prepare-check` and `recovery-check`. The mutation tests take `BH_RECOVERY_WORK` pointing to the private build root. Operator checks use the actual macro dump, objects, ELF and manifest. The boot-first audit takes the original full/probe ELF pins and the additional `--recovery-baseline` physical-identity ELF. Packaging uses the existing `--boot-first BHF1-977aa1737ea7371c` content checks. Only the existing fixed research Python was used. Binaries, vendor-derived units, map files, disassembly and raw logs stay private.

No suitable installed ARC simulator was identified. The bundled ARC GDB lacks a simulation target. ARC cross-compilation, link validation and native execution of real preparation code are complete. Actual ARC execution, latency, whole-flash readback, target high-water, Windows host behavior and physical PDM/DMA behavior are unverified. Device access and Windows execution were outside this mission's authorization. The owner plan isolates the next discriminating measurement at model allocation and frozen feature inference.

The launch requested the local `gpt-6.2-astra` alias and `model_reasoning_effort=xhigh`. CLI 0.174.0 advertised the preferred `--approve-for-me` and `--no-daemon` options selected by the interactive launcher. The launcher passes the mission as its initial prompt. Local config and sanitized interactive CLI turn metadata report the requested alias and xhigh effort. No fallback or rejection was observed. Actual service backend identity was unavailable.
