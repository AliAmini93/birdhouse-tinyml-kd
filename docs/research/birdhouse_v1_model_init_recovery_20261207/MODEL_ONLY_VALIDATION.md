# One model-only test on the full candidate

**Current result:** all eight frozen inputs produced the exact expected INT8 output on native reference kernels. All 15 ARC kernel preparation steps completed on a native ABI with MLI worker entry trapped. Target allocation, MLI Invoke results and durations are pending an owner decision. The sole proposed test operates directly on synthetic feature bytes in RAM. It has no microphone, PCM generation, DMA, capture or dump step.

## Command and side effects

The old plain `AT+BIRDSELFTEST` called `RuntimeSelfTestModelAll`, constructing and invoking up to eight fixtures and summarizing mismatches at the end. Its numbered form ran a single selected fixture and could be repeated. `AT+BIRDSYNTH=<kind>` used a different, synthetic PCM path. The recovery profile intercepts the plain command and reuses the original single-step routine under a one-use latch. The alternate numbered and synthetic paths are refused. Only a fresh IDLE boot with successful identity, no pending request, model uninitialized, transmitter healthy, capture unarmed and zero PDM opens can start the test. [Command gate](../../../firmware/himax_arc/model_recovery/gate.cc) · [Frozen fixture implementation](../../../firmware/himax_arc/birdhouse/bh_runtime.cc)

One approved plain command consumes the model-test latch, allocates once, then runs steps 1 through 8 in order. Each step uses the existing ready interpreter. Feature byte i for step k is `-67 + trunc((reference[i] + 67) * k / 8)`. The 9960-byte fixture CRC, signed output, successful Invoke and existing error tolerance are checked at each step. An absolute error of zero is EXACT, one or two is CLOSE, and three or more fails. The decision threshold remains 45. Steps 1–4 are below threshold and steps 5–8 are above. [Expected outputs](../../../firmware/himax_arc/birdhouse/bh_selftest_expected.h)

| Step | Feature CRC32 | Expected q | Accepted q | Native result |
|---:|---|---:|---|---:|
| 1 | `1699e7d0` | −128 | −128 to −126 | −128 |
| 2 | `a076cc9c` | −125 | −127 to −123 | −125 |
| 3 | `465e5d91` | −89 | −91 to −87 | −89 |
| 4 | `40a36a19` | 12 | 10 to 14 | 12 |
| 5 | `e467f562` | 100 | 98 to 102 | 100 |
| 6 | `e0553cc1` | 116 | 114 to 118 | 116 |
| 7 | `7225c21b` | 116 | 114 to 118 | 116 |
| 8 | `0605df04` | 116 | 114 to 118 | 116 |

## Reading the UART evidence

Retain every line in order in the owner's private record. The following is the expected successful framing on ARC. Bracketed tokens denote measurements. The target head/tail estimate is in the root-cause report. Record the actual counts. The ABI and timer differ from the native test.

```text
BIRDHOUSE ALLOC stage=ALLOCATED node=-1 op=NA version=-1 rc=0 reason=NONE detail=-1
BIRDHOUSE ARENA head_temp=<bytes> tail=<bytes> available16=<bytes> request=-1 align=-1 scratch_requests=1 scratch_max=384
BIRDHOUSE RESOLVER conv=0 depthwise=0 mean=0 fc=0 logistic=0
BIRDHOUSE BACKEND conv=ARC_MLI depthwise=ARC_MLI fc=ARC_MLI mean=TFLM logistic=TFLM
BIRDHOUSE MODEL status=OK arena_size=262144 arena_used=<bytes>
BIRDHOUSE SELFTEST model step=<1..8> out_q=<q> expected_q=<qref> abs_diff=<0..2> feature_crc=<8 hex> invoke_us=<ticks converted to us> verdict=<EXACT or CLOSE>
BIRDHOUSE MODELTEST PASS worst=<max abs_diff> ready=1 invokes=8 state=DONE pdm_open_calls=0 armed=0 run_attempted=0
```

There must be **eight** distinct consecutive fixture lines with the table's CRCs and expectations. A pass requires the full final line with the actual maximum. The terminal state is DONE, pending 0, seq 8, valid synthetic features, zero valid PCM samples, model ready with eight successful invokes. PDM stays NEVER_INITIALIZED, zero opens. The capture attempt and arm remain unused. No additional query is part of this test. Any later capture review must start from this post-test state.

| First failure | What to retain and how to interpret it |
|---|---|
| Registration or model initialization | Preserve ALLOC, ARENA, RESOLVER, BACKEND, optional KERNEL, MODEL and MODELTEST FAIL. A nonzero resolver entry identifies a failed registration. `PREPARE` is the kernel status, `PREPARE_CLEANUP` the per-node lifetime check and `PLAN` the graph-wide allocation. Failure before the first fixture leaves ready 0, invokes 0, IDLE, seq 0. |
| Kernel Invoke | Retain any RESULT/COMPUTE lines and the INVOKE-stage diagnostic, failing node, status and fixture number. The failing Invoke does not increment the count. The model is deinitialized. |
| Numeric or fixture CRC | Retain the failing fixture line and final FAIL stage. A completed Invoke counts even if its output or fixture CRC is rejected. No subsequent fixture runs. |
| UART error, silence, truncation, incomplete or unexpected report | An incomplete record cannot establish a pass. A sticky TX failure can suppress even the failure line. Preserve the last complete line and LED state. |

`head_temp` includes live temporary reservations and `tail` is persistent usage. `available16` uses the allocator's 16-aligned gap. `request` and `align` are filled only when an intercepted operation supplies them. A stage without a specific node has `node=-1 op=NA version=-1`. The first supported kernel expression may appear with a line number and clipping flag. Invoke diagnostics have no live allocator snapshot. The test gate stays consumed on every exit. The capture gate opens to ordinary identity/arm policy only after complete successful reporting. A failed test provides no retry route within that boot.
