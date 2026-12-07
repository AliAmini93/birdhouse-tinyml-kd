#!/usr/bin/env bash
# Owner-confirmed, offline-only, independent interactive Claude Fable 5.2 / xhigh.
set -Eeuo pipefail
ROOT="/mnt/HDD/AliWorks/birdhouse-tinyml-kd"
REPO="AliAmini93/birdhouse-tinyml-kd"
PREVIOUS="research/birdhouse-v1-first-capture-20261207"
BRANCH="research/birdhouse-v1-model-init-fable52-20261207"
ASTRA="research/birdhouse-v1-model-init-recovery-20261207"
ASTRA_PIN="d849275637969b5fea181d2bfb593b68c98192be"
OLD="0acb7bb1661baa13d3313f93e3a417c9f9cc2e42"
EVIDENCE="4c51357c6e9d914dd3e7aef5014d4c6c69d76efd"
MISSION="docs/agents/CLAUDE_BIRDHOUSE_MODEL_INIT_RECOVERY_FABLE52_20261207.md"
PYTHON_FIXED="/mnt/HDD/AliWorks/HCI Tagging Database/HCI/bin/python3"
MODEL="claude-fable-5-2"
EFFORT="xhigh"
stop() { printf 'FABLE52_MODEL_INIT_STOP: %s\n' "$*" >&2; exit 2; }
[[ $# -eq 2 && "$2" == "--confirm-no-concurrent-agent" ]] || stop "Pass reviewed commit pin and explicit owner confirmation."
PIN="$1"
[[ "$PIN" =~ ^[0-9a-f]{40}$ ]] || stop "Invalid commit pin."
cd "$ROOT"
[[ -t 0 && -t 1 ]] || stop "Interactive terminal required."
command -v claude >/dev/null || stop "Claude Code CLI missing."
[[ -x "$PYTHON_FIXED" ]] || stop "Fixed Python absent."
case "$(git remote get-url origin)" in
  "https://github.com/$REPO"|"https://github.com/$REPO.git"|"git@github.com:$REPO.git") ;;
  *) stop "Unexpected origin." ;;
esac
[[ -z "$(git status --porcelain=v1 --untracked-files=all)" ]] || stop "Dirty checkout; do not reset or clean."
git fetch origin "$PREVIOUS" "$BRANCH"
live() { git ls-remote origin "refs/heads/$1" | awk 'NR==1 {print $1}'; }
[[ "$(git rev-parse "origin/$PREVIOUS")" == "$EVIDENCE" && "$(live "$PREVIOUS")" == "$EVIDENCE" ]] || stop "Previous evidence pin differs."
[[ "$(git rev-parse "origin/$BRANCH")" == "$PIN" && "$(live "$BRANCH")" == "$PIN" ]] || stop "New branch pin differs."
git merge-base --is-ancestor "$OLD" "$EVIDENCE" || stop "Evidence not fast-forward."
git merge-base --is-ancestor "$EVIDENCE" "$PIN" || stop "Mission missing evidence ancestor."
check_artifact() {
  local file="$1" size="$2" hash="$3"
  [[ -f "$file" ]] || stop "Missing preserved artifact: $file"
  [[ "$(stat -c %s "$file")" == "$size" ]] || stop "Size mismatch: $file"
  printf '%s  %s\n' "$hash" "$file" | sha256sum -c -
}
check_artifact ".local-tools/port-himax/boot-first-20261207-OFFLINE_ONLY/package-s1/out/birdhouse_v1_boot_first_OFFLINE_ONLY_do_not_deploy.uf2" 958464 e1cf67947e65a2676dfcddaaeffb149c962781884934ef9dacf6073b84988e58
check_artifact ".local-tools/port-himax/pdm-quiescence-diagnostic-20261113-OFFLINE_ONLY/package-native-terminal-01/out/birdhouse_candidate_OFFLINE_ONLY_do_not_deploy.uf2" 1260032 0eb316e68ba5b88c407d9f2f907891bab722820077e40de8d93f167d746f9cf8
check_artifact ".local-tools/port-himax/postflash-20261205-OFFLINE_ONLY/package-native-verified/out/birdhouse_v1_boot_probe_OFFLINE_ONLY_do_not_deploy.uf2" 385024 fec1740a5138a28c8d9adb6a079cd80dbba31d6a3f76a143076700026489e9e6
check_artifact ".local-tools/port-himax/uart-recovery-20261205-OFFLINE_ONLY/package/out/birdhouse_v1_uart_probe_OFFLINE_ONLY_do_not_deploy.uf2" 385536 ec02f2c32cb8242ccd16683e98ae066dd25ee10c3cd61ec65cfbdfa84f2e46eb
CURRENT="$(git branch --show-current)"
# The explicit owner flag attests no active agent; do not infer this from process names.
case "$CURRENT" in
  "$PREVIOUS")
    HEAD_NOW="$(git rev-parse HEAD)"
    [[ "$HEAD_NOW" == "$OLD" || "$HEAD_NOW" == "$EVIDENCE" ]] || stop "Unexpected previous HEAD."
    git merge --ff-only "origin/$PREVIOUS"
    [[ "$(git rev-parse HEAD)" == "$EVIDENCE" && "$(live "$PREVIOUS")" == "$EVIDENCE" ]] || stop "Evidence sync failed."
    if git show-ref --verify --quiet "refs/heads/$BRANCH"; then
      [[ "$(git rev-parse "$BRANCH")" == "$PIN" ]] || stop "Existing mission branch differs."
      git switch "$BRANCH"
    else
      git switch --track -c "$BRANCH" "origin/$BRANCH"
    fi
    ;;
  "$ASTRA")
    # Codex must have fully exited; preserve its completed branch, never read its patch.
    git fetch origin "$ASTRA"
    ASTRA_LIVE="$(live "$ASTRA")"
    [[ -n "$ASTRA_LIVE" && "$(git rev-parse "origin/$ASTRA")" == "$ASTRA_LIVE" && "$(git rev-parse HEAD)" == "$ASTRA_LIVE" ]] || stop "Astra work is not fully synced."
    git merge-base --is-ancestor "$ASTRA_PIN" "$ASTRA_LIVE" || stop "Unexpected Astra history."
    [[ "$ASTRA_LIVE" != "$ASTRA_PIN" ]] || stop "No completed Astra commit; do not interrupt a running mission."
    if git show-ref --verify --quiet "refs/heads/$BRANCH"; then
      [[ "$(git rev-parse "$BRANCH")" == "$PIN" ]] || stop "Existing Fable branch differs."
      git switch "$BRANCH"
    else
      git switch --track -c "$BRANCH" "origin/$BRANCH"
    fi
    ;;
  "$BRANCH") ;;
  *) stop "Unexpected branch; preserve existing work." ;;
esac
[[ "$(git rev-parse "$PREVIOUS")" == "$EVIDENCE" && "$(git rev-parse "origin/$PREVIOUS")" == "$EVIDENCE" && "$(live "$PREVIOUS")" == "$EVIDENCE" ]] || stop "Previous local evidence branch not synced."
[[ "$(git rev-parse HEAD)" == "$PIN" && "$(git rev-parse "origin/$BRANCH")" == "$PIN" && "$(live "$BRANCH")" == "$PIN" ]] || stop "Mission sync failed."
[[ -z "$(git status --porcelain=v1 --untracked-files=all)" ]] || stop "Dirty mission worktree."
[[ -f "$MISSION" ]] && grep -Fq 'MODEL INIT RECOVERY (CLAUDE FABLE 5.2 XHIGH)' "$MISSION" || stop "Mission identity missing."
printf 'MODEL_FAILURE_EVIDENCE_SYNC=OK\nFABLE52_MODEL_INIT_RECOVERY_SYNC=OK\nBRANCH=%s\nLOCAL_TRACKING_LIVE=%s\nWORKTREE=CLEAN\n' "$BRANCH" "$PIN"
# Do not install/update CLI or accept a lower model/effort.
VERSION="$(claude --version)"
[[ "$VERSION" =~ ([0-9]+\.[0-9]+\.[0-9]+) ]] || stop "Cannot parse Claude Code version."
SEMVER="${BASH_REMATCH[1]}"
HELP="$(claude --help 2>&1)"
for opt in --model --effort --permission-mode; do
  grep -Fq -- "$opt" <<<"$HELP" || stop "CLI does not advertise $opt; no fallback."
done
grep -Fq -- xhigh <<<"$HELP" || stop "CLI does not advertise xhigh; no fallback."
grep -Fq -- auto <<<"$HELP" || stop "CLI does not advertise auto; no fallback."
export BH_PYTHON="$PYTHON_FIXED"
export CLAUDE_CODE_EFFORT_LEVEL="$EFFORT"
printf 'CLAUDE_VERSION=%s\nREQUESTED_MODEL=%s\nREQUESTED_EFFORT=%s\nPERMISSION_MODE=auto\n' "$SEMVER" "$MODEL" "$EFFORT"
printf 'OFFLINE_ONLY: no board actions, no concurrent agent. Requested settings are not backend verification; stop if rejected or fallback observed.\n'
# Interactive only; send the full mission immediately.
exec claude --model "$MODEL" --effort "$EFFORT" --permission-mode auto "$(cat "$MISSION")"
