#!/usr/bin/env bash
# Continue the already validated Fable worktree; offline review only.
set -Eeuo pipefail
WT="/mnt/HDD/AliWorks/birdhouse-tinyml-kd-fable52-20261207"
BRANCH="research/birdhouse-v1-model-init-fable52-20261207"
BASE="fd248aae83f43217e118fcd6140dfe6da6180b62"
MISSION="docs/agents/CLAUDE_BIRDHOUSE_FIRST_REAL_AUDIO_CAPTURE_FABLE52_20261208.md"
PYTHON_FIXED="/mnt/HDD/AliWorks/HCI Tagging Database/HCI/bin/python3"
SDK_REL="source/firmware-seeed-grove-vision-ai"
SDK_PIN="9dc2370d4dc269dc4bcafcf0354b8f745d08801f"
TOOL_REL="toolchains/arc_gnu_ei_prebuilt_minimal_elf32_le_linux_install"
UF2=".local-tools/port-himax/model-init-fable52-20261207-OFFLINE_ONLY/package-c1/out/birdhouse_v1_model_init_OFFLINE_ONLY_do_not_deploy.uf2"
MODEL="claude-fable-5-2"
EFFORT="xhigh"
stop() { printf 'FIRST_REAL_AUDIO_CAPTURE_STOP: %s\n' "$*" >&2; exit 2; }
[[ $# -eq 2 && "$2" == "--confirm-no-concurrent-agent" ]] || stop "Pass reviewed pin and confirm no concurrent agent."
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
[[ -d "$WT" && ! -L "$WT" ]] || stop "Dedicated Fable worktree missing."
cd "$WT"
[[ "$(git rev-parse --show-toplevel)" == "$(realpath "$WT")" ]] || stop "Wrong worktree."
case "$(git remote get-url origin)" in
  https://github.com/AliAmini93/birdhouse-tinyml-kd|https://github.com/AliAmini93/birdhouse-tinyml-kd.git|git@github.com:AliAmini93/birdhouse-tinyml-kd.git) ;;
  *) stop "Unexpected origin." ;;
esac
[[ "$(git branch --show-current)" == "$BRANCH" ]] || stop "Wrong branch."
[[ -z "$(git status --porcelain=v1 --untracked-files=all)" ]] || stop "Dirty checkout; preserve work."
CURRENT="$(git rev-parse HEAD)"
[[ "$CURRENT" == "$BASE" || "$CURRENT" == "$PIN" ]] || stop "Unexpected local HEAD; preserve work."
git fetch origin "$BRANCH"
live() { git ls-remote origin "refs/heads/$BRANCH" | awk 'NR==1 {print $1}'; }
[[ "$(git rev-parse "origin/$BRANCH")" == "$PIN" && "$(live)" == "$PIN" ]] || stop "Remote pin differs."
git merge-base --is-ancestor "$BASE" "$PIN" || stop "Physical evidence ancestor absent."
[[ -d .local-tools && ! -L .local-tools && -f .local-tools/.fable-baseline-ready ]] || stop "Independent baseline absent."
SDK="$WT/.local-tools/$SDK_REL"
[[ -d "$SDK/.git" && ! -L "$SDK/.git" && ! -s "$SDK/.git/objects/info/alternates" ]] || stop "SDK is not independent."
[[ "$(git -C "$SDK" rev-parse HEAD)" == "$SDK_PIN" ]] || stop "SDK pin mismatch."
[[ -z "$(GIT_OPTIONAL_LOCKS=0 git -C "$SDK" status --porcelain=v1 --untracked-files=all)" ]] || stop "SDK not pristine."
export BH_SDK="$SDK/Synopsys_PA8535_EM9D_DFSS_SDK_3.3"
export BH_TOOLCHAIN_BIN="$WT/.local-tools/$TOOL_REL/bin"
export BH_PYTHON="$PYTHON_FIXED"
export PYTHONDONTWRITEBYTECODE=1
export CLAUDE_CODE_EFFORT_LEVEL="$EFFORT"
[[ -d "$BH_SDK" && -x "$BH_TOOLCHAIN_BIN/arc-elf32-gcc" ]] || stop "Independent toolchain/SDK absent."
[[ -f "$UF2" && ! -L "$UF2" && "$(stat -c %s -- "$UF2")" == 853504 ]] || stop "Physical candidate size/path differs."
case "$(realpath "$UF2")" in "$WT/.local-tools/"*) ;; *) stop "Candidate path escapes worktree." ;; esac
printf '%s  %s\n' e3359a3f1e111a2716f662af9173bb6ed41e626be9a61176023cae2870298b42 "$UF2" | sha256sum -c -
git merge --ff-only "$PIN"
[[ "$(git rev-parse HEAD)" == "$PIN" && "$(git rev-parse "origin/$BRANCH")" == "$PIN" && "$(live)" == "$PIN" ]] || stop "Git synchronization failed."
[[ -z "$(git status --porcelain=v1 --untracked-files=all)" ]] || stop "Worktree dirty."
[[ -f "$MISSION" ]] || stop "Mission absent."
printf 'FABLE_SYNC=PASS\nFIRMWARE_VERIFICATION=PASS\nWORKTREE=CLEAN\nFABLE_WORKTREE=%s\nLOCAL_TRACKING_LIVE=%s\nCLAUDE_VERSION=%s\nREQUESTED_MODEL=%s\nREQUESTED_EFFORT=%s\nPERMISSION_MODE=auto\n' "$WT" "$PIN" "$VERSION" "$MODEL" "$EFFORT"
printf 'OFFLINE_ONLY: do not access the board. No firmware changes, no capture authorization.\n'
exec claude --model "$MODEL" --effort "$EFFORT" --permission-mode auto "$(cat "$MISSION")"
