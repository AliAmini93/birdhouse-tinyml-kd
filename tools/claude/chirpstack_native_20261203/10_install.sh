#!/usr/bin/env bash
# Stage 10 (forest-server, run with: sudo bash <private dir>/scripts/10_install.sh)
# - Adds the official ChirpStack 4.x APT repository with a scoped Signed-By keyring after checking
#   the key's SHA256 and primary fingerprint.
# - Masks chirpstack.service BEFORE installing the package, so its postinst cannot start it with the
#   shipped defaults (API bind 0.0.0.0:8080, default database credentials).
# - Installs PostgreSQL, Redis, Mosquitto (Debian packages, no recommends) and ChirpStack, checking
#   after each service stage that nothing listens outside loopback.
# No configuration is changed here; secrets are created in stage 20.
set -Eeuo pipefail
# shellcheck source=common.sh
source "$(dirname "$(readlink -f "$0")")/common.sh"

# Key evidence (2026-12-03): identical bytes fetched over HTTPS from artifacts.chirpstack.io from two
# networks; the same primary key is served by keyserver.ubuntu.com for key ID 1CE2AFD36DBCCA00 from
# ChirpStack's earlier keyserver instructions; it is the key that signs the current 4.x InRelease.
readonly KEY_SHA256=3a48fa0507f8985bf011bfa0538c8d9fecff18a34e868f975ead30067f20ee46
readonly KEY_FPR=E078226D4144665AD8793A601CE2AFD36DBCCA00
readonly KEY_SRC="$BASE_DIR/keycheck/chirpstack.key"
readonly KEYRING=/etc/apt/keyrings/chirpstack.gpg
readonly SOURCES=/etc/apt/sources.list.d/chirpstack.sources
readonly REPO_URI=https://artifacts.chirpstack.io/packages/4.x/deb
readonly INFRA_PKGS=(postgresql redis-server redis-tools mosquitto mosquitto-clients)
readonly DSH_MASK_STATE=/var/lib/systemd/deb-systemd-helper-masked/chirpstack.service
readonly UNIT_MASK=/etc/systemd/system/chirpstack.service

start_stage

if [[ -f $STATE_DIR/10.done ]]; then
  ok "stage 10 already completed earlier; nothing to do (re-masking would undo stage 20)"
  exit 0
fi

if [[ ! -e $RESULT_DIR/listeners-baseline.txt ]]; then
  listeners > "$RESULT_DIR/listeners-baseline.txt"
  chown "$EXPECTED_ADMIN:$EXPECTED_ADMIN" "$RESULT_DIR/listeners-baseline.txt"
  ok "recorded pre-install listener baseline"
fi
check_listeners pre-install || die "unexpected listener state before installation"

if pkg_installed chirpstack && [[ ! -f $STATE_DIR/10.done ]]; then
  die "chirpstack is already installed by something else; preserving existing state"
fi
for p in chirpstack-sqlite chirpstack-gateway-bridge; do
  if pkg_installed "$p"; then die "$p is installed; preserving existing state"; fi
done

# --- 1. Repository key ------------------------------------------------------------------------
make_tmp
[[ -f $KEY_SRC && ! -L $KEY_SRC ]] || die "missing key file $KEY_SRC"
[[ $(sha256sum < "$KEY_SRC" | cut -c1-64) == "$KEY_SHA256" ]] || die "key file SHA256 mismatch"
install -d -m 0700 "$TMP/gnupg"
fprs=$(gpg --homedir "$TMP/gnupg" --batch --show-keys --with-colons "$KEY_SRC" 2>/dev/null \
  | awk -F: '$1 == "pub" { want = 1; next } want && $1 == "fpr" { print $10; want = 0 }')
[[ $fprs == "$KEY_FPR" ]] || die "unexpected primary key fingerprint(s): $fprs"
gpg --homedir "$TMP/gnupg" --batch --dearmor < "$KEY_SRC" > "$TMP/chirpstack.gpg"
if [[ -e $KEYRING ]]; then
  cmp -s "$KEYRING" "$TMP/chirpstack.gpg" || die "$KEYRING exists with different content; not overwriting"
  ok "keyring already present and identical"
else
  install -d -m 0755 /etc/apt/keyrings
  install -o root -g root -m 0644 "$TMP/chirpstack.gpg" "$KEYRING"
  ok "installed $KEYRING (primary key $KEY_FPR)"
fi

# --- 2. Repository definition (deb822, scoped Signed-By, amd64 only) ---------------------------
printf '%s\n' "# Managed by $MISSION_ID: official ChirpStack 4.x repository." \
  "Types: deb" "URIs: $REPO_URI" "Suites: stable" "Components: main" "Architectures: amd64" \
  "Signed-By: $KEYRING" > "$TMP/chirpstack.sources"
others=$(grep -rlsF 'artifacts.chirpstack.io' /etc/apt/sources.list /etc/apt/sources.list.d/ | grep -vxF "$SOURCES" || true)
[[ -z $others ]] || die "other APT source files already reference artifacts.chirpstack.io: $others"
if [[ -e $SOURCES ]]; then
  cmp -s "$SOURCES" "$TMP/chirpstack.sources" || die "$SOURCES exists with different content; not overwriting"
  ok "repository definition already present and identical"
else
  install -o root -g root -m 0644 "$TMP/chirpstack.sources" "$SOURCES"
  ok "installed $SOURCES"
fi

log "apt-get update"
if ! apt-get "${APT_OPTS[@]}" update > "$TMP/update.log" 2>&1; then
  sed 's/^/    /' "$TMP/update.log"; die "apt-get update failed"
fi
sed 's/^/    /' "$TMP/update.log"
if grep -qE '^(E:|Err:)' "$TMP/update.log"; then die "apt-get update reported errors"; fi
if grep -qE '^W:.*artifacts\.chirpstack\.io' "$TMP/update.log"; then die "APT warned about the ChirpStack repository"; fi
policy=$(apt-cache policy chirpstack)
cand=$(awk '/Candidate:/ { print $2 }' <<<"$policy")
[[ $cand =~ ^4\.[0-9]+\.[0-9]+ ]] || die "no ChirpStack 4.x candidate (got '$cand')"
grep -qF "$REPO_URI stable/main amd64 Packages" <<<"$policy" || die "ChirpStack candidate does not come from $REPO_URI"
ok "signed repository usable; ChirpStack candidate $cand"
apt-cache show "chirpstack=$cand" | grep -E '^(Package|Version|Architecture|Filename|SHA256):' | sed 's/^/    /'

# --- 3. Mask ChirpStack before installation ----------------------------------------------------
[[ ! -e $DSH_MASK_STATE ]] || die "deb-systemd-helper mask state exists for chirpstack.service; postinst could unmask it"
if [[ -L $UNIT_MASK && $(readlink "$UNIT_MASK") == /dev/null ]]; then
  ok "chirpstack.service already masked"
elif [[ -e $UNIT_MASK || -L $UNIT_MASK ]]; then
  die "unexpected $UNIT_MASK; not touching it"
else
  systemctl mask chirpstack.service
fi
[[ $(systemctl is-enabled chirpstack.service 2>/dev/null || true) == masked ]] || die "mask is not effective"
ok "chirpstack.service is masked"

# --- 4. Backing services (Debian packages) ------------------------------------------------------
log "installing ${INFRA_PKGS[*]} (no recommends)"
apt-get "${APT_OPTS[@]}" install -y --no-install-recommends "${INFRA_PKGS[@]}"
read -r PG_VER PG_CLUSTER PG_PORT < <(pg_lsclusters -h | awk '{ print $1, $2, $3; exit }')
log "PostgreSQL cluster $PG_VER/$PG_CLUSTER on port $PG_PORT"
for u in "postgresql@$PG_VER-$PG_CLUSTER" redis-server mosquitto; do
  wait_active "$u" 60 || die "$u is not active"
done
ok "postgresql@$PG_VER-$PG_CLUSTER, redis-server and mosquitto are active"
if ! check_listeners after-infra; then
  systemctl stop mosquitto redis-server postgresql || true
  die "a backing service listened outside loopback; services stopped"
fi

# --- 5. ChirpStack (masked; must not run) -------------------------------------------------------
log "installing chirpstack=$cand (service masked)"
apt-get "${APT_OPTS[@]}" install -y --no-install-recommends "chirpstack=$cand"
[[ $(dpkg-query -W -f='${Architecture}' chirpstack) == amd64 ]] || die "unexpected chirpstack architecture"
[[ $(systemctl is-enabled chirpstack.service 2>/dev/null || true) == masked ]] || die "chirpstack.service is no longer masked"
if systemctl is-active --quiet chirpstack.service; then die "chirpstack.service is active despite the mask"; fi
if pgrep -x chirpstack > /dev/null; then die "a chirpstack process is running"; fi
ok "chirpstack installed; service masked and inactive; no chirpstack process"
check_listeners after-chirpstack-install || die "unexpected listener after installing chirpstack"

# --- 6. Record installed defaults (no secrets) --------------------------------------------------
log "installed versions:"
dpkg-query -W -f='    ${Package} ${Version} ${Architecture}\n' chirpstack postgresql "postgresql-$PG_VER" \
  redis-server redis-tools mosquitto mosquitto-clients
log "PostgreSQL listen_addresses=$(psql_value -c 'show listen_addresses') port=$(psql_value -c 'show port') password_encryption=$(psql_value -c 'show password_encryption')"
log "pg_hba rules:"
psql_value -F ' ' -c "select rule_number, type, database, user_name, coalesce(address, '-'), coalesce(netmask, '-'), auth_method from pg_hba_file_rules order by rule_number" | sed 's/^/    /'
log "redis.conf: $(grep -E '^(bind|protected-mode|port) ' /etc/redis/redis.conf | paste -sd ';')"
log "mosquitto conf.d entries: $(ls -A /etc/mosquitto/conf.d | paste -sd ' ')"
log "chirpstack postinst replaced the placeholder API secret: $(grep -q 'you-must-replace-this' /etc/chirpstack/chirpstack.toml && echo no || echo yes)"
stat -c '    %U:%G %a %n' /etc/chirpstack /etc/chirpstack/chirpstack.toml /etc/chirpstack/region_eu868.toml
touch "$STATE_DIR/10.done"
