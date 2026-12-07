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
[[ "$(git -C "$WT" branch --show-current)" == "$BRANCH" && "$(git -C "$WT" rev-parse HEAD)" == "$PIN" ]] || stop "Unexpected Fable branch/HEAD."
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
if [[ ! -e "$WT/.local-tools" && ! -L "$WT/.local-tools" ]]; then
  [[ ! -e "$WT/.local-tools.seed" && ! -L "$WT/.local-tools.seed" ]] || stop "Interrupted seed exists; preserve and inspect it."
  check_sdk "$MAIN/.local-tools/$SDK_REL"
  check_four "$MAIN/.local-tools"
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
  for p in "${INPUTS[@]}"; do
    [[ -e "$MAIN/.local-tools/$p" && ! -L "$MAIN/.local-tools/$p" ]] || stop "Missing or linked baseline input: $p"
    case "$(realpath "$MAIN/.local-tools/$p")" in "$(realpath "$MAIN/.local-tools")"/*) ;; *) stop "Baseline input escapes private root: $p";; esac
  done
  mkdir "$STAGE"
  printf 'Copying named historical inputs (reflink where supported; no shared hardlinks).\n'
  for p in "${INPUTS[@]}"; do
    mkdir -p "$STAGE/$(dirname "$p")"
    cp -a --reflink=auto "$MAIN/.local-tools/$p" "$STAGE/$p"
  done
  # Reject symlinks escaping the independent seed (including absolute links to MAIN).
  find "$STAGE" -type l -print0 > "$STAGE/.symlinks"
  while IFS= read -r -d '' p; do
    case "$(realpath -m "$p")" in "$(realpath "$STAGE")"/*) ;; *) stop "External symlink in seed: $p";; esac
    [[ "$(readlink "$p")" != /* ]] || stop "Absolute symlink in seed: $p"
  done < "$STAGE/.symlinks"
  rm "$STAGE/.symlinks"
  check_sdk "$STAGE/$SDK_REL"
  check_four "$STAGE"
  printf '%s\n' "$EVIDENCE" > "$STAGE/.fable-baseline-ready"
  mv -T "$STAGE" "$WT/.local-tools"
fi
[[ -d "$WT/.local-tools" && ! -L "$WT/.local-tools" && -f "$WT/.local-tools/.fable-baseline-ready" ]] || stop "Unverified Fable private inputs; do not overwrite."
[[ "$(cat "$WT/.local-tools/.fable-baseline-ready")" == "$EVIDENCE" ]] || stop "Baseline marker mismatch."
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
