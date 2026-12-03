# Forest Internet Local Server: Status and Roadmap

**Status date:** 2026-12-03.
**Host:** `forest-server`, an Intel NUC DC53427HYE.
**Related documents:** [hardware inventory](MINI_PC_NUC_DC53427HYE.md), [ChirpStack installation report](chirpstack_native_20261203/INSTALLATION_REPORT.md), [operations guide](chirpstack_native_20261203/OPERATIONS_GUIDE.md).

**Overall status:** the local LoRaWAN network-server stack is installed and running. It is reachable on loopback only. It is **PARTIAL** because the default web admin password is still in place under an owner-approved exception.

Not started yet:
- the physical gateway;
- sensors;
- data acquisition;
- AI deployment.

## 1. Completed infrastructure work

| # | Item | Status | Evidence |
|---|---|---|---|
| C1 | Hardware inventory: CPU, RAM, SSD, firmware and network hardware | Verified on the running system, 2026-12-03 | [Inventory](MINI_PC_NUC_DC53427HYE.md) |
| C2 | Debian 13.8 installer media | `DEBIAN_USB_VERIFIED_OK` (2026-12-01) | [Media report](debian_usb_20261201/VERIFICATION_REPORT.md) |
| C3 | Debian 13.8 base system, installed by the owner: SSH server, network time, GNOME desktop | Verified read-only, 2026-12-03 | [Inventory](MINI_PC_NUC_DC53427HYE.md) |
| C4 | Native ChirpStack 4.20.2 with PostgreSQL 17, Redis 8.0.2 and Mosquitto 2.0.21: loopback only, authenticated, EU868 only, starts at boot | **PARTIAL.** 22 of 23 validation checks pass. The remaining check (default web admin password) is an owner-approved exception. | [Report](chirpstack_native_20261203/INSTALLATION_REPORT.md), Sections 7–8 |
| C5 | Mosquitto ACL file ownership corrected | PASS (stage 25) | Report, Section 9 |
| C6 | Web UI reachable on the NUC and from MAIN through an SSH tunnel | Tested by the owner | Report, Section 7.4 |
| C7 | Reviewed scripts (with SHA256 manifest), installation report and operations guide in Git | Done | [Scripts](../../tools/claude/chirpstack_native_20261203/) |

**Observed, not formally tested:** one orderly reboot happened after installation (13:15Z on 2026-12-03). All services came back without intervention and validation passed afterwards (report, Section 7.3).

## 2. Pending work

The items are listed in the recommended order.

| # | Item | Needs | Done when |
|---|---|---|---|
| P1 | **Close the security exception:** change the web admin password | The owner, in the web UI | `30_validate.sh` passes all 23 checks. Only then may `CHIRPSTACK_NATIVE_VERIFIED_OK` be reported. |
| P2 | **Planned reboot verification** | The owner present, and approval to reboot | The validator gives the same result before and after `sudo systemctl reboot`, and all services become active without intervention |
| P3 | **Power-loss behaviour** | A physical check of the BIOS "After Power Failure" setting. Changing it is a firmware decision for the owner. | The setting is recorded; optionally, a controlled power-cut test |
| P4 | **Backups and a restore test** | The owner | A database dump and a configuration archive exist; a restore into a scratch database succeeds; the schedule and off-host encrypted storage are decided (operations guide, Section 6) |
| P5 | **SSD health** | Approval to install `smartmontools`, for read-only use | SMART overall health and wear indicators are recorded |
| P6 | **Physical LoRaWAN gateway integration** (not started) | The IoT team chooses the gateway model and forwarder: Semtech UDP with ChirpStack Gateway Bridge, Basic Station, or an MQTT forwarder on the gateway. Each option needs a new network listener, which needs owner approval and a host-firewall design first. P1 must be closed. | The gateway is online in ChirpStack, uplink frames are visible, and only the approved ports are exposed |
| P7 | **Sensor and device registration** | Device profiles (LoRaWAN version, regional parameters, payload codec), applications, and devices. Their DevEUI, JoinEUI and AppKey stay out of Git. P1 and P4 must be done. | Devices join over OTAA and their uplinks are decoded |
| P8 | **Data acquisition** | A consumer of the MQTT integration (`application/#`) with its own MQTT account, mapping to the forest-health-monitoring data schema, a retention policy and backups | Data is stored, quality-checked and backed up end to end |
| P9 | **Local AI deployment** | A runtime that works on Ivy Bridge (AVX yes, AVX2 and FMA no), and a memory and latency benchmark run alongside ChirpStack | The model meets its latency target without disturbing ChirpStack |
| P10 | **Operations hardening** | Decisions on monitoring and alerting, update policy (automatic upgrades are not enabled), a host-firewall baseline, and a UPS | Decisions documented and applied |

### Dependencies

- P1 must come before P6 and P7.
- P4 must come before P7, because P7 is where real keys first appear.
- P6, P7 and P8 run in that order.
- P9 does not depend on the gateway, but it does need the capacity benchmark.
- P2 and P3 can be done whenever the owner is present.

## 3. Boundaries

- This server track does not change the scope of the Birdhouse TinyML project ([project status](../PROJECT_STATUS_AND_NEXT_STEP.md)) or of the [forest-health-monitoring subproject](../../subprojects/forest-health-monitoring/README.md). Device-side LoRaWAN work is still as described there.
- Gateway and network administration is coordinated with the Forest Internet IoT team. This follows the system boundary in the forest-health-monitoring README.
- No new network port is opened without an explicit owner decision.
