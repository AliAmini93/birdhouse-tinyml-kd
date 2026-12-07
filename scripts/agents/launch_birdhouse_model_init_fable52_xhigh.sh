#!/usr/bin/env bash
# Independent Fable worktree; preserve interrupted Astra checkout.
set -Eeuo pipefail
MAIN="/mnt/HDD/AliWorks/birdhouse-tinyml-kd"
WT="/mnt/HDD/AliWorks/birdhouse-tinyml-kd-fable52-20261207"
REPO="AliAmini93/birdhouse-tinyml-kd"
BRANCH="research/birdhouse-v1-model-init-fable52-20261207"
EVIDENCE="4c51357c6e9d914dd3e7aef5014d4c6c69d76efd"
MISSION="docs/agents/CLAUDE_BIRDHOUSE_MODEL_INIT_RECOVERY_FABLE52_20261207.md"
PYTHON_FIXED="/mnt/HDD/AliWorks/HCI Tagging Database/HCI/bin/python3"
SDK_REL="source/firmware-seeed-grove-vision-ai"
SDK_PIN="9dc2370d4dc269dc4bcafcf0354b8f745d08801f"
TOOL_REL="toolchains/arc_gnu_ei_prebuilt_minimal_elf32_le_linux_install"
MODEL="claude-fable-5-2"
EFFORT="xhigh"
stop() { printf 'FABLE52_ISOLATED_STOP: %s\n' "$*" >&2; exit 2; }
[[ $# -eq 2 && "$2" == "--confirm-astra-paused" ]] || stop "Pass reviewed pin and confirm Astra is not actively executing."
PIN="$1"
[[ "$PIN" =~ ^[0-9a-f]{40}$ ]] || stop "Invalid commit pin."
[[ -t 0 && -t 1 ]] || stop "Interactive terminal required."
command -v claude >/dev/null || stop "Claude Code CLI missing."
[[ -x "$PYTHON_FIXED" ]] || stop "Fixed Python absent."
VERSION="$(claude --version)"
HELP="$(claude --help 2>&1)"
for opt in --model --effort --permission-mode xhigh auto; do
  grep -Fq -- "$opt" <<<"$HELP" || stop "CLI does not advertise $opt; no fallback."
done
case "$(git -C "$MAIN" remote get-url origin)" in
  "https://github.com/$REPO"|"https://github.com/$REPO.git"|"git@github.com:$REPO.git") ;;
  *) stop "Unexpected origin." ;;
esac
git -C "$MAIN" fetch origin "$BRANCH"
live() { git -C "$MAIN" ls-remote origin "refs/heads/$BRANCH" | awk 'NR==1 {print $1}'; }
[[ "$(git -C "$MAIN" rev-parse "origin/$BRANCH")" == "$PIN" && "$(live)" == "$PIN" ]] || stop "Remote pin differs."
git -C "$MAIN" merge-base --is-ancestor "$EVIDENCE" "$PIN" || stop "Evidence ancestor missing."
# No status/checkout/reset/stash or build in MAIN. Only shared Git metadata and
# the explicitly named pre-Astra private inputs are accessed.
if [[ ! -e "$WT" && ! -L "$WT" ]]; then
  if git -C "$MAIN" show-ref --verify --quiet "refs/heads/$BRANCH"; then
    [[ "$(git -C "$MAIN" rev-parse "$BRANCH")" == "$PIN" ]] || stop "Existing local Fable ref differs."
    git -C "$MAIN" worktree add "$WT" "$BRANCH"
  else
    git -C "$MAIN" worktree add --track -b "$BRANCH" "$WT" "origin/$BRANCH"
  fi
fi
[[ -d "$WT" && ! -L "$WT" ]] || stop "Unexpected Fable path."
[[ "$(git -C "$WT" rev-parse --show-toplevel)" == "$(realpath "$WT")" ]] || stop "Not the dedicated worktree."
[[ "$(git -C "$WT" rev-parse --path-format=absolute --git-common-dir)" == "$(git -C "$MAIN" rev-parse --path-format=absolute --git-common-dir)" ]] || stop "Not a worktree of the expected repository."
[[ "$(git -C "$WT" branch --show-current)" == "$BRANCH" ]] || stop "Unexpected Fable branch."
[[ -z "$(git -C "$WT" status --porcelain=v1 --untracked-files=all)" ]] || stop "Fable worktree dirty; preserve its work."
# Only the known pre-seeding launcher revision can be advanced automatically.
# Never touch the Astra checkout or discard Fable commits.
PREVIOUS_LAUNCHER="3f417c9eb88805caef8db0370d29d20fcf962539"
CURRENT="$(git -C "$WT" rev-parse HEAD)"
if [[ "$CURRENT" != "$PIN" ]]; then
  [[ "$CURRENT" == "$PREVIOUS_LAUNCHER" ]] || stop "Unexpected Fable HEAD; preserve work."
  [[ ! -e "$WT/.local-tools" && ! -L "$WT/.local-tools" ]] || stop "Existing initialized Fable environment; review before updating."
  git -C "$WT" merge-base --is-ancestor "$CURRENT" "$PIN" || stop "Not a fast-forward."
  git -C "$WT" merge --ff-only "$PIN"
fi
[[ "$(git -C "$WT" rev-parse HEAD)" == "$PIN" ]] || stop "Fable HEAD mismatch."
[[ -z "$(git -C "$WT" status --porcelain=v1 --untracked-files=all)" ]] || stop "Fable worktree dirty; preserve its work."
git -C "$WT" check-ignore -q .local-tools/seed-probe || stop "Private path not ignored."
git -C "$WT" check-ignore -q .local-tools.seed/seed-probe || stop "Private staging path not ignored."
check_sdk() {
  local s="$1"
  [[ -d "$s/.git" && ! -L "$s/.git" && ! -s "$s/.git/objects/info/alternates" ]] || stop "SDK is not an independent Git checkout: $s"
  [[ "$(GIT_OPTIONAL_LOCKS=0 git -C "$s" rev-parse --show-toplevel)" == "$(realpath "$s")" ]] || stop "SDK worktree path mismatch."
  [[ "$(GIT_OPTIONAL_LOCKS=0 git -C "$s" rev-parse HEAD)" == "$SDK_PIN" ]] || stop "SDK pin mismatch."
  [[ -z "$(GIT_OPTIONAL_LOCKS=0 git -C "$s" status --porcelain=v1 --untracked-files=all)" ]] || stop "SDK not pristine."
}
check_artifact() {
  local root="$1" rel="$2" size="$3" hash="$4"
  [[ -f "$root/$rel" ]] || stop "Missing historical artifact: $rel"
  [[ "$(stat -c %s "$root/$rel")" == "$size" ]] || stop "Historical size mismatch: $rel"
  printf '%s  %s\n' "$hash" "$root/$rel" | sha256sum -c -
}
check_four() {
  local root="$1"
  check_artifact "$root" "port-himax/boot-first-20261207-OFFLINE_ONLY/package-s1/out/birdhouse_v1_boot_first_OFFLINE_ONLY_do_not_deploy.uf2" 958464 e1cf67947e65a2676dfcddaaeffb149c962781884934ef9dacf6073b84988e58
  check_artifact "$root" "port-himax/pdm-quiescence-diagnostic-20261113-OFFLINE_ONLY/package-native-terminal-01/out/birdhouse_candidate_OFFLINE_ONLY_do_not_deploy.uf2" 1260032 0eb316e68ba5b88c407d9f2f907891bab722820077e40de8d93f167d746f9cf8
  check_artifact "$root" "port-himax/postflash-20261205-OFFLINE_ONLY/package-native-verified/out/birdhouse_v1_boot_probe_OFFLINE_ONLY_do_not_deploy.uf2" 385024 fec1740a5138a28c8d9adb6a079cd80dbba31d6a3f76a143076700026489e9e6
  check_artifact "$root" "port-himax/uart-recovery-20261205-OFFLINE_ONLY/package/out/birdhouse_v1_uart_probe_OFFLINE_ONLY_do_not_deploy.uf2" 385536 ec02f2c32cb8242ccd16683e98ae066dd25ee10c3cd61ec65cfbdfa84f2e46eb
}
# Sanitize copied historical build trees only. Never dereference an escaping
# symlink, never remove anything from MAIN, and never permit external links in
# the SDK, toolchain or factory inputs. Historical originals are preserved.
audit_seed_links() {
  local root="$1" policy="$2" list p rel target resolved canonical
  canonical="$(realpath "$root")"
  list="$(mktemp "$root/.fable-link-scan.XXXXXX")"
  find -P "$root" -type l -print0 > "$list"
  while IFS= read -r -d '' p; do
    target="$(readlink -- "$p")"
    resolved="$(realpath -m -- "$p" 2>/dev/null)" || resolved=""
    if [[ "$target" != /* && "$resolved" == "$canonical/"* ]]; then
      continue
    fi
    rel="${p#"$root/"}"
    case "$rel" in
      port-himax/boot-first-20261207-OFFLINE_ONLY/*|port-himax/pdm-quiescence-diagnostic-20261113-OFFLINE_ONLY/*|port-himax/postflash-20261205-OFFLINE_ONLY/*|port-himax/uart-recovery-20261205-OFFLINE_ONLY/*|port-himax/birdhouse-executable-step50/*)
        [[ "$policy" == omit-historical ]] || stop "External historical symlink after seeding: $rel"
        [[ -L "$p" ]] || stop "Expected symlink: $rel"
        # unlink removes the copied link itself, never its target.
        unlink -- "$p"
        printf 'OMITTED_COPIED_HISTORICAL_SYMLINK=%s\n' "$rel"
        printf '%s\n' "$rel" >> "$root/.fable-omitted-historical-links.txt"
        ;;
      *) stop "External or absolute symlink in required seed: $rel" ;;
    esac
  done < "$list"
  rm -- "$list"
}
if [[ ! -e "$WT/.local-tools" && ! -L "$WT/.local-tools" ]]; then
  STAGE="$WT/.local-tools.seed"
  INPUTS=(
    "$SDK_REL"
    "$TOOL_REL"
    "firmware/grove-ai-v1/factory/grove_ai_v02-00.uf2"
    "firmware/grove-ai-v1/seeed-grove-vision-ai.zip"
    "port-himax/boot-first-20261207-OFFLINE_ONLY"
    "port-himax/pdm-quiescence-diagnostic-20261113-OFFLINE_ONLY"
    "port-himax/postflash-20261205-OFFLINE_ONLY"
    "port-himax/uart-recovery-20261205-OFFLINE_ONLY"
    "port-himax/birdhouse-executable-step50"
  )
  check_sdk "$MAIN/.local-tools/$SDK_REL"
  check_four "$MAIN/.local-tools"
  for p in "${INPUTS[@]}"; do
    [[ -e "$MAIN/.local-tools/$p" && ! -L "$MAIN/.local-tools/$p" ]] || stop "Missing or linked baseline input: $p"
    case "$(realpath "$MAIN/.local-tools/$p")" in "$(realpath "$MAIN/.local-tools")"/*) ;; *) stop "Baseline input escapes private root: $p";; esac
  done
  if [[ ! -e "$STAGE" && ! -L "$STAGE" ]]; then
    mkdir "$STAGE"
    printf 'Copying named historical inputs (reflink where supported; no shared hardlinks).\n'
    for p in "${INPUTS[@]}"; do
      mkdir -p "$STAGE/$(dirname "$p")"
      cp -a --reflink=auto "$MAIN/.local-tools/$p" "$STAGE/$p"
    done
    printf '%s\n' "$EVIDENCE" > "$STAGE/.fable-copy-complete"
  else
    [[ -d "$STAGE" && ! -L "$STAGE" ]] || stop "Unexpected seed path."
    # The old launcher wrote .symlinks only after all cp commands completed.
    # This is the exact previous failure stage, not permission to accept a
    # partially copied tree. Do not recopy or overwrite existing inputs.
    if [[ -f "$STAGE/.fable-copy-complete" && ! -L "$STAGE/.fable-copy-complete" ]]; then
      [[ "$(cat "$STAGE/.fable-copy-complete")" == "$EVIDENCE" ]] || stop "Seed copy marker mismatch."
    elif [[ -f "$STAGE/.symlinks" && ! -L "$STAGE/.symlinks" ]]; then
      printf '%s\n' "$EVIDENCE" > "$STAGE/.fable-copy-complete"
    else
      stop "Seed lacks evidence that the copy phase finished; preserve for review."
    fi
    printf 'Resuming previously copied private seed.\n'
  fi
  for p in "${INPUTS[@]}"; do
    [[ -e "$STAGE/$p" && ! -L "$STAGE/$p" ]] || stop "Missing or linked copied input: $p"
    case "$(realpath "$STAGE/$p")" in "$(realpath "$STAGE")"/*) ;; *) stop "Copied input escapes seed: $p";; esac
  done
  [[ ! -L "$STAGE/.fable-omitted-historical-links.txt" ]] || stop "Unexpected omission log symlink."
  audit_seed_links "$STAGE" omit-historical
  audit_seed_links "$STAGE" strict
  check_sdk "$STAGE/$SDK_REL"
  check_four "$STAGE"
  # Compare factory inputs and the compiler binary with the original named inputs.
  for p in "firmware/grove-ai-v1/factory/grove_ai_v02-00.uf2" "firmware/grove-ai-v1/seeed-grove-vision-ai.zip" "$TOOL_REL/bin/arc-elf32-gcc"; do
    [[ -f "$STAGE/$p" ]] && cmp -s -- "$MAIN/.local-tools/$p" "$STAGE/$p" || stop "Copied baseline differs: $p"
  done
  [[ ! -L "$STAGE/.fable-baseline-ready" ]] || stop "Unexpected readiness marker symlink."
  printf '%s\n' "$EVIDENCE" > "$STAGE/.fable-baseline-ready"
  mv -T -- "$STAGE" "$WT/.local-tools"
fi
[[ -d "$WT/.local-tools" && ! -L "$WT/.local-tools" && -f "$WT/.local-tools/.fable-baseline-ready" ]] || stop "Unverified Fable private inputs; do not overwrite."
[[ "$(cat "$WT/.local-tools/.fable-baseline-ready")" == "$EVIDENCE" ]] || stop "Baseline marker mismatch."
audit_seed_links "$WT/.local-tools" strict
check_sdk "$WT/.local-tools/$SDK_REL"
check_four "$WT/.local-tools"
export BH_SDK="$WT/.local-tools/$SDK_REL/Synopsys_PA8535_EM9D_DFSS_SDK_3.3"
export BH_TOOLCHAIN_BIN="$WT/.local-tools/$TOOL_REL/bin"
export BH_PYTHON="$PYTHON_FIXED"
export PYTHONDONTWRITEBYTECODE=1
export CLAUDE_CODE_EFFORT_LEVEL="$EFFORT"
[[ -d "$BH_SDK" && -x "$BH_TOOLCHAIN_BIN/arc-elf32-gcc" ]] || stop "Independent SDK/toolchain absent."
cd "$WT"
[[ "$(git rev-parse HEAD)" == "$PIN" && "$(git rev-parse "origin/$BRANCH")" == "$PIN" && "$(live)" == "$PIN" ]] || stop "Fable sync failed."
[[ -z "$(git status --porcelain=v1 --untracked-files=all)" ]] || stop "Fable worktree dirty."
[[ -f "$MISSION" ]] && grep -Fq 'FABLE_WORKTREE' "$MISSION" || stop "Independent mission missing."
printf 'FABLE_ISOLATION=OK\nFABLE_SYNC=OK\nFABLE_WORKTREE=%s\nLOCAL_TRACKING_LIVE=%s\nWORKTREE=CLEAN\n' "$WT" "$PIN"
printf 'CLAUDE_VERSION=%s\nREQUESTED_MODEL=%s\nREQUESTED_EFFORT=%s\nPERMISSION_MODE=auto\n' "$VERSION" "$MODEL" "$EFFORT"
printf 'OFFLINE_ONLY: no board actions, do not access Astra work. Stop if model or effort rejected or fallback observed.\n'
exec claude --model "$MODEL" --effort "$EFFORT" --permission-mode auto "$(cat "$MISSION")"
