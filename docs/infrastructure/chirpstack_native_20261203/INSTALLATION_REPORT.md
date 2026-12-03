# Native ChirpStack v4 on the Forest Internet NUC: Installation Report

**Mission:** `chirpstack-native-20261203`. **Date:** 2026-12-03 (all times UTC). **Branch:** `ops/chirpstack-native-20261203`.
**Host:** `forest-server`, Intel NUC DC53427HYE, Debian 13.8 (see the [hardware inventory](../MINI_PC_NUC_DC53427HYE.md)).
**Operations:** see the [operations guide](OPERATIONS_GUIDE.md) and the [status and roadmap](../FOREST_SERVER_STATUS_AND_ROADMAP.md).

This report is sanitized. It contains no network addresses, MAC or serial numbers, SSH fingerprints, control-socket paths, home-directory paths, secrets or raw logs. Values are quoted from the stage result logs, which stay on the NUC in the mission's private directory (mode 0700).

## Result

**Status: PARTIAL. The stack is operational, with one owner-approved security exception. `CHIRPSTACK_NATIVE_VERIFIED_OK` is not claimed.**

- **What runs:** ChirpStack 4.20.2 (PostgreSQL build), PostgreSQL 17.12, Redis 8.0.2 and Mosquitto 2.0.21. All of them are installed, running and reachable on loopback only.
- **Final validation:** 22 of 23 required checks passed (stage 30, run 2, 13:24:40Z). They cover services, configuration, authentication, network exposure, logs and HTTP.
- **The failed check:** the web administrator account still has the upstream default password. The owner explicitly approved keeping it for the initial laboratory setup. It is recorded as a security exception (Section 8), not as a passed check. **Security validation is therefore not complete.**
- **Not tested:**
  - a planned reboot test;
  - power-loss behaviour;
  - any gateway or device traffic;
  - backup and restore;
  - performance under load;
  - SSD health.
- **Reboot:** one unplanned, orderly reboot happened after installation (Section 7.3). All services came back up without intervention.

## 1. Scope and method

**In scope:**
- PostgreSQL, Redis and Mosquitto from Debian 13.
- ChirpStack from the official ChirpStack 4.x APT repository.
- Services on loopback only.
- Generated secrets and a least-privilege database role.
- Authenticated MQTT.
- The EU868 region only.

**Out of scope and not done:**
- ChirpStack Gateway Bridge, UDP 1700 or any other new network listener.
- Changes to the firewall, SSH, network, DNS, GUI, boot or firmware.
- Docker and AI runtimes.
- Any real gateway or sensor traffic.

**How the work was done:**
- **Claude's access:** Claude worked from the MAIN computer through one unprivileged, non-interactive SSH channel. The channel ran over a master connection that the owner authenticated:
  - strict host-key checking;
  - `BatchMode=yes` and `PreferredAuthentications=none`, so no password prompt and no fallback authentication.
- **Privileged steps:** each one was a reviewed script. Its SHA256 was compared on MAIN and on the NUC before it ran. The owner then ran it in a separate SSH terminal with a TTY, using normal `sudo`.
- **Passwords:** Claude never typed, stored or saw one. No `sshpass`, `sudo -S` or NOPASSWD rule was used.
- **Failures:** failed privileged steps were never retried automatically.

## 2. Architecture

```text
Operator on MAIN                        forest-server (Intel NUC, Debian 13.8)
----------------                        --------------------------------------
browser -> 127.0.0.1:18080
  == SSH tunnel via sshd :22 ==>        127.0.0.1:8080  ChirpStack 4.20.2 (web UI + gRPC API)
browser on the NUC desktop ---------->  127.0.0.1:8080

                                        ChirpStack -> 127.0.0.1:5432  PostgreSQL 17 (database/role "chirpstack")
                                        ChirpStack -> 127.0.0.1:6379  Redis 8.0.2 (password required)
                                        ChirpStack -> 127.0.0.1:1883  Mosquitto 2.0.21 (accounts + ACL)
                                                         eu868/gateway/#  gateway backend (no gateway yet)
                                                         application/#    MQTT integration (no consumer yet)

Not installed: LoRaWAN gateway -> Gateway Bridge or MQTT forwarder -> eu868/gateway/# (needs approval)
```

Once a gateway is connected, data will flow as follows:
1. The gateway's uplinks reach Mosquitto on `eu868/gateway/<gateway-id>/…`, either through a bridge or directly from the gateway.
2. ChirpStack processes them and stores device and network state in PostgreSQL and Redis.
3. ChirpStack publishes decoded application events on `application/…` for a future data-acquisition consumer.

## 3. Installed software

| Package | Version | Source |
|---|---|---|
| `chirpstack` | 4.20.2-1 (amd64) | `https://artifacts.chirpstack.io/packages/4.x/deb`, suite `stable`, component `main` |
| `postgresql` / `postgresql-17` | 17+278+deb13u1 / 17.12-0+deb13u1 | Debian 13 |
| `redis-server`, `redis-tools` | 5:8.0.2-3+deb13u3 | Debian 13 |
| `mosquitto`, `mosquitto-clients` | 2.0.21-1 | Debian 13 |

**Platform:** Debian GNU/Linux 13.8 (trixie), kernel 6.12.118+deb13-amd64, x86_64.

**Install summary:** everything was installed with `--no-install-recommends`. The backing services brought 18 new packages and ChirpStack brought 1. Nothing was upgraded or removed.

## 4. Repository authenticity

| Item | Value |
|---|---|
| Key file SHA256 | `3a48fa0507f8985bf011bfa0538c8d9fecff18a34e868f975ead30067f20ee46` |
| Primary key | `E078 226D 4144 665A D879  3A60 1CE2 AFD3 6DBC CA00` (created 2017-01-13, no expiry, can sign) |
| `InRelease` signer | The primary key itself (GnuPG `VALIDSIG`, signature dated 2026-12-02). The key's separate signing subkey expired on 2025-12-21 and is not used. |
| APT source | `/etc/apt/sources.list.d/chirpstack.sources`: deb822 format, `Architectures: amd64`, `Signed-By: /etc/apt/keyrings/chirpstack.gpg` |

**Evidence collected before installation (Gate A, read-only):**
- The key bytes fetched over HTTPS from `artifacts.chirpstack.io` were identical from two different networks (MAIN and the NUC).
- `keyserver.ubuntu.com` serves the same primary key for ID `1CE2AFD36DBCCA00`, the ID used in ChirpStack's earlier keyserver-based instructions.
- The current 4.x `InRelease` verifies with this key.
- The `chirpstack_4.20.2-1` package matched the SHA256 in the signed index. Its maintainer scripts were inspected before installation.

**Limits:**
- Trust rests on HTTPS delivery from the vendor's host and on these cross-checks. No separately published full fingerprint was used.
- The keyring is limited by `Signed-By` to this one source. It is not trusted for Debian's own repositories.

## 5. Procedure

Each privileged stage ran as `sudo bash <private-dir>/scripts/<stage>.sh`, where `<private-dir>` is the mission's 0700 directory in the admin user's home on the NUC. Every stage:
- refuses to run on another host or for another sudo user;
- writes `<private-dir>/results/<stage>.log`, with the first 16 hex digits of its own SHA256 in the first line;
- never prints secrets.

| Stage | Time (UTC) | What it did | Result |
|---|---|---|---|
| Gate A (read-only) | before 12:43 | Checks of host identity, OS, resources, time sync, free space, existing listeners and packages; repository key and package (Section 4) | Complete |
| `10_install.sh` | 12:43:11–12:43:42 | Recorded the listener baseline. Installed the key and source, then ran `apt-get update` with error checks. **Masked `chirpstack.service` before installation.** Installed PostgreSQL, Redis and Mosquitto with their clients and checked listeners. Installed `chirpstack=4.20.2-1` and confirmed it stayed masked and inactive. Recorded the installed defaults. | PASS |
| `10_install.sh`, second invocation | 12:47:30 | Stopped at its completion guard | PASS, no changes |
| `20_configure_start.sh` | 12:48:24–12:48:32 | Made root-only backups and generated five secrets. Set up the database role, database and `pg_trgm`, the Redis password, and the Mosquitto listener, accounts and ACL. Wrote the ChirpStack configuration from the pristine shipped files and verified it. Added the systemd drop-in. Unmasked, enabled and started ChirpStack, then ran the listener and HTTP checks. | PASS |
| Web UI tests by the owner | after stage 20 | UI on the NUC at `127.0.0.1:8080` and from MAIN through an SSH tunnel | Reported working |
| Unplanned orderly reboot | 13:15:07–13:15:25 | See Section 7.3 | Services started automatically |
| `30_validate.sh`, run 1 | 13:17:25–13:17:28 | 23 checks | 22 PASS, 1 FAIL (default admin password). Mosquitto ACL ownership warnings visible. |
| `25_mosquitto_acl_owner.sh` | 13:24:36–13:24:40 | Set the ACL file owner to `mosquitto:mosquitto` (mode 0640), reloaded the broker (SIGHUP), repeated the checks | PASS |
| `30_validate.sh`, run 2 | 13:24:40–13:24:44 | 23 checks | 22 PASS, 1 FAIL (owner-approved exception) |

## 6. Configuration decisions

### 6.1 ChirpStack

Configuration lives in `/etc/chirpstack` (`chirpstack:chirpstack`, directory 0750, `*.toml` files 0640). Both files were regenerated from pristine shipped copies by exact-line substitution: each substitution had to match exactly once, or the stage aborted.

| Setting | Value | Reason |
|---|---|---|
| `[api] bind` | `127.0.0.1:8080` (shipped: `0.0.0.0:8080`) | The UI and API never listen on the network; remote use goes through an SSH tunnel. |
| `[api] secret` | Generated 256-bit value | Signs login and API tokens. The package's postinst had already replaced the public placeholder; stage 20 replaced that value again with its own. |
| `[postgresql] dsn` | `postgres://chirpstack:<generated>@127.0.0.1:5432/chirpstack?sslmode=disable` | Loopback TCP with SCRAM authentication. |
| `[redis] servers` | `["redis://:<generated>@127.0.0.1:6379/"]` | Loopback, password required. |
| `[network] enabled_regions` | `["eu868"]` (shipped: all regions) | Lithuanian deployment; one region means one gateway topic namespace. |
| `[integration]` | `enabled = ["mqtt"]`, server `tcp://127.0.0.1:1883/`, user `chirpstack` | Application events go to `application/#`. |
| `region_eu868.toml` | Gateway backend MQTT `tcp://127.0.0.1:1883` as `chirpstack` | Topic prefix `eu868` and all radio parameters are as shipped. |
| Monitoring endpoint, backend interfaces | Disabled | Shipped defaults, verified. |

Everything else is as shipped.

### 6.2 PostgreSQL 17 (cluster `17/main`, port 5432)

- `listen_addresses = localhost` and `password_encryption = scram-sha-256` (Debian defaults).
- `pg_hba.conf` is unchanged: local connections use peer authentication, and host connections are accepted only from `127.0.0.1/32` and `::1/128` with `scram-sha-256`.
- Role `chirpstack` has LOGIN only (`NOSUPERUSER NOCREATEDB NOCREATEROLE NOREPLICATION NOBYPASSRLS`) and owns database `chirpstack`.
- Extension `pg_trgm` 1.6 was created up front by the database superuser.
- `REVOKE ALL ON DATABASE chirpstack FROM PUBLIC`: other roles cannot connect.
- ChirpStack applied its 31 schema migrations at first start.

### 6.3 Redis 8.0.2

- Debian defaults are kept: `bind 127.0.0.1 -::1`, `protected-mode yes`, `port 6379`.
- `requirepass` is in `/etc/redis/forest-chirpstack-auth.conf` (`root:redis` 0640). `redis.conf` includes it through a marked block (`# BEGIN/END chirpstack-native-20261203`).

### 6.4 Mosquitto 2.0.21

`/etc/mosquitto/conf.d/forest-chirpstack.conf` (`root` 0644):

```text
listener 1883 127.0.0.1
allow_anonymous false
password_file /etc/mosquitto/forest-passwd
acl_file /etc/mosquitto/forest-acl
```

- **Listeners:** there is no TLS or WebSocket listener, because nothing outside loopback may connect.
- **Password file:** PBKDF2-SHA512 hashes (`$7$`), `mosquitto:mosquitto` 0600.
- **ACL file:** `mosquitto:mosquitto` 0640, owner corrected by stage 25. Its content:

```text
user chirpstack
topic readwrite eu868/gateway/#
topic readwrite application/#

user healthcheck
topic readwrite healthcheck/#
```

- **`healthcheck` account:** the validator uses it. Its client option files are in `/etc/mosquitto/forest-healthcheck/` (root, 0700).

### 6.5 systemd

- `chirpstack.service` is the shipped unit (`User=chirpstack`, `Restart=on-failure`), plus the drop-in `/etc/systemd/system/chirpstack.service.d/10-forest-local-services.conf`:

```ini
[Unit]
Wants=postgresql.service redis-server.service mosquitto.service
After=postgresql.service postgresql@17-main.service redis-server.service mosquitto.service

[Service]
RestartSec=5s
```

- All four services are enabled through `multi-user.target`. The default target is `graphical.target`, which includes it.
- Restart policies:
  - redis-server: `always`;
  - mosquitto and chirpstack: `on-failure`;
  - `postgresql@17-main`: `no` (Debian default).

### 6.6 Secrets

Stage 20 generated five 256-bit random values from `/dev/urandom`:
- the database password;
- the Redis password;
- the MQTT `chirpstack` and `healthcheck` passwords;
- the ChirpStack API secret.

How they are handled:
- They were never printed or logged.
- They were passed through standard input or root-only temporary files on tmpfs, never in command arguments or environment variables.
- They are stored only in the files above, readable by root and the owning service.
- They are not in Git.

## 7. Validation results

### 7.1 Final validation (`30_validate.sh`, run 2, 13:24:40Z)

| # | Check | Result |
|---|---|---|
| 1 | `redis-server` enabled and active | PASS |
| 2 | `mosquitto` enabled and active | PASS |
| 3 | `chirpstack` enabled and active | PASS |
| 4 | `postgresql.service` enabled; `postgresql@17-main` active | PASS |
| 5 | `chirpstack.service` NRestarts=0 | PASS |
| 6 | `chirpstack.service` ordered after PostgreSQL, Redis and Mosquitto (drop-in) | PASS |
| 7 | PostgreSQL accepts connections on 127.0.0.1:5432 | PASS |
| 8 | PostgreSQL `listen_addresses = localhost` | PASS |
| 9 | `pg_trgm` installed in database `chirpstack` | PASS |
| 10 | Role `chirpstack` has no superuser, createdb, createrole, replication or bypassrls attribute | PASS |
| 11 | Database owned by `chirpstack`; PUBLIC has no CONNECT | PASS |
| 12 | Schema migrations applied (31) | PASS |
| 13 | Redis refuses an unauthenticated PING (NOAUTH); authenticated PING returns PONG on 127.0.0.1 and ::1 | PASS |
| 14 | Mosquitto refuses an anonymous client; authenticated QoS 1 publish/subscribe round trip works | PASS |
| 15 | ChirpStack connected to Mosquitto with its own account | PASS |
| 16 | ChirpStack configuration, 11 sub-checks: bind, API secret, DSN, Redis, regions = eu868, monitoring and backend interfaces disabled, MQTT integration, region file, file permissions | PASS |
| 17 | API listening on 127.0.0.1:8080 | PASS |
| 18 | `GET http://127.0.0.1:8080/` returns 200 | PASS |
| 19 | ChirpStack journal of the current run: 54 lines, 0 ERROR, 0 WARN | PASS |
| 20 | Managed services listen on loopback only; no new non-loopback listener compared with the pre-install baseline | PASS |
| 21 | Self-test against the host's own global IPv4 address(es): TCP 5432, 6379, 1883, 8080 and 1700 all refused | PASS |
| 22 | No ChirpStack Gateway Bridge installed; nothing on UDP 1700 | PASS |
| 23 | No user still has the default admin password (found: 1 user, who is the only active admin) | **FAIL: owner-approved exception (Section 8)** |

Run 1 (13:17:25Z) gave the same results; its journal check counted 53 lines, 0 ERROR and 0 WARN.

### 7.2 Network listeners after installation

Non-loopback addresses are redacted.

| Protocol | Address | Port | Process | Origin |
|---|---|---|---|---|
| tcp | 127.0.0.1 | 8080 | chirpstack | New, loopback |
| tcp | 127.0.0.1 | 1883 | mosquitto | New, loopback |
| tcp | 127.0.0.1 and ::1 | 5432 | postgres | New, loopback |
| tcp | 127.0.0.1 and ::1 | 6379 | redis-server | New, loopback |
| tcp | 127.0.0.1 and ::1 | 631 | cupsd | Pre-existing, loopback |
| tcp | all addresses | 22 | sshd | Pre-existing, unchanged |
| udp | all addresses | 5353, plus one random port per address family | avahi-daemon | Pre-existing (mDNS) |
| udp | host address | 5353 | chrome | Pre-existing (browser mDNS while the browser runs) |

**No host firewall is active:** the nftables service is disabled, and ufw and firewalld are not installed. Exposure control therefore relies on loopback binding, which was checked after every stage.

### 7.3 Boot behaviour (observed, not a planned test)

- **What happened:** the previous boot ended with an orderly shutdown at 13:15:07Z, and the system booted again at 13:15:25Z.
  - Claude did not start this reboot, and its cause is not recorded here.
  - The reboot also ended the shared SSH master connection.
- **Without intervention:** services came up in this order, all with NRestarts=0:
  - `redis-server` active at 13:15:33Z;
  - PostgreSQL at 13:15:35Z;
  - Mosquitto and ChirpStack at 13:15:40Z.
- **Afterwards:** both validation runs passed every functional check.
- **What this means:** it is evidence that enablement and startup ordering work. It is not the planned reboot verification, which is still pending.

### 7.4 Web UI access (owner-reported)

After stage 20 the owner confirmed both access paths:
- on the NUC, at `http://127.0.0.1:8080`;
- from MAIN, through an SSH tunnel at `http://127.0.0.1:18080`.

The ChirpStack journal shows the UI's API calls answered with HTTP 200 (13:16Z).

### 7.5 Resource footprint

Measured at idle around 16:40Z, with a desktop session and browser running. No load test was performed.

| Measure | Value |
|---|---|
| Load average | 0.05 |
| System memory used | 2.3 GiB of 15 GiB |
| ChirpStack resident memory | about 50 MiB |
| PostgreSQL resident memory | about 128 MiB (summed over its processes, so shared memory is counted more than once) |
| Redis resident memory | about 17 MiB |
| Mosquitto resident memory | about 9 MiB |
| Root filesystem | 6.9 GiB used of 103 GiB (8 %) |

## 8. Owner-approved security exception: default web administrator password

| Field | Record |
|---|---|
| Exception | The ChirpStack web administrator account keeps the upstream default password, which is publicly documented. |
| Detected by | Check 23 of `30_validate.sh`: the stored hash equals the public default hash. Both runs found 1 such user, who is the only active admin. Stage 20 had logged the same state at 12:48:32Z. |
| Approval | The owner explicitly approved keeping it on 2026-12-03 for the initial laboratory setup, as a security exception and not as a passed check. |
| Compensating controls | The UI and API are bound to 127.0.0.1:8080 only (checks 17, 20 and 21). Remote use is possible only through an SSH tunnel, which requires SSH authentication to the NUC. There is no gateway, no device and no real data yet. |
| Residual risk | Anyone who can run a program or browser on the NUC, or who can log in over SSH and open a tunnel, can sign in as administrator. They could then create API keys, users, gateways and devices, and read everything stored. |
| Must be closed before | Gateway integration; registering real devices or keys; any non-loopback exposure; giving other people access; any production use. |
| How to close | The owner signs in and changes the password in the web UI, then re-runs `30_validate.sh`; all 23 checks must pass. Only then may `CHIRPSTACK_NATIVE_VERIFIED_OK` be reported. |
| Note | An earlier status message said the password had already been changed. The database check did not support that, and the owner then approved this exception. |

## 9. Issues and resolutions

| # | Issue | Cause | Resolution | Status |
|---|---|---|---|---|
| 1 | Mosquitto logged `Warning: File /etc/mosquitto/forest-acl owner is not mosquitto. Future versions will refuse to load this file.` (12:48:27Z and 13:15:40Z) | Stage 20 installed the ACL as `root:mosquitto` 0640, but Mosquitto 2.0.21 expects the broker user to own it | Stage 25: `chown mosquitto:mosquitto`, mode kept at 0640, then `systemctl reload mosquitto`. No warning or error after the reload; the MQTT and listener checks passed. | Resolved at 13:24:38Z |
| 2 | Run 2 of the validator still lists those two warning lines | It prints the last warning lines of the whole broker log | Both lines predate the fix; stage 25 checked the lines written after its reload | Explained |
| 3 | Messages during the masked install: `Failed to preset unit … is masked`, `deb-systemd-helper: error: systemctl preset failed …`, `chirpstack.service is a disabled or a static unit, not starting it.` | Expected effect of masking before installation | dpkg finished successfully; stage 20 unmasked, enabled and started the unit after configuration | Expected |
| 4 | Shared SSH master connection lost | The NUC rebooted at 13:15Z | The owner re-created the master with the launcher's options plus `ServerAliveInterval=30` and `ServerAliveCountMax=4`. The stage 25 script was copied and its SHA256 checked on both ends before use. | Resolved |
| 5 | Two validator defects found before its first run: ChirpStack colours its log levels with ANSI codes, and Debian starts PostgreSQL instances through `postgresql.service` | Found while reviewing real journal output | ANSI codes are stripped before counting ERROR and WARN lines. The PostgreSQL check uses "`postgresql.service` enabled and instance active", plus a drop-in ordering check. | Fixed before execution; the committed version is the executed one |
| 6 | Stage 10 invoked a second time (12:47:30Z) | Operator re-run | The completion guard stopped it; no changes | No impact |
| 7 | Analysis tooling errors on MAIN during Gate A: missing temporary GnuPG home, a parsing command that selected the wrong hash section, a slow package download, a wrong path for `createcluster.conf` | Local command errors | Corrected and re-run | No effect on the NUC |
| 8 | Conflicting reports on the admin password | — | The database check is authoritative; the owner approved the exception (Section 8) | Recorded |

## 10. Files created or changed on the NUC

| Path | Owner and mode | Content |
|---|---|---|
| `/etc/apt/keyrings/chirpstack.gpg` | root, 0644 | ChirpStack repository key (binary) |
| `/etc/apt/sources.list.d/chirpstack.sources` | root, 0644 | Repository definition (Section 4) |
| `/etc/chirpstack/chirpstack.toml`, `region_eu868.toml` | `chirpstack:chirpstack`, 0640 | Configuration, including secrets |
| `/etc/redis/redis.conf` | package file | Marked include block appended |
| `/etc/redis/forest-chirpstack-auth.conf` | `root:redis`, 0640 | `requirepass` (secret) |
| `/etc/mosquitto/conf.d/forest-chirpstack.conf` | root, 0644 | Listener and authentication settings |
| `/etc/mosquitto/forest-passwd` | `mosquitto:mosquitto`, 0600 | Hashed MQTT passwords |
| `/etc/mosquitto/forest-acl` | `mosquitto:mosquitto`, 0640 | MQTT ACL |
| `/etc/mosquitto/forest-healthcheck/` | root, 0700 | Validator client options (secret) |
| `/etc/systemd/system/chirpstack.service.d/10-forest-local-services.conf` | root, 0644 | Ordering drop-in |
| PostgreSQL objects | — | Role and database `chirpstack`, extension `pg_trgm` |
| `/var/backups/chirpstack-native-20261203/20261203T124825Z/` | root only | Copies of `/etc/chirpstack`, `/etc/mosquitto`, `/etc/redis` and `/etc/postgresql`, taken before configuration |
| `/var/backups/chirpstack-native-20261203/pristine/` | root only | Shipped `chirpstack.toml` and `region_eu868.toml` |
| `/var/lib/chirpstack-native-20261203/` | root | Stage markers `10.done`, `pg-role-created`, `20.done`, `25.done` |
| `<private-dir>/scripts/`, `<private-dir>/results/` | admin user, 0700 | Executed scripts, stage logs and listener snapshots |

## 11. Upgrades and maintenance

- **Modified conffiles:** `chirpstack.toml` and `region_eu868.toml` (ChirpStack) and `/etc/redis/redis.conf` (redis-server).
  - If an update ships a new version of one of them, dpkg asks what to do. Keep the installed version (the default answer, `N`).
  - Then compare it with the new upstream file (`.dpkg-dist`) by hand.
- **ChirpStack postinst on upgrade:**
  - It re-applies `chirpstack:chirpstack` with modes 0750/0640 on every run.
  - It replaces the API secret only if it is the placeholder or empty, so the generated secret is kept.
- **Database migrations:** ChirpStack runs them on start. Before an upgrade, read the release notes and take a database dump (operations guide, Section 6).
- **Manual upgrade:** `sudo apt-get update && sudo apt-get install --only-upgrade chirpstack`, then re-run `30_validate.sh`.
- **Automatic upgrades:** not enabled.
  - The `unattended-upgrades` package is installed, but there is no `APT::Periodic::Unattended-Upgrade` setting, so updates are manual.
  - If automatic upgrades are enabled later, the configured Debian origin patterns do not cover the ChirpStack repository.
- **Third-party APT sources on the host:** ChirpStack (added by this mission) and Google Chrome (pre-existing, installed by the owner).

## 12. Rollback (documented, not tested)

To remove the ChirpStack stack and keep the Debian base system:

```bash
sudo systemctl disable --now chirpstack
sudo apt-get purge chirpstack
sudo rm -r /etc/systemd/system/chirpstack.service.d && sudo systemctl daemon-reload
sudo runuser -u postgres -- dropdb chirpstack
sudo runuser -u postgres -- dropuser chirpstack
sudo rm /etc/mosquitto/conf.d/forest-chirpstack.conf /etc/mosquitto/forest-passwd /etc/mosquitto/forest-acl
sudo rm -r /etc/mosquitto/forest-healthcheck && sudo systemctl restart mosquitto
# Delete the "# BEGIN/END chirpstack-native-20261203" block from /etc/redis/redis.conf, then:
sudo rm /etc/redis/forest-chirpstack-auth.conf && sudo systemctl restart redis-server
sudo rm /etc/apt/sources.list.d/chirpstack.sources /etc/apt/keyrings/chirpstack.gpg && sudo apt-get update
```

- A rollback destroys all ChirpStack data unless a database dump exists (operations guide, Section 6).
- Also purging `postgresql*`, `redis-server` and `mosquitto` deletes their data as well.

## 13. Pending work

Full list and order: see the [status and roadmap](../FOREST_SERVER_STATUS_AND_ROADMAP.md).

1. Close the security exception: change the admin password, then get 23 of 23 validator checks.
2. Run the planned reboot test, and check the power-loss behaviour (BIOS setting).
3. Run backups and test a restore.
4. Check SSD SMART health.
5. Integrate the physical gateway.
6. Register sensors.
7. Set up data acquisition.
8. Deploy local AI.

## 14. Scripts (the executed versions)

Location: [`tools/claude/chirpstack_native_20261203/`](../../../tools/claude/chirpstack_native_20261203/), with `SHA256SUMS`, the launcher `run.sh` and the mission text `MISSION.md`.

| Script | SHA256 | Role | Executed |
|---|---|---|---|
| `common.sh` | `d12bd00d65e29bff9c1da5fcc65046cb9c0a8ac60cbba11df383c19f8f103d50` | Shared helpers and checks (sourced by every stage) | With every stage |
| `10_install.sh` | `0ad8a1bd3d6773cc490da0c3a9e07fd549e1544b46cb037f7a97f9996807ab59` | Repository setup; installation with ChirpStack masked | 12:43Z PASS (12:47Z no-op) |
| `20_configure_start.sh` | `710621dc9a0b2d049b862a7d4a775335c6bbf3b570e06a263241f9018f4d5455` | Configuration, secrets, start | 12:48Z PASS |
| `25_mosquitto_acl_owner.sh` | `aa7f48e32c9ed305606aec8d81aa19ff04c64018d605b4900e78cd00528b9984` | Mosquitto ACL owner correction | 13:24Z PASS |
| `30_validate.sh` | `57002736cb096d61e31724cd51066066550002ce0341594db344c7dfe01bcbbe` | Read-only validation | 13:17Z and 13:24Z, 22 of 23 each |

**Identical to what ran:**
- The committed files are byte-identical to the copies executed on the NUC. Their SHA256 values were compared on both machines on 2026-12-03.
- Each stage log also records the start of its script's hash.
- To verify: `cd tools/claude/chirpstack_native_20261203 && sha256sum -c SHA256SUMS`.

**What the scripts contain:**
- They deliberately contain the expected host name and admin user name. Both already appear in the committed launcher and mission text.
- They contain the public upstream default-password hash, which the validator compares against.
- They contain no secrets: every secret is generated on the NUC at run time.
