#!/usr/bin/env bash
# Sync recorded physical milestone, then launch interactive offline Codex.
set -Eeuo pipefail
ROOT="/mnt/HDD/AliWorks/birdhouse-tinyml-kd"
REPO="AliAmini93/birdhouse-tinyml-kd"
PREVIOUS="research/birdhouse-v1-uart-recovery-20261205"
BRANCH="research/birdhouse-v1-boot-first-20261207"
OLD="e9e430d737df7cfe393e2c151d26906a881cd200"
EVIDENCE="7d93a094078f8347b4ab9a43c6a2f99887b43ae6"
MISSION="docs/agents/CODEX_BIRDHOUSE_BOOT_FIRST_20261207.md"
PYTHON_FIXED="/mnt/HDD/AliWorks/HCI Tagging Database/HCI/bin/python3"
stop() { printf 'BOOT_FIRST_STOP: %s\n' "$*" >&2; exit 2; }
[[ $# -eq 1 ]] || stop "Pass the reviewed launcher commit SHA."
PIN="$1"
[[ "$PIN" =~ ^[0-9a-f]{40}$ ]] || stop "Invalid commit pin."
cd "$ROOT"
[[ -t 0 && -t 1 ]] || stop "Interactive terminal required."
command -v codex >/dev/null || stop "Codex CLI missing."
[[ -x "$PYTHON_FIXED" ]] || stop "Fixed Python absent."
case "$(git remote get-url origin)" in
  "https://github.com/$REPO"|"https://github.com/$REPO.git"|"git@github.com:$REPO.git") ;;
  *) stop "Unexpected origin." ;;
esac
[[ -z "$(git status --porcelain=v1 --untracked-files=all)" ]] || stop "Dirty checkout; do not reset or clean."
git fetch origin "$PREVIOUS" "$BRANCH"
live() { git ls-remote origin "refs/heads/$1" | awk 'NR==1 {print $1}'; }
[[ "$(git rev-parse "origin/$PREVIOUS")" == "$EVIDENCE" && "$(live "$PREVIOUS")" == "$EVIDENCE" ]] || stop "Previous branch evidence pin differs."
[[ "$(git rev-parse "origin/$BRANCH")" == "$PIN" && "$(live "$BRANCH")" == "$PIN" ]] || stop "New branch pin differs."
git merge-base --is-ancestor "$OLD" "$EVIDENCE" || stop "Evidence not fast-forward."
git merge-base --is-ancestor "$EVIDENCE" "$PIN" || stop "Mission missing evidence ancestor."
check_artifact() {
  local file="$1" size="$2" hash="$3"
  [[ -f "$file" ]] || stop "Missing private artifact: $file"
  [[ "$(stat -c %s "$file")" == "$size" ]] || stop "Size mismatch: $file"
  printf '%s  %s\n' "$hash" "$file" | sha256sum -c -
}
check_artifact ".local-tools/port-himax/pdm-quiescence-diagnostic-20261113-OFFLINE_ONLY/package-native-terminal-01/out/birdhouse_candidate_OFFLINE_ONLY_do_not_deploy.uf2" 1260032 0eb316e68ba5b88c407d9f2f907891bab722820077e40de8d93f167d746f9cf8
check_artifact ".local-tools/port-himax/postflash-20261205-OFFLINE_ONLY/package-native-verified/out/birdhouse_v1_boot_probe_OFFLINE_ONLY_do_not_deploy.uf2" 385024 fec1740a5138a28c8d9adb6a079cd80dbba31d6a3f76a143076700026489e9e6
check_artifact ".local-tools/port-himax/uart-recovery-20261205-OFFLINE_ONLY/package/out/birdhouse_v1_uart_probe_OFFLINE_ONLY_do_not_deploy.uf2" 385536 ec02f2c32cb8242ccd16683e98ae066dd25ee10c3cd61ec65cfbdfa84f2e46eb
CURRENT="$(git branch --show-current)"
case "$CURRENT" in
  "$PREVIOUS")
    HEAD_NOW="$(git rev-parse HEAD)"
    [[ "$HEAD_NOW" == "$OLD" || "$HEAD_NOW" == "$EVIDENCE" ]] || stop "Unexpected previous HEAD."
    git merge --ff-only "origin/$PREVIOUS"
    [[ "$(git rev-parse HEAD)" == "$EVIDENCE" && "$(live "$PREVIOUS")" == "$EVIDENCE" ]] || stop "Evidence sync failed."
    printf 'UART_EVIDENCE_SYNC=OK\nLOCAL_PREVIOUS=%s\n' "$EVIDENCE"
    if git show-ref --verify --quiet "refs/heads/$BRANCH"; then
      [[ "$(git rev-parse "$BRANCH")" == "$PIN" ]] || stop "Existing new branch differs."
      git switch "$BRANCH"
    else
      git switch --track -c "$BRANCH" "origin/$BRANCH"
    fi
    ;;
  "$BRANCH")
    [[ "$(git rev-parse "$PREVIOUS")" == "$EVIDENCE" ]] || stop "Previous local evidence branch not synced."
    ;;
  *) stop "Unexpected branch; preserve existing work." ;;
esac
[[ "$(git rev-parse HEAD)" == "$PIN" && "$(git rev-parse "origin/$BRANCH")" == "$PIN" && "$(live "$BRANCH")" == "$PIN" ]] || stop "Mission sync failed."
[[ -z "$(git status --porcelain=v1 --untracked-files=all)" ]] || stop "Dirty mission worktree."
[[ -f "$MISSION" ]] && grep -Fq 'BIRDHOUSE V1 BOOT-FIRST FULL APPLICATION' "$MISSION" || stop "Mission identity missing."
printf 'BOOT_FIRST_SYNC=OK\nBRANCH=%s\nLOCAL_TRACKING_LIVE=%s\nWORKTREE=CLEAN\n' "$BRANCH" "$PIN"
read -r -p 'Confirm offline-only mission; no physical action by Codex (YES): ' REPLY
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
