# Grove Vision AI V1: model-only feasibility and preservation audit

2026-11-16. **Audit COMPLETE; deployment remains unauthorized.** Initial branch
`research/birdhouse-v1-first-flash-prep-20261113`, HEAD
`85d688b478fdb69525b186732391662280c40688`, worktree clean. No firmware/model
change, firmware build, UF2 generation, uploader, device discovery or hardware
operation occurred. Only selected official source text was fetched into ignored
storage; no executable firmware was downloaded. The existing SDK stayed clean.

## Executive finding

Seeed's model-only mechanism is real and valuable for **compatible application
pipelines**. It does not turn an arbitrary TFLite graph into a microphone driver,
log-mel frontend or application command/safety implementation. Our model is not
compatible with the three inspected vision examples. The installed factory
application cannot be identified from existing evidence, so its exact capability
is UNKNOWN and complete factory model-only Birdhouse operation is NOT PROVEN.

A Birdhouse application with a separate model slot is technically plausible. It
would still require initial application installation and new loader/integrity/
failure-handling work. For this sole-board first experiment, defer that work and
retain the already validated all-in-one diagnostic as the preferred candidate
for a separate owner risk decision. This conclusion follows the compatibility
findings below, not the earlier direct-flash preference.

## Evidence identity and limits

Source identifiers used below, with exact file/line/claim records and hashes in
[results/summary.json](results/summary.json):

| ID | Source / pinned revision | What it can establish |
|---|---|---|
| S1 | `Seeed-Studio/yolov5-swift` / `b246faed8ceaefd67105420214fb93154de66c9d` | Official converter's tag/address selection, block structure and payload word order; not the receiving updater. |
| S2 | `Seeed-Studio/sscma-example-vision-ai` / `0ccba696871a972c17be377d360959286ebd1d49` | Reusable V1 examples, XIP reading, source resolver/frontend contracts. These examples are not a proven build source for the installed factory app or `grove_ai_v02-00.uf2`. |
| S3 | `edgeimpulse/firmware-seeed-grove-vision-ai` / `9dc2370d4dc269dc4bcafcf0354b8f745d08801f` | Exact cached SDK used by Birdhouse, its converter, microphone APIs and compiled-model architecture. |
| S4 | `Seeed-Studio/Seeed_Arduino_GroveAI` / v2.0.0, `49664aa8d5d63dfaaefe319b54455fb320791cbc` | Host-side I2C model/algorithm selection protocol; not firmware implementation. |
| S5 | Birdhouse / initial HEAD above | Actual model, manifest, capture/preprocessing/runtime and exact prior artifact audit. |
| V1 | Owner-relayed Seeed Technical Support confirmation supplied for this mission | Compatible custom TFLite model-only updates are officially supported and preserve the Himax bootloader. Original correspondence was not independently inspected; no private correspondence is published. |

Public documentation consulted read-only: the official
[V1 training/model-slot guide](https://wiki.seeedstudio.com/Train-Deploy-AI-Model-Grove-Vision-AI/)
documents four models, each less than 1 MiB, with one selected for inference;
the [V1 product page](https://wiki.seeedstudio.com/Grove-Vision-AI-Module/)
confirms support for this version has concluded. No V2 implementation is used
as evidence for V1. Newer example source does not identify a 2022 installed app.

## Q1. Can the factory runtime execute this audio graph?

**UNKNOWN for the exact installed application; UNSUPPORTED by the inspected
YOLO, FOMO and meter reference implementations.** No installed Himax dump/version
or exact matching factory build source is available. The cached official factory
UF2 is a fallback asset, not proof of the board's installed application identity.
USB/COM enumeration and AT silence cannot supply that identity.

The actual `.tflite` was parsed using the existing TensorFlow schema dependency
and compared with every field of the recorded manifest and the embedded C array:

| Requirement | Actual unchanged Birdhouse model |
|---|---|
| Bytes / SHA-256 | 59,760 / `9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55` |
| Schema | 3; one subgraph, 15 operator nodes |
| Input | INT8 `[1,40,249,1]`, 9,960 elements; scale `0.0200184378772974`, zero point `-67` |
| Output | INT8 `[1,1]`; scale `0.00390625`, zero point `-128`; one bird probability, not a spatial detection tensor |
| Required builtin versions | CONV_2D v3, DEPTHWISE_CONV_2D v3, MEAN v2, FULLY_CONNECTED v4, LOGISTIC v2 |

S2 `examples/*/tflitemicro_algo.cc` supplies decisive incompatible contracts:

| Example | Missing required registrations | Frontend / output mismatch | Source arena |
|---|---|---|---:|
| YOLO | MEAN, FULLY_CONNECTED | YUV-to-image conversion then pixel offset -128; output code accesses rank >=3, while ours has rank 2 | 600 KiB |
| FOMO | MEAN, FULLY_CONNECTED, LOGISTIC | Same image frontend; spatial class output accesses rank >=4 | 450 KiB |
| Meter | LOGISTIC | Image frontend; result is consumed as coordinate pairs, not a scalar bird probability | 600 KiB |

Equal INT8 element type does not imply equal feature semantics. YOLO/FOMO schema
checks and `AllocateTensors()` do not make their postprocessing shape-safe for
this graph. No incompatible model was invoked. The S2 resolver's `FindOp` matches
builtin code without explicit version negotiation; registration names alone do
not prove that the required versions, options and INT8 kernels work. Missing
registrations already prevent a supported allocation path. Arena capacity alone
cannot prove allocation: peak-live activation estimates omit allocator and
scratch overhead. Exact factory allocation, invocation and kernel binaries are
not established. Birdhouse's own previously validated runtime is a different build.

Loading/selection is application dependent. The official guide gives custom
indices 1..4. S4 defines `MODEL_EXT_INDEX_1..4`, read/write-model commands and a
valid-model command; `GroveAI::set_model()` writes the chosen index and reads it
back. This proves a host protocol, not the installed firmware's slot enumeration
or validation implementation. S2 FOMO/meter load fixed XIP address `0x30000000`;
YOLO instead loads `0x30200000` despite its logical model-index definition being
1. A README example using tag 1 therefore cannot be applied indiscriminately to
every sample. FOMO/YOLO optionally skip a recognized four-byte model header;
meter directly passes its fixed address to `GetModel`.

S3 is not the stock multi-slot factory runtime: `ei_i2c_write_model()` forces
index 1 and `ei_i2c_read_valid_model()` returns a fixed bit. Its generated
`graph_config->model`, image DSP configuration and operator data-type gates are
compiled into firmware. The default model header even disables INT8 fully
connected kernels; Birdhouse's existing overlay corrects that in its own build.
Swapping external weights cannot change those compiled decisions.

## Q2. Can model-only deliver the complete audio pipeline?

**NOT PROVEN on the installed factory app; NO for the inspected vision examples.**
The required distinctions are:

| Layer | Established | Not established |
|---|---|---|
| Hardware | V1 has a microphone; S3 provides Himax PDM/audio operations at 16 kHz | Uninterrupted physical five-second capture, DMA quiescence and timing |
| Source availability | S2 includes a microphone demonstration; S3 includes ingestion and audio-inference functions | Inclusion/exposure in the installed factory binary |
| Reference application build/path | S2 YOLO selects `SENSOR_CAMERA`; its component list omits the mic directory. The mic demonstration prints sample words from its callback | A production five-second Birdhouse buffer and safe ownership/stop path |
| S3 inference configuration | Cached metadata selects CAMERA, frequency 0 and 9,216 raw samples; audio inference is guarded by `EI_CLASSIFIER_SENSOR_MICROPHONE` | A dynamically loaded external audio model or matching audio DSP configuration |
| User-visible behavior | Official vision/model-selection interfaces exist for their intended apps | Exact Birdhouse frontend, scalar result semantics and diagnostics without changing application code |

Indispensable existing first-party behavior is in `bh_capture.cc`, `bh_pdm_port.cc`,
`bh_runtime.cc`, `bh_model.cc`, `bh_console.cc`, `audio_preprocess.cc` and their
constants/filterbank. It retains 80,000 mono PCM samples after configured settling,
checks capture quality/order/ownership, applies PCM /32768, padded 400-sample
Hann window, 512-point FFT, 320-sample hop, 40 fixed mel filters (50..8000 Hz),
natural log with epsilon 1e-6, normalization mean `-9.193479537963867` and std
`3.789201021194458`, then rounded/saturated INT8 quantization in mel-major order.
The result is 40x249 features. The model itself consumes those features; it
contains none of the microphone, frontend or AT/DMA implementation.

The smallest necessary functional change to an incompatible application is to
provide that capture/frontend path, required resolver/kernel configuration,
model tensor/quantization validation, scalar decision semantics and accessible
control/results. Preserving the required Birdhouse safety scope also needs P1
quarantine and diagnostics. That is an application-firmware change, not a new
model file. Existing Birdhouse already contains it; a rewrite of vendor source
or an initial external-slot loader is not required for the current objective.

## Q3. Stable application plus independent model updates

**CONDITIONAL, technically feasible as future development; defer for this experiment.**
S2 `external_flash_xip_enable()` and the same S3 driver select SPI master 1,
enable quad XIP, and the examples pass mapped model addresses to TFLM without
copying. S3 supplies the needed interface. These source operations demonstrate
a read mechanism, not measured reliability of the owner's storage/mux. They
do not constitute the BL702 programming implementation.

Relative to current Birdhouse, a separate-model implementation would need:

1. Replace `RuntimeEnsureModel`'s embedded-array selection with a controlled slot/length
   provider. Existing `ModelInit(data,len,arena,size)` already accepts a pointer,
   but its identifier/schema/tensor checks are not a complete bounds verifier.
2. Define a versioned loader contract: accepted slot, maximum length, payload
   byte order/header variant, input/output quantization, frontend identity,
   operator/version/type set and supported model size. Validate bounded FlatBuffer
   structure before dereferencing; verify integrity (trusted expected hash or a
   suitable manifest; CRC alone is not authentication). Reject invalid models.
3. Retain model bytes unchanged for the interpreter lifetime. Verify XIP memory
   layout and required alignment, particularly optional +4 headers and ARC/MLI
   weight access. An aligned RAM copy is an alternative, costing at least another
   59,760 bytes plus validation/storage overhead; memory fit must be re-audited.
   An XIP read is not proof of DMA suitability or atomic model updates.
4. Re-run tensor allocation and numerical reference tests for allowed models.
   Current preprocessing constants and output threshold are compiled contracts;
   an arbitrary replacement graph cannot silently redefine them. Restrict later
   models to the same contract or update the app deliberately.
5. Exclude updates while inference/capture uses XIP. Provide bounded missing/
   corrupt-model failure reporting and a known embedded fallback or separately
   designed valid-slot fallback. In-place update is not atomic. A/B slots need
   verified erase isolation and selection metadata, not merely two filenames.
6. Preserve P1 and address P4 independently. Slot loading neither stops DMA nor
   bounds the vendor PDM poll. Add appropriate slot/integrity status reporting;
   AT is one possible control interface, not required by the UF2 format itself.

Initial installation still replaces application firmware. Only later compatible
model updates could use the official model-only domain, avoiding intentional
application/loader payloads. This is useful for repeated deployed-model revisions,
but adds loader/storage validation and another qualification path for one board.
It does not remove the risky first installation or solve the current safety gaps.

## Q4. Encoded destinations versus actual programming/erase

**Logical separation VERIFIED; general preservation vendor-supported; exact
installed write/erase confinement UNKNOWN.** S1, S2 and S3 converters agree for
tags 0..4. Tag selection changes target address, not a separate model-type flag
in the standard UF2 block. They use family `0xef32c892`, 512-byte blocks and
256-byte data payloads. Those sizes are transport framing, not flash erase/page
geometry. The converter main includes installer/discovery/serial behavior and
was never imported or run; the audit uses address AST inspection and only a
vetted pure byte-transform function on eight toy bytes.

| Region / operation | VERIFIED source/package fact | Interpretation / exact installed uncertainty |
|---|---|---|
| Full-firmware tag 0 | UF2 base `0x10000000` | Firmware programming convention; not proof of a physical flash address. Existing diagnostic ends at `0x10099d00` in this domain. |
| Model tag 1 | `[0x30000000,0x30100000)` nominal slot | Separate model programming namespace; also the Himax SPI1 XIP window used by samples. Receiver translation/erase bounds unknown. |
| Model tag 2 | `[0x30100000,0x30200000)` nominal slot | Same qualification limit. |
| Model tag 3 | `[0x30200000,0x30300000)` nominal slot | Same qualification limit; selected by inspected YOLO source. |
| Model tag 4 | `[0x30300000,0x30400000)` nominal slot | Same qualification limit. |
| Model storage device | Samples read via SPI master 1/XIP; internal-flash helper uses a separate device-0 API | Intended target is external model NOR visible to Himax, not replacement BL702 firmware (INFERRED with official mechanism). Exact installed chip-select, physical offset and staging are UNKNOWN. |
| Himax loader/config bytes | Prior exact package audit identifies loader image offsets `[0,0x10000)`, `[0x10000,0x20000)` and config `[0x21000,0x22000)` | These are packed firmware-image offsets, not independently verified physical erase ranges. Model-domain blocks contain no deliberate payload for them. |
| BL702 firmware | A separate bridge `.bin` upgrade mechanism exists | A model-only update is not intended to replace it. Exact updater implementation/staging writes are unobserved. |
| Physical erase/program | No installed-2022 handler or matching binary available | Sector boundaries, page size, whole-slot/chip erase policy, ACK/durability, isolation and power-failure behavior UNKNOWN. SDK helper's 4096-byte sector constant is not evidence for this updater. |

`0x30000000` is a CPU memory-mapped XIP address window in the
Himax SDK, not a claim of a 768 MiB physical flash offset. UF2 uses matching
logical domain numbers by convention; the absent receiver must translate them
into device operations. No inspected source establishes the exact translation
for installed TinyUF2 `2d5b48b`.

An additional format detail matters: with `-f GROVEAI` and model tags, the
converters reverse bytes within each four-byte word; they do not add the model
header used by their separate `VISIONAI` branch. Thus the raw transport payload
must not be treated as an unchanged little-endian `.tflite` without accounting
for the receiving/XIP path. That reconciliation is not attributed to a particular
BL702 instruction without source. A future loader must verify the bytes actually
visible through XIP. Our model is divisible by four, so the converter's partial-
word truncation does not affect its size. The converter is not an independent
safety validator and does not enforce the documented slot-size limit itself.

For this model, arithmetic predicts 234 blocks / 119,808 container bytes if a
model UF2 were generated. **None was generated.** Fitting in a slot establishes
transport size only. Non-overlapping header addresses alone do not establish
non-overlapping physical erases. Earlier upstream TinyUF2 comparisons did not
contain the installed Grove BL702 port; the two newly inspected official repos
likewise provide converters/application examples, not that updater. General
Seeed preservation support (V1) is meaningful, but cannot be relabeled an
independent exact-build sector-isolation or interrupted-write guarantee.

Power interruption may leave a corrupt/partial selected model (INFERRED), and
the unchecked model-loading examples can fail before useful application output
even if loader bytes remain intact. Whether other slots, loaders, bridge state
or update availability survive on this build is UNKNOWN. No transactional commit,
rollback or qualified recovery guarantee was established. Do not use a model
write as a supposedly harmless updater transport test.

## Verification and artifact preservation

[Host checker](../../../tools/himax/audit_model_only.py): **42 checks PASS**, including
actual FlatBuffer/manifest/C-array equality, three source resolver comparisons,
positive and five negative registration controls, output-rank contradictions,
three converters' five tag mappings, toy-byte word-order tests, size/word-alignment
arithmetic and all 2,461 blocks of the existing full firmware's address domain.
PASS means the evidence checks succeeded, not factory compatibility. No factory
arena/invocation test was possible without a proven matching runtime. Existing
Birdhouse host/link tests were not rebuilt or rerun.

Private input files were rehashed before/after. Model digest remains as above;
diagnostic UF2 remains **1,260,032 bytes**, SHA-256
`0eb316e68ba5b88c407d9f2f907891bab722820077e40de8d93f167d746f9cf8`;
ELF remains SHA-256
`3e350b171ed79ae9cdc96d635475b9f6de921288adbc29aab34905d96db41eee`.
No slot payload or deployment artifact was created. Reproduction instructions
and selected-source identities are in the summary; source caches and raw logs
remain ignored and no vendor source/documentation dump is committed.

## Deployment approaches and final recommendation

| Approach | Feasibility / required changes | Effort / loader exposure | AT / DMA implications | Value now |
|---|---|---|---|---|
| A. Model-only on factory | NOT PROVEN installed; inspected vision references incompatible. Needs an already matching audio frontend/resolver/result pipeline, which is not evidenced. | Minimal packaging effort would not fix missing application behavior. General official loader-preservation benefit, exact-build erase confinement unknown. | Model-only UF2 itself requires no AT; app selection/results depend on firmware. Cannot install Birdhouse P1/P4 handling or diagnostics. | Do not generate or flash our model as a factory-only deployment/test. |
| B. Birdhouse app once, then separate models | Technically conditional; add validated slot loader, model contract, integrity and failure/fallback logic. | Substantial new qualification; first installation still exposes full application update path. Later compatible updates omit intended loader/app payloads. | Keep app's interface; no automatic capture/recovery. Does not solve P1/P4. | Worth revisiting for repeated field model updates; defer for the sole-board first experiment. |
| C. Existing all-in-one diagnostic | Exact source/model/ELF/package correspondence already validated offline; no new runtime required. | Lowest additional development; full package includes loader bytes, even where equal to factory. Physical preservation not inferred from parity. | Known conditional AT registration; bridge open effects unknown. P1 quarantine retained; P4 unresolved. | Preferred existing first candidate for explicit owner risk review, not an unconditional GO. |

**One preferred next action:** review the exact existing C candidate and its
manual Windows one-write/risk record for an explicit owner approve/decline
decision. Do not substitute a model-only write or preliminary BL702 update.
No new evidence establishes a specific installed bridge incompatibility. S3's
README recommends a BL702 update for its intended Edge Impulse workflow; this
vendor guidance is acknowledged, but is not an exact-build demonstration that
this Birdhouse AT path fails or that model-only deployment needs a bridge update.
P1/P4, actual write/boot behavior and unqualified independent Himax recovery
prevent unconditional GO. See [explicit final answers](FINAL_DEPLOYMENT_RECOMMENDATION.md).
