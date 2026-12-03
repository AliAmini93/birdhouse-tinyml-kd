#!/usr/bin/env bash
# Stage 30 (forest-server, run with: sudo bash <private dir>/scripts/30_validate.sh)
# Read-only validation of the installed stack (the only writes are the result log and one MQTT
# test message on a unique healthcheck/ topic). Prints PASS/FAIL per check and a summary; never
# prints secrets or host addresses.
set -Eeuo pipefail
# shellcheck source=common.sh
source "$(dirname "$(readlink -f "$0")")/common.sh"

start_stage
trap - ERR
FAILED=()
check() {  # check "description" command...
  local desc=$1; shift
  if "$@"; then ok "$desc"; else log "FAIL  $desc"; FAILED+=("$desc"); fi
}

read -r PG_VER PG_CLUSTER PG_PORT PG_STATUS < <(pg_lsclusters -h | awk '{ print $1, $2, $3, $4; exit }')

log "package versions and architecture:"
dpkg-query -W -f='    ${Package} ${Version} ${Architecture}\n' chirpstack postgresql "postgresql-$PG_VER" \
  redis-server redis-tools mosquitto mosquitto-clients
log "binary versions: $(/usr/bin/chirpstack --version 2>/dev/null | head -n1); $(psql --version); $(redis-server --version | cut -d' ' -f1-3); $(mosquitto -h 2>/dev/null | head -n1)"
log "ChirpStack APT source: $(apt-cache policy chirpstack | awk '/\*\*\*/ { getline; print $2, $3 }')"

svc_ok() { [[ $(systemctl is-enabled "$1" 2>/dev/null) == enabled && $(systemctl is-active "$1" 2>/dev/null) == active ]]; }
for u in redis-server mosquitto chirpstack; do
  check "service $u enabled and active" svc_ok "$u"
done
# Debian starts cluster instances through postgresql.service (generator), not by enabling them.
check "postgresql.service enabled and cluster postgresql@$PG_VER-$PG_CLUSTER active" \
  bash -c "[[ \$(systemctl is-enabled postgresql) == enabled && \$(systemctl is-active postgresql@$PG_VER-$PG_CLUSTER) == active ]]"
check "chirpstack.service has no restarts (NRestarts=0)" bash -c '[[ $(systemctl show -p NRestarts --value chirpstack) == 0 ]]'
check "chirpstack.service ordered after PostgreSQL, Redis and Mosquitto (drop-in)" \
  bash -c "a=\$(systemctl show -p After --value chirpstack); [[ \$a == *postgresql@$PG_VER-$PG_CLUSTER.service* && \$a == *redis-server.service* && \$a == *mosquitto.service* ]]"

# PostgreSQL
check "PostgreSQL accepting connections on 127.0.0.1:5432" pg_isready -q -h 127.0.0.1 -p 5432
check "PostgreSQL listen_addresses = localhost" bash -c "[[ \$(runuser -u postgres -- psql -X -A -t -c 'show listen_addresses') == localhost ]]"
check "pg_trgm installed in database chirpstack" bash -c "[[ -n \$(runuser -u postgres -- psql -X -A -t -d chirpstack -c \"select extversion from pg_extension where extname = 'pg_trgm'\") ]]"
check "role chirpstack has no superuser/createdb/createrole/replication/bypassrls" \
  bash -c "[[ \$(runuser -u postgres -- psql -X -A -t -c \"select (rolsuper or rolcreatedb or rolcreaterole or rolreplication or rolbypassrls)::text from pg_roles where rolname = 'chirpstack'\") == false ]]"
check "database chirpstack owned by chirpstack; PUBLIC has no CONNECT" \
  bash -c "[[ \$(runuser -u postgres -- psql -X -A -t -c \"select pg_get_userbyid(datdba) || ' ' || has_database_privilege('public', 'chirpstack', 'CONNECT')::text from pg_database where datname = 'chirpstack'\") == 'chirpstack false' ]]"
migrations=$(psql_value -d chirpstack -c 'select count(*) from __diesel_schema_migrations' 2>/dev/null || echo 0)
check "ChirpStack schema migrations applied ($migrations recorded)" bash -c "(( $migrations > 0 ))"

# Redis
if read_redis_pw; then check "Redis requires authentication; authenticated PING -> PONG" redis_check
else check "Redis password file readable" false; fi

# MQTT
check "Mosquitto: anonymous refused, authenticated pub/sub round trip" mqtt_check
mqtt_log=/var/log/mosquitto/mosquitto.log
cs_conn=$(grep -c "u'chirpstack'" "$mqtt_log" 2>/dev/null || true)
check "ChirpStack connected to Mosquitto with its own account ($cs_conn connection log lines)" bash -c "(( ${cs_conn:-0} > 0 ))"
log "mosquitto log warnings/errors (sanitized):"
{ grep -iE 'warning|error|denied' "$mqtt_log" || true; } | tail -n 10 | sed -E 's/\b([0-9]{1,3}\.){3}[0-9]{1,3}\b/<ip>/g; s/^/    /'

# ChirpStack
check "ChirpStack configuration (bind, secrets, DSN, Redis, MQTT, regions, permissions)" verify_chirpstack_config
check "ChirpStack API listening on 127.0.0.1:8080" wait_tcp_listen 127.0.0.1:8080 5
code=$(http_status http://127.0.0.1:8080/)
check "HTTP GET http://127.0.0.1:8080/ -> 200 (got $code)" bash -c "[[ $code == 200 ]]"
inv=$(systemctl show -p InvocationID --value chirpstack)
make_tmp
# ChirpStack colours its log levels; strip ANSI sequences before matching.
journalctl "_SYSTEMD_INVOCATION_ID=$inv" --no-pager -o cat 2>/dev/null | sed -E 's/\x1b\[[0-9;]*m//g' > "$TMP/journal" || true
lines=$(wc -l < "$TMP/journal")
errs=$(grep -cE '^[^ ]+ +ERROR ' "$TMP/journal" || true)
warns=$(grep -cE '^[^ ]+ +WARN ' "$TMP/journal" || true)
check "ChirpStack journal of the current run: $lines line(s), $errs ERROR, $warns WARN" bash -c "(( ${lines:-0} > 0 && ${errs:-0} == 0 ))"
log "chirpstack journal of the current run (sanitized, last 25 lines):"
tail -n 25 "$TMP/journal" \
  | grep -viE 'password|secret|dsn|postgres://|redis://|token|authorization' \
  | sed -E 's/[0-9a-fA-F]{32,}/<redacted-hex>/g; s/^/    /' || true

# Network exposure
check "listeners: managed services on loopback only; no new non-loopback listener" check_listeners validate
host_exposed=()
while read -r ip; do
  for port in 5432 6379 1883 8080 1700; do
    if timeout 3 bash -c "exec 3<>/dev/tcp/$ip/$port" 2>/dev/null; then host_exposed+=("$port"); fi
  done
done < <(ip -o -4 addr show scope global | awk '{ split($4, a, "/"); print a[1] }')
check "self-test on this host's own global address(es): ports 5432/6379/1883/8080/1700 refused (open: ${host_exposed[*]:-none})" \
  bash -c "[[ -z '${host_exposed[*]:-}' ]]"
check "no ChirpStack Gateway Bridge installed and nothing on UDP 1700" \
  bash -c "! dpkg-query -W -f='\${db:Status-Status}' chirpstack-gateway-bridge 2>/dev/null | grep -qx installed && ! ss -H -lun 'sport = :1700' | grep -q ."

# Web administrator credential (compared with the public default hash; no password is handled)
default_users=$(printf "select count(*) from \"user\" where password_hash = '%s';\n" "$DEFAULT_ADMIN_HASH" | psql_value -d chirpstack)
admins=$(psql_value -d chirpstack -c 'select count(*) from "user" where is_admin and is_active')
check "no user still has the default admin password (default-hash users: $default_users; active admins: $admins)" \
  bash -c "[[ $default_users == 0 ]]"

log "SUMMARY: $(( ${#FAILED[@]} )) failed check(s)"
for f in "${FAILED[@]}"; do log "    FAILED: $f"; done
if (( ${#FAILED[@]} == 0 )); then log "VALIDATION: ALL REQUIRED CHECKS PASSED"; else log "VALIDATION: INCOMPLETE"; exit 1; fi
