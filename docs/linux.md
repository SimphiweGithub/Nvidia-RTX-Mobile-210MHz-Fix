# NVIDIA RTX Mobile 210 MHz Fix on Linux

**Native Linux port (`v3.2.1` — diagnosis, verified offline payload builder,
auto-discovered in-memory `apply` / `rollback` via `nvbios`, and lightweight GTK3 GUI).**
The Linux binaries identify the GPU, report power anomalies and active override
state, generate verified `<= 512 KiB` offline VBIOS payloads (`build-offline`),
and orchestrate reversible in-memory loading and rollback via
[nvidia-linux-vbios-vix-loader](https://github.com/Panchovix/nvidia-linux-vbios-vix-loader)
(`apply`, `rollback`, `check-reapply`, and interactive menu options `1`, `2`, `3`, `6`).
Windows Task Scheduler thermal watchdog commands (`enable-guard`, `disable-guard`,
`guard-loop`) remain Windows-only; native GPU firmware/driver thermal protection
stays active on Linux. Do not flash generated images to GPU SPI storage, and do
not use the historical Windows scripts or example ROMs on your laptop.
See [Phase 2](linux-phase-2-recovery.md) for the raw idle measurements,
source-event tests and driver audit.

## Supported Linux Distributions & Build

### Compatibility

- **CLI tools (`diagnose`, `build-offline`, `ab-clean-curve`):** Work on **any `x86_64` Linux distribution** with `gcc` and `make` (`python3` for tests). Verified on Fedora 45 (GCC 16) and Ubuntu CI (GCC 15).
- **In-memory `apply` / `rollback` (via `nvidia-linux-vbios-vix-loader` / `nvbios`):**
  - **Fedora / Nobara:** `dnf5` / `dnf4`, `dracut`, `fedora-bls` *(live-verified on Fedora 45 with Secure Boot & SELinux enabled)*
  - **Ubuntu / Debian / Pop!_OS / Linux Mint:** `apt`, `initramfs-tools`, `grub` / `systemd-boot`
  - **Arch / CachyOS / EndeavourOS / Manjaro:** `pacman`, `mkinitcpio`, `grub` / `systemd-boot` / `uki`
- **Requirements for live `apply`:**
  1. **NVIDIA Open Kernel Module (`nvidia-open`, `615.x` / `620.x+`)** — the closed-source proprietary module cannot be patched to accept an in-memory GSP VBIOS override.
  2. **Supported GPU (`RTX 40` Ada, `RTX 30` Ampere, `RTX 20` / `GTX 1650–1660 Ti` Turing Mobile)** + **full stock VBIOS dump** (`~560–660 KiB`, not Linux `sysfs rom`).
  3. **Standard (non-immutable) `x86_64` Linux** (immutable OS images such as Silverblue/Bazzite/SteamOS are not directly supported).

### Quick Start (GUI or 1-Command CLI)

1. Download `rtx-mobile-210mhz-fix-linux-x86_64.tar.gz` from [Releases](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/releases/latest) (or build with `make` below).
2. **GUI:** Run `./nv-210mhz-gui` (uses system `libgtk-3.so.0`, zero extra dependencies) — click **Apply Fix...**, pick your stock `.rom`/`.bin` dump, and authenticate via `pkexec`.
3. **CLI:** `nv-210mhz-fix apply --vbios <stock.bin>` automatically detects your `nvidia-open` source (`/usr/src/nvidia*`, `/var/lib/dkms/nvidia*`) and Secure Boot MOK keys (Fedora `/etc/pki/akmods/` & Ubuntu `/var/lib/shim-signed/mok/`) — you only need `--driver-source` if yours is in a custom path.

### Install prerequisites & build

```bash
# Fedora / Nobara
sudo dnf install gcc make glibc-devel python3

# Ubuntu / Debian / Pop!_OS / Mint
sudo apt install gcc make libc6-dev python3

# Arch / CachyOS / EndeavourOS
sudo pacman -S gcc make python
```

Then from the repository root:

```bash
make
make test
# Or run the full verification script (mirrors Windows build.ps1 + gcc -fanalyzer):
./nv-210mhz-toolkit/build_linux.sh
# Optional system-wide install / removal (/usr/local/bin):
sudo make install
sudo make uninstall
```

Alternatively, download the prebuilt portable tarball
`rtx-mobile-210mhz-fix-linux-x86_64.tar.gz` (built on `ubuntu-22.04` / `glibc 2.35`
for forward compatibility across Fedora, CachyOS/Arch, Ubuntu 22.04+, Debian 12+,
and derivatives) and verify it with `sha256sum -c SHA256SUMS.txt`.

Python runs tests only. On an existing Fedora RPM Fusion driver installation,
check `rpm -q xorg-x11-drv-nvidia-cuda-libs` for NVML and
`rpm -q xorg-x11-drv-nvidia-cuda` for optional `nvidia-smi`.
Diagnosis and offline builds need no CUDA toolkit, X11, root access, or
background service. Do not disable Secure Boot or SELinux.

```fish
./build/nv-210mhz-fix
./build/nv-210mhz-fix diagnose
./build/nv-210mhz-fix diagnose --report
```

The first command opens the original menu. Use 1 for diagnosis or Q to exit.
`report` aliases `diagnose --report`. Review the Markdown for personal details
before sharing. Diagnosis returns 0 for a uniquely identified GPU even when
some measurements are unavailable. Missing or ambiguous hardware returns 1.
A family match does not establish that an override would be safe.

The tool checks PCI identity and runtime power state before using NVML. It
skips inactive or unknown states. Polling an active GPU may delay suspension.
If values are unavailable, check the binding with `lspci -nnk`, the userspace
driver version and device access. A sandbox can hide NVIDIA device nodes.
Use the host terminal, without sudo. The program refuses ambiguous NVIDIA
display devices and MPS locality enumeration.

## Reading the results & verified Linux hardware recovery

On a hybrid AMD/RTX 3060 Legion 5 Pro 16ACH6H (`82JQ`, BIOS `GKCN65WW`,
`10DE:2560`, Subsys `17AA:3A80`, VBIOS `94.06.13.40.81`), Fedora 45 (kernel
`7.3.7-300.fc45.x86_64`, Secure Boot Enabled, SELinux Enforcing) and RPM Fusion
`nvidia-open 620.73.04`:

- **Before override (stock driver):** Both `nvidia-smi` and `nv-210mhz-fix`
  reported **752.67 W** frozen at idle, `P8`, `210 / 405 MHz`, `SW Power Cap: ACTIVE`,
  and `55 / 80 / 130 W` enforced/default/max limits (plus Linux AC vs NVML Battery
  disagreement after suspend/resume).
- **After in-memory `v2.1` override (`vix-loader` + MOK-signed `nvidia-open 620.73.04`
  in a separate GRUB BLS entry, Secure Boot & SELinux still enabled):**
  - **Idle:** `10.60–10.94 W`, `SW Power Cap: Not Active` (`0x1`), `AC / AC` agreement,
    `80 W` enforced (`balanced`) / `115 W` enforced (`performance`), `36–40 °C`.
  - **4-engine verification (`balanced` 95 W → `performance` 130 W):**
    - **3D Shaders (Headless EGL + OpenGL ES 3.2, 1080p Raymarching, 8 s):**
      `1,586.1 FPS` (`1,665 MHz`, `96.0 W`, `47.3 °C`) →
      **`1,760.6 FPS`** (**`1,837 MHz`**, peak `1,875 MHz`, **`131.7 W`**, `49.7 °C`).
    - **VRAM Bandwidth & Integrity (1.5 GiB GDDR6 CUDA STREAM Triad, 5 s):**
      `321.5 GB/s` → **`321.7 GB/s`** (`95.7%` of `336 GB/s` theoretical peak,
      `7,001 MHz`, **`0 / 8,192` integrity errors**).
    - **Hardware Video Engine (FFmpeg NVENC 4K60):**
      HEVC `79.6 → 82.5 FPS` (`1.49×`), H.264 `86.9 → 89.0 FPS` (`1.63×`) at `1,987 MHz`, `45 °C`.
    - **Sustained 25-second Full-Load Stability (CUDA FP32 FMA):**
      `9.77 TFLOPS` (`1,545 MHz`, `94 W`, `53.0 °C`) →
      **`11.07 TFLOPS`** (**`1,747 MHz`**, peak `1,807 MHz`, **`128.9–130.1 W`** sustained
      full factory TGP, peak **`56.2 °C`**), clean cooldown back to `P8 / 210 MHz / 11.6 W`
      within 4 s, **0 `NVRM: Xid` errors**, **0 thermal/HW slowdown flags**.

Check the adapter rating and compare both power-source fields during normal
use. A clock of 210 MHz at idle can be normal. Confirm demand on the discrete
GPU and compare measurements before, during and after usual activity.
Stop if thermal or external brake events appear. See the
[validation procedure and evidence](linux-port-analysis.md) before drawing
conclusions.

## Opt-in Linux workflow (`build-offline`, `apply`, `rollback`)

`nv-210mhz-fix` never flashes GPU SPI storage and always preserves your
distribution's stock GRUB boot entry as an immediate fallback. A Btrfs snapshot
alone cannot restore running GPU firmware.

### 1. Generating a verified offline payload (`build-offline`)

`build-offline [--static-6w] [--msvdd-weight <pct>] [--nvvdd-weight <pct>] <stock.bin> <patched.bin>`
reads a user-supplied regular VBIOS file (up to 64 MiB; symlinks, FIFOs,
devices, `/sys`, `/proc` and in-place overwrites are refused), applies the
v2.2.0 `Live Silicon Telemetry` patch (or `--static-6w` fallback), strips the
EFI GOP gap and duplicate Bank 1 to `<= 512 KiB`, verifies that the result has
exactly one matching NVIDIA legacy PCIR image with a valid 8-bit checksum
(matching `nvidia-linux-vbios-vix-loader`'s `payload.py` /
`kgspVbiosOverrideFindLegacy` contract), and writes `<patched.bin>` atomically.

```fish
./build/nv-210mhz-fix build-offline ./stock-vbios-backup.bin ./gpu0-patched.bin
```

> **Note on dumping stock VBIOS on Linux:** `/sys/bus/pci/devices/<bdf>/rom`
> on Ampere mobile GPUs exposes only the first ~154 KiB (Legacy + EFI GOP up to
> `PCIR.indicator = 0x80`) and truncates the NVIDIA power tables that follow EFI
> GOP. Obtain your full stock VBIOS dump (~560–610 KiB) from Windows NVAPI
> (`nv-210mhz-fix` backup), GPU-Z, or `nvflash --save` for your exact GPU.

> **Hardware safety warning:** Like the Windows toolkit, the generated image
> attenuates `class-5` external current-sense feedback (`4096 -> 32`) and
> estimates TGP from on-die silicon rails (`1.00×const + 1.25×MSVDD + 1.50×NVVDD`
> on Ampere, or `1.00×const + 1.60×NVVDD` on Turing). It does **not** restore
> original input-rail current sensing or replace component-level board repair.
> **Never flash this file to the GPU's SPI chip.**

### 2. Applying & rolling back in memory via `nvbios` (`apply` / `rollback`)

Stock Linux `nvidia-open` does not populate `vbiosOverrideArgs`, so in-memory
loading delegates module patching, Secure Boot MOK signing, initramfs packaging
and separate GRUB BLS boot entry creation to
[Panchovix/nvidia-linux-vbios-vix-loader](https://github.com/Panchovix/nvidia-linux-vbios-vix-loader) (`nvbios`):

```fish
# 1) Preview safely without root (verifies hardware gates, PCI VID:DID match,
#    patches & verifies the VBIOS payload, and prints the exact nvbios commands):
./build/nv-210mhz-fix apply \
  --vbios ./stock-vbios-backup.bin \
  --driver-source ./open-gpu-kernel-modules-620.73.04 \
  --allow-non-dell --enable-hooks --dry-run

# 2) Stage & build the separate GRUB '(VBIOS override)' entry (requires root):
sudo ./build/nv-210mhz-fix apply \
  --vbios ./stock-vbios-backup.bin \
  --driver-source ./open-gpu-kernel-modules-620.73.04 \
  --signing-key /etc/nvidia-vbios/signing/mok.priv \
  --signing-cert /etc/nvidia-vbios/signing/mok.der \
  --allow-non-dell --enable-hooks

# 3) Check live override + nvbios status after rebooting into '(VBIOS override)':
./build/nv-210mhz-fix diagnose --report
sudo ./build/nv-210mhz-fix check-reapply

# 4) Roll back at any time (restores normal boot entry; add --uninstall for full removal):
sudo ./build/nv-210mhz-fix rollback
```

Interactive menu options `2` (`v2.2 Live Telemetry`), `6` (`v1 Static 6W`), and
`3` (`Rollback`) walk through the same flow (and automatically run `--dry-run`
when started without root).

**Fedora Secure Boot & `vix-loader` practical notes:**
- **MOK key permissions:** `vix-loader` requires a root-only `0600` non-symlink
  private key. Fedora's `/etc/pki/akmods/private/private_key.priv` is `0640 root:akmods`
  (and symlinked). Copy the enrolled `akmods` keypair to `/etc/nvidia-vbios/signing/mok.{priv,der}`
  with `0600`/`0644` `root:root` instead of changing `/etc/pki/akmods/` permissions.
- **`mokutil --test-key` exit code (`vix-loader` `0.1.9–0.1.10`):** `mokutil --test-key <cert>`
  reports `"is already enrolled"` with exit code `1` on `mokutil <= 0.7.2` and exit
  code `0` on `mokutil >= 0.7.3`. If `nvbios system reconcile` reports
  `Secure Boot signing certificate is not enrolled` despite `mokutil --test-key`
  saying `is already enrolled`, update `nvidia-linux-vbios-vix-loader` to a release
  with the cross-version `mokutil` check in `nvidia_vbios/lifecycle/system.py`.
- **DNF5/Akmods deadlock & `modinfo` permissions (`vix-loader` `0.1.9–0.1.10`):**
  Upstream `vix-loader 0.1.9–0.1.10` omits `--defer` in `/etc/dnf/libdnf5-plugins/actions.d/nvidia-vbios.actions`
  and `/etc/dnf/plugins/post-transaction-actions.d/nvidia-vbios.action` (causing a
  circular wait between DNF, Akmods, and `nvidia-vbios-reconcile.service` on Fedora
  updates) and runs `depmod` under `UMask=0077` (creating `0600` module indexes that
  break unprivileged `modinfo nvidia`). After `apply --enable-hooks`, `nv-210mhz-fix`
  performs a **read-only** check and prints a warning if a legacy DNF hook without
  `--defer` is present. Do **not** manually edit `vix-loader`-owned trigger files
  (doing so invalidates `owned.json` and blocks `rollback` / future `vix-loader`
  upgrades); upgrade `nvidia-linux-vbios-vix-loader` instead.
- **Automatic kernel & NVIDIA driver updates (`auto_source` & `driver-drift`):**
  Install `libdnf5-plugin-actions` on Fedora before enabling hooks (`--enable-hooks`).
  On packaged distributions (`rpm`, `deb`, `pacman`), `vix-loader` enables `auto_source`
  by default: after a compatible 3-part NVIDIA driver upgrade (for example `620.73.04`
  → `620.85.02`), `nvidia-vbios-reconcile.service` detects `driver-drift`, downloads
  the matching upstream `open-gpu-kernel-modules` release tag, cross-checks `kernel-open/`
  file-for-file against the distro's packaged source when one is locally installed
  (otherwise recording `"unavailable"`), rebuilds and MOK-signs the override, and
  updates the `(VBIOS override)` boot entry. If the system is offline during the
  update, `driver-drift` parks the override on an existing matching normal boot entry
  when available and `nvidia-vbios-reconcile.timer` retries automatically.
- **Recovering manually from an NVML / driver version mismatch:**
  If `nv-210mhz-fix diagnose` reports `NVML/driver version mismatch (18)`:
  - **Without an active override (stock driver):** reboot to load the newly installed
    kernel module, or align your installed NVIDIA userspace/kernel driver packages.
  - **With an active `vix-loader` override:** inspect `sudo nv-210mhz-fix check-reapply`
    (`nvbios system status`), obtain the matching `open-gpu-kernel-modules-<ver>` source
    directory, and register + rebuild it directly with `vix-loader`:
    `sudo nvbios system post-install --source ./open-gpu-kernel-modules-<ver>`.
    If you instead want a clean reinstall from scratch, run
    `sudo ./build/nv-210mhz-fix rollback --uninstall` first and pass a fresh `--work-dir`
    to `apply --enable-hooks` (plain `rollback` runs `nvbios system disable`, which keeps
    `fleet.json` and restores the normal boot entry, so re-enabling after `disable`
    requires `sudo nvbios system reconcile --kernel "$(uname -r)" --select-default`
    followed by `sudo nvbios system enable --kernel "$(uname -r)"`), then reboot into
    `(VBIOS override)`.

## Afterburner companion

Use only a detached directory you own on a local Linux filesystem containing
one `VEN_10DE&*.cfg` file. A build needs an unmodified saved Profile1.
The following examples operate solely on an offline copy.

```fish
./build/ab-clean-curve inspect --profiles-dir ./profiles
./build/ab-clean-curve build --profiles-dir ./profiles --slot 5 --mv 850 --mhz 1850
./build/ab-clean-curve restore --profiles-dir ./profiles --slot 5
```

The companion never opens live Afterburner or alters the source profile.
It uses a private directory under `$XDG_STATE_HOME/ab-clean-curve` or
`~/.local/state/ab-clean-curve`. Each slot has its own copy, verified
`original.bak`, checksum and optional marker. Keep the original directory,
name and bytes unchanged. Restore requires a matching source and intact copy.
A failed or interrupted staging operation leaves the published generation in
place until atomic exchange. If verification fails, preserve the backup and
source for inspection. A leftover staging directory is not a valid backup.
No live profile or GPU setting is restored.

[Feature matrix](linux-feature-parity.md) · [Phase 2 evidence](linux-phase-2-recovery.md)

## Verification record

On Fedora 45, `make -B test` compiled and exercised the shared C code, both
menus, success and refusal paths, mock NVML, Linux device discovery, the
[upstream readback](linux-port-analysis.md#scope-and-provenance) and the 20
supplied profiles. Negative tests include truncated input,
2,400 deterministic ROM mutations, malformed profile data, interrupted writes,
corrupt backups and an edited working copy. Tests never require a GPU.
A matching compiler and sanitizer runtime are needed for the optional run.

```fish
sudo dnf install libasan libubsan
make -B test BUILD=build/check HARDEN= CFLAGS="-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined"
```

The separate host ROM test and GCC `-fanalyzer` static analysis passed.
ELF inspection confirmed x86_64, PIE, RELRO, eager binding and a non-executable
stack. Real-hardware Linux recovery was verified on Lenovo Legion 5 Pro 16ACH6H
(`RTX 3060 Laptop`, Fedora 45, `nvidia-open 620.73.04`, Secure Boot Enabled,
SELinux Enforcing) across idle, 1080p 3D shaders, 1.5 GiB GDDR6 STREAM, 4K60
NVENC, and 25-second sustained 95 W (`balanced`) / 130 W (`performance`) workloads
with zero `Xid` errors and verified rollback/DNF5 hook automation.
