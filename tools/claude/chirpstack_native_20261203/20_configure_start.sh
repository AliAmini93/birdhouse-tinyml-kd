#!/usr/bin/env bash
# Stage 20 (forest-server, run with: sudo bash <private dir>/scripts/20_configure_start.sh)
# Configures the local stack and only then unmasks/starts ChirpStack:
# - PostgreSQL: least-privilege role "chirpstack" (LOGIN only) owning database "chirpstack";
#   pg_trgm created by the superuser; PUBLIC access to the database revoked; loopback TCP login check.
# - Redis: unchanged loopback binding (127.0.0.1/::1, protected-mode) plus requirepass via an
#   included root:redis 0640 file.
# - Mosquitto: single listener 127.0.0.1:1883, anonymous access disabled, hashed password file,
#   per-user ACL (chirpstack: eu868/gateway/#, application/#; healthcheck: healthcheck/#).
# - ChirpStack: API bind 127.0.0.1:8080, new API secret, loopback DSN/Redis/MQTT with generated
#   credentials, enabled_regions = ["eu868"]; shipped region files are left as shipped except the
#   MQTT credentials/host in region_eu868.toml. Starts after the backing services (systemd drop-in).
# Every secret is 256-bit random hex generated here, never printed, and stored only in restricted
# service configuration. Pristine copies and timestamped backups stay root-only on this host.
set -Eeuo pipefail
# shellcheck source=common.sh
source "$(dirname "$(readlink -f "$0")")/common.sh"

readonly CS_DIR=/etc/chirpstack
readonly PRISTINE="$BACKUP_DIR/pristine"
readonly DROPIN_DIR=/etc/systemd/system/chirpstack.service.d
readonly DROPIN="$DROPIN_DIR/10-forest-local-services.conf"

start_stage
[[ -f $STATE_DIR/10.done ]] || die "stage 10 has not completed"
for p in chirpstack postgresql redis-server redis-tools mosquitto mosquitto-clients; do
  pkg_installed "$p" || die "package $p is not installed"
done
read -r PG_VER PG_CLUSTER PG_PORT PG_STATUS < <(pg_lsclusters -h | awk '{ print $1, $2, $3, $4; exit }')
[[ $PG_PORT == 5432 && $PG_STATUS == online ]] || die "PostgreSQL cluster is not online on 5432"
for u in "postgresql@$PG_VER-$PG_CLUSTER" redis-server mosquitto; do
  wait_active "$u" 30 || die "$u is not active"
done
check_listeners before-configure || die "unexpected listener before configuration"

if [[ -f $STATE_DIR/20.done ]]; then
  log "stage 20 already completed; verifying only (no secrets are regenerated)"
  verify_chirpstack_config || die "ChirpStack configuration check failed"
  systemctl is-active --quiet chirpstack.service || die "chirpstack.service is not active"
  check_listeners rerun-20 || die "listener check failed"
  exit 0
fi

if [[ $(systemctl is-enabled chirpstack.service 2>/dev/null || true) != masked ]] || systemctl is-active --quiet chirpstack.service; then
  die "chirpstack.service must still be masked and inactive before configuration"
fi

# --- Backups (root-only) ----------------------------------------------------------------------
TS=$(date -u +%Y%m%dT%H%M%SZ)
install -d -m 0700 "$BACKUP_DIR/$TS"
cp -a "$CS_DIR" /etc/mosquitto /etc/redis /etc/postgresql "$BACKUP_DIR/$TS/"
if [[ ! -d $PRISTINE ]]; then
  install -d -m 0700 "$PRISTINE"
  cp -a "$CS_DIR/chirpstack.toml" "$CS_DIR/region_eu868.toml" "$PRISTINE/"
fi
ok "backup of existing configuration in $BACKUP_DIR/$TS (root-only); pristine ChirpStack files kept in $PRISTINE"

# --- Secrets (in memory only) -----------------------------------------------------------------
PG_PW=$(gen_secret); REDIS_PW=$(gen_secret); MQTT_CS_PW=$(gen_secret); MQTT_HC_PW=$(gen_secret); API_SECRET=$(gen_secret)
ok "generated database, Redis, MQTT (chirpstack, healthcheck) and API secrets"

# --- PostgreSQL ---------------------------------------------------------------------------------
[[ $(psql_value -c 'show listen_addresses') == localhost ]] || die "PostgreSQL listen_addresses is not 'localhost'"
bad_hba=$(psql_value -c "select count(*) from pg_hba_file_rules where error is not null or (type like 'host%' and (address is null or address not in ('127.0.0.1', '::1') or auth_method in ('trust', 'password')))")
[[ $bad_hba == 0 ]] || die "pg_hba.conf has non-loopback, trust or plaintext host rules"
role_n=$(psql_value -c "select count(*) from pg_roles where rolname = 'chirpstack'")
db_n=$(psql_value -c "select count(*) from pg_database where datname = 'chirpstack'")
if [[ -f $STATE_DIR/pg-role-created ]]; then
  [[ $role_n == 1 ]] || die "role marker present but role missing"
  printf "SET log_min_error_statement = 'panic';\nALTER ROLE chirpstack WITH PASSWORD '%s';\n" "$PG_PW" | psql_admin -d postgres
  ok "PostgreSQL role chirpstack (created by this mission earlier): password set"
else
  [[ $role_n == 0 && $db_n == 0 ]] || die "a PostgreSQL role or database named chirpstack already exists; not modifying it without approval"
  printf "SET log_min_error_statement = 'panic';\nCREATE ROLE chirpstack WITH LOGIN NOSUPERUSER NOCREATEDB NOCREATEROLE NOREPLICATION NOBYPASSRLS PASSWORD '%s';\n" "$PG_PW" | psql_admin -d postgres
  touch "$STATE_DIR/pg-role-created"
  ok "PostgreSQL role chirpstack created (LOGIN only)"
fi
if [[ $(psql_value -c "select count(*) from pg_database where datname = 'chirpstack'") == 0 ]]; then
  psql_admin -d postgres -c 'CREATE DATABASE chirpstack WITH OWNER chirpstack'
fi
[[ $(psql_value -c "select pg_get_userbyid(datdba) from pg_database where datname = 'chirpstack'") == chirpstack ]] || die "database chirpstack is not owned by role chirpstack"
psql_admin -d chirpstack -c 'CREATE EXTENSION IF NOT EXISTS pg_trgm'
psql_admin -d postgres -c 'REVOKE ALL ON DATABASE chirpstack FROM PUBLIC'
[[ $(psql_value -c "select (rolsuper or rolcreatedb or rolcreaterole or rolreplication or rolbypassrls)::text from pg_roles where rolname = 'chirpstack'") == false ]] || die "role chirpstack has elevated attributes"
make_tmp
printf '*:5432:chirpstack:chirpstack:%s\n' "$PG_PW" > "$TMP/pgpass"
for h in 127.0.0.1 ::1; do
  res=$(PGPASSFILE="$TMP/pgpass" psql -X -A -t -w -h "$h" -p 5432 -U chirpstack -d chirpstack \
        -c "select current_user || ' pg_trgm=' || (select extversion from pg_extension where extname = 'pg_trgm')")
  [[ $res == "chirpstack pg_trgm="* ]] || die "password login over $h failed"
  ok "PostgreSQL: chirpstack logs in over $h with its password ($res)"
done
rm -f "$TMP/pgpass"

# --- Redis ----------------------------------------------------------------------------------------
grep -qx 'bind 127.0.0.1 -::1' /etc/redis/redis.conf && grep -qx 'protected-mode yes' /etc/redis/redis.conf \
  && grep -qx 'port 6379' /etc/redis/redis.conf || die "redis.conf lacks the expected loopback defaults"
printf '# Managed by %s: password for local ChirpStack access.\nrequirepass %s\n' "$MISSION_ID" "$REDIS_PW" > "$TMP/redis-auth.conf"
install -o root -g redis -m 0640 "$TMP/redis-auth.conf" "$REDIS_AUTH_CONF"
if ! grep -qxF "include $REDIS_AUTH_CONF" /etc/redis/redis.conf; then
  printf '\n# BEGIN %s (managed)\ninclude %s\n# END %s\n' "$MISSION_ID" "$REDIS_AUTH_CONF" "$MISSION_ID" >> /etc/redis/redis.conf
fi
systemctl restart redis-server
wait_active redis-server 30 || die "redis-server did not restart"
sleep 1
redis_check || die "Redis authentication check failed"

# --- Mosquitto ------------------------------------------------------------------------------------
unexpected=$(find /etc/mosquitto/conf.d -mindepth 1 -maxdepth 1 ! -name README ! -name forest-chirpstack.conf)
[[ -z $unexpected ]] || die "unexpected files in /etc/mosquitto/conf.d: $unexpected"
printf 'chirpstack:%s\nhealthcheck:%s\n' "$MQTT_CS_PW" "$MQTT_HC_PW" > "$TMP/mosquitto-passwd"
mosquitto_passwd -U "$TMP/mosquitto-passwd"
grep -q '^chirpstack:\$7\$' "$TMP/mosquitto-passwd" && grep -q '^healthcheck:\$7\$' "$TMP/mosquitto-passwd" \
  || die "mosquitto password hashing failed"
install -o mosquitto -g mosquitto -m 0600 "$TMP/mosquitto-passwd" /etc/mosquitto/forest-passwd
cat > "$TMP/mosquitto-acl" <<EOF
# Managed by $MISSION_ID.
# ChirpStack service account: EU868 gateway backend topics and the MQTT integration.
user chirpstack
topic readwrite eu868/gateway/#
topic readwrite application/#

# Local health-check account: restricted to its own namespace.
user healthcheck
topic readwrite healthcheck/#
EOF
install -o root -g mosquitto -m 0640 "$TMP/mosquitto-acl" /etc/mosquitto/forest-acl
cat > "$TMP/mosquitto.conf" <<EOF
# Managed by $MISSION_ID: local-only, authenticated broker for ChirpStack.
listener 1883 127.0.0.1
allow_anonymous false
password_file /etc/mosquitto/forest-passwd
acl_file /etc/mosquitto/forest-acl
EOF
install -o root -g root -m 0644 "$TMP/mosquitto.conf" /etc/mosquitto/conf.d/forest-chirpstack.conf
install -d -o root -g root -m 0700 "$MQTT_HC_DIR"
for c in mosquitto_pub mosquitto_sub; do
  printf -- '-h 127.0.0.1\n-p 1883\n-u healthcheck\n-P %s\n' "$MQTT_HC_PW" > "$TMP/$c"
  install -o root -g root -m 0600 "$TMP/$c" "$MQTT_HC_DIR/$c"
done
systemctl restart mosquitto
wait_active mosquitto 30 || die "mosquitto did not restart"
wait_tcp_listen 127.0.0.1:1883 15 || die "mosquitto is not listening on 127.0.0.1:1883"
mqtt_check || die "MQTT check failed"
check_listeners after-backing-config || die "listener check failed after configuring backing services"

# --- ChirpStack configuration (generated from the pristine shipped files) --------------------------
declare -A hits=()
out=$(mktemp "$CS_DIR/.chirpstack.toml.XXXXXX")
skip=0
while IFS= read -r line || [[ -n $line ]]; do
  if (( skip )); then [[ $line == '  ]' ]] && skip=0; continue; fi
  case $line in
    '  dsn = "postgres://chirpstack:chirpstack@localhost/chirpstack?sslmode=disable"')
      printf '  dsn = "postgres://chirpstack:%s@127.0.0.1:5432/chirpstack?sslmode=disable"\n' "$PG_PW"; hits[dsn]=$(( ${hits[dsn]:-0} + 1 )) ;;
    '  servers = ["redis://localhost/"]')
      printf '  servers = ["redis://:%s@127.0.0.1:6379/"]\n' "$REDIS_PW"; hits[redis]=$(( ${hits[redis]:-0} + 1 )) ;;
    '  enabled_regions = [')
      printf '  enabled_regions = [\n    "eu868",\n  ]\n'; skip=1; hits[regions]=$(( ${hits[regions]:-0} + 1 )) ;;
    '  bind = "0.0.0.0:8080"')
      printf '  bind = "127.0.0.1:8080"\n'; hits[bind]=$(( ${hits[bind]:-0} + 1 )) ;;
    '  secret = "'*)
      printf '  secret = "%s"\n' "$API_SECRET"; hits[secret]=$(( ${hits[secret]:-0} + 1 )) ;;
    '    server = "tcp://localhost:1883/"')
      printf '    server = "tcp://127.0.0.1:1883/"\n    username = "chirpstack"\n    password = "%s"\n' "$MQTT_CS_PW"; hits[mqtt]=$(( ${hits[mqtt]:-0} + 1 )) ;;
    *) printf '%s\n' "$line" ;;
  esac
done < "$PRISTINE/chirpstack.toml" > "$out"
for k in dsn redis regions bind secret mqtt; do
  [[ ${hits[$k]:-0} == 1 ]] || { rm -f "$out"; die "chirpstack.toml: expected exactly one shipped '$k' line"; }
done
chown chirpstack:chirpstack "$out"; chmod 0640 "$out"; mv -f "$out" "$CS_DIR/chirpstack.toml"

declare -A rhits=()
out=$(mktemp "$CS_DIR/.region_eu868.toml.XXXXXX")
while IFS= read -r line || [[ -n $line ]]; do
  case $line in
    '        server = "tcp://localhost:1883"') printf '        server = "tcp://127.0.0.1:1883"\n'; rhits[server]=$(( ${rhits[server]:-0} + 1 )) ;;
    '        username = ""') printf '        username = "chirpstack"\n'; rhits[user]=$(( ${rhits[user]:-0} + 1 )) ;;
    '        password = ""') printf '        password = "%s"\n' "$MQTT_CS_PW"; rhits[pw]=$(( ${rhits[pw]:-0} + 1 )) ;;
    *) printf '%s\n' "$line" ;;
  esac
done < "$PRISTINE/region_eu868.toml" > "$out"
for k in server user pw; do
  [[ ${rhits[$k]:-0} == 1 ]] || { rm -f "$out"; die "region_eu868.toml: expected exactly one shipped '$k' line"; }
done
chown chirpstack:chirpstack "$out"; chmod 0640 "$out"; mv -f "$out" "$CS_DIR/region_eu868.toml"
unset PG_PW REDIS_PW MQTT_CS_PW MQTT_HC_PW API_SECRET
ok "wrote $CS_DIR/chirpstack.toml and $CS_DIR/region_eu868.toml (chirpstack:chirpstack 0640)"
verify_chirpstack_config || die "ChirpStack configuration check failed; ChirpStack stays masked"

install -d -m 0755 "$DROPIN_DIR"
cat > "$TMP/dropin.conf" <<EOF
# Managed by $MISSION_ID: start after the local backing services; restart with a delay.
[Unit]
Wants=postgresql.service redis-server.service mosquitto.service
After=postgresql.service postgresql@$PG_VER-$PG_CLUSTER.service redis-server.service mosquitto.service

[Service]
RestartSec=5s
EOF
install -o root -g root -m 0644 "$TMP/dropin.conf" "$DROPIN"
systemctl daemon-reload

# --- Start ChirpStack -----------------------------------------------------------------------------
log "configuration verified safe; unmasking, enabling and starting chirpstack.service"
systemctl unmask chirpstack.service
systemctl enable chirpstack.service
systemctl start chirpstack.service
if ! wait_tcp_listen 127.0.0.1:8080 180 || ! systemctl is-active --quiet chirpstack.service; then
  log "ChirpStack did not become ready; stopping and disabling it"
  systemctl stop chirpstack.service || true
  systemctl disable chirpstack.service || true
  chirpstack_journal 80
  die "ChirpStack start failed"
fi
ok "chirpstack.service active; API listening on 127.0.0.1:8080"
check_listeners after-chirpstack-start || { systemctl stop chirpstack.service || true; die "listener check failed; ChirpStack stopped"; }
code=$(http_status http://127.0.0.1:8080/)
[[ $code == 200 ]] || die "HTTP GET http://127.0.0.1:8080/ returned $code"
ok "HTTP GET http://127.0.0.1:8080/ -> $code (loopback)"
log "applied ChirpStack migrations: $(psql_value -d chirpstack -c 'select count(*) from __diesel_schema_migrations' 2>/dev/null || echo unknown)"
default_users=$(printf "select count(*) from \"user\" where password_hash = '%s';\n" "$DEFAULT_ADMIN_HASH" | psql_value -d chirpstack)
log "users still on the default admin password hash: $default_users (must be 0 before completion)"
log "chirpstack journal (sanitized):"
chirpstack_journal 40
touch "$STATE_DIR/20.done"
