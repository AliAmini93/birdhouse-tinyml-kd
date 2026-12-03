# Forest Internet NUC: ChirpStack Operations Guide

This guide applies to `forest-server` (Intel NUC DC53427HYE, Debian 13.8) running the native stack from mission `chirpstack-native-20261203`. For background, see the [installation report](INSTALLATION_REPORT.md) and the [status and roadmap](../FOREST_SERVER_STATUS_AND_ROADMAP.md). Written 2026-12-03.

**Placeholders.** Never write the real values, any password or any secret into Git, tickets or chat.

| Placeholder | Meaning |
|---|---|
| `<admin-user>` | The NUC's administrative login |
| `<nuc-address>` | The NUC's network address |
| `<private-dir>` | The mission's 0700 directory on the NUC: `~/.local/state/chirpstack-native-20261203` in the admin user's home |
| `<control-socket>` | The launcher's temporary SSH control socket on MAIN |

**Status labels.**

| Label | Meaning |
|---|---|
| **Tested** | Done successfully on 2026-12-03 |
| **Observed** | Happened once, but not as a planned test |
| **Documented only** | Not executed yet |

## 0. Quick reference

| Item | Value |
|---|---|
| Web UI and API | `http://127.0.0.1:8080`, on the NUC only |
| systemd units | `chirpstack`, `postgresql` (starts instance `postgresql@17-main`), `redis-server`, `mosquitto` |
| ChirpStack configuration | `/etc/chirpstack/chirpstack.toml` and `region_eu868.toml`. They contain secrets and are readable by root and `chirpstack` only. |
| Logs | `sudo journalctl -u chirpstack`, `/var/log/mosquitto/mosquitto.log`, `/var/log/postgresql/postgresql-17-main.log`, `/var/log/redis/redis-server.log` |
| Full check | `sudo bash <private-dir>/scripts/30_validate.sh` (Section 4.4) |
| Ports | 8080, 1883, 5432 and 6379, all loopback only. Nothing new listens on the network. |

## 1. Automatic startup after power-on

### What is configured (verified 2026-12-03)

- All four services are enabled and wanted by `multi-user.target`. The default target, `graphical.target`, includes it.
  - Nobody has to log in to the desktop for the services to run.
- ChirpStack waits for its backing services: a drop-in orders it after PostgreSQL, Redis and Mosquitto and pulls them in.
- Restart policies:

| Unit | Restart policy |
|---|---|
| `chirpstack` | `on-failure`, after 5 s |
| `redis-server` | `always` |
| `mosquitto` | `on-failure` |
| `postgresql@17-main` | `no` (Debian default). After a PostgreSQL crash, restart it by hand (Section 4.2). |

### Evidence

- **Observed:** after the orderly reboot at 13:15Z on 2026-12-03, every service was active within 15 seconds, without intervention. Validation passed afterwards (installation report, Section 7.3).
- **Pending:** a planned reboot test.

### Power loss

Whether the NUC switches itself on after a power cut depends on a BIOS setting. On Intel NUC BIOS it is usually under Power, named "After Power Failure" (enter setup with F2 during start-up).

- **Status:** not inspected; changing firmware settings was outside this mission.
- **Until it is checked:** assume someone must press the power button after an outage.

### Post-boot check

These commands are read-only. All of them were used during validation (**Tested**).

```bash
systemctl is-active postgresql@17-main redis-server mosquitto chirpstack   # expect "active" four times
ss -H -lnt | awk '{print $4}' | sort -u     # 8080, 1883, 5432, 6379 only on 127.0.0.1 or [::1]
wget -q -S -O /dev/null http://127.0.0.1:8080/ 2>&1 | head -n 1           # expect "HTTP/1.1 200 OK"
sudo bash <private-dir>/scripts/30_validate.sh                            # full check, Section 4.4
```

## 2. Local dashboard access (on the NUC)

**Tested** by the owner on 2026-12-03.

1. Log in to the NUC desktop.
2. Open `http://127.0.0.1:8080` in a browser.
   - Use `127.0.0.1`, not `localhost`. ChirpStack listens on IPv4 loopback only, and `localhost` may try IPv6 `::1` first.
3. Sign in with the administrator account.
   - While the security exception is open (installation report, Section 8), this account still has the upstream default password.
   - Change it before any gateway or device work, then re-run the validator.

## 3. Remote dashboard access through an SSH tunnel (from MAIN)

**Tested** by the owner on 2026-12-03.

1. On MAIN, open the tunnel. Enter the SSH password only at ssh's own prompt.

```bash
ssh -o StrictHostKeyChecking=yes -o ExitOnForwardFailure=yes \
    -o ServerAliveInterval=30 -o ServerAliveCountMax=4 \
    -N -L 127.0.0.1:18080:127.0.0.1:8080 <admin-user>@<nuc-address>
```

2. Open `http://127.0.0.1:18080` in a browser on MAIN.
3. Stop the tunnel with Ctrl+C.

Notes:
- **What was tested:** the command printed by the launcher, which is the same but without the two `ServerAlive…` options. Those keepalive options were tested on the shared master connection instead (Section 5).
- **Keep the local side on `127.0.0.1`.** Never use `-g`, `0.0.0.0:` or `*:`: they would publish the UI on MAIN's network.
- **If port 18080 is taken:** `ExitOnForwardFailure=yes` makes ssh exit instead of running without the forward. Close the other tunnel, or use another local port such as 18081.
- **Nothing changes on the NUC:** the tunnel needs no change to its SSH server, whose configuration was not modified.

## 4. Service management and troubleshooting

### 4.1 Status and logs (read-only)

```bash
systemctl status chirpstack postgresql@17-main redis-server mosquitto --no-pager
sudo journalctl -u chirpstack -b --no-pager -n 100   # ChirpStack, current boot
sudo journalctl -u chirpstack -f                      # follow live
sudo tail -n 50 /var/log/mosquitto/mosquitto.log
sudo tail -n 50 /var/log/postgresql/postgresql-17-main.log
sudo tail -n 50 /var/log/redis/redis-server.log
pg_lsclusters                                         # expect: 17 main 5432 online
pg_isready -h 127.0.0.1 -p 5432                       # expect: accepting connections
redis-cli -h 127.0.0.1 ping                           # expect: NOAUTH Authentication required.
mosquitto_sub -h 127.0.0.1 -t probe -C 1 -W 3         # expect: Connection Refused: not authorised.
```

The ChirpStack journal contains ANSI colour codes. For plain text, append `| sed -E 's/\x1b\[[0-9;]*m//g'`.

### 4.2 Start, stop and restart

```bash
sudo systemctl restart chirpstack
sudo systemctl reload mosquitto          # re-reads password and ACL files, keeps clients connected (tested, stage 25)
sudo systemctl restart mosquitto
sudo systemctl restart redis-server
sudo systemctl restart postgresql@17-main
```

- **After restarting a backing service:** check the ChirpStack journal. If connection errors do not clear, restart `chirpstack` as well. This reconnection behaviour was not tested.
- **For maintenance:** stop `chirpstack` first, then the backing services. `sudo systemctl start chirpstack` starts the backing services again, because the drop-in pulls them in.
- **Avoid `mask` and `disable`** unless you intend to take a service out of operation. Re-enable with `sudo systemctl enable --now <unit>`.

### 4.3 Configuration changes

- Edit with `sudoedit`, restart the affected service, then run the validator.
- **`chirpstack.toml` contains secrets.** Never print, paste or commit it.
  - To check that it parses without printing it: `sudo -u chirpstack chirpstack -c /etc/chirpstack configfile > /dev/null && echo "config parses"`.
  - The command renders the full configuration, secrets included, which is why its output is discarded.
- **Keep backups outside `/etc/chirpstack`.** ChirpStack merges every `*.toml` file in that directory, so a stray copy there would be loaded too.
- **After changing the admin password in the UI:** run the validator. Check 23 should now pass.

### 4.4 Validation script

`sudo bash <private-dir>/scripts/30_validate.sh`

- **It is read-only, with two exceptions:**
  - it appends its output to `<private-dir>/results/30_validate.log`;
  - it publishes one test message on `healthcheck/…`.
- **Who can run it:** only the admin user, through `sudo`, on `forest-server`.
- **Expected result now:** `VALIDATION: INCOMPLETE`, with exactly one failed check (the default admin password).
- **After the exception is closed:** `VALIDATION: ALL REQUIRED CHECKS PASSED`.
- **Any other failed check is a fault.**

### 4.5 Troubleshooting

| Symptom | Check | Likely fix |
|---|---|---|
| UI does not load on the NUC | `systemctl is-active chirpstack`; `ss -H -lnt 'sport = :8080'`; ChirpStack journal | Fix the cause shown in the journal, then `sudo systemctl restart chirpstack` |
| Tunnel fails with `bind [127.0.0.1]:18080: Address already in use` | Another tunnel is already running | Close it or use another local port |
| Tunnel is up but the page fails, and ssh prints `connect failed: Connection refused` | ChirpStack is not listening on the NUC | Same as the first row |
| `REMOTE HOST IDENTIFICATION HAS CHANGED` or `Host key verification failed` | The NUC may have been reinstalled, or the connection may be intercepted | Stop. On the NUC's physical console, compare the fingerprint with `ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub`. Never disable `StrictHostKeyChecking`, and never delete `known_hosts` entries blindly. |
| ChirpStack keeps restarting | `systemctl show -p NRestarts chirpstack`; journal shows connection or authentication errors for 127.0.0.1:5432, 6379 or 1883 | Start the missing backing service. Authentication errors mean the configuration and the service no longer share the same secret (for example after a manual edit): restore the configuration (Section 6.5). Never print secrets. |
| PostgreSQL is down | `pg_lsclusters` shows `down` | `sudo systemctl restart postgresql@17-main`, then read the PostgreSQL log. It is not restarted automatically. |
| Mosquitto logs `owner is not mosquitto` | `stat -c '%U:%G %a %n' /etc/mosquitto/forest-acl /etc/mosquitto/forest-passwd` | Expected: `mosquitto:mosquitto` with mode 640 (ACL) and 600 (passwords). Fix with `chown`, then `sudo systemctl reload mosquitto`, as stage 25 did. |
| Disk filling up | `df -h /`; `sudo journalctl --disk-usage` | Free space. Plan data retention before data acquisition starts. |
| Wrong timestamps | `timedatectl` should show `System clock synchronized: yes` | Check network time; the host uses `systemd-timesyncd` |
| A package update asks about `chirpstack.toml`, `region_eu868.toml` or `redis.conf` | The file was modified locally (it is a conffile) | Keep the installed version (default answer `N`). Compare with the `.dpkg-dist` file, then re-run the validator. |

## 5. SSH reconnection and keepalive

### How the operator session works

This is how `tools/claude/chirpstack_native_20261203/run.sh` sets things up:

- **Master connection:** the launcher opens one master SSH connection and the human types the password at ssh's prompt. Command:

  ```text
  ssh -M -S <control-socket> -o ControlPersist=no -o StrictHostKeyChecking=yes -o ForwardAgent=no \
      -o ClearAllForwardings=yes -o ConnectTimeout=10 -fN <admin-user>@<nuc-address>
  ```

- **Claude's commands:** they run through that socket with `BatchMode=yes` and `PreferredAuthentications=none`, so they can never prompt for a password or fall back to another authentication method.
- **The socket:** it lives in a private temporary directory on MAIN and is removed when the launcher exits. Its path is never published.
- **Privileged commands:** they run in a second terminal, attached to the same master, with normal `sudo`:

  ```text
  ssh -S <control-socket> -o ControlMaster=no -o StrictHostKeyChecking=yes -t <admin-user>@<nuc-address>
  ```

### When the master connection is lost

The symptom is the message `SSH master unavailable; stop and restart launcher.` Common causes:
- a NUC reboot (the case on 2026-12-03);
- MAIN going to sleep;
- a network change;
- an idle timeout in NAT or a firewall.

Two ways to recover:

1. **Restart the launcher (preferred; documented only).**
   - Exit the Claude session.
   - From the repository on MAIN, run `bash tools/claude/chirpstack_native_20261203/run.sh <admin-user>@<nuc-address>`.
   - The launcher creates a new socket and wrapper and checks the remote host name and user.
2. **Rebuild the master in place (tested on 2026-12-03).** This keeps the running session.
   1. Delete the stale socket file.
   2. Re-create the master on the same socket path. Use the launcher's exact options plus keepalive:

      ```bash
      ssh -M -S <control-socket> -o ControlPersist=no -o StrictHostKeyChecking=yes \
          -o ForwardAgent=no -o ClearAllForwardings=yes -o ConnectTimeout=10 \
          -o ServerAliveInterval=30 -o ServerAliveCountMax=4 -fN <admin-user>@<nuc-address>
      ssh -S <control-socket> -O check <admin-user>@<nuc-address>    # expect "Master running"
      ```

   3. Re-open the sudo terminal (command above).
   4. Before running any script copied for a privileged step, check its SHA256 on the NUC.

### Keepalive

- **What the options do:**
  - `ServerAliveInterval=30` sends an encrypted keepalive every 30 seconds, which also keeps NAT and firewall state fresh.
  - `ServerAliveCountMax=4` drops a dead connection after about two minutes instead of letting it hang.
- **Where to use them:** on tunnels and on the master connection.
- **The launcher does not set them yet.** Adding them is a recommended future change, on the client side only; the NUC's SSH server configuration stays unchanged.

### After a reboot

A NUC reboot ends every SSH session and tunnel. Reconnect as above, then run the post-boot check (Section 1).

### Never

- Use `sshpass`, password pipes, `sudo -S` or NOPASSWD rules.
- Disable host-key checking.

## 6. Backup and recovery

Most procedures below have **not** been executed yet. Only the creation of the pre-configuration snapshot has happened.

| Procedure | Status |
|---|---|
| Pre-configuration snapshot, made by stage 20 at 12:48:25Z: copies of `/etc/chirpstack`, `/etc/mosquitto`, `/etc/redis` and `/etc/postgresql`, plus the pristine shipped ChirpStack files, under `/var/backups/chirpstack-native-20261203/` (root only) | **Created** and logged by stage 20; contents not re-inspected since. Restoring from it: **documented only**. |
| 6.1 Database dump | Documented only |
| 6.2 Configuration archive of the current state | Documented only |
| 6.3 Redis snapshot copy | Documented only |
| 6.4 Database restore | Documented only |
| 6.5 Configuration restore | Documented only |
| 6.6 Rebuild on a fresh Debian installation | Documented only |

About the pre-configuration snapshot:
- It was taken before stage 20 generated any secret, so it holds the packages' default configuration.
- Restoring it would return the host to its unconfigured state. It is a rollback aid, not a backup of the running system.

**Every backup below contains secrets** (service passwords, password hashes, API keys, and later device root keys):
- Keep backups root-only on the NUC.
- Never commit them.
- Encrypt them before copying them off the host.

### 6.1 Database dump (documented only)

```bash
sudo install -d -m 0700 -o postgres -g postgres /var/backups/chirpstack-db
sudo -u postgres pg_dump -Fc -d chirpstack -f "/var/backups/chirpstack-db/chirpstack-$(date -u +%Y%m%dT%H%M%SZ).dump"
sudo -u postgres pg_restore -l /var/backups/chirpstack-db/<file>.dump > /dev/null && echo "archive readable"
```

### 6.2 Configuration archive (documented only)

```bash
sudo sh -c 'umask 077 && tar -C / -czf "/var/backups/chirpstack-config-$(date -u +%Y%m%dT%H%M%SZ).tar.gz" \
  etc/chirpstack etc/systemd/system/chirpstack.service.d \
  etc/mosquitto/conf.d/forest-chirpstack.conf etc/mosquitto/forest-passwd etc/mosquitto/forest-acl \
  etc/mosquitto/forest-healthcheck etc/redis/redis.conf etc/redis/forest-chirpstack-auth.conf \
  etc/apt/sources.list.d/chirpstack.sources etc/apt/keyrings/chirpstack.gpg'
```

### 6.3 Redis (documented only)

- PostgreSQL holds ChirpStack's durable data: tenants, users, applications, device profiles, devices and gateways.
- Redis holds metrics and short-lived state. Losing it loses metrics history, not the device registry.
- If `/var/lib/redis/dump.rdb` exists, it can be copied as an optional extra:

```bash
sudo sh -c 'umask 077 && cp -a /var/lib/redis/dump.rdb "/var/backups/redis-dump-$(date -u +%Y%m%dT%H%M%SZ).rdb"'
```

### 6.4 Database restore (documented only; rehearse it first)

**Rehearsal.** Restore into a scratch database; this does not touch the live database:

```bash
sudo -u postgres createdb chirpstack_restore_test
sudo -u postgres pg_restore -d chirpstack_restore_test /var/backups/chirpstack-db/<file>.dump
sudo -u postgres psql -d chirpstack_restore_test -c 'select count(*) from __diesel_schema_migrations'
sudo -u postgres dropdb chirpstack_restore_test
```

**Real restore.** It replaces the live database:

```bash
sudo systemctl stop chirpstack
sudo -u postgres pg_restore --clean --if-exists -d chirpstack /var/backups/chirpstack-db/<file>.dump
sudo systemctl start chirpstack
sudo bash <private-dir>/scripts/30_validate.sh
```

Restore a dump only into the ChirpStack version that created it. ChirpStack migrates the schema forward on start, never backward.

### 6.5 Configuration restore (documented only)

```bash
sudo systemctl stop chirpstack
sudo tar -C / -xzpf /var/backups/chirpstack-config-<timestamp>.tar.gz
sudo systemctl daemon-reload
sudo systemctl restart redis-server mosquitto
sudo systemctl start chirpstack
sudo bash <private-dir>/scripts/30_validate.sh
```

### 6.6 Rebuild after disk loss (documented only)

1. Reinstall Debian 13; see the [installer media report](../debian_usb_20261201/VERIFICATION_REPORT.md).
2. Use the same host name and admin user: the scripts check both.
3. Copy the five scripts to `<private-dir>/scripts/` and verify them against `SHA256SUMS`.
4. Download the repository key again into `<private-dir>/keycheck/chirpstack.key`, from the URL in ChirpStack's Debian/Ubuntu documentation. Stage 10 refuses the key unless its SHA256 and fingerprint match.
5. Run stages 10, 20, 25 and 30. Stage 20 generates new secrets, and stage 25 corrects the ACL ownership.
6. Restore the last database dump (Section 6.4), then change the admin password and validate again.

## 7. Security rules

- **Ports:** keep 8080, 1883, 5432 and 6379 on loopback. Opening any of them, or adding a gateway listener such as UDP 1700, first needs a written owner decision and a host-firewall design.
- **Admin password:** close the default-password exception before any gateway or device work.
- **Never in Git, chat or tickets:** passwords, keys, the contents of `chirpstack.toml`, device keys, network addresses or full logs.
- **Validation:** re-run the validator after every configuration change and every package upgrade.
