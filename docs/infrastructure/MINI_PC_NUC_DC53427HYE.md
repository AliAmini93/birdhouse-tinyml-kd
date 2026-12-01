# Forest Internet local server — Intel NUC DC53427HYE

Recorded 2026-12-01. Owner supplied a photograph of the underside label identifying the mini-PC intended for the local Forest Internet server. The photo and unique serial identifiers are not included. No installation, hardware changes, or benchmark has been performed.

## Hardware inventory

| Field | Value | Evidence |
|---|---|---|
| Product | Intel NUC DC53427HYE | Owner label photograph |
| Manufacture date | June 2013 | Owner label photograph |
| DC input rating | 19 V, 3.42 A | Owner label photograph |
| CPU | Intel Core i5-3427U, Ivy Bridge, x86-64/amd64, 2 cores/4 threads, 1.8 GHz base, 2.8 GHz turbo, 3 MB cache, 17 W TDP | Intel kit specification; installed CPU not independently probed |
| Memory capability | Two DDR3-1333/1600 1.5 V SO-DIMM slots, up to 16 GB | Intel kit specification |
| Installed RAM | UNKNOWN | Verify on the physical machine |
| Internal storage capability | One mSATA SSD | Intel kit specification |
| Installed SSD capacity/health | UNKNOWN | Verify on the physical machine |
| Networking | Gigabit Ethernet; optional wireless via expansion, no integrated Wi-Fi/Bluetooth | Intel kit specification |
| USB | One external USB 3.0 and two external USB 2.0; two internal USB 2.0 | Intel kit specification |
| Graphics | Intel HD Graphics 4000 | CPU specification |
| Product status | Discontinued | Intel kit specification |

The 65 W approximate adapter rating is not a measurement of idle/operating consumption.

## OS and server stack

The meeting on 2026-09-10 with Prof. Rytis agreed on a lightweight Debian system; no release was specified (see [transcript](../../meetings/2026-09-10_rytis/transcript.md#L165-L177)). Proposed implementation: Debian 13 stable (Trixie), amd64 netinst, no desktop, SSH server and standard system utilities. Verify hardware boot, storage, network and package dependencies on the actual machine.

ChirpStack officially supports native Debian/Ubuntu APT installation on amd64; Docker is not required. Proposed single-machine stack: ChirpStack 4.x PostgreSQL build, PostgreSQL, Redis (or Valkey if selected deliberately), Mosquitto MQTT broker, systemd services. Install ChirpStack Gateway Bridge locally only if required by the gateway forwarding arrangement; coordinate with IoT team. Use EU868 region for Lithuanian deployment, subject to project gateway configuration. ChirpStack web UI normally listens on TCP 8080; restrict access to trusted networks, set non-default credentials and keep database/MQTT services private. Raw audio/video transferred separately over appropriate higher-bandwidth links is not assumed to be carried by LoRaWAN.

Data flow: sensor nodes -> gateway -> MQTT/Gateway Bridge as appropriate -> ChirpStack -> application data ingestion / project database -> local AI / web UI. The mini-PC is distinct from the Grove Vision AI V1 node.

Practical sizing estimate (not a vendor minimum or measured capacity): 4 GB RAM may suffice for a small pilot without heavy inference; 8 GB preferred, 16 GB beneficial if running additional database/AI workloads. Prefer a healthy SSD with sufficient free capacity; 128 GB or more is a reasonable starting target, depending on retention. CPU is suitable in principle for a modest LoRaWAN pilot and lightweight inference; benchmark actual node count, traffic, database retention and AI model latency before promising production capacity. Old CPU lacks AVX2, so validate future AI runtime compatibility; native ChirpStack packaging alone does not establish AI runtime support.

## Local verification (after Debian boot; read-only)

```bash
lscpu
free -h
lsblk -o NAME,SIZE,TYPE,MODEL
cat /etc/os-release
ip -br link
```

Record aggregate RAM, storage, CPU and OS details here after inspection. Keep MAC addresses, serials, passwords, private IPs and credentials out of Git. Do not treat this inventory as authorization to overwrite an existing disk; back up required data before installation.

## Official sources

- Intel NUC kit: https://www.intel.com/content/www/us/en/products/sku/74483/intel-nuc-kit-dc53427hye/specifications.html
- Debian download: https://www.debian.org/download
- ChirpStack native quickstart: https://www.chirpstack.io/docs/getting-started/debian-ubuntu.html
- ChirpStack binaries: https://www.chirpstack.io/docs/chirpstack/downloads.html
- ChirpStack requirements: https://www.chirpstack.io/docs/chirpstack/requirements.html

Status: inventory recorded, OS/native service installation and actual performance pending.
