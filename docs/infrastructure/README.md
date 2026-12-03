# Infrastructure Documentation: Forest Internet Local Server

These documents cover the local server for the Forest Internet / Birdhouse project. They are a separate track from the TinyML model work described in the [repository README](../../README.md) and the [project status](../PROJECT_STATUS_AND_NEXT_STEP.md).

| Document | Purpose | Status |
|---|---|---|
| [FOREST_SERVER_STATUS_AND_ROADMAP.md](FOREST_SERVER_STATUS_AND_ROADMAP.md) | What is completed and what is pending: reboot verification, gateway, sensors, data acquisition, local AI | 2026-12-03 |
| [MINI_PC_NUC_DC53427HYE.md](MINI_PC_NUC_DC53427HYE.md) | Hardware and operating-system inventory of the Intel NUC | Verified on the running system, 2026-12-03 |
| [debian_usb_20261201/VERIFICATION_REPORT.md](debian_usb_20261201/VERIFICATION_REPORT.md) | Verification of the Debian 13.8 installer USB | `DEBIAN_USB_VERIFIED_OK` |
| [chirpstack_native_20261203/INSTALLATION_REPORT.md](chirpstack_native_20261203/INSTALLATION_REPORT.md) | Native ChirpStack v4 installation: versions, architecture, procedure, configuration, validation, issues, security exception | **PARTIAL** (owner-approved default-password exception) |
| [chirpstack_native_20261203/OPERATIONS_GUIDE.md](chirpstack_native_20261203/OPERATIONS_GUIDE.md) | Startup after power-on, local and SSH-tunnel dashboard access, service management, troubleshooting, SSH reconnection, backup and recovery | Each procedure is marked tested or documented only |
| [tools/claude/chirpstack_native_20261203/](../../tools/claude/chirpstack_native_20261203/) | Mission text, launcher, and the five executed installation scripts with `SHA256SUMS` | Byte-identical to the executed copies |

Publication rule: no network addresses, MAC or serial numbers, SSH fingerprints, socket paths, home-directory paths, passwords, secrets or raw logs.
