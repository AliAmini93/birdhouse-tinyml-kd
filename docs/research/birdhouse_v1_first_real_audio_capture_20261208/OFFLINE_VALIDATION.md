# Offline validation

2026-12-08. Everything here ran on the development PC. No board, serial port, USB device, microphone or Windows machine was touched. No firmware image was built, packaged or transferred. The firmware sources, the model and the vendor SDK were not edited.

## What ran, in one table

| Check | Variants | Result |
|---|---|---|
| New host test `test_first_real_capture`: 21 cases, 233 checks | reference kernels; the same with AddressSanitizer and UndefinedBehaviorSanitizer; board kernel selection over the MLI stand-in (`arcmock`); that with the sanitizers | **4 runs × 233 checks, 0 failed.** No sanitizer report. Output identical across the four runs |
| Existing suites re-run as regression context, unchanged | recovery profile (`run-modelfix`): 2 suites, 627 checks. Earlier profile (`run-all`): 9 suites, 2,014 checks | 0 failed; same counts as on 2026-12-07 |
| Independent reference for the synthetic audio (librosa 0.11.0, TensorFlow 2.15.1 reference kernels) | 6 stimuli | Features: 0 differences in 5 stimuli, 1 of 9,960 (by 1) in one. Output: equal in all 6 |
| Protocol test `tools/himax/tests/test_first_real_capture.py` | against each of the four host builds, with the reference check | **4 runs × 24 tests, 0 failed, 0 skipped.** Without a host build: 17 run, 7 skipped |
| Existing tool tests, unchanged, without a build | `test_first_capture_plan.py`, `test_model_init.py` | 8 (1 skipped) and 43 (32 skipped, they need a firmware build directory): 0 failed |
| Preserved candidate files | SHA-256 before and after | identical |

## The host test

`firmware/himax_arc/tests/test_first_real_capture.cc`, built by `first_real_capture.mk`, which includes the existing `Makefile` unchanged and adds one program. It links the **unchanged** sources of the running build — boot-first console and gate, PDM guard, PDM port, runtime, preprocessing, guarded model wrapper, first-party kernels, and the link-time gate with the same four `--wrap` interpositions as the firmware — over the existing stand-ins: a UART that records bytes, an audio library with a DMA ring model, and a PDM driver model. The audio is deterministic synthetic PCM placed in the stand-in's DMA ring. Markers in the settling blocks, the right channel and behind the last sample prove that none of them reaches the PCM buffer.

Each case first reaches the reviewed state the way the owner did (identity, one self-test, identity) and checks it field by field.

| Case | What it establishes |
|---|---|
| The reviewed state | `DONE`, `seq=8`, `invokes=8`, `invokes_ok=8`, `selftest=PASS`, `features_valid=1`, `pcm_valid_samples=0`, PDM never initialised, gate untouched, five blips; the feature buffer is the frozen reference input, CRC-32 `0605df04` |
| One capture, line by line | Identity unchanged → arm (flags only) → run (**two lines, no model line**, one PDM initialisation) → report with `seq=9 source=MIC state=DONE`, the nominal `CAPTURE` and `TIMING` lines → 36-line shutdown observation, read from RAM only → identity after. PCM equals the stimulus; features equal an independent computation from that PCM and differ from the self-test's; `invokes` and `invokes_ok` 9; `inits=15 prepares=15` and the arena unchanged; LED five → three → steady → four |
| Quarantine | Second run refused (`run_already_used`); arm, self-test and synthetic commands refused; 2,000 further loop passes and late interrupts print and start nothing |
| Commands outside the plan | A stop command after the capture makes a second vendor stop call; the dump commands do print stored audio and features |
| Other states are visible | A second self-test (`seq=16`), a synthetic run (`source=SYNTH`, synthetic PCM marked valid) and a restart (`IDLE seq=0 selftest=NOT_RUN`) each change the identity reply |
| Gate refusals | No arm → `rc=-4`; damaged, mis-cased and bad-count lines; a line feed alone joins two commands into one refused arm request; carriage return + line feed is one command. The reviewed state is intact after each |
| Transmit fault | Refused, nothing started, fast LED |
| PDM initialisation refused | `rc=-5`, no capture, attempt spent, four blips — and **the stored result is still the self-test's, labelled `seq=8 source=REFERENCE`** |
| Start failures (two kinds), no audio, audio stops part way, PDM error interrupt, vendor stop error, stop command mid-capture | Each: `seq=9 source=MIC state=FAILED` with the right stage; **no stale result** (no `REFERENCE`, no `seq=8`, no output, no decision, no `0605df04`, no `PCM` line); no invocation; no retry |
| Invocation failure | Fresh features, no output, model locked, `selftest=LOCKED`, lock LED pattern, `invokes` stays 8 |
| Irregular timing (clock step; slow blocks) | Run completes, one invocation, `decision=NONE` with `CLOCK` or `SUSPECT` |
| Threshold | Output 44 → `NON-BIRD`, 6718; 45 → `BIRD`, 6757 |
| Three stimuli against the firmware's own synthetic path | Same PCM checksum, statistics, feature checksum and output by two routes; three different feature checksums |
| Frozen reference clip, rounded to 16 bits, through the capture path | Against the frozen reference input (made from the float clip): 351 of 9,960 features differ, each by 1; frozen rule met; output 116, equal to the frozen output |
| Constant signals | All-zero audio: every feature at the lowest value (checksum `82645b85`), output −100, a well-formed `NON-BIRD`. Constant 100: output −125 |
| Transport | Longest line 184 characters of 383 |

### Commands

All output went to `.local-tools/port-himax/first-real-audio-capture-20261208-OFFLINE_ONLY/` (private, not committed). `<out>` is that directory.

```text
make -C firmware/himax_arc/tests BUILD=<out>/host-tests -f first_real_capture.mk BACKEND=reference SAN=0 run-first-real-capture
make -C firmware/himax_arc/tests BUILD=<out>/host-tests -f first_real_capture.mk BACKEND=reference SAN=1 run-first-real-capture
make -C firmware/himax_arc/tests BUILD=<out>/host-tests -f first_real_capture.mk BACKEND=arcmock   SAN=0 run-first-real-capture
make -C firmware/himax_arc/tests BUILD=<out>/host-tests -f first_real_capture.mk BACKEND=arcmock   SAN=1 run-first-real-capture
make -C firmware/himax_arc/tests BUILD=<out>/host-tests PROFILE=modelfix BACKEND=reference run-modelfix
make -C firmware/himax_arc/tests BUILD=<out>/host-tests run-all
BH_FRC_HOST=<out>/host-tests/<variant> BH_FRC_REFERENCE=1 <research python> -B tools/himax/tests/test_first_real_capture.py -v
    # <variant>: overlay-modelfix, overlay-modelfix-san, overlay-arcmock-modelfix, overlay-arcmock-modelfix-san
<research python> -B tools/himax/tests/test_first_real_capture.py     # no host build: 17 run, 7 skipped
```

gcc 13.3.0, GNU Make 4.3, vendor SDK at its pinned commit and pristine. The host objects of the vendor inference library were compiled into the new directory; that is a PC build of test programs, not a firmware build.

## Independent reference

The host test proves the firmware path against itself. To prove it against something else, the protocol test rebuilds each stimulus in Python by its integer rule, checks the PCM checksum against the one the console printed (so both sides hold the same audio), and then:

- computes the features with the training-side definition (librosa mel spectrogram, the frozen normalisation and quantisation) and compares them with the features the firmware path produced;
- runs those features through the TensorFlow Lite interpreter with **reference kernels** and compares the output.

The same Python pipeline reproduces the frozen reference input from the frozen clip with 0 differences in 9,960, so it is the pipeline the reference was made with.

| Stimulus | Feature differences (of 9,960) | Largest | Output, firmware path | TensorFlow reference kernels |
|---|---:|---:|---:|---:|
| Two triangle tones | 0 | 0 | −128 | −128 |
| Pseudo-random noise | 1 | 1 | −127 | −127 |
| Stepped square chirp | 0 | 0 | −128 | −128 |
| Frozen reference clip, 16-bit | 0 | 0 | 116 | 116 |
| All zero | 0 | 0 | −100 | −100 |
| Constant 100 | 0 | 0 | −125 | −125 |

Acceptance was not relaxed: features by the frozen rule of `firmware/preprocess/testdata/preprocess_parity_report.txt` (mean absolute difference ≤ 2 and at least 95 % within 2), outputs with tolerance 0.

## Protocol test

`tools/himax/tests/test_first_real_capture.py`:

- **Sources (7).** The build identity recomputed from the working tree equals `BHF1-2bd9272eea95ad35`, so the sources read here are the ones the board runs. Every expected line of the protocol matches a `printf` format in the reporting sources. The nominal `CAPTURE` and `TIMING` numbers follow from the configuration constants. Threshold 45; the probability examples. The two checksums named in the documents (`0605df04`, `82645b85`) are recomputed. Gate order and the invalidation statements are where the contract says.
- **Protocol (6).** Only `AT+BIRDINFO?`, `AT+BIRDDMA=1`, `AT+BIRDRUN=1`, `AT+BIRDDMA?`, `AT+BIRDINFO?`, in that order; no other command and no script fragment anywhere in the text; the run command named exactly twice (Gate 6 and step 4). **Negative control:** eleven altered texts — a second run, a self-test, a stop, either dump, a synthetic run, a stored-result query, a script block, an antivirus exclusion, a retry, arm and run swapped — are each rejected. Inactive banner, six gates before the steps, the key stop rules. *Identity before* equals the state the earlier protocol expected after the self-test, with the arena value the board reported. *Identity after* differs from it in exactly five lines.
- **Documents (4).** All six exist; every relative link and anchor resolves; no path, port name, address or device identifier; the summary claims no authority, no capture and no security clearance; the preserved private candidate has the size and hashes named.
- **Host output (7).** Each expected block of the protocol is compared with what the console really prints, after replacing the three things only a PC build prints (build name, platform line, arena size). **Negative control:** fifteen altered expected lines — among them the historical `seq=1`, a `REFERENCE` source, `invokes=1`, a fresh-boot identity, a wrong sample or callback count — an added `MODEL` line, and the real replies of a refused run, a timed-out run and a failed invocation are each rejected as the expected reply. Failed and refused replies have the documented shapes. The reference check above.

## Preserved candidate

SHA-256 of the six preserved files (UF2, packed image, ELF and map of the first build; ELF and UF2 of the second) was recorded before the first command of this review and again after the last. Identical. UF2 `e3359a3f…298b42`, 853,504 bytes; ELF `381b396b…e41e2c`; both builds byte-identical. `git diff 11b086e HEAD -- firmware tools` was empty before this work; this work adds three files under `firmware/himax_arc/tests` and `tools/himax/tests`, none of them in the build identity.

## Failures and corrections during this work

The first run of the new test reported 226 passed, 4 failed. All four were wrong expectations in the new test, found by reading the code, not behaviour changes:

1. and 2. Two hand-counted prefix lengths were off by one. Replaced by a prefix helper.
3. A line feed alone: expected `unknown_command` for the following command. The console skips line feeds, so the two commands join into one arm request with a bad argument, answered `arm_rc=-2`. This is now in the contract and in Gate 2.
4. A failing vendor stop: expected `INCONCLUSIVE`. The stand-in transfer keeps running, the first post-stop row shows it busy, and a failure witness takes precedence: `FAIL`.

The first run of the protocol test reported 2 of 23 failed, and its negative control later 2 more; again the test was wrong, not the documents: a search for the bare word `SELFTEST` matched the file name of the contract; an anchor found a call of `RuntimeEnsureModel()` instead of its definition; and a rule counting how often the run command is named was miscounted (it is named twice).

No expectation was loosened to make a check pass.

## Evidence reused, not repeated

- Binary audit of the running image, 175 of 175 checks, and packaging, 44 of 44 ([2026-12-07](../birdhouse_v1_model_init_fable52_20261207/OFFLINE_BUILD_VALIDATION.md)). Relevant here: the PDM driver opens only through the bounded replacement; only the guard reaches the vendor callback registration; PDM initialisation is called by the run command only; every DMA enable passes the diagnostic wrapper; the capture path and the interrupt path reach no function of the recovery profile; interrupt code reaches no transmit function; every function shared with the previously installed image except six reviewed ones is equal instruction by instruction (1,139 of 1,145); shared model, preprocessing, runtime and capture code equals the original full build (265 compared, 0 changed).
- The sanitizer and `arcmock` rows of the earlier host matrix for the existing suites.
- The physical self-test report of 2026-12-08, as an owner report.

## Not run

- `test_deployment_barriers.py` and `test_pdm_safety.py`: they need the ELF of the 2026-11 candidate, which is not among the preserved artifacts. They cover nothing changed here.
- The `PREPROCESS` failure stage: the stand-ins cannot make feature extraction fail.
- No test on Windows, and none with a serial port.

## What this does not validate, and what that means for readiness

| Not validated | Effect |
|---|---|
| The microphone, the PDM block, the DMA controller, interrupt timing, the board clock | The stand-ins model the documented behaviour of the vendor library, not the silicon. Whether a capture starts, completes and stops on this board is what the capture itself would show. Accepted or not in Gate 3 |
| Feature arithmetic on the ARC core | The features were never computed on this processor, and a live capture's features cannot be checked afterwards because nothing is exported. A completed run cannot confirm them. Stated in the interpretation; **does not block the plumbing test, limits what it can claim** |
| Feature extraction time on the board | The 60 s observation bound is far above any estimate, but it is an estimate. Stated in the protocol |
| Full DMA quiescence | Unobservable by design. The class is at best `PASS_SAMPLED_ONLY` |
| Stack use with the interrupt path | No bound. `stack_peak` reports what was reached |
| The Windows host: protection state, serial driver, the owner's session | **Blocks execution until the owner confirms Gates 1 and 2.** It does not affect the engineering conclusion about the firmware |

Nothing safety-related was found inconclusive on the firmware side. The open items are physical and host-side, and are listed as gates.
