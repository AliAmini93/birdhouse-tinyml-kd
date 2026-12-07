#!/usr/bin/env bash
# Owner-confirmed, offline-only, interactive Sonnet 5.5 xhigh.
set -Eeuo pipefail
ROOT="/mnt/HDD/AliWorks/birdhouse-tinyml-kd"
REPO="AliAmini93/birdhouse-tinyml-kd"
PREVIOUS="research/birdhouse-v1-boot-first-20261207"
BRANCH="research/birdhouse-v1-first-capture-20261207"
OLD="8a8c7779212b5372fb028d7b6b37504e45218c6a"
EVIDENCE="3f9631269e9f1625d53a9fe96a93c2a56c08fe0c"
MISSION="docs/agents/CLAUDE_BIRDHOUSE_FIRST_CAPTURE_20261207.md"
PYTHON_FIXED="/mnt/HDD/AliWorks/HCI Tagging Database/HCI/bin/python3"
FW=".local-tools/port-himax/boot-first-20261207-OFFLINE_ONLY/package-s1/out/birdhouse_v1_boot_first_OFFLINE_ONLY_do_not_deploy.uf2"
MODEL="claude-sonnet-5-5"
EFFORT="xhigh"
stop() { printf 'FIRST_CAPTURE_STOP: %s\n' "$*" >&2; exit 2; }
[[ $# -eq 2 && "$2" == "--confirm-no-concurrent-agent" ]] || stop "Pass commit pin and owner confirmation."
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
[[ -f "$FW" ]] || stop "Installed candidate's private reference file absent."
[[ "$(stat -c %s "$FW")" == 958464 ]] || stop "Candidate size mismatch."
printf '%s  %s\n' 'e1cf67947e65a2676dfcddaaeffb149c962781884934ef9dacf6073b84988e58' "$FW" | sha256sum -c -
CURRENT="$(git branch --show-current)"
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
  "$BRANCH") ;;
  *) stop "Unexpected branch; preserve existing work." ;;
esac
[[ "$(git rev-parse "$PREVIOUS")" == "$EVIDENCE" && "$(git rev-parse "origin/$PREVIOUS")" == "$EVIDENCE" && "$(live "$PREVIOUS")" == "$EVIDENCE" ]] || stop "Previous local evidence branch not synced."
[[ "$(git rev-parse HEAD)" == "$PIN" && "$(git rev-parse "origin/$BRANCH")" == "$PIN" && "$(live "$BRANCH")" == "$PIN" ]] || stop "Mission sync failed."
[[ -z "$(git status --porcelain=v1 --untracked-files=all)" ]] || stop "Dirty mission worktree."
[[ -f "$MISSION" ]] && grep -Fq 'FIRST PHYSICAL CAPTURE READINESS' "$MISSION" || stop "Mission identity missing."
printf 'IDENTITY_EVIDENCE_SYNC=OK\nFIRST_CAPTURE_SYNC=OK\nBRANCH=%s\nLOCAL_TRACKING_LIVE=%s\nWORKTREE=CLEAN\n' "$BRANCH" "$PIN"
# Check installed client rather than assuming it supports the requested configuration.
VERSION="$(claude --version)"
[[ "$VERSION" =~ ([0-9]+\.[0-9]+\.[0-9]+) ]] || stop "Cannot parse Claude Code version."
SEMVER="${BASH_REMATCH[1]}"
[[ "$(printf '%s\n' 2.1.284 "$SEMVER" | sort -V | head -n 1)" == "2.1.284" ]] || stop "Sonnet 5.5 requires Claude Code >=2.1.284 per official documentation. No automatic update."
HELP="$(claude --help 2>&1)"
for option in --model --effort --permission-mode; do
  grep -Fq -- "$option" <<<"$HELP" || stop "CLI does not advertise $option."
done
grep -Fq -- xhigh <<<"$HELP" || stop "CLI help does not advertise xhigh. Inspect version/help manually; no fallback."
export BH_PYTHON="$PYTHON_FIXED"
export CLAUDE_CODE_EFFORT_LEVEL="$EFFORT"
printf 'CLAUDE_VERSION=%s\nREQUESTED_MODEL=%s\nREQUESTED_EFFORT=%s\nPERMISSION_MODE=auto\n' "$SEMVER" "$MODEL" "$EFFORT"
printf 'OFFLINE_ONLY: no board actions, no concurrent agent. Requested settings are not backend verification.\n'
# Start at the interactive prompt; owner verifies displayed model and effort before
# sending the mission. No automatic first request or silent model fallback.
printf '\nIn the interactive UI verify /status, /model and /effort without changing settings.\n'
printf 'If Sonnet 5.5 and xhigh are shown, send this exact prompt:\n'
printf 'Read and execute %s in full. Follow all gates and report model/effort evidence.\n\n' "$MISSION"
exec claude --model "$MODEL" --effort "$EFFORT" --permission-mode auto
