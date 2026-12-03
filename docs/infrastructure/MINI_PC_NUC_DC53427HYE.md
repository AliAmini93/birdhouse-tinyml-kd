# Forest Internet local server — Intel NUC DC53427HYE

- **First recorded on 2026-12-01.** The owner supplied a photograph of the label on the underside, identifying the mini-PC intended as the local Forest Internet server.
- **Updated on 2026-12-03.** Values were checked on the running system (host name `forest-server`) with read-only commands. No hardware was changed and no benchmark was run.
- **Kept out of this document:** the photograph, serial numbers, MAC addresses, network addresses and SSH fingerprints.

## Hardware inventory

| Field | Value | Evidence |
|---|---|---|
| Product | Intel NUC DC53427HYE; firmware reports board D53427RKE (Intel Corporation) | Owner label photograph; DMI board fields |
| Manufacture date | June 2013 | Owner label photograph |
| DC input rating | 19 V, 3.42 A | Owner label photograph |
| CPU | Intel Core i5-3427U (Ivy Bridge), x86-64: 2 cores / 4 threads, 0.8–2.8 GHz (1.8 GHz base), L2 512 KiB in total, L3 3 MiB, 17 W TDP | `lscpu` (2026-12-03); TDP from the Intel specification |
| CPU instruction sets | AVX, AES-NI, SSE4.2, F16C and VT-x present. **AVX2, FMA and AVX-512 absent.** | `/proc/cpuinfo` flags (2026-12-03) |
| Memory capability | Two DDR3-1333/1600 1.5 V SO-DIMM slots, up to 16 GB | Intel kit specification |
| Installed RAM | 16 GB nominal, which is the kit maximum. Usable: 15.4 GiB (`MemTotal` 16,199,988 kB). Module layout not read, because `dmidecode` needs root. | `/proc/meminfo`, `free -h` |
| Swap | 5.8 GiB swap partition | `free -h`, `lsblk` |
| Internal storage capability | One mSATA SSD | Intel kit specification |
| Installed SSD | Intel SSDMCEAC120B3, mSATA SATA SSD (non-rotational), 120,034,123,776 bytes (120 GB / 111.8 GiB) | `lsblk` |
| Partitions | UEFI system partition 976 MiB (vfat, `/boot/efi`); root 105.1 GiB (ext4, `/`); swap 5.8 GiB | `lsblk`, `df` |
| Free space | Root: 6.9 GiB used of 103 GiB (8 %), after the ChirpStack installation | `df -h /` (2026-12-03) |
| SSD health (SMART) | **Not checked.** `smartmontools` is not installed, and installing it was outside the ChirpStack mission. | — |
| Networking | Gigabit Ethernet, link up at 1000 Mb/s. A wireless interface (expansion card) is present but down and unused. No integrated Wi-Fi or Bluetooth. | `/sys/class/net`; Intel kit specification |
| USB | One external USB 3.0, two external USB 2.0, two internal USB 2.0 | Intel kit specification |
| Graphics | Intel HD Graphics 4000 (`lspci`: 3rd Gen Core processor Graphics Controller) | `lspci`; CPU specification |
| Firmware | Intel BIOS `RKPPT10H.86A.0017.2013.0425.1251` (2013-04-25); boots in UEFI mode. Not modified. The power-loss setting ("After Power Failure") was not inspected. | DMI fields; `/sys/firmware/efi` |
| Product status | Discontinued | Intel kit specification |

The adapter rating (about 65 W) is not a measurement of idle or operating power draw.

## Operating system and base services

Verified on 2026-12-03, read-only.

| Item | State |
|---|---|
| OS | Debian GNU/Linux 13.8 (trixie), amd64; kernel `6.12.118+deb13-amd64` |
| Desktop | GNOME with `gdm3` installed and active; default target `graphical.target`. This differs from the original no-desktop proposal below: the owner installed a desktop, and it was left unchanged. |
| SSH server | Enabled and active. Its configuration was not modified by the infrastructure missions. |
| Time | `systemd-timesyncd` active and NTP synchronized; time zone Europe/Vilnius |
| Host firewall | None active: the `nftables` service is disabled, and `ufw` and `firewalld` are not installed. The ruleset was not inspected (needs root). Exposure is controlled by binding services to loopback. |
| Security framework | AppArmor active |
| Updates | The `unattended-upgrades` package is installed, but periodic runs are not enabled (no `APT::Periodic::Unattended-Upgrade` setting). Updates are manual. |
| Third-party APT sources | ChirpStack (added on 2026-12-03, signed and scoped) and Google Chrome (pre-existing, installed by the owner) |
| Network listeners before ChirpStack | `sshd` TCP 22 on all addresses; `avahi-daemon` mDNS UDP 5353 plus random UDP ports; Chrome mDNS UDP 5353 while the browser runs; CUPS TCP 631 on loopback only |
| ChirpStack stack | ChirpStack 4.20.2, PostgreSQL 17.12, Redis 8.0.2 and Mosquitto 2.0.21, all loopback only. **PARTIAL:** the default web admin password is retained under an owner-approved exception. See the [installation report](chirpstack_native_20261203/INSTALLATION_REPORT.md). |
| Idle footprint | Load average 0.05; 2.3 GiB of memory used system-wide, with the desktop and browser running. Resident memory: ChirpStack about 50 MiB, PostgreSQL about 128 MiB, Redis about 17 MiB, Mosquitto about 9 MiB. |

The NUC's network address is publicly routable on an institutional network. For that reason:
- No service other than the pre-existing ones may listen on a non-loopback address.
- New listeners need an explicit owner decision and a host-firewall design.

## OS and server stack: original plan (2026-12-01)

**Agreed in the meeting.** On 2026-09-10, the meeting with Prof. Rytis agreed on a lightweight Debian system; no release was specified (see the [transcript](../../meetings/2026-09-10_rytis/transcript.md#L165-L177)).

**Proposed implementation.** Debian 13 stable (Trixie), amd64 netinst, no desktop, SSH server and standard system utilities. Actual result: Debian 13.8 with a GNOME desktop (see above).

**Proposed server stack.** ChirpStack officially supports native installation through APT on Debian/Ubuntu amd64; Docker is not required. The proposed single-machine stack:
- ChirpStack 4.x, PostgreSQL build;
- PostgreSQL;
- Redis (or Valkey, if chosen deliberately);
- Mosquitto MQTT broker;
- systemd services.

Actual result: installed natively on 2026-12-03, without the Gateway Bridge.

**Design points:**
- **Gateway Bridge:** install ChirpStack Gateway Bridge locally only if the gateway forwarding arrangement requires it; coordinate with the IoT team.
- **Region:** use the EU868 region for the Lithuanian deployment, subject to the project's gateway configuration.
- **Web UI and services:** the ChirpStack web UI normally listens on TCP 8080. Restrict access to trusted networks, set non-default credentials, and keep the database and MQTT services private.
- **Raw audio and video:** these are transferred separately over suitable higher-bandwidth links. LoRaWAN is not assumed to carry them.

**Data flow:**

```text
sensor nodes -> gateway -> MQTT / Gateway Bridge as appropriate -> ChirpStack
             -> application data ingestion / project database -> local AI / web UI
```

The mini-PC is a separate machine from the Grove Vision AI V1 node.

**Sizing estimate.** This is not a vendor minimum and not a measured capacity.
- **Memory:** 4 GB may be enough for a small pilot without heavy inference; 8 GB is preferred; 16 GB helps if extra database or AI workloads run. The installed 16 GB is the maximum this kit supports.
- **Storage:** prefer a healthy SSD with enough free capacity. 128 GB or more is a reasonable starting target, depending on retention. The installed 120 GB SSD has 91 GiB free now, but its health has not been checked.
- **CPU:** suitable in principle for a modest LoRaWAN pilot and lightweight inference.
- **Before promising production capacity,** benchmark the actual node count, traffic, database retention and AI model latency.
- **AI runtimes:** the CPU has AVX but no AVX2 or FMA (verified), and many prebuilt AI runtime binaries assume AVX2. Validate AI runtime compatibility before planning local AI. Native ChirpStack packaging alone says nothing about AI runtime support.

## Local verification

Done on 2026-12-03, read-only. The commands used were:

```bash
lscpu; grep -m1 '^flags' /proc/cpuinfo
free -h; grep -E '^(MemTotal|SwapTotal):' /proc/meminfo
lsblk -d -b -o NAME,SIZE,ROTA,TRAN,MODEL; lsblk -o NAME,SIZE,TYPE,FSTYPE,MOUNTPOINTS; df -hT /
cat /etc/os-release /etc/debian_version; uname -r
cat /sys/class/dmi/id/{board_vendor,board_name,bios_version,bios_date}
```

- **Network details:** only the link state, type and speed were read from `/sys/class/net`. `ip -br link` was not used, because it prints MAC addresses.
- **Keep out of Git:** MAC addresses, serial numbers, passwords, network addresses and credentials.
- **Do not treat this inventory as permission to overwrite a disk.** Back up any needed data before reinstalling.

## Official sources

- Intel NUC kit: https://www.intel.com/content/www/us/en/products/sku/74483/intel-nuc-kit-dc53427hye/specifications.html
- Debian download: https://www.debian.org/download
- ChirpStack native quickstart: https://www.chirpstack.io/docs/getting-started/debian-ubuntu.html
- ChirpStack binaries: https://www.chirpstack.io/docs/chirpstack/downloads.html
- ChirpStack requirements: https://www.chirpstack.io/docs/chirpstack/requirements.html

**Status (2026-12-03):**
- Hardware inventory and operating system verified on the running system.
- Native ChirpStack stack installed and operational. It is **PARTIAL** because of the owner-approved default-password exception.
- Pending: SSD SMART health, a planned reboot test, the power-loss setting, and performance benchmarks.
- Status and next steps: [FOREST_SERVER_STATUS_AND_ROADMAP.md](FOREST_SERVER_STATUS_AND_ROADMAP.md).
