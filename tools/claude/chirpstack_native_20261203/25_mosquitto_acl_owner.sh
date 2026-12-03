#!/usr/bin/env bash
# Stage 25 (forest-server, run with: sudo bash <private dir>/scripts/25_mosquitto_acl_owner.sh)
# Minimal correction after stage 20. Mosquitto 2.0 warns when its acl_file is not owned by the
# broker user ("owner is not mosquitto ... Future versions will refuse to load this file").
# Stage 20 installed /etc/mosquitto/forest-acl as root:mosquitto 0640; this sets the owner to
# mosquitto:mosquitto (mode stays 0640, the file holds no secrets) and reloads the broker with
# SIGHUP, which re-reads the password and ACL files without restarting or changing the listener.
# Nothing else is changed: no passwords, no listeners, no other services.
set -Eeuo pipefail
# shellcheck source=common.sh
source "$(dirname "$(readlink -f "$0")")/common.sh"

readonly ACL=/etc/mosquitto/forest-acl
readonly MLOG=/var/log/mosquitto/mosquitto.log

start_stage
[[ -f $STATE_DIR/20.done ]] || die "stage 20 has not completed"
[[ -f $ACL && ! -L $ACL ]] || die "missing $ACL"
log "before: $(stat -c '%U:%G %a %n' "$ACL" /etc/mosquitto/forest-passwd | paste -sd ';')"
log "broker warnings about files so far (timestamps stripped, counted):"
{ grep -E 'Warning: File ' "$MLOG" || true; } | sed -E 's/^[0-9]+: //' | sort | uniq -c | sed 's/^/    /'

before_lines=$(wc -l < "$MLOG")
if [[ $(stat -c '%U:%G %a' "$ACL") != 'mosquitto:mosquitto 640' ]]; then
  chown mosquitto:mosquitto "$ACL"
  chmod 0640 "$ACL"
  ok "set $ACL to mosquitto:mosquitto 0640"
else
  ok "$ACL already mosquitto:mosquitto 0640"
fi
systemctl reload mosquitto
sleep 2
wait_active mosquitto 10 || die "mosquitto is not active after reload"
new=$(tail -n +"$(( before_lines + 1 ))" "$MLOG" | sed -E 's/^[0-9]+: //')
log "broker log since reload (sanitized):"
sed -E 's/\b([0-9]{1,3}\.){3}[0-9]{1,3}\b/<ip>/g; s/^/    /' <<<"$new"
grep -q 'Reloading config' <<<"$new" || die "no reload recorded in the broker log"
if grep -qiE 'warning|error' <<<"$new"; then die "the broker still logs warnings/errors after the reload"; fi
ok "broker reloaded; no warnings or errors"
wait_tcp_listen 127.0.0.1:1883 10 || die "mosquitto is not listening on 127.0.0.1:1883"
mqtt_check || die "MQTT check failed after the reload"
check_listeners after-acl-owner-fix || die "listener check failed"
touch "$STATE_DIR/25.done"
