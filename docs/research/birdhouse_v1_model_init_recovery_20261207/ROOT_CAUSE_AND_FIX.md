# Depthwise Prepare retained twelve arena allocations

**MODEL_INIT_FIX_OFFLINE_READY_FOR_OWNER_REVIEW.** The pinned ARC depthwise kernel left temporary tensor descriptors live at the end of node 1. In a controlled native build of the actual ARC preparation code, repairing just their ownership changed the original interpreter from a broken cleanup invariant to successful allocation of all 15 nodes. The physical build reported only the outer failure. Establishing the first failing instruction on that board or successful execution on the replacement requires separate physical evidence.

## Source and execution evidence

The prior ELF and map select the ARC implementations of Conv2D, DepthwiseConv2D and FullyConnected in the pinned SDK (`9dc2370d4dc269dc4bcafcf0354b8f745d08801f`). Inspection followed the objects back through the wrapper, makefiles, compile configuration, resolver, schema and kernel Prepare functions. The first-party classifier header takes precedence. The macro dump selects ARC MLI, retains reference implementations, enables convolution INT8 paths and sets both FC INT8 disable macros to zero. Mean and Logistic use the TFLM kernels. The two FC nodes satisfy MLI's activation and zero-point constraints. This SDK's ARC FC has no alternate INT8 worker. All three linked INT8 MLI worker contracts pass for both new ELFs. The prior 83 operator checks establish configuration and linked-worker evidence only.

1. In `kernels/depthwise_conv.cc`, the outer ARC `Prepare` acquires input, filter, bias and output through the micro context. Each quantized descriptor owns three arena temporaries (tensor, affine metadata, zero-point array). The function exits without releasing its four handles. The inner CalculateOpData helper releases its own four on the applicable MLI path, and could also leak them on its alternate early return. The first depthwise node on this graph is node 1.
2. The single-arena allocator checks both its outstanding count and its pointer checksum before resetting temporary storage. The original `FinishPrepareNodeAllocations(0)` succeeded. The original call for node 1 returned an error with temporaries still live. The instrumented version stopped there with `PREPARE_CLEANUP node=1 op=DEPTHWISE_CONV_2D version=3 reason=TEMP_BUFFERS_OUTSTANDING detail=12`. Remaining aligned space was 255568 bytes. Increasing capacity cannot balance these handles.
3. The pinned graph discarded that cleanup return. Processing could continue with inconsistent bookkeeping, including an unassigned node ID in the Mean scratch request. The final planner depends on correctly assigned lifetimes and a resettable temp arena. The unrestricted native old-code control faulted in `CommitPlan` while writing a planned output pointer. The physical board returned an error to its caller. The native fault location cannot identify the physical location.
4. The controlled A/B used the original model wrapper, `AllocateTensors(true)`, graph, allocator, model and ARC kernel sources compiled for x86-64. The old observation hook stopped at the first original cleanup error. With just the depthwise translation unit repaired, the original allocation succeeded at 153728 bytes. This control separates ownership from the fail-fast, logging and initialization changes below. The native harness traps any call to a binary MLI worker. No target Eval ran in this experiment.

Here `AllocateTensors(true)` tells the SDK to continue checking nodes after a kernel Prepare error and return an error for the failed preparation. It cannot recover an ignored cleanup status. The SDK strips `MicroPrintf` strings for this configuration, and the boot-first build deliberately leaves vendor xprintf without a transmitter. The historical wrapper returned a single model status. Host reference Prepare takes a different path and succeeded at 148800 bytes. [A/B harness](../../../firmware/himax_arc/tests/test_recovery_prepare.cc) · [Build selection](../../../tools/himax/sdk_make.sh)

## Changes in the recovery profile

The opt-in build generates six translation units from exact, hash-checked SDK inputs in private build storage. The public generator contains first-party edits by location. Two small patches apply to the repository's own model wrapper and console. The SDK checkout and former build modes remain intact. The original model, resolver operators, kernel workers, DSP arithmetic, capture processing, DMA/P1/P4 protections and permanent one-shot quarantine are retained. The change to command availability for this build is described in the validation protocol. [Generator](../../../tools/himax/model_recovery_overlay.py) · [Scope guard](../../../firmware/himax_arc/model_recovery/temps.h)

- Scope guards release both sets of depthwise handles on all exits, including failed checks. Node cleanup status now propagates. The wrapper verifies all five registration results and uses `AllocateTensors(false)` to stop on the first failure.
- At explicit model initialization the wrapper checks minimum factory metadata space and zeros the supplied arena before constructing the allocator. The ELF places this arena outside CRT-cleared DCCM BSS, and the loader omits the zero-filled section. Several persistent fields in ARC kernel state lack explicit initialization on the MLI branch, and partial teardown can inspect registration entries. Clearing at this point gives both defined starting storage. The physical board's original byte contents are unknown.
- The diagnostic retains the first observed stage, graph node, builtin name and schema version, return code, five resolver results, backend, allocated head including temp, tail, 16-aligned available bytes, request and alignment when exposed, scratch count and largest request. It distinguishes Prepare, per-node cleanup, static planning, input/output setup, and Invoke. A supported ENSURE expression can contribute a source line and up to 63 printable characters. Unexposed values use `-1`. There is no reliable per-layer trace for a CPU fault, a hang, or a failure before control reaches a hook.
- Failure information is captured before destruction. Allocation failure never marks the model ready. The model-only latch consumes the test before entering initialization. An allocation, Invoke, CRC or numeric failure stops the sequence and leaves capture and repeat tests locked. Successful invocations remain counted. [Diagnostics](../../../firmware/himax_arc/model_recovery/diagnostic.cc) · [Command gate](../../../firmware/himax_arc/model_recovery/gate.cc)

## Frozen graph and allocation order

The frozen FlatBuffer, generated C array, manifest and linked model match (59760 bytes, SHA-256 `9e04d17723b87f9acbba3030c23e1e50b551493125e9bf7dc0aeb27f0b12db55`, CRC32 `7ae54f96`). The graph has 43 tensors in one linear subgraph. At each node the previous activation and next output coexist. Convolutions use SAME, unit dilation, RELU6, signed per-channel weights with zero point 0 (axis 0 for Conv, axis 3 for Depthwise) and INT32 biases. Depth multiplier is 1. Mean reduces the two spatial axes to 96 channels, FC12 uses RELU, FC13 uses NONE, and Logistic produces signed INT8 at scale 1/256 and zero point −128. See the manifest for individual scales, shapes and bias channels. [Frozen manifest](../../../firmware/himax_arc/birdhouse/model_manifest.json)

| Node | Builtin, version | Input tensor indices | Output tensor | Output dimensions | Output bytes |
|---:|---|---|---:|---|---:|
| 0 | CONV_2D v3 | 0, 27, 26 | 28 | 1×20×125×24 | 60000 |
| 1 | DEPTHWISE_CONV_2D v3 | 28, 25, 24 | 29 | 1×20×125×24 | 60000 |
| 2 | CONV_2D v3 | 29, 23, 22 | 30 | 1×20×125×32 | 80000 |
| 3 | DEPTHWISE_CONV_2D v3 | 30, 21, 20 | 31 | 1×10×63×32 | 20160 |
| 4 | CONV_2D v3 | 31, 19, 18 | 32 | 1×10×63×48 | 30240 |
| 5 | DEPTHWISE_CONV_2D v3 | 32, 17, 16 | 33 | 1×10×63×48 | 30240 |
| 6 | CONV_2D v3 | 33, 15, 14 | 34 | 1×10×63×64 | 40320 |
| 7 | DEPTHWISE_CONV_2D v3 | 34, 13, 12 | 35 | 1×5×32×64 | 10240 |
| 8 | CONV_2D v3 | 35, 11, 10 | 36 | 1×5×32×96 | 15360 |
| 9 | DEPTHWISE_CONV_2D v3 | 36, 9, 8 | 37 | 1×5×32×96 | 15360 |
| 10 | CONV_2D v3 | 37, 7, 6 | 38 | 1×5×32×96 | 15360 |
| 11 | MEAN v2 | 38, 1 | 39 | 1×96 | 96 |
| 12 | FULLY_CONNECTED v4 | 39, 5, 4 | 40 | 1×64 | 64 |
| 13 | FULLY_CONNECTED v4 | 40, 3, 2 | 41 | 1×1 | 1 |
| 14 | LOGISTIC v2 | 41 | 42 | 1×1 | 1 |

The interface is INT8 tensor 0, shape 1×40×249×1, scale 0.0200184378772974, zero point −67, to tensor 42, shape 1×1, scale 0.00390625, zero point −128. The decision threshold remains 45. A five-second mono input has 80000 samples at 16 kHz. The 40×249 logmel uses FFT 512, window 400, hop 320, mean −9.193479537963867, standard deviation 3.789201021194458 and probability threshold 0.673462986946106.

## Target memory reconstruction

Object debug types from the actual ARC compilation give 4-byte little-endian pointers and size_t. ARC/native sizes in bytes are 40/64 for TfLiteTensor, 12/24 for TfLiteEvalTensor and affine metadata, 32/64 for NodeAndRegistration, 36/72 for SingleArenaBufferAllocator and MicroAllocator, 44/72 for GreedyMemoryPlanner, 8/16 for the builtin allocator and 64/80 for an MLI tensor. Target Node, Registration and Context sizes are 28, 36 and 88. Target/native OpData sizes are 80/120 for Conv and Depthwise, 52/72 for FC, 36/36 for Mean and 16/16 for Logistic. Target convolution MLI configuration occupies 12 bytes.

The following replay allocates from the top of a 16-aligned 262144-byte arena, rounding down to each allocation's alignment. It includes 43 evaluation tensors, 15 node/registration entries, parsed options, one persistent OpData per node, two INT32 per-channel arrays per convolution, four MLI tensor descriptors per optimized node, convolution configuration, one scratch handle, and persistent input and output metadata. Target padding totals 91 bytes.

| Stage | Reconstructed ARC32 cumulative tail, bytes |
|---|---:|
| Allocator, planner, subgraph and tables | 1128 |
| Parsed builtin data | 1440 |
| Node Init | 2512 |
| All nodes prepared | 11008 |
| Scratch handle | 11012 |
| Persistent input and output | 11148 |

The greedy activation peak is 140000 bytes at node 2 (60000 live input plus 80000 output). The 384-byte Mean scratch request is live only at node 11 and shares the activation head across lifetimes. Before committing head storage, the initial scratch list is 144 bytes and grows to 156. Temporary allocation-planning metadata plus that list requires about 1216 bytes before planner setup. The planner borrows the remaining aligned temporary span during planning and releases it before reserving the 140000-byte head. At 96 channels two nested groups of four quantized tensor handles can occupy 2000 bytes, plus a 144-byte scratch list. These phases do not coexist with the final activation reservation.

| Execution or estimate | Head | Tail | Total used | Available at alignment 16 |
|---|---:|---:|---:|---:|
| Native reference, measured | 140000 | 8800 | 148800 | 113344 |
| ARC Prepare sources on native ABI, measured | 140000 | 13728 | 153728 | 108416 |
| ARC32 linked ABI, reconstructed | 140000 | 11148 | 151148 | 110992 |

The reconstruction with native sizes reproduces the measured 13728-byte tail. On ARC32 it leaves 110996 bytes before alignment. The arena stays at 262144 bytes. A separate 32768-byte negative control reached PLAN and failed an actual 140000-byte, alignment-16 request with head 0, tail 8584 and 24176 bytes available. It produces a different signature from the leaked handles.

MLI Eval uses its own statically linked 32 KiB X and 32 KiB Y banks, sliced and reused per operation. The selected `__Xxy` path has no Z scratch capacity. Prepare builds descriptors and quantizers in normal arena memory. No DMA transfer is needed to reproduce this failure. Hardware cache behavior, physical RAM contents, full stack margin, MLI numerics and timing still require hardware evidence. [Linker and stack checks](OFFLINE_BUILD_VALIDATION.md)
