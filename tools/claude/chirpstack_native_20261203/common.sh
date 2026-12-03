# shellcheck shell=bash
# Shared helpers for the native ChirpStack installation on forest-server (mission 2026-12-03).
# Sourced by the numbered stage scripts; run those with normal sudo from the admin account.
# Never prints secrets and never enables shell tracing. Secrets are generated on the server,
# kept in shell variables or root-only tmpfs files, and written only to restricted service config.

set -Eeuo pipefail
set +x
umask 077

STAGE_SCRIPT=$(readlink -f "$0")
STAGE_NAME=$(basename "$STAGE_SCRIPT" .sh)
SCRIPT_DIR=$(dirname "$STAGE_SCRIPT")
BASE_DIR=$(dirname "$SCRIPT_DIR")
readonly STAGE_SCRIPT STAGE_NAME SCRIPT_DIR BASE_DIR
cd /

export LC_ALL=C.UTF-8
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
export DEBIAN_FRONTEND=noninteractive

readonly MISSION_ID=chirpstack-native-20261203
readonly EXPECTED_HOST=forest-server
readonly EXPECTED_ADMIN=ali
readonly RESULT_DIR="$BASE_DIR/results"
readonly STATE_DIR="/var/lib/$MISSION_ID"
readonly BACKUP_DIR="/var/backups/$MISSION_ID"
readonly APT_OPTS=(-o DPkg::Lock::Timeout=600 -o Dpkg::Use-Pty=0)
# Ports/processes of the services managed here; they must only ever listen on loopback.
readonly MANAGED_PORTS='^(5432|6379|1883|8883|8080|1700|9001)$'
readonly MANAGED_PROCS='^(postgres|redis-server|mosquitto|chirpstack)$'
readonly REDIS_AUTH_CONF=/etc/redis/forest-chirpstack-auth.conf
readonly MQTT_HC_DIR=/etc/mosquitto/forest-healthcheck
# Password hash of the default "admin" user inserted by ChirpStack's initial PostgreSQL
# migration (public, from chirpstack/migrations_postgres/00000000000000_initial/up.sql).
readonly DEFAULT_ADMIN_HASH='$pbkdf2-sha512$i=10000,l=32$InHYgzvDBYmbZnGWfkxkYg$V+L5uraQ4R+f2tHn+aWjXiso/JHaffK0EQRW5wW1x4s'

TMP_DIRS=()
TMP=
LOG_FILE=
TEE_PID=

log()  { printf '%s [%s] %s\n' "$(date -u +%FT%TZ)" "$STAGE_NAME" "$*"; }
ok()   { log "OK    $*"; }
warn() { log "WARN  $*"; }
die()  { log "ABORT $*"; exit 1; }

on_err() { log "ERROR exit=$1 line=$2 command: $3"; }

finish() {
  local rc=$? d
  for d in "${TMP_DIRS[@]}"; do rm -rf -- "$d"; done
  if (( rc == 0 )); then log "STAGE RESULT: PASS"; else log "STAGE RESULT: FAIL (exit $rc); nothing is retried automatically"; fi
  if [[ -n $LOG_FILE ]]; then chown "$EXPECTED_ADMIN:$EXPECTED_ADMIN" "$LOG_FILE" 2>/dev/null || true; fi
  exec 1>&3 2>&4 3>&- 4>&-
  if [[ -n $TEE_PID ]]; then wait "$TEE_PID" 2>/dev/null || true; fi
  exit "$rc"
}

require_context() {
  (( EUID == 0 )) || die "run this script with sudo"
  [[ $(< /proc/sys/kernel/hostname) == "$EXPECTED_HOST" ]] || die "unexpected hostname"
  [[ ${SUDO_USER:-} == "$EXPECTED_ADMIN" ]] || die "start this script with sudo from the $EXPECTED_ADMIN account"
  [[ $(. /etc/os-release && echo "$ID:$VERSION_ID") == debian:13 ]] || die "expected Debian 13"
  [[ $(dpkg --print-architecture) == amd64 ]] || die "expected amd64"
  [[ -d /run/systemd/system ]] || die "systemd is not running"
  [[ $BASE_DIR == "/home/$EXPECTED_ADMIN/"* && ! -L $BASE_DIR ]] || die "unexpected script location"
}

start_stage() {
  require_context
  [[ ! -L $RESULT_DIR ]] || die "results path is a symlink"
  install -d -m 0700 -o "$EXPECTED_ADMIN" -g "$EXPECTED_ADMIN" "$RESULT_DIR"
  install -d -m 0700 -o root -g root "$STATE_DIR" "$BACKUP_DIR"
  LOG_FILE="$RESULT_DIR/$STAGE_NAME.log"
  [[ ! -L $LOG_FILE ]] || die "log path is a symlink"
  exec 3>&1 4>&2
  exec > >(tee -a "$LOG_FILE") 2>&1
  TEE_PID=$!
  trap finish EXIT
  trap 'on_err $? $LINENO "$BASH_COMMAND"' ERR
  log "start; host=$EXPECTED_HOST sudo-user=$SUDO_USER script-sha256=$(sha256sum < "$STAGE_SCRIPT" | cut -c1-16)"
}

make_tmp() { TMP=$(mktemp -d "/run/$MISSION_ID.XXXXXX"); TMP_DIRS+=("$TMP"); }

pkg_installed() { [[ $(dpkg-query -W -f='${db:Status-Status}' "$1" 2>/dev/null || true) == installed ]]; }

wait_active() {
  local unit=$1 t=${2:-60} i
  for (( i = 0; i < t; i++ )); do systemctl is-active --quiet "$unit" && return 0; sleep 1; done
  return 1
}

wait_tcp_listen() {
  local spec=$1 t=${2:-60} i
  for (( i = 0; i < t; i++ )); do
    ss -H -ltn "sport = :${spec##*:}" | awk '{print $4}' | grep -qxF "$spec" && return 0
    sleep 1
  done
  return 1
}

gen_secret() {
  local s
  s=$(od -An -N32 -tx1 /dev/urandom | tr -d ' \n')
  [[ $s =~ ^[0-9a-f]{64}$ ]] || return 1
  printf '%s' "$s"
}

psql_admin() { runuser -u postgres -- psql -X -q -v ON_ERROR_STOP=1 -v VERBOSITY=terse "$@"; }
psql_value() { runuser -u postgres -- psql -X -A -t -q -v ON_ERROR_STOP=1 "$@"; }

# Listening sockets as "proto class addr port process". Addresses that are neither loopback nor
# wildcard are replaced by <host-addr> so that host IPs never reach logs.
listeners() {
  ss -H -lntup | awk '
    { proto = $1; local = $5; proc = $7
      n = split(local, a, ":"); port = a[n]
      addr = substr(local, 1, length(local) - length(port) - 1); sub(/%.*/, "", addr)
      name = "-"; if (match(proc, /\(\("[^"]+"/)) name = substr(proc, RSTART + 3, RLENGTH - 4)
      if (addr ~ /^127\./ || addr == "[::1]" || addr ~ /^\[::ffff:127\./) cls = "loopback"
      else if (addr == "0.0.0.0" || addr == "*" || addr == "[::]") cls = "wildcard"
      else { cls = "host"; addr = "<host-addr>" }
      print proto, cls, addr, port, name }' | sort -u
}

# Non-loopback listeners keyed by protocol, class, port (TCP only; UDP ports of pre-existing
# daemons such as avahi are ephemeral) and process.
listener_keys() { awk '$2 != "loopback" { print $1, $2, ($1 == "tcp" ? $4 : "*"), $5 }' | sort -u; }

check_listeners() {
  local label=$1 file bad new
  file="$RESULT_DIR/listeners-$label.txt"
  listeners > "$file"
  chown "$EXPECTED_ADMIN:$EXPECTED_ADMIN" "$file"
  log "listening sockets ($label; non-loopback addresses redacted):"
  sed 's/^/    /' "$file"
  bad=$(awk -v ports="$MANAGED_PORTS" -v procs="$MANAGED_PROCS" '$2 != "loopback" && ($4 ~ ports || $5 ~ procs)' "$file")
  if [[ -n $bad ]]; then log "managed service listening outside loopback:"; sed 's/^/    /' <<<"$bad"; return 1; fi
  if [[ -f $RESULT_DIR/listeners-baseline.txt ]]; then
    new=$(comm -13 <(listener_keys < "$RESULT_DIR/listeners-baseline.txt") <(listener_keys < "$file"))
    if [[ -n $new ]]; then log "new non-loopback listener(s) compared with the pre-install baseline:"; sed 's/^/    /' <<<"$new"; return 1; fi
  fi
  ok "no managed or new listener outside loopback ($label)"
}

read_redis_pw() {
  local k v
  REDIS_PW=
  while read -r k v; do [[ $k == requirepass ]] && REDIS_PW=$v; done < "$REDIS_AUTH_CONF"
  [[ $REDIS_PW =~ ^[0-9a-f]{64}$ ]]
}

# Requires REDIS_PW. The password reaches redis-cli via stdin only (not argv/environment).
redis_check() {
  local host out
  for host in 127.0.0.1 ::1; do
    out=$(redis-cli -h "$host" -p 6379 ping 2>&1 || true)
    [[ $out == *NOAUTH* ]] || { log "redis $host: unauthenticated PING was not refused"; return 1; }
    out=$(printf 'AUTH %s\nPING\n' "$REDIS_PW" | redis-cli -h "$host" -p 6379 2>&1 || true)
    [[ $(tail -n 1 <<<"$out") == PONG ]] || { log "redis $host: authenticated PING failed"; return 1; }
  done
  ok "redis: unauthenticated PING refused (NOAUTH); authenticated PING -> PONG on 127.0.0.1 and ::1"
}

# Anonymous access must be refused; the health-check account (options file, root-only) must
# complete a QoS 1 publish/subscribe round trip on a unique topic in its own namespace.
mqtt_check() {
  local topic payload out rc=0 sub_pid t
  make_tmp; t=$TMP
  topic="healthcheck/selftest-$(od -An -N6 -tx1 /dev/urandom | tr -d ' \n')"
  payload="selftest $(date -u +%FT%TZ)"
  out=$(env -u XDG_CONFIG_HOME HOME=/nonexistent mosquitto_pub -h 127.0.0.1 -p 1883 -q 1 -t "$topic" -m probe 2>&1) || rc=$?
  if (( rc == 0 )) || [[ ${out,,} != *"not authori"* ]]; then log "mqtt: anonymous publish not refused as expected (rc=$rc: $out)"; return 1; fi
  ok "mqtt: anonymous client refused ($out)"
  XDG_CONFIG_HOME=$MQTT_HC_DIR timeout 25 mosquitto_sub -q 1 -C 1 -W 20 -t "$topic" > "$t/received" 2> "$t/sub.err" &
  sub_pid=$!
  sleep 2
  if ! XDG_CONFIG_HOME=$MQTT_HC_DIR mosquitto_pub -q 1 -t "$topic" -m "$payload" 2> "$t/pub.err"; then
    log "mqtt: authenticated publish failed: $(head -c 300 "$t/pub.err")"; wait "$sub_pid" || true; return 1
  fi
  if ! wait "$sub_pid"; then log "mqtt: subscriber failed: $(head -c 300 "$t/sub.err")"; return 1; fi
  [[ $(< "$t/received") == "$payload" ]] || { log "mqtt: received payload differs"; return 1; }
  ok "mqtt: authenticated QoS1 publish/subscribe round trip on unique topic $topic"
}

# Validate the configuration ChirpStack itself parses (rendered by `chirpstack configfile` as the
# service user). Only non-secret values are printed; secrets are checked for shape only.
verify_chirpstack_config() {
  local r line key val sec="" in_list="" fails=0
  local -A seen=()
  local regions=() redis_servers=() integrations=()
  make_tmp; r="$TMP/rendered"
  if ! runuser -u chirpstack -- /usr/bin/chirpstack -c /etc/chirpstack configfile > "$r" 2> "$TMP/render.err"; then
    log "chirpstack could not load /etc/chirpstack (parse or permission error)"; return 1
  fi
  while IFS= read -r line || [[ -n $line ]]; do
    line="${line#"${line%%[![:space:]]*}"}"
    [[ -z $line || $line == \#* ]] && continue
    if [[ $line =~ ^\[+([A-Za-z0-9_.]+)\]+$ ]]; then sec=${BASH_REMATCH[1]}; in_list=""; continue; fi
    if [[ -n $in_list ]]; then
      if [[ $line == "]" ]]; then in_list=""; continue; fi
      if [[ $line =~ ^\"(.*)\",?$ ]]; then
        case $in_list in
          regions) regions+=("${BASH_REMATCH[1]}") ;;
          redis) redis_servers+=("${BASH_REMATCH[1]}") ;;
          integrations) integrations+=("${BASH_REMATCH[1]}") ;;
        esac
      fi
      continue
    fi
    [[ $line =~ ^([A-Za-z0-9_]+)[[:space:]]*=[[:space:]]*(.*)$ ]] || continue
    key=${BASH_REMATCH[1]}; val=${BASH_REMATCH[2]}
    case "$sec|$key" in
      "network|enabled_regions") in_list=regions ;;
      "redis|servers") in_list=redis ;;
      "integration|enabled") in_list=integrations ;;
      "postgresql|dsn") seen[dsn]=$val ;;
      "api|bind") seen[api_bind]=$val ;;
      "api|secret") seen[api_secret]=$val ;;
      "monitoring|bind") seen[mon_bind]=$val ;;
      "backend_interfaces|bind") seen[bi_bind]=$val ;;
      "integration.mqtt|server") seen[mqtt_server]=$val ;;
      "integration.mqtt|username") seen[mqtt_user]=$val ;;
      "integration.mqtt|password") seen[mqtt_pw]=$val ;;
    esac
  done < "$r"
  check_cfg() { if eval "$2"; then ok "config: $1"; else log "FAIL  config: $1"; fails=$((fails + 1)); fi; }
  check_cfg 'api.bind = "127.0.0.1:8080"' '[[ ${seen[api_bind]:-} == "\"127.0.0.1:8080\"" ]]'
  check_cfg 'api.secret is a unique 256-bit value (not the placeholder)' '[[ ${seen[api_secret]:-} =~ ^\"[0-9a-f]{64}\"$ ]]'
  check_cfg 'postgresql.dsn = chirpstack@127.0.0.1:5432/chirpstack with generated password' '[[ ${seen[dsn]:-} =~ ^\"postgres://chirpstack:[0-9a-f]{64}@127\.0\.0\.1:5432/chirpstack\?sslmode=disable\"$ ]]'
  check_cfg 'redis.servers = [redis://:***@127.0.0.1:6379/]' '(( ${#redis_servers[@]} == 1 )) && [[ ${redis_servers[0]} =~ ^redis://:[0-9a-f]{64}@127\.0\.0\.1:6379/$ ]]'
  check_cfg "network.enabled_regions = [${regions[*]:-}] (expected eu868 only)" '(( ${#regions[@]} == 1 )) && [[ ${regions[0]} == eu868 ]]'
  check_cfg 'monitoring.bind disabled' '[[ ${seen[mon_bind]:-} == "\"\"" ]]'
  check_cfg 'backend_interfaces.bind disabled' '[[ ${seen[bi_bind]:-} == "\"\"" ]]'
  check_cfg "integration.enabled = [${integrations[*]:-}]" '[[ "${integrations[*]:-}" == mqtt ]]'
  check_cfg 'integration.mqtt = tcp://127.0.0.1:1883/ as user chirpstack with generated password' '[[ ${seen[mqtt_server]:-} == "\"tcp://127.0.0.1:1883/\"" && ${seen[mqtt_user]:-} == "\"chirpstack\"" && ${seen[mqtt_pw]:-} =~ ^\"[0-9a-f]{64}\"$ ]]'
  local rf=/etc/chirpstack/region_eu868.toml
  check_cfg 'region_eu868.toml: id = "eu868", gateway backend MQTT tcp://127.0.0.1:1883 as chirpstack' \
    "grep -qxF '  id = \"eu868\"' $rf && grep -qxF '        server = \"tcp://127.0.0.1:1883\"' $rf && grep -qxF '        username = \"chirpstack\"' $rf && grep -Eqx '        password = \"[0-9a-f]{64}\"' $rf"
  check_cfg '/etc/chirpstack is chirpstack:chirpstack 750 and every *.toml is 640 (no world access)' \
    "[[ \$(stat -c '%U:%G %a' /etc/chirpstack) == 'chirpstack:chirpstack 750' ]] && [[ -z \$(find /etc/chirpstack -maxdepth 1 -name '*.toml' \\( ! -perm 0640 -o ! -user chirpstack \\) -print) ]]"
  (( fails == 0 ))
}

chirpstack_journal() {
  journalctl -u chirpstack.service -b --no-pager -o cat -n "${1:-60}" \
    | grep -viE 'password|secret|dsn|postgres://|redis://|token|authorization' \
    | sed -E 's/[0-9a-fA-F]{32,}/<redacted-hex>/g; s/\b127\.([0-9]{1,3})\.([0-9]{1,3})\.([0-9]{1,3})\b/LOOPBACK_\1_\2_\3/g; s/\b([0-9]{1,3}\.){3}[0-9]{1,3}\b/<ip>/g; s/LOOPBACK_([0-9]+)_([0-9]+)_([0-9]+)/127.\1.\2.\3/g' \
    | sed 's/^/    /' || true
}

http_status() {
  { wget --no-proxy -q -S -O /dev/null --tries=1 --timeout=5 --max-redirect=0 "$1" 2>&1 || true; } \
    | awk '/^  HTTP\//{ c = $2 } END { print (c == "" ? "none" : c) }'
}
