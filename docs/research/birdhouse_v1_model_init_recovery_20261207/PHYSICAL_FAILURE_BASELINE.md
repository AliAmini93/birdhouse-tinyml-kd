# What the owner observed on 7 December 2026

The responsive board was running build `BHF1-1a2f50dce4f6e80a`. Tera Term received the firmware's invalid-line response. In a later approved PowerShell session the owner received all 13 expected identity lines. The board reported IDLE, zero lost RX bytes, model ready 0, invokes 0, PDM NEVER_INITIALIZED and zero opens. Identity and bidirectional UART were physically demonstrated. The identity exchange did not read back the complete flash.

One arm request returned `arm_rc=0 capture_queued=0` and three red blips. The single subsequent run request returned exactly these three lines.

```text
BIRDHOUSE MODEL status=ALLOCATE_TENSORS arena_size=262144 arena_used=0
BIRDHOUSE RUN queued=0 rc=-6
BIRDHOUSE GATE refused=model_init
```

The owner saw four red blips afterward and no sustained capture LED. In the linked boot-first implementation, `RunOnce` consumes the attempt, calls `RuntimeEnsureModel`, then can reach `PdmInitOnce` only after success. This refusal occurred before PDM initialization, queueing, capture, inference or DMA stop. There is no shutdown record to interpret. P1/P4 remain physically untested. The historical zero for arena use came from a field populated only after success. The transcript contains no inner allocator error, node or failing byte count.

The original UF2 on Linux is 958464 bytes with SHA-256 `e1cf67947e65a2676dfcddaaeffb149c962781884934ef9dacf6073b84988e58`. The physical evidence is pinned at `4c51357c6e9d914dd3e7aef5014d4c6c69d76efd`, readiness at `0acb7bb1661baa13d3313f93e3a417c9f9cc2e42`, and full firmware engineering at `8a8c7779212b5372fb028d7b6b37504e45218c6a`. Recovery began at `d849275637969b5fea181d2bfb593b68c98192be`.

Preserve the board in this state until owner review. This investigation did not enumerate devices, open serial, query DMA, reset, replug, flash or collect audio. [Physical failure](../birdhouse_v1_first_capture_20261207/PHYSICAL_MODEL_INIT_FAILURE_20261207.md) · [Owner evidence](../birdhouse_v1_first_capture_20261207/results/physical_model_init_failure_20261207.json) · [Physical identity](../birdhouse_v1_boot_first_20261207/PHYSICAL_IDENTITY_MILESTONE_20261207.md) · [PDM safety decision](../birdhouse_v1_boot_first_20261207/PDM_SAFETY_DECISION.md)
