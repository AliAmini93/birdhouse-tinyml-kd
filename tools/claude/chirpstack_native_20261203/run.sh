#!/usr/bin/env bash
set -Eeuo pipefail
umask 077
BRANCH=ops/chirpstack-native-20261203
REPO="/mnt/HDD/AliWorks/birdhouse-tinyml-kd"
[[ -t 0 && -t 1 && -t 2 ]] || { echo "Run in an interactive terminal."; exit 1; }
[[ $# == 1 && $1 =~ ^ali@[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "Usage: bash run.sh ali@SERVER_IP"; exit 1; }
TARGET=$1
command -v claude >/dev/null
command -v ssh >/dev/null
claude --version
git -C "$REPO" fetch origin "$BRANCH:refs/remotes/origin/$BRANCH"
BASE=$(git -C "$REPO" rev-parse "origin/$BRANCH")
STATE=$(mktemp -d "${TMPDIR:-/tmp}/forest-ssh.XXXXXXXX")
SOCK="$STATE/control"
WORKTREE="$HOME/.local/state/birdhouse-ops/chirpstack-native-20261203"
cleanup() { ssh -S "$SOCK" -O exit "$TARGET" >/dev/null 2>&1 || true; rm -f -- "$SOCK" "$STATE/remote"; rmdir -- "$STATE" 2>/dev/null || true; }
trap cleanup EXIT
trap "exit 130" INT
trap "exit 143" TERM
mkdir -p "$(dirname "$WORKTREE")"
if [[ -e "$WORKTREE" ]]; then
  [[ $(git -C "$WORKTREE" branch --show-current) == "$BRANCH" ]]
  [[ -z $(git -C "$WORKTREE" status --porcelain) ]]
  git -C "$WORKTREE" merge --ff-only "origin/$BRANCH"
elif git -C "$REPO" show-ref --verify --quiet "refs/heads/$BRANCH"; then
  git -C "$REPO" worktree add "$WORKTREE" "$BRANCH"
  git -C "$WORKTREE" merge --ff-only "origin/$BRANCH"
else
  git -C "$REPO" worktree add --track -b "$BRANCH" "$WORKTREE" "origin/$BRANCH"
fi
[[ $(git -C "$WORKTREE" rev-parse HEAD) == "$BASE" ]] || { echo "Local mission branch differs from remote; reconcile manually."; exit 1; }
echo "Opening shared SSH connection. Enter the Debian password locally."
echo "Check the saved host fingerprint against the physical server console if not already independently verified."
ssh -M -S "$SOCK" -o ControlPersist=no -o StrictHostKeyChecking=yes -o ForwardAgent=no -o ClearAllForwardings=yes -o ConnectTimeout=10 -fN "$TARGET"
export FOREST_SSH_TARGET="$TARGET" FOREST_SSH_SOCKET="$SOCK" FOREST_REMOTE="$STATE/remote" FOREST_MISSION_BRANCH="$BRANCH"
cat > "$FOREST_REMOTE" <<'REMOTE'
#!/usr/bin/env bash
set -euo pipefail
ssh -S "$FOREST_SSH_SOCKET" -O check "$FOREST_SSH_TARGET" >/dev/null 2>&1 || { echo "SSH master unavailable; stop and restart launcher." >&2; exit 1; }
exec ssh -S "$FOREST_SSH_SOCKET" -o ControlMaster=no -o BatchMode=yes -o PreferredAuthentications=none -o StrictHostKeyChecking=yes -o ForwardAgent=no -o ConnectTimeout=10 "$FOREST_SSH_TARGET" "$@"
REMOTE
chmod 700 "$FOREST_REMOTE"
[[ $("$FOREST_REMOTE" hostname) == forest-server && $("$FOREST_REMOTE" whoami) == ali ]] || { echo "Unexpected remote identity"; exit 1; }
echo "SSH ready. For manual remote sudo, use a second terminal and the following command:"
printf "ssh -S %q -o ControlMaster=no -o StrictHostKeyChecking=yes -t %q\n" "$SOCK" "$TARGET"
echo "For a web UI tunnel, when the service is ready, run in another terminal:"
printf "ssh -o StrictHostKeyChecking=yes -o ExitOnForwardFailure=yes -N -L 127.0.0.1:18080:127.0.0.1:8080 %q\n" "$TARGET"
cd "$WORKTREE"
claude --permission-mode auto "$(cat tools/claude/chirpstack_native_20261203/MISSION.md)"
