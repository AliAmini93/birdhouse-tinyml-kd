# Root cause and fix

2026-12-07. Every result here is from source reading, the linked ARC binary or PC tests. **None is a hardware result.** SDK references are to the pinned tree (`9dc2370d`), file and line, under `edge-impulse-sdk/tensorflow/lite/micro/`.

## Summary

The board's `ALLOCATE_TENSORS` is caused by a defect in the vendor's ARC variant of the `DEPTHWISE_CONV_2D` kernel: its `Prepare` returns success with temporary tensors still allocated. The interpreter does not notice, skips its bookkeeping for that node, and fails later without a message. Arena size, operator registration, alignment and the PDM play no part.

Behind it sits a second vendor defect that would have failed the first inference. For that reason the candidate does not repair the vendor kernel. It runs the three affected operators through first-party registrations that use the SDK's own shared preparation code and the SDK's reference integer arithmetic, with no MLI call. The result is bit-exact on the PC for all 28 reference vectors and the 8 self-test inputs.

## The failure, step by step

1. **The leak.** In `kernels/depthwise_conv.cc`, the `Prepare` of the ARC section (line 636) requests four temporary tensors (output, input, filter, bias; lines 646 to 649) and returns from line 819 without handing any of them back. The helper it calls returns its own four. Measured on the PC with the same source file: after `Prepare` of node 1, the first `DEPTHWISE_CONV_2D`, **12 temporary buffers** (three per tensor) are still allocated. The model has five such nodes. The ARC sections of `conv.cc` and `fully_connected.cc` return what they request: measured, no buffer stays open after their nodes.
2. **The ignored result.** After each node the interpreter calls `FinishPrepareNodeAllocations` and discards its result (`micro_graph.cc:116`).
3. **The skipped bookkeeping.** That function first resets the temporary area (`micro_allocator.cc:552`). The reset is refused while temporaries are outstanding, so the function returns early. The scratch-buffer requests the node has just made keep the "no owner yet" mark (lines 563 to 565 are not reached), and the head is not re-adjusted.
4. **The plan with an ownerless request.** When the memory plan is built, a scratch request receives its destination pointer only if some node owns it (`micro_allocation_info.cc:309` to `313`). The ownerless ones are still planned, and the planned address is written through a pointer that was never set (`micro_allocator.cc:108`).
5. **The error.** Directly after the plan the temporary area is reset again and the result is checked this time (`micro_allocator.cc:866`). The leaked temporaries are still there. `AllocateTensors` returns an error, which the earlier wrapper reports as `ALLOCATE_TENSORS`.

No text accompanies any of this: the build defines `TF_LITE_STRIP_ERROR_STRINGS`, and step 2 has no error path at all.

### Evidence

| Evidence | Result |
|---|---|
| Board kernel variants (the vendor ARC sources of the three operators) compiled for the PC against a mock of the MLI library, under the **earlier** wrapper (`make BACKEND=arcmock run-arc`) | Bring-up never succeeds. It stops at the store of step 4, at address 0, on every run. With sanitizers the report names `micro_allocator.cc:108` |
| The same vendor kernels under the new guard (host-only switch) | `stage=TEMP_LEAK fail_node=1 fail_op=DEPTHWISE_CONV_2D temp_open=12` |
| The SDK's portable kernels (no ARC section) under the earlier wrapper (`make run-tflm`) | Bring-up succeeds using 148,800 bytes, 28 of 28 reference vectors exact. The model, the resolver and the arena size are therefore not the cause |
| Linked installed image | Contains the ARC variants: 23 `mli_` functions and `EvalMliQuantizedPerChannel` for both convolutions |

### What is proven and what is inferred

Proven on the PC, from the vendor source the board runs: steps 1 to 4, deterministically, before any MLI library function is called. The mock is therefore not involved in the reproduction.

Inferred for the board: that execution continues past step 4 to step 5. The PC traps on the store because the destination pointer is null in a zeroed arena. The board has memory at address 0 (ICCM0, not used by the image) and does not trap; what the store did there, and whether the arena was zero when the earlier wrapper ran, is **not known**. The observed status is what step 5 produces.

### Explanations that are excluded

| Hypothesis | Why it does not hold |
|---|---|
| Arena too small | The PC needs 148,800 of 262,144 bytes with 64-bit pointers (148,736 under the new guard); the board's structures are smaller. The reproduction fails at 256 KiB, and the leak does not depend on size. `arena_used=0` on the board was never a measurement |
| Missing or wrong operator registration | The earlier resolver registers all five operators; with portable kernels the same wrapper comes up |
| Alignment | The arena is aligned to 16 in the linked image, as the SDK requires |
| PDM, DMA, audio | Not initialised before the model on that path |
| Stack | The failing path ends in a status return, not a fault; frame data shows no large frame on it. Not measured on hardware |

## The second defect

To see what lies beyond the first defect, a host-only switch hands the leaked temporaries back after each depthwise `Prepare` (5 nodes, 60 buffers). Bring-up then completes, and the first inference asks the mock for more than a scratch bank holds: the vendor slicing for node 1 copies an 11-row slice of **33,000 bytes** into the **32,456 bytes** left in the 32 KiB X bank. The mock refuses the access and reports it; the real library would not check. The sizing is done by vendor code before the library is called, so this too is independent of MLI numerics.

Consequence: a one-line repair of the leak would have produced a second, worse failure on the board.

## Decision

| Option | Verdict |
|---|---|
| Enlarge the arena | Rejected. Not the cause |
| Patch the vendor kernel in place | Rejected. Two defects are known in the path, the library behind it cannot be run or checked offline, and its numerics were never measured |
| Keep the MLI kernels for `CONV_2D` and `FULLY_CONNECTED` only | Rejected. The slicing code of the second defect is shared, and the vendor `FULLY_CONNECTED` has no INT8 path without MLI |
| Toggle the SDK macro that disables the ARC variants | Rejected. It changes every kernel object and the vendor configuration globally |
| **First-party registrations for the three operators over SDK shared helpers and SDK reference arithmetic** | **Chosen.** Smallest change that removes both defects, and the only one whose arithmetic can be checked bit for bit offline |

## What the candidate contains

An opt-in build profile, `BH_MODEL_INIT=1`: the boot-first application plus `firmware/himax_arc/model_init/`. Earlier build modes are untouched and rebuild byte-identically.

### Kernels (`mi_kernels.cc`)

| Operator | Prepare | Arithmetic |
|---|---|---|
| `CONV_2D` v3 | SDK `tflite::ConvPrepare` | SDK `reference_integer_ops::ConvPerChannel` |
| `DEPTHWISE_CONV_2D` v3 | SDK `tflite::DepthwiseConvPrepare` | SDK `reference_integer_ops::DepthwiseConvPerChannel` |
| `FULLY_CONNECTED` v4 | SDK `CalculateOpDataFullyConnected`, every temporary returned on every path | SDK `reference_integer_ops::FullyConnected` |
| `MEAN` v2, `LOGISTIC` v2 | SDK kernels, unchanged (they have no ARC section) | unchanged |

Before any SDK code runs, each first-party kernel checks what the frozen graph has: three inputs and one output, INT8 / INT8 / INT32 to INT8, no omitted tensor, dilation 1, and the tensor ranks. The SDK copies a shape into a fixed array of five entries without a check, so a wrong rank is refused first.

No MLI function is linked. The two 32 KiB scratch banks are still placed by the vendor linker script, and no code refers to them.

### Guard (`mi_model.cc`)

Replaces the earlier wrapper `bh_model.cc` behind the same interface. It adds no retry and no fallback.

- A resolver with exactly the five operators, each at its frozen version and with its SDK parser. Any other operator or version stops bring-up before the interpreter starts.
- The arena allocator is a subclass that forwards to the SDK allocator and counts. Every kernel entry goes through one first-party function per operator kind.
- After **each** node's `Prepare`: if temporaries are outstanding, stop with `TEMP_LEAK` and the node. The defect that failed the board can no longer pass silently, whichever kernel causes it.
- If the arena refused any request and the SDK carried on, stop with `ARENA_REQUEST`.
- `AllocateTensors(false)`: stop at the first node that cannot be prepared.
- The arena is cleared before use. One bring-up per boot. After any failure the model is **locked** until the next boot: not ready, no second bring-up, capture refused.
- The existing tensor checks (shape, type, scale, zero point of input and output) are kept.

### Diagnostics

Two lines after every bring-up, printed from the main context through the existing bounded transmit path, which honours the sticky transmit fault:

```text
BIRDHOUSE MODELDIAG stage=<stage> status=<status> locked=<0|1> nodes=<n> inits=<n> prepares=<n> fail_node=<n> fail_op=<name> fail_opver=<n> fail_status=<n> temp_open=<n> reset_refused=<n>
BIRDHOUSE MODELDIAG arena size=<n> head=<n> tail=<n> free=<n> refused=<class> refused_bytes=<n> refused_align=<n> refused_free=<n> kernels=reference vendor_text=stripped
```

They give the stage, the first failing node with operator and version, the kernel's status, how many nodes were initialised and prepared, temporaries left open, the first refused request with its class, size, alignment and the room at that moment, and the arena use. Values that do not exist are printed as `-1`, `UNKNOWN` or `NONE`. `vendor_text=stripped` states that the SDK's own messages are compiled out; none is invented. The failure record is taken before the interpreter is destroyed. A failed inference adds a line with node and operator; a self-test lock adds one with step and difference. [Stage meanings](MODEL_ONLY_VALIDATION.md#stages).

No vendor error sink is installed. No interrupt code reaches the profile or a transmitter (checked on the binary).

### Gate (`mi_gate.cc`)

Makes the existing self-test command a bounded model-only test: [model-only validation](MODEL_ONLY_VALIDATION.md). It interposes four calls at link time (`ld --wrap`) so that no boot-first source file changes.

### Link order

The SDK objects contain weak inline functions whose compiled bodies differ between objects (6 of 334 in the installed build, among them `MultiplyByQuantizedMultiplier`). The new objects are linked **after** the SDK objects, so shared inline functions resolve to the copies the installed image already uses. The binary audit confirms it: every function the two images share is equal instruction by instruction, except six reviewed ones.

## What changed in the binary

Compared function by function with the installed image:

| | Count | What |
|---|---|---|
| Shared and equal | 1,139 | including capture, preprocessing, PDM guard, console, transport, MEAN, LOGISTIC, interpreter and allocator |
| Changed | 6 | the wrapper (`ModelInit`, `ModelInvoke`, `ModelStatusName`), and three boot-first functions that differ **only** in the interposed call target (`ConsolePoll`, `Info`, `main`) |
| Added | 85 | guard, gate, first-party kernels, and the SDK helpers they call |
| Removed | 104 | the vendor ARC kernels, 23 `mli_` functions and their support code |

`.text` shrinks from 191,194 to 139,128 bytes. The reviewed lists are in `tools/himax/model_init_reviewed.json`; a different set fails the audit.

## What is preserved

Frozen model bytes; operator contract; capture and preprocessing arithmetic; threshold (0.673462986946106, quantised 45); the DMA and interrupt guards of the boot-first profile; model before PDM; one capture attempt per boot with quarantine afterwards; no audio or model activity at boot or on the identity request. No retraining, requantisation, graph change or tolerance. The arena stays 262,144 bytes.

## SDK allocator weaknesses found on the way

They matter only when the arena is exhausted, which the frozen model does not do, and the guard closes them:

- A persistent request is checked against the head only and can be placed over live temporaries. A temporary request's room computation wraps once the temporary area has passed the tail. The guard refuses both before forwarding.
- Several allocation results are used unchecked between the start of bring-up and the memory plan. The guard therefore does not start the SDK with less than 16 KiB of arena and keeps 1,024 bytes clear above the head.

Measured on the PC over 1,406 arena sizes below the requirement: every one ends in a reported refusal, none in a fault and none ready. The smallest working arena is 149,552 bytes (64-bit pointers); the margin at 256 KiB is 112,592 bytes.

## Limits

- Not run on the ARC core. The first-party kernels are compiled for ARC and their code is audited, but **ARC inference is not verified offline**. The self-test on the board is what decides.
- Inference time on the board is unknown. One inference is 9,050,848 multiply-accumulates in plain C instead of the DSP library. The firmware has no watchdog. Each self-test step reports its time.
- The board's arena figures (`tail`, `free`) are unknown until the diagnostic line prints them.
- The explanation of the board's failure rests on the vendor source and its PC reproduction, not on a second board observation.
