# Debian 13 Installer USB: Verification Report

Purpose: removable Debian installation media for an amd64 Intel NUC.
Report date: 2026-12-01. Sanitized: serial numbers, user names and private paths are redacted.

**Result: DEBIAN_USB_VERIFIED_OK**. The ISO is authentic, the human authorized the write, and the full read-back matched (byte count and SHA512).
**Physical boot status: NOT TESTED.** The boot test on the NUC is a separate task and still needs approval.

## 1. ISO identity and authenticity (Gate B)

| Item | Value |
|---|---|
| Release | Debian GNU/Linux 13.8.0 "Trixie", Official amd64 NETINST with firmware (build 20261121-09:46, from `/.disk/info`) |
| File | `debian-13.8.0-amd64-netinst.iso` |
| Source URL | `https://cdimage.debian.org/debian-cd/current/amd64/iso-cd/debian-13.8.0-amd64-netinst.iso` (HTTPS only, redirected to an official cdimage mirror) |
| Discovered via | `https://www.debian.org/download` (lists 13.8.0 as the current netinst) |
| Size | 794,820,608 bytes (1,552,384 × 512-byte sectors) |
| SHA512 | `825d85a068532854f81c2d99a1890d8dfa969beeafd2ace976d86fb22ca5a3b0e4012f8b681682e668db3b883bd5f4e3dcdbdb2685f945a27aef0230558eaadb` |
| Checksum source | `SHA512SUMS` and `SHA512SUMS.sign` from the same official release directory |
| Checksum line | Exactly one line for this filename. `sha512sum -c --strict` reported OK |
| Signature | Good signature; VALIDSIG made 2026-11-21 |
| Signing key (primary fpr) | `DF9B 9C49 EAA9 2984 3258  9D76 DA87 E80D 6294 BE9B`, "Debian CD signing key" |

How the key was verified:
- GnuPG ran in an isolated temporary home directory. The key came from `https://www.debian.org/CD/key-DA87E80D6294BE9B.txt`.
- The full primary fingerprint was matched against the official page `https://www.debian.org/CD/verify`. It was also cross-checked against `keyring.debian.org`. Short key IDs were not relied on.
- The key has no expiry and no revocation.
- The key is not the testing-only key (`F41D 3034 …`).
- GnuPG printed an "uncertified key" warning. This is expected in an empty keyring. Trust comes from the independent fingerprint match above.

ISO contents and boot structure (inspected read-only with xorriso, sfdisk, blkid and 7z on the local file):
- **amd64 installer.** Contains `/install.amd/vmlinuz` and `/install.amd/initrd.gz`.
- **Fits the target.** The ISO is 794,820,608 bytes; the USB is 8,100,249,600 bytes.
- **Boot records.** El Torito with BIOS (`/isolinux/isolinux.bin`) and UEFI (`/boot/grub/efi.img`) entries. The system area is MBR isohybrid with GPT and APM.
- **MBR partitions.**
  - p1: boot flag set, start sector 0, 1,552,384 sectors.
  - p2: type `0xEF`, start sector 4116, 7,360 sectors. This is `/boot/grub/efi.img`.
- **EFI image.** `efi.img` is FAT12 and contains:
  - `efi/boot/bootx64.efi` (1,036,152 bytes)
  - `efi/boot/grubx64.efi`
  - `efi/debian/grub.cfg`
- **ISO9660 filesystem.** `/EFI/boot/bootx64.efi` is also present here.
- No downloaded scripts were executed.

## 2. Target USB identification (Gate A)

| Item | Value |
|---|---|
| Device | Sony "Storage Media", USB transport, removable |
| Capacity | 8,100,249,600 bytes (lsblk 7.5G) |
| Persistent path | `/dev/disk/by-id/usb-Sony_Storage_Media_<serial-redacted>-0:0` (whole disk, not a `-part` link) |
| Kernel name at write time | `/dev/sdb`, major:minor 8:16 (used for consistency checks only, not as authorization) |
| Prior contents | One vfat partition labelled `LINUX MINT` (an old Linux Mint live image), MBR/dos table |
| Hint match | Label, model and size all matched `TARGET_HINTS.txt`. It was the only USB disk that matched |

Protected disks were traced and left untouched:
- Internal NVMe SSD (1 TB): holds `/` (ext4), `/boot/efi` (vfat) and the swap file `/swap.img` (on `/`).
- External 2 TB USB HDD: holds one ext4 data volume.

## 3. Human authorization and write (Gate C)

- The human explicitly confirmed this exact USB in the session after seeing its whole-disk path, persistent path, capacity and label, and after being told that all of its contents would be lost.
- The reviewed helper is `write_debian_usb.sh` (SHA256 `34e7a72cc4903b62ea101bdc4220eb5cfd59fa973591ffcad2b6aa00719dff93`). Its hash was re-checked after the run and had not changed.
- The human ran the helper in a real terminal with sudo, passing the approved SHA512 on the command line. The agent did not execute it.

Helper run attempts:

| Attempt | Time (UTC) | Outcome |
|---|---|---|
| 1 | 15:38:06–15:39 | **ABORTED** at the `unmount-target` stage. `umount` exited with 32, most likely because the volume was busy. The abort came **before** the write stage, so nothing was written. |
| 2 | 15:43:23–15:46:18 | **Success.** Details below. |

Attempt 2 details:
- The ISO was re-hashed and matched. The signed `SHA512SUMS` line matched.
- The typed `/dev/tty` confirmation of the persistent path matched.
- Validations passed at `pre-unmount` (twice), `post-unmount` and `post-write`. Each one checked:
  - identity: whole disk, 8:16, size, usb, removable, vendor/model/serial
  - the expected single partition with the expected label
  - no holders
  - no system filesystem, swap or ISO on the target
- Only the target partition was unmounted.
- Write command: `dd if=<ISO> of=<by-id whole disk> bs=4M conv=fsync status=progress`. Exit status 0. 794,820,608 bytes written.
- Afterwards: `sync` and `blockdev --flushbufs`.
- Nothing was formatted. There was no wipefs, no partition-table editing, no wildcard device command, and no write to any other disk.

## 4. Read-back and post-write checks (Gate D)

| Check | Result |
|---|---|
| Read-back method | `dd iflag=direct,count_bytes count=794820608` from the by-id whole disk, piped through `sha512sum` with pipefail |
| Bytes read | 794,820,608. **Matches** the ISO length |
| Read-back SHA512 | `825d85a0…558eaadb` (all 128 hex digits recorded locally). **Matches** the authenticated ISO SHA512 |
| Whole drive hashed? | No. The read was limited to the ISO length |
| Partition table on USB (helper `fdisk -l`) | dos, disk id `0x05851a77`. p1: boot flag, sectors 0–1,552,383, type 0. p2: sectors 4116–11475, type `ef` (EFI). Identical to the ISO |
| Kernel/udev view of USB | iso9660 UUID `2026-11-21-09-49-59-00`, label `Debian 13.8.0 amd64 n`, PT UUID `05851a77`. p2 is vfat/FAT12 with type 0xEF. All of these equal the probe of the ISO file |
| EFI boot path | `EFI/BOOT/BOOTX64.EFI` is present both in the EFI system partition image and in the ISO9660 tree. Because the USB's first 794,820,608 bytes are byte-identical (verified by the hash), these files are on the USB |
| Target mounts after write | None. Nothing was auto-mounted. No holders. `sync` was run |
| Non-target inventory vs preflight | **Identical.** Same disks, sizes, models, partitions, mount points and swap |
| Host changes | None. Nothing was installed and the machine was not rebooted. No settings, sudoers or permissions were changed |

Limitation: the agent session has no raw read access to the block device (it is not in the `disk` group) and did not use sudo. So the agent did not repeat the device read-back itself. The authoritative read-back is the one inside the reviewed helper, as MISSION.md prefers. The agent checked the helper's actual result file and inspected the USB through the kernel/udev metadata, which it can read without privileges.

## 5. Status

- Authentic ISO: **PASS**
- Human-authorized write: **PASS** (attempt 2; attempt 1 aborted safely before writing)
- Full byte count and SHA512 read-back: **PASS**
- Boot structure (MBR/EFI/El Torito): **PASS** (read-only inspection)
- Other disks unchanged: **PASS**
- **Physical boot on the Intel NUC: PENDING.** Not observed; this is a separate task that needs approval. The later netinst will need a wired network connection.

Local-only artifacts are kept in the workspace and were not uploaded:
- the ISO
- `SHA512SUMS` and `SHA512SUMS.sign`
- the key files
- `preflight_inventory.txt`
- `helper_result_*.txt` (these contain unredacted identifiers)
- `write_debian_usb.sh`
