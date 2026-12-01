#!/usr/bin/env bash
set -euo pipefail
umask 077

# This launcher never writes to a block device. It starts an interactive
# Claude Code session outside the research checkout.
if [[ $EUID -eq 0 ]]; then
  echo "Run this launcher as your normal user, not root." >&2
  exit 1
fi
if [[ ! -t 0 || ! -t 1 ]]; then
  echo "A real interactive terminal is required." >&2
  exit 1
fi
if [[ $# -ne 3 ]]; then
  echo "Usage: bash run.sh EXPECTED_LABEL EXPECTED_MODEL EXPECTED_SIZE" >&2
  exit 2
fi
command -v claude >/dev/null || {
  echo "Claude Code CLI is missing. Install/authenticate it through the official setup first." >&2
  exit 1
}
claude --version
help="$(claude --help)"
if ! grep -q -- '--permission-mode' <<< "$help"; then
  echo "This Claude CLI does not advertise --permission-mode. Stop; do not fall back to bypass." >&2
  exit 1
fi

base="$HOME/.local/state/debian-usb-installer"
mkdir -p "$base"
workspace="$(mktemp -d "$base/run-XXXXXXXX")"
cd "$workspace"
printf 'Expected existing volume label: %s\nExpected model: %s\nExpected lsblk size: %s\n' "$1" "$2" "$3" > TARGET_HINTS.txt
cat > MISSION.md <<'MISSION'
# Forest Internet / Debian installer USB preparation

Execute this task interactively; do not just describe instructions. This is
preparation of removable Debian installation media for an amd64 Intel NUC.
It is NOT authorization to install on the NUC or modify the current host OS.
Use the official Debian 13 stable (Trixie) amd64 netinst hybrid ISO, latest
verified point release. A wired network will be needed during later netinst.
Work only in this isolated directory. TARGET_HINTS.txt contains local hints
for the expendable USB, not permission to assume a device name.

## Gate A - read-only inventory
- Verify Linux host and required tools; list whole disks and partitions with
  lsblk (including byte size, model, transport, removable, serial, mountpoints).
- Identify exactly one USB whole disk matching ALL label, model, size hints.
  Check the existing partition, persistent /dev/disk/by-id/usb-* path (whole
  disk, never a -part symlink), realpath, size, major:minor and serial where
  available. If ambiguous or stable identity unavailable, stop and ask the
  human to unplug/replug ONLY the intended USB and repeat read-only discovery.
- Trace root, EFI, swap, mounted filesystems and active holders to their
  parent disks. Protect every other disk, including all external HDDs.
  Do not unmount, probe destructively, or write any other disk.
- Do not use a remembered /dev/sdX name as authorization.

## Gate B - authentic ISO
- Start from https://www.debian.org/download and
  https://www.debian.org/CD/verify . Locate current Debian 13 amd64 netinst ISO
  and signed SHA512SUMS from the same official release directory. Download ISO,
  SHA512SUMS and SHA512SUMS.sign into this workspace, not the USB.
- Verify OpenPGP signature with a trusted Debian CD release signing key.
  Use an isolated temporary GnuPG home or Debian role keyring. Independently
  match the full primary fingerprint to the official Debian authenticity
  page; reject unknown, testing-only, expired or revoked keys, bad signatures
  or unavailable trustworthy verification. Do not rely on short key IDs or
  simply a keyserver saying "Good signature".
- Select exactly the checksum line for the downloaded ISO, verify SHA512,
  and record version, URL, file length, signature/fingerprint and hash.
  Check that it is the amd64 installer and fits the confirmed target.
  Stop on any failure. Do not run downloaded scripts.

## Gate C - irreversible operation requires direct human approval
- Show confirmed whole-disk path, persistent by-id, capacity and existing
  volume label to the human locally; explain ALL existing USB contents will
  be lost. Explicitly ask for confirmation of that exact USB. Do not treat
  generic consent, auto permission mode, or sudo authentication as consent.
- Prepare a small local Bash helper for the HUMAN to run in a real terminal.
  It must use strict shell error handling and an interactive /dev/tty typed
  confirmation of the persistent target path. It must refuse non-tty use,
  re-resolve and re-check stable device identity, size, transport, expected
  label and model, and verify that no system filesystem, swap, or active
  holder is on that disk. Require the exact approved ISO checksum again.
  Validate BEFORE and after unmounting only the confirmed target partitions.
  If any check changes or fails, abort. No wildcard device commands, no
  formatting, no wipefs or partition-table editing, no other disk writes.
- Present the helper for human inspection and give ONE exact terminal
  command to run it. Do not execute the destructive helper from the Claude
  Bash tool or supply its confirmation yourself. The human must enter sudo
  credentials directly in the terminal if needed; never ask for passwords
  in chat or store them. Do not change sudoers, permissions, policy or
  security settings. If authorization or privilege is unavailable, stop.
- Inside the reviewed helper, after these checks and typed consent, write
  only the verified hybrid ISO to the entire confirmed USB disk using
  Debian's documented raw-image method (e.g. dd with progress and fsync).
  The destination is the verified by-id whole disk, not a partition.
  Check exit status and flush. Never install to the host or reboot.

## Gate D - verification and safe removal
- Verify exact ISO-length read-back from the confirmed USB, preferably in
  the reviewed helper after flushing writes and refreshing the kernel's
  view; use a byte-limited read and SHA512 with pipefail. Compare to the
  authenticated ISO SHA512. Do not hash the entire larger drive. Do not
  declare success unless the full ISO byte count and hash agree.
- Inspect partition/boot structure read-only, including EFI boot image
  or EFI/BOOT/BOOTX64.EFI as applicable; do not mount read-write or alter
  the image. Compare non-target disk inventory and mount status to preflight.
- Safely unmount any target-only auto-mounted volumes and flush. Physical
  boot testing on the intended NUC is a separate task, pending approval.
  Do not reboot or change the current system or NUC.

## Deliverables and privacy
- Continue with local verification after the human runs the helper; inspect
  its actual results rather than assuming success. Record failures honestly.
- Write VERIFICATION_REPORT.md locally with ISO version, source, size,
  fingerprint, SHA512, USB identification and write/read-back outcomes,
  boot structure checks and actual boot status.
- Print DEBIAN_USB_VERIFIED_OK ONLY after authentic ISO, human-authorized
  write, full byte-count and matching read-back checks succeed. State
  physical boot test pending unless actually observed.
- No upload or git push from this workspace. Keep serials, private paths,
  logs and credentials local; no research datasets, no unrelated files.
- Remain interactive with auto permission mode; no headless execution,
  bypass, allow-all rules, changing global settings or permission escalation.
  If auto mode is unavailable or blocked by policy, stop rather than switch
  to a less restrictive mode.
- Summarize progress and final results in Persian.
MISSION

printf 'Mission workspace: %s\n' "$workspace"
printf 'Starting Claude Code in interactive auto permission mode.\n'
exec claude --permission-mode auto 'Read MISSION.md and TARGET_HINTS.txt in this directory. Execute the complete mission step by step, with its strict human-confirmation gate for the destructive USB write. Confirm auto permission mode is active; stop if unavailable. Respond in Persian.'
