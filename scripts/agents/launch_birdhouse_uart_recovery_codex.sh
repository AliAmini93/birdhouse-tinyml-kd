#!/usr/bin/env bash
# Interactive Codex only. Preserve current physical board; offline engineering.
set -Eeuo pipefail
ROOT="/mnt/HDD/AliWorks/birdhouse-tinyml-kd"
REPO="AliAmini93/birdhouse-tinyml-kd"
BRANCH="research/birdhouse-v1-uart-recovery-20261205"
PREVIOUS="research/birdhouse-v1-postflash-diagnosis-20261205"
BASE="62c8481c36ac448a590fa8b6413769f051019492"
MISSION="docs/agents/CODEX_BIRDHOUSE_UART_RECOVERY_20261205.md"
PYTHON_FIXED="/mnt/HDD/AliWorks/HCI Tagging Database/HCI/bin/python3"
FW=".local-tools/port-himax/postflash-20261205-OFFLINE_ONLY/package-native-verified/out/birdhouse_v1_boot_probe_OFFLINE_ONLY_do_not_deploy.uf2"
stop() { printf 'UART_RECOVERY_STOP: %s\n' "$*" >&2; exit 2; }
[[ $# -eq 0 ]] || stop "No arguments expected."
cd "$ROOT"
[[ -t 0 && -t 1 ]] || stop "Interactive terminal required."
command -v codex >/dev/null || stop "Codex CLI missing."
[[ -x "$PYTHON_FIXED" ]] || stop "Fixed Python absent."
case "$(git remote get-url origin)" in
  "https://github.com/$REPO"|"https://github.com/$REPO.git"|"git@github.com:$REPO.git") ;;
  *) stop "Unexpected origin." ;;
esac
[[ -z "$(git status --porcelain=v1 --untracked-files=all)" ]] || stop "Dirty checkout; do not reset or clean."
git fetch origin "$BRANCH"
REMOTE_SHA="$(git ls-remote origin "refs/heads/$BRANCH" | awk 'NR==1 {print $1}')"
[[ -n "$REMOTE_SHA" && "$(git rev-parse "origin/$BRANCH")" == "$REMOTE_SHA" ]] || stop "Remote mismatch."
[[ -f "$FW" ]] || stop "Proven private boot probe missing."
[[ "$(stat -c %s "$FW")" == 385024 ]] || stop "Probe size mismatch."
printf '%s  %s\n' 'fec1740a5138a28c8d9adb6a079cd80dbba31d6a3f76a143076700026489e9e6' "$FW" | sha256sum -c -
CURRENT="$(git branch --show-current)"
if [[ "$CURRENT" != "$BRANCH" ]]; then
  [[ "$CURRENT" == "$PREVIOUS" && "$(git rev-parse HEAD)" == "$BASE" ]] || stop "Unexpected starting branch/commit. Preserve existing work."
  if git show-ref --verify --quiet "refs/heads/$BRANCH"; then
    [[ "$(git rev-parse "$BRANCH")" == "$REMOTE_SHA" ]] || stop "Existing mission branch differs from remote."
    git switch "$BRANCH"
  else
    git switch --track -c "$BRANCH" "origin/$BRANCH"
  fi
fi
[[ "$(git rev-parse HEAD)" == "$REMOTE_SHA" ]] || stop "Local/remote mismatch; no automatic reset."
[[ -z "$(git status --porcelain=v1 --untracked-files=all)" ]] || stop "Dirty mission worktree."
[[ -f "$MISSION" ]] && grep -Fq 'OWNER-AUTHORIZED INTERACTIVE UART RECOVERY' "$MISSION" || stop "Mission missing or identity mismatch."
printf 'UART_RECOVERY_PREFLIGHT=PASS\nBRANCH=%s\nHEAD=%s\n' "$BRANCH" "$REMOTE_SHA"
read -r -p 'Confirm Grove V1 remains on separate Windows PC; no physical action during this mission (YES): ' REPLY
[[ "$REPLY" == YES ]] || stop "Physical boundary not confirmed."
export BH_PYTHON="$PYTHON_FIXED"
HELP="$(codex --help 2>&1)"
if grep -Fq -- '--approve-for-me' <<<"$HELP"; then
  ARGS=(--approve-for-me)
  if grep -Fq -- '--no-daemon' <<<"$HELP"; then ARGS+=(--no-daemon); fi
else
  ARGS=(--sandbox workspace-write --ask-for-approval on-request)
  printf 'Approve-for-me unavailable; using interactive workspace-write with normal approval prompts.\n'
fi
exec codex "${ARGS[@]}" "$(cat "$MISSION")"
