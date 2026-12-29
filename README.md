# NVIDIA RTX / GTX Mobile `210 MHz` Fix

[![Release v3.2.2](https://img.shields.io/github/v/release/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix?label=Download%20Release)](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/releases/latest)
[![License: GPL-3.0](https://img.shields.io/badge/License-GPL%20v3-blue.svg)](LICENSE)
[![Platform: Windows x64](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-0078D6.svg)](#quick-start)
[![Platform: Linux x86_64](https://img.shields.io/badge/Platform-Linux%20x86__64-FCC624.svg)](#linux-support-x86_64)
[![GPUs: RTX 40 / RTX 30 / RTX 20 / GTX 1650-1660 Ti](https://img.shields.io/badge/GPUs-RTX%2040%20%7C%20RTX%2030%20%7C%20RTX%2020%20%7C%20GTX%201650--1660%20Ti-76B900.svg)](#supported-gpus--safety)

Fix for NVIDIA laptop GPUs stuck at **`210 MHz`** / **`300 MHz`** with impossible frozen wattage (**`752.7 W`**, **`624 W`**, **`~590 W`**, **`169 W`**, or `> 250 W` at idle) and **`SW Power Cap` / `PerfCap Reason: Pwr`** on modern drivers — restoring **live power telemetry, native TGP throttling, and full boost clocks** without flashing your GPU chip.

> **[Download Standalone Toolkit (`v3.2.2` Windows `.zip` + Linux `.tar.gz`)](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/releases/latest)** — no `git clone` required.
>
> - **New in `v3.2.0`:** Lightweight native C11 GUIs for **both Windows (`nv-210mhz-gui.exe`, ~103 KB Win32)** and **Linux (`nv-210mhz-gui`, ~27 KB dynamic GTK3, zero `-dev` headers required)** — inspired by walking `@leovanii` (MSI GE76 Raider 11UE) through the fix step by step. The full terminal CLIs (`nv-210mhz-fix.exe` / `nv-210mhz-fix`) remain first-class and unchanged.
> - **Universal engine (`v3.0+`):** Zero OEM or architecture opt-in flags needed across GTX 16 / RTX 20 / RTX 30 / RTX 40 Mobile, dual-rail `MSVDD + NVVDD` telemetry on Ampere & Ada, **Power Sensors Table (`0x20`) validation**, **in-memory dry-run preflight**, **`reapply`**, auto-generated **`EMERGENCY-UNDO.cmd`**, and per-image checksum repair.
> - **Linux (`x86_64`, native C11 port):** See **[Linux Support](#linux-support-x86_64)** and **[Linux Guide](docs/linux.md)** — read-only NVML diagnosis, verified `build-offline` payloads, reversible in-memory `apply` / `rollback` via [`nvidia-linux-vbios-vix-loader`](https://github.com/Panchovix/nvidia-linux-vbios-vix-loader) (`nvbios`, live-verified up to `130 W` on RTX 3060 Laptop with Secure Boot & SELinux enabled), and offline Afterburner profile tooling.
> - **Dell G15 5510 CPU ThrottleStop locked after BIOS Recovery?** See the sibling **[Dell G15 5510 CPU Undervolt Unlock](https://github.com/SimphiweGithub/Dell-G15-5510-CPU-Undervolt-Unlock)** repo.
> - **Community Guides:** **[Guía en Español + Scripts](https://github.com/Hectorajm2001/nvidia-laptop-gpu-210mhz-fix)** by `@Hectorajm2001` *(Spanish guide & helper scripts that download and SHA-256-verify official releases from this repo)*.

---

## Before vs. After (`v3.0` Full Live Telemetry)

| Before — Broken Rail (`210 MHz`, `752.7 W`, `PerfCap: Pwr`) | After — Live Silicon Telemetry (`1,702 MHz`, `24.8 W` Live Split) |
| :---: | :---: |
| ![Before: 210 MHz and 752.7 W frozen power in GPU-Z](evidence/screenshots/highlights/01-before-invalid-power.png) | ![After: v2.1 live Board Power 24.8 W, GPU Chip 13.1 W, PWR_SRC 11.7 W in GPU-Z](evidence/screenshots/highlights/05-v21-live-telemetry-gpuz.png) |
| *GPU stuck at `210.0 MHz`, `752.7 W` Board Power, `22.7 V` rail fault, `PerfCap: Pwr` even at 56 °C.* | *Restored live split: `24.8 W` Board = `13.1 W` GPU Chip + `11.7 W` `PWR_SRC`; `8-Pin #1` & `MVDDC` safely muted at `1/128`.* |

With a clean `850 mV` undervolt curve via [`ab-clean-curve.exe`](nv-210mhz-toolkit/bin/ab-clean-curve.exe), the same Dell G15 5510 (`RTX 3060`) jumped from **`1,539`** → **`1,993` ("Excellent", `19.94 FPS`, +9.6% above average)** in **3DMark Steel Nomad** at `77.0 °C` peak (`1,852 MHz @ 850 mV`):

![3DMark Steel Nomad 1993 score at 1852 MHz 850 mV](evidence/screenshots/highlights/04-steel-nomad-1993-850mv.jpg)

---

## Do I Have This Exact Bug?

Plug in your AC charger, open **[GPU-Z](https://www.techpowerup.com/gpuz/)** (Sensors tab) or **HWiNFO64** under a 3D load, and check for all three signs:

1. **Core clock pinned at `~210 MHz`** (sometimes `210–308 MHz`) while **GPU Temp is cool** (`35–60 °C`).
2. **Impossible frozen wattage** — typically **`752.67 W` / `752.7 W`**, **`624 W`**, or `> 250 W` even sitting on the desktop.
3. **`PerfCap Reason: Pwr`** (`SW Power Cap: Active`).

Run **`nv-210mhz-fix.exe diagnose`** (100% read-only, no Admin rights needed) to verify your VBIOS topology and run an in-memory **dry-run preflight** in 5 seconds.

---

## Quick Start (4 Steps)

1. **[Download `nv-210mhz-toolkit-v3.2.2-win64.zip`](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/releases/latest)** and extract it anywhere.
2. Plug in your **AC power adapter** and double-click **`nv-210mhz-gui.exe`** (guided 1-click GUI) — or run **`nv-210mhz-fix.exe`** if you prefer the terminal menu / CLI.
3. Press **`1`** (**Diagnose + Dry-Run Preflight**) to verify your GPU passes cleanly, then press **`2`** (**Apply**) to install the reversible registry override *(works on any supported OEM laptop with zero flags; arms a **60-second dead-man rollback** + boot rollback + `backups\EMERGENCY-UNDO.cmd`; on NVIDIA **`616.x+` drivers**, choose **Reboot-Apply**, perform a full Windows Restart, then press **`5`** / `confirm` within 3 minutes)*.
4. *(Recommended)* Press **`9`** (or run **`ab-clean-curve.exe`**) for a cool **`850 mV` / `800 mV`** MSI Afterburner curve, and press **`6`** in `nv-210mhz-fix.exe` to enable the **87 °C thermal watchdog**.

<details>
<summary><b>CLI Commands & Flags (Administrator PowerShell)</b></summary>

```powershell
# Read-only diagnosis + in-memory dry-run preflight / Markdown report / VBIOS dump
.\bin\nv-210mhz-fix.exe diagnose
.\bin\nv-210mhz-fix.exe diagnose --report
.\bin\nv-210mhz-fix.exe diagnose --dump-vbios

# Check if a driver update wiped the override (exit 0 = active, 2 = missing) and re-apply
.\bin\nv-210mhz-fix.exe check-reapply
.\bin\nv-210mhz-fix.exe reapply

# Apply on any supported laptop GPU (Dell, ASUS, MSI, HP, Lenovo, Tongfang, etc.)
.\bin\nv-210mhz-fix.exe apply

# Apply on NVIDIA 616.x+ / 621.x drivers (stages 3-min post-boot auto-rollback)
.\bin\nv-210mhz-fix.exe apply --reboot-apply
# ... perform a full Windows Restart, then confirm within 3 minutes:
.\bin\nv-210mhz-fix.exe confirm

# Optional custom telemetry weights or legacy v1 constant-rail fallback
.\bin\nv-210mhz-fix.exe apply --msvdd-weight 125 --nvvdd-weight 150
.\bin\nv-210mhz-fix.exe apply --static-6w

# Revert cleanly to stock hardware VBIOS
.\bin\nv-210mhz-fix.exe rollback
```

Full step-by-step guides: [Toolkit README](nv-210mhz-toolkit/README.md) • [Guide 01 — 210 MHz Fix](nv-210mhz-toolkit/docs/01-NVIDIA-210MHZ-FIX.md) • [Guide 02 — Clean Afterburner Curve](nv-210mhz-toolkit/docs/02-CLEAN-AFTERBURNER-UNDERVOLT.md)

</details>

---

## Supported GPUs & Safety

| Architecture | Supported Mobile GPUs | Gate | Registry Cap |
| :--- | :--- | :--- | :--- |
| **Ada (`AD10x`)** | RTX 4050, 4060, 4070, 4080, 4090 Mobile | Universal *(any OEM)* | `<= 512 KiB` *(`FWSEC_DBG` reloc)* |
| **Ampere (`GA10x`)** | RTX 3050, 3050 Ti, 3060, 3070, 3070 Ti, 3080, 3080 Ti | Universal *(any OEM)* | `<= 512 KiB` |
| **Turing (`TU10x` / `TU116` / `TU117`)** | RTX 2060, 2070, 2080 (incl. Super) & GTX 1650 / 1650 Ti / 1660 Ti Mobile | Universal *(any OEM)* | `<= 512 KiB` |

*(Legacy `--allow-non-dell`, `--allow-turing`, and `--allow-experimental-ada` flags are still accepted as silent backwards-compatible aliases.)*

**Why it's safe:**
- **Zero permanent GPU flashing:** Reads your laptop's own running VBIOS via NVAPI, validates the Power Sensors Table (`0x20`) so only true on-die silicon channels (`type=0x02`) are used, repairs each modified `PCIR`/`NPDS` image's checksum individually, and writes a reversible Windows `REG_BINARY vbios` driver override. On **RTX 40 Ada Mobile**, tables above `512 KiB` are relocated cleanly into the unused debug-silicon `FWSEC_DBG` (`0x45`) slot (unconditionally skipped on retail production GPUs per NVIDIA `kern_vbios.c`), leaving `FWSEC_PROD` (`0x85`) 100% untouched.
- **Quadruple rollback protection:** **TGP-scaled post-restart sanity check** (`1.5× tgp_max`), **60-second dead-man timer** (or **3-minute post-boot dead-man rollback** via `--reboot-apply` + `confirm` on `616.x+` drivers), **boot rollback task** (`S-1-5-18` SID + UTF-16LE XML for all Windows locales, also cleaning up legacy `DellNv210*` tasks), and **auto-generated `backups\EMERGENCY-UNDO.cmd`** for 1-click Safe Mode recovery.
- **Automatic live silicon telemetry (`v3.0`):** Rewires `C0` (`Board Power`) and `C1`/`C11` (`GPU Chip`) onto verified `MSVDD` + `NVVDD` rails (`1.00×const + 1.25×MSVDD + 1.50×NVVDD` on Ampere/Ada; `1.00×const + 1.60×NVVDD` on Turing), restoring real wattage & native Dynamic Boost — or falling back cleanly to `--static-6w` if silicon channels are absent.

---

## Verified Systems & Results

| Laptop | GPU & PCI ID | Driver | Before → After |
| :--- | :--- | :--- | :--- |
| **MECHREVO Kuangshi16 Super (`GM6PX8X`)** *(Tongfang, live)* | RTX 4080 (`AD104`, `10DE:27A0`, Subsys `1D05:1252`) | `621.47` | `500+ W / 210 MHz` → **`2,372 MHz` measured / `~110 FPS` in *PoE 2*** (`100/100` weights + `--mute-hw-threshold`, `75–79 °C`, `v3.2.3`, [Issue #21](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/21)) |
| **RTX 4070 Laptop (`@Soulize`)** *(reloc, live)* | RTX 4070 (`AD106`, `10DE:2820`, VBIOS `95.06.35.00.0F`) | — | Live `FWSEC_DBG` (`0x45`) `<= 512 KiB` Ada relocation confirmed on physical hardware (ported to `nvidia-vbios-vix-editor` `v0.1.52`, [vix-loader #2](https://github.com/Panchovix/nvidia-windows-vbios-vix-loader/issues/2#issuecomment-7673946856)) |
| **MECHREVO Yilong15 Pro (`GM5HG0A`)** *(Tongfang, live)* | RTX 4060 (`AD107`, `10DE:28A0`, Subsys `1D05:1394`) | `610.88` | `~517 W / 210 MHz` → **`2,370 MHz`** (`4–7 W` idle, `62 °C` peak under load, survived reboot + MUX dGPU-only switch, [Issue #11](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/11)) |
| **ASUS ROG Zephyrus G16 (`GU603VV`)** *(live)* | RTX 4060 (`AD107`, `10DE:28E0`, Subsys `1043:185D`) | `621.24` | `589 W / 210 MHz` → **`1,995 MHz`** (`~6 W` idle, `104.5 W` peak, `75.8 °C` GPU, *Valheim* `60–90 FPS` max / `160+` low, `--reboot-apply`, [Issue #22](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/22)) |
| **ASUS ROG Zephyrus G14 (`GA402NU`)** *(live)* | RTX 4050 (`AD107`, `10DE:28E1`, Subsys `1043:1463`) | `621.40` | `~486 W / 210 MHz` → **`2,355 MHz / 8,101 MHz`** (`3.42 W` idle @ `47 °C`, `60 °C` in-game @ 99%, Secure Boot on, `--reboot-apply`, [Issue #12](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/12)) |
| **Avell STORM BS** *(Tongfang, live)* | RTX 4050 (`AD107`, `10DE:28A1`, Subsys `1D05:1243`) | `621.47` | `~590 W / 210 MHz` → **`2,370 MHz / 8,001 MHz`** (`8.66–14.12 W` live idle, `800 mV` curve, `--reboot-apply`) |
| **Dell G15 5510** *(live)* | RTX 3060 (`GA106`, `10DE:2520`, Subsys `1028:0A64`) | `610.62` | `752.7 W / 210 MHz` → **`1,800–1,852 MHz @ 850 mV`** (`1,993` Steel Nomad, `77 °C` peak) |
| **Dell G15 5515** *(live)* | RTX 3060 (`GA106`, `10DE:2560`, Subsys `1028:0A6E`) | `621.01` | `632–638 W / 210 MHz` → **`1,680–1,930 MHz` @ full `130 W` TGP** (`6–17 W` idle, `37–60 °C`, Chinese Win11, `--reboot-apply`, [Issue #9](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/9)) |
| **Eluktronics MAX-17 (2022)** *(Tongfang, live)* | RTX 3070 Ti (`GA104`, 150 W) | `621.47` | `752.07 W / 210 MHz` → **`22.93 W` idle / `107.78 W` in-game** (*Dragon's Dogma 2* `15–27` → **`69–115 FPS`**, `--reboot-apply`, [Issue #8](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/8)) |
| **Hansung TFG5577XG** *(live)* | RTX 3070 (`GA104`, `10DE:249D`, Subsys `1D05:1113`) | `621.24` | [`624 W / 210 MHz`](evidence/screenshots/community/hansung-tfg5577xg-rtx3070/01-diagnose-before-624w.png) → [**`1,710 MHz @ 850 mV`**](evidence/screenshots/community/hansung-tfg5577xg-rtx3070/02-gpuz-after-1710mhz-850mv.png) (`70.7 °C` GPU) |
| **Monster Tulpar T7 V21.8** *(Tongfang, live)* | RTX 3070 (`GA104`, `10DE:249D`, Subsys `1D05:1147`) | `621.47` | `752.67 W / 210 MHz` → **`1,620 MHz @ 800 mV`** (`7–17 W` idle, `36–55 W` in-game, `68 °C` GPU, `--reboot-apply`, [Issue #6](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/6)) |
| **MSI GE76 Raider 11UE** *(live)* | RTX 3060 (`GA106`, `10DE:2520`, Subsys `1462:1305`) | `621.47` | `752.67 W / 210 MHz` → **`1,702 MHz`** (`20.73 W` live idle, `--reboot-apply`) |
| **Lenovo Legion 5 Pro 16IAH7H (`82RF`)** *(live)* | RTX 3060 (`GA106`, `10DE:2560`, Subsys `17AA:3B32`) | `546.30` → `621.47` | `752.67 W / 210 MHz` → **normal live power scaling & `~60 FPS` in *Deadlock*** (default live NVVDD TGP, survived driver update to `621.47`, [Discussion #17](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/discussions/17)) |
| **ASUS TUF F17 (`FX706HEB`)** *(live)* | RTX 3050 Ti (`GA107`, `10DE:25A0`, Subsys `1043:142C`) | `576.80` | `752.7 W / 210–308 MHz` → **`1,800 MHz @ 850 mV`** |
| **HP Victus 15 (`15-fa0xxx`)** *(live)* | RTX 3050 Ti (`GA107`, `10DE:25A0`, Subsys `103C:8A4F`) | `610.91` | `173.35 W / 210 MHz` → **`1,470–1,485 MHz`** (`8.16 W` idle, `31.9 W` @ 100% load, `58 °C`, works even with missing/dead battery, [`@Hectorajm2001`](https://github.com/Hectorajm2001/nvidia-laptop-gpu-210mhz-fix)) |
| **MSI GF63 Thin 11UC** *(live)* | RTX 3050 (`GA107`, `10DE:25A2`, Subsys `1462:132E`) | `610.78` | `167.0 W (93.7 V) / 210 MHz` → **`1,057+ MHz` boost** (live `v2.1` telemetry, normal idle power, `v3.1.2`, [Issue #14](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/14)) |
| **Eurocom Sky X4C** *(Clevo MXM, live)* | RTX 2070 MXM (`TU106`, `10DE:1F54`, Subsys `1558:7510`) | `621.47` | Broken board power → **`1,965–1,980 MHz @ 0.987 V`** (`7.80 W` idle, `68 °C` GPU, `SW Power Cap: Not Active`, first live RTX 20-series confirmation, [Issue #15](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/15)) |
| **MSI GF63 Thin 11SC** *(live)* | GTX 1650 Max-Q (`TU117M`, `10DE:1F9D`, Subsys `1462:132E`) | `610.74` | `168.7 W / 300 MHz` → **`1,350 MHz` in-game** (`2.6 W` idle, `11.7 W` @ 54% load, `40.8 °C`) |
| **Lenovo Legion 5 Pro (`82JQ`)** *(live, Linux)* | RTX 3060 (`GA106M`, `10DE:2560`, Subsys `17AA:3A80`) | `620.73.04` *(Fedora 45 `nvidia-open`)* | `752.7 W / 210 MHz` → **`1,747–1,875 MHz` @ full `130 W` TGP** (`56.2 °C`, `0 Xid`, Secure Boot & SELinux on) |
| **Offline `build-offline` (`22/22`)** | Dell, ASUS, HP, MSI, Clevo (`1650`, `1660 Ti`, `2060–2080`, `3050–3080`, `4050–4090`, `5000 Ada`) | — | All 22 reference Mobile VBIOS & dual-bank SPI `.rom` images verified `<= 512 KiB` |

- **Live Turing verification:** Confirmed on **RTX 2070 MXM (`TU106` `10DE:1F54`, `621.47`)** by `@gui78143` ([Issue #15](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/15)) and **GTX 1650 Max-Q (`TU117M` `10DE:1F9D`, `610.74`)** by `@BellamineOussama` ([Issue #5](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/5)). **All four consumer generations (GTX 16, RTX 20, RTX 30, RTX 40) are now live-confirmed.**
- **Live Ada verification:** Confirmed on **RTX 4080 Laptop** on MECHREVO Kuangshi16 Super (`621.47`, `@hongyabo`, `v3.2.3` `--mute-hw-threshold`, [Issue #21](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/21)), **RTX 4060 Laptop** on MECHREVO Yilong15 Pro (`610.88`, `@QAQAAA233`, [Issue #11](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/11)) & ASUS ROG Zephyrus G16 (`621.24`, `@tufahoteit`, [Issue #22](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/22)), and **RTX 4050 Laptop** on ASUS ROG Zephyrus G14 (`621.40`, `@RieScript`, [Issue #12](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/12)) & Avell STORM BS (`621.47`, `@JoaoDalri`, [Issue #4](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/issues/4)); the same `FWSEC_DBG` (`0x45`) `<= 512 KiB` relocation layout was also independently confirmed live on **RTX 4070 Laptop (`10DE:2820`)** by `@Soulize` ([vix-loader #2](https://github.com/Panchovix/nvidia-windows-vbios-vix-loader/issues/2#issuecomment-7673946856)) and merged into `nvidia-vbios-vix-editor` `v0.1.52`.
- **Live `v2.1+` wattage verification (`Dell G15 5510`, Driver `610.62`):** **`24.8 W`** idle (`13.1 W` Chip + `11.7 W` `PWR_SRC`) → **`62.7–72.1 W`** gaming (`850 mV`, `71 °C`) → **`125.9–130.6 W` (`140.15 W` peak)** stock Dynamic Boost modulation without dropping back to `210 MHz`.
- **Related diagnosis (Issue #1):** **ASUS TUF F15 (`FX506HCB`, RTX 3050 `GA107`)** matched the identical `752.673 W` / `22.715 V` broken rail fault while retaining live `NVVDD` telemetry.

---

## Linux Support (`x86_64`)

The native C11 port (`Makefile` + [`nv-210mhz-toolkit/build_linux.sh`](nv-210mhz-toolkit/build_linux.sh)) has zero third-party runtime dependencies — only standard `libc` and `libm` (`libnvidia-ml.so.1` is loaded dynamically via `dlopen`).

### Compatibility Matrix

| Scope | Supported Linux Distributions | Notes |
| :--- | :--- | :--- |
| **CLI tools (`diagnose`, `build-offline`, `ab-clean-curve`)** | **Any `x86_64` Linux (`glibc >= 2.35`)** *(Fedora, Ubuntu 22.04+, Debian 12+, Arch, CachyOS, Pop!_OS, Mint, Nobara, openSUSE, …)* | Standalone portable binaries built on `ubuntu-22.04` (`glibc 2.35`), or compile from source with `gcc` + `make`. |
| **In-memory `apply` / `rollback` (via [`nvbios`](https://github.com/Panchovix/nvidia-linux-vbios-vix-loader))** | **Fedora / Nobara** (`dnf5`/`dnf4`, `dracut`, `fedora-bls`) · **Ubuntu / Debian / Pop!_OS / Mint** (`apt`, `grub`/`systemd-boot`, `initramfs-tools`) · **Arch / CachyOS / EndeavourOS / Manjaro** (`pacman`, `grub`/`systemd-boot`/`uki`, `mkinitcpio`) | Live-verified up to full **`130 W` TGP** on Fedora 45 with **Secure Boot Enabled** and **SELinux Enforcing**, using a separate GRUB fallback entry (zero SPI flashing). |

### Requirements Before Running on Linux

- **For `diagnose`, `build-offline`, and `ab-clean-curve`:**
  - Any `x86_64` Linux distribution (`glibc >= 2.35`) + installed NVIDIA driver (`libnvidia-ml.so.1` for live telemetry). No root, no CUDA SDK, no X11 required.
- **Additional requirements for live in-memory `apply` / `rollback`:**
  1. **NVIDIA Open Kernel Module (`nvidia-open`, `615.x` / `620.x+`)** — the closed-source proprietary module cannot be patched for in-memory GSP VBIOS loading.
  2. **Supported GPU (`RTX 40` Ada, `RTX 30` Ampere, or `RTX 20 / GTX 1650–1660 Ti` Turing Mobile)** + **your GPU's full stock VBIOS dump** (`~560–610 KiB`, dumped via Windows NVAPI / GPU-Z / `nvflash` — Linux `/sys/bus/pci/devices/.../rom` truncates Ampere ROMs at `~154 KiB`).
  3. **Standard (non-immutable) `x86_64` Linux** with kernel headers (`kernel-devel` / `linux-headers`) and [`nvidia-linux-vbios-vix-loader`](https://github.com/Panchovix/nvidia-linux-vbios-vix-loader) (`nvbios`) installed (immutable OS images like Silverblue/Bazzite/SteamOS are not directly supported).
  4. **AC adapter plugged in** and `sudo` privileges (or run `--dry-run` first without `sudo` to verify gates and preview commands).

### Linux Quick Start

**Option A — Download prebuilt portable binary (no compiler needed, like Windows `.exe`):**
Download `rtx-mobile-210mhz-fix-linux-x86_64.tar.gz` and `SHA256SUMS.txt` from **[Releases](../../releases)** (or the latest Linux CI artifact):

```bash
sha256sum -c SHA256SUMS.txt
tar -xzf rtx-mobile-210mhz-fix-linux-x86_64.tar.gz
cd rtx-mobile-210mhz-fix-linux-x86_64
./nv-210mhz-fix                       # interactive menu (1: diagnose, 2/6: apply, 3: rollback)
```

**Option B — Build & test from source (3 seconds):**

```bash
git clone https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix.git
cd Nvidia-RTX-Mobile-210MHz-Fix
./nv-210mhz-toolkit/build_linux.sh    # build + all 7 test suites + gcc -fanalyzer
sudo make install                     # optional: installs to /usr/local/bin (sudo make uninstall to remove)
nv-210mhz-fix diagnose                # read-only GPU check
```

Full setup, Secure Boot MOK signing, DNF5/apt/pacman update hooks, and benchmark details: **[Linux Guide](docs/linux.md)** · **[Feature Parity](docs/linux-feature-parity.md)**.

---

## FAQ

**How does this fix `752.67 W` / `624 W` / `590 W` / `NCP45491` / `NCP45495` power rail faults?**
Laptops affected by this bug have an open/drifted external current-sense shunt resistor or faulty power-monitor (`NCP45495` / `NCP45491` / `INA3221` / `class-5`) channel pinning `8-Pin #1` / `MVDDC` / `PWR_SRC` to an impossible constant value. *(A board-level repair technician independently confirmed replacing the **`NCP45495`** telemetry IC permanently resolves the 752 W / 210 MHz hardware fault — see [Discussion #16](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/discussions/16).)* Instead of letting that broken reading choke `Board Power (C0)` against TGP (`SW Power Cap: Active`), `nv-210mhz-fix.exe` scales the broken `class-5` slopes (`4096 -> 32`) and rewires `Board Power` onto the GPU's verified on-die/VRM `MSVDD` + `NVVDD` rails.

**Will this void hardware warranty or permanently modify my VBIOS?**
No hardware SPI flashing occurs. It only sets a Windows registry `REG_BINARY vbios` value inside your NVIDIA display driver key. Running `rollback`, double-clicking `backups\EMERGENCY-UNDO.cmd`, or cleanly reinstalling drivers removes it completely.

**Why did my GPU go back to `210 MHz` after updating NVIDIA drivers?**
Clean driver installs reset the driver registry key. Run `nv-210mhz-fix.exe check-reapply` (returns exit code `2` if missing), then run `nv-210mhz-fix.exe reapply` (Option `3`) to verify your saved stock backup and re-apply in seconds.

**Why did `apply` say `Post-restart NVAPI readback: MISMATCH` on NVIDIA `616.x+ / 621.x` drivers?**
NVIDIA `616.x+` drivers in default mode cache the VBIOS until a full Windows restart rather than reloading on a PnP disable/enable. Run `apply --reboot-apply` (or choose Reboot-Apply in menu Option `2`), perform a full **Windows Restart** (`Start -> Restart`, not Fast Startup Shut Down), then run `confirm` (Option `5`) within 3 minutes of login.

**Should I use `v3.0` Live Telemetry or `--static-6w`?**
Use default **v3.0 Live Telemetry** so GPU-Z wattage and stock TGP/Dynamic Boost throttling keep working normally. Only use `--static-6w` (Option `8`) if your unit has faulty internal `NVVDD` telemetry — and always pair `--static-6w` with a flat `800–850 mV` Afterburner curve and the 87 °C thermal watchdog.

---

## Repository Map & Investigation Archive

| Location | What's Inside |
| :--- | :--- |
| [`nv-210mhz-toolkit/`](nv-210mhz-toolkit/README.md) | Standalone executables (`nv-210mhz-fix.exe`, `ab-clean-curve.exe`), modular C11 source (`src/core/`, `src/win32/`, `src/linux/`, `build.ps1`, `build_linux.sh`), native tests, and user guides. |
| [`docs/linux.md`](docs/linux.md) | Native Linux guide, supported distros, Secure Boot / `nvbios` workflow, and [feature parity](docs/linux-feature-parity.md). |
| [`tests/`](tests) | Automated Linux C11 & Python test suites (`make test`, offline golden SHA-256 parity, mock NVML & `nvbios`). |
| [`evidence/INVESTIGATION-README.md`](evidence/INVESTIGATION-README.md) | **Archived previous README** (full investigation summary, legacy `GPU-Slope-Switch.cmd` instructions, and v1 `6.1 W` screenshots). |
| [`RTX-Mobile-P8-Lock-Writeup.md`](RTX-Mobile-P8-Lock-Writeup.md) | Deep-dive technical diagnosis and reverse-engineering write-up. |
| [`evidence/`](evidence/README.md) | Raw VBIOS captures, kernel/NVML debugging logs, benchmarks, and highlight screenshots. |
| [`tools/`](tools/README.md) | Legacy machine-specific switch (`1028:0A64`) and read-only research probes. |
| [`llms.txt`](llms.txt) | Machine-readable spec (symptoms, hardware scope, CLI commands) for AI assistants and search indexing. |

---

## License, Safety & Support

- **License:** [GNU General Public License v3.0 (GPL-3.0)](LICENSE) — 100% free and open source; modified or redistributed binaries/code must remain open source under GPLv3.
- **Safety Disclaimer:** `nv-210mhz-fix` modifies GPU power-topology relationships and current-correction slopes in a Windows driver registry override (no permanent VBIOS flash) to bypass a frozen-power telemetry lock. Pair with an `800–850 mV` voltage/frequency cap (`ab-clean-curve.exe`), enable the 87 °C thermal guard, and monitor temperatures on AC power.
- **Support:** If this project saved your laptop from a motherboard replacement, optional support is welcome via **[GitHub Sponsors](https://github.com/sponsors/SimphiweGithub)**.
