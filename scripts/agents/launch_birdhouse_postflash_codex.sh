#!/usr/bin/env bash
# Interactive Codex, no physical board actions. Run from ordinary Ubuntu terminal.
set -Eeuo pipefail
ROOT="/mnt/HDD/AliWorks/birdhouse-tinyml-kd"
REPO="AliAmini93/birdhouse-tinyml-kd"
BRANCH="research/birdhouse-v1-postflash-diagnosis-20261205"
BASE="44cc75b98c5b7f2cdc90fececb550a4566bef493"
MISSION="docs/agents/CODEX_BIRDHOUSE_POSTFLASH_DIAGNOSIS_20261205.md"
PYTHON_FIXED="/mnt/HDD/AliWorks/HCI Tagging Database/HCI/bin/python3"
FW=".local-tools/port-himax/pdm-quiescence-diagnostic-20261113-OFFLINE_ONLY/package-native-terminal-01/out/birdhouse_candidate_OFFLINE_ONLY_do_not_deploy.uf2"
stop() { printf 'POSTFLASH_STOP: %s\n' "$*" >&2; exit 2; }
[[ $# -eq 0 ]] || stop "No arguments expected."
cd "$ROOT"
[[ -t 0 && -t 1 ]] || stop "Real interactive terminal required."
command -v codex >/dev/null || stop "Codex CLI missing."
[[ -x "$PYTHON_FIXED" ]] || stop "Fixed Python absent; no new venv."
case "$(git remote get-url origin)" in
  "https://github.com/$REPO"|"https://github.com/$REPO.git"|"git@github.com:$REPO.git") ;;
  *) stop "Unexpected origin." ;;
esac
[[ -z "$(git status --porcelain=v1 --untracked-files=all)" ]] || stop "Dirty checkout; preserve changes, no reset or clean."
git fetch origin "$BRANCH"
REMOTE_SHA="$(git ls-remote origin "refs/heads/$BRANCH" | awk 'NR==1 {print $1}')"
[[ -n "$REMOTE_SHA" && "$(git rev-parse "origin/$BRANCH")" == "$REMOTE_SHA" ]] || stop "Remote mismatch."
[[ -f "$FW" ]] || stop "Original private UF2 missing."
[[ "$(stat -c %s "$FW")" == 1260032 ]] || stop "Original UF2 size mismatch."
printf '%s  %s\n' '0eb316e68ba5b88c407d9f2f907891bab722820077e40de8d93f167d746f9cf8' "$FW" | sha256sum -c -
CURRENT="$(git branch --show-current)"
if [[ "$CURRENT" != "$BRANCH" ]]; then
  [[ "$CURRENT" == "research/birdhouse-v1-first-flash-prep-20261113" && "$(git rev-parse HEAD)" == "$BASE" ]] || stop "Unexpected starting branch/commit. Preserve existing work."
  if git show-ref --verify --quiet "refs/heads/$BRANCH"; then
    [[ "$(git rev-parse "$BRANCH")" == "$REMOTE_SHA" ]] || stop "Existing mission branch differs from remote."
    git switch "$BRANCH"
  else
    git switch --track -c "$BRANCH" "origin/$BRANCH"
  fi
fi
[[ "$(git rev-parse HEAD)" == "$REMOTE_SHA" ]] || stop "Local/remote mismatch; no automatic reset."
[[ -z "$(git status --porcelain=v1 --untracked-files=all)" ]] || stop "Dirty mission worktree."
[[ -f "$MISSION" ]] && grep -Fq 'OWNER-AUTHORIZED INTERACTIVE POST-FLASH DIAGNOSIS' "$MISSION" || stop "Mission missing or identity mismatch."
printf 'POSTFLASH_PREFLIGHT=PASS\nBRANCH=%s\nHEAD=%s\n' "$BRANCH" "$REMOTE_SHA"
read -r -p 'Confirm Grove V1 remains on separate Windows PC, no board actions during this mission (YES): ' REPLY
[[ "$REPLY" == YES ]] || stop "Physical boundary not confirmed."
export BH_PYTHON="$PYTHON_FIXED"
HELP="$(codex --help 2>&1)"
if grep -Fq -- '--approve-for-me' <<<"$HELP"; then
  ARGS=(--approve-for-me)
  if grep -Fq -- '--no-daemon' <<<"$HELP"; then ARGS+=(--no-daemon); fi
else
  # Safe interactive fallback for CLI versions without the preset.
  ARGS=(--sandbox workspace-write --ask-for-approval on-request)
  printf 'Approve-for-me preset unavailable; using interactive workspace-write with normal approval prompts.\n'
fi
exec codex "${ARGS[@]}" "$(cat "$MISSION")"
