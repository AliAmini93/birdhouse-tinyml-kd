# Final recommendation: model-only versus Birdhouse application

2026-11-16. **COMPLETE offline audit; no deployment authorized.**

| Required question | Evidence-based answer |
|---|---|
| Can model-only UF2 on factory achieve the full Birdhouse audio objective? | **NOT PROVEN for the unidentified installed app; NO for inspected vision references.** Our model expects precomputed INT8 log-mel features, not camera pixels. References lack required resolver entries and use incompatible result handling. Model-only bytes cannot install capture/frontend/AT/DMA functionality. |
| Must custom application firmware be installed at least once? | **Yes for the currently evidenced, reproducible Birdhouse implementation.** No matching installed factory audio pipeline is established. This is not a universal claim that every possible factory application is incapable. |
| Is separating the model technically worthwhile? | **Feasible conditionally, useful for repeated future model updates; defer now.** It requires validated loading, layout/byte-order/alignment, integrity, schema/operator/frontend contract, lifetime, allocation and interrupted-update/fallback handling. It cannot avoid the first app installation. |
| Does model-only demonstrably preserve bootloader regions? | **Officially supported in general for compatible genuine model-only updates.** Source verifies a separate logical model address domain and no intended firmware/loader payload. Exact physical erase confinement and power-failure preservation on installed BL702 `2d5b48b` remain **UNKNOWN**, not independently guaranteed. |
| Does this audit justify updating BL702 now? | **No new bridge-specific defect or model-only prerequisite was established.** The Edge Impulse README recommends an upgrade for its supported workflow, but this does not identify a proven incompatibility of the installed bridge with our exact console. A bridge rewrite changes another chip without qualifying the audio model or recovery. |
| Should the existing diagnostic UF2 remain the preferred first candidate? | **Yes, conditionally for this one-board experiment.** It already contains the required app behavior and has validated source/model/ELF/UF2 correspondence. A new model-only package would not provide an evidenced factory-compatible system; architecture B adds development without reducing first-installation exposure. |
| What prevents unconditional GO? | Unknown physical update/durable programming/boot and bridge control-line behavior; P1 DMA shutdown remains unproven, P4 can hang boot/ISR, and no qualified independent Himax-loader recovery exists. Sole-board and installed-state loss remain possible. |

The source-backed comparison, memory/write table and 42 passing host evidence
checks are in the [audit](MODEL_ONLY_FEASIBILITY_AUDIT.md) and
[summary](results/summary.json). The official support confirmation is preserved
as an owner-relayed vendor statement, not discarded or inflated into exact-build
physical verification.

The **single preferred next action** is an owner approve/decline review of the
existing all-in-one diagnostic and its
[manual Windows risk/write decision](../birdhouse_v1_deployment_decision_20261114/FINAL_AT_BL702_DECISION.md).
No preliminary model-only experiment, factory rehearsal, new runtime or BL702
update is recommended for this first attempt. Defer architecture B until repeated
independent model updates become a concrete requirement.

Exact unchanged private candidate:
`.local-tools/port-himax/pdm-quiescence-diagnostic-20261113-OFFLINE_ONLY/package-native-terminal-01/out/birdhouse_candidate_OFFLINE_ONLY_do_not_deploy.uf2`

SHA-256 `0eb316e68ba5b88c407d9f2f907891bab722820077e40de8d93f167d746f9cf8`;
**1,260,032 bytes / 2,461 blocks**. Source baseline plus diagnostic patch is
committed at `0030d091c81331941ed1c967e9c36abd063872de`; the later documentation
HEAD at audit start was `85d688b478fdb69525b186732391662280c40688`. Neither the
model, firmware source nor deployable artifact was changed by this audit.

Any later approval must separately specify the exact digest/size, physical V1
target, step-by-step manual Windows write/mode-entry operation and explicit loss
acceptance. Console access and at most one microphone capture require their own
scope. Git publication, model-slot support and this recommendation provide no
flash permission. No flash, erase, reset, USB/COM access, AT command, UART probing
or hardware modification occurred.
