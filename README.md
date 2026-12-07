# NVIDIA RTX Mobile `210 MHz` Fix

[![Release v2.2.0](https://img.shields.io/github/v/release/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix?label=Download%20Release)](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/releases/latest)
[![License: GPL-3.0](https://img.shields.io/badge/License-GPL%20v3-blue.svg)](LICENSE)
[![Platform: Windows x64](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-0078D6.svg)](#quick-start)
[![GPUs: RTX 30 / RTX 20 / GTX 1660 Ti](https://img.shields.io/badge/GPUs-RTX%2030%20%7C%20RTX%2020%20%7C%20GTX%201660%20Ti%20Mobile-76B900.svg)](#supported-gpus--safety)

Fix for NVIDIA laptop GPUs stuck at **`210 MHz`** with impossible frozen wattage (**`752.7 W`**, **`624 W`**, or `> 250 W` at idle) and **`SW Power Cap` / `PerfCap Reason: Pwr`** on modern drivers — restoring **live power telemetry, native TGP throttling, and full boost clocks** without flashing your GPU chip.

> **[Download Standalone Toolkit (`v2.2.0` `.zip`)](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/releases/latest)** — no `git clone` required.
>
> - **RTX 40-series (`RTX 4050–4090 Mobile`) testers:** See the separate [`experimental/rtx-40-ada`](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/tree/experimental/rtx-40-ada) branch.
> - **Dell G15 5510 CPU ThrottleStop locked after BIOS Recovery?** See the sibling **[Dell G15 5510 CPU Undervolt Unlock](https://github.com/SimphiweGithub/Dell-G15-5510-CPU-Undervolt-Unlock)** repo.

---

## Before vs. After (`v2.2` Full Live Telemetry)

| Before — Broken Rail (`210 MHz`, `752.7 W`, `PerfCap: Pwr`) | After — Live Silicon Telemetry (`1,702 MHz`, `24.8 W` Live Split) |
| :---: | :---: |
| ![Before: 210 MHz and 752.7 W frozen power in GPU-Z](evidence/screenshots/highlights/01-before-invalid-power.png) | ![After: v2.1 live Board Power 24.8 W, GPU Chip 13.1 W, PWR_SRC 11.7 W in GPU-Z](evidence/screenshots/highlights/05-v21-live-telemetry-gpuz.png) |
| *GPU stuck at `210.0 MHz`, `752.7 W` Board Power, `22.7 V` rail fault, `PerfCap: Pwr` even at 56 °C.* | *Restored live split: `24.8 W` Board = `13.1 W` GPU Chip + `11.7 W` `PWR_SRC`; `8-Pin #1` & `MVDDC` safely muted at `1/128`.* |

With a clean `850 mV` undervolt curve via [`ab-clean-curve.exe`](dell-210mhz-toolkit/bin/ab-clean-curve.exe), the same Dell G15 5510 (`RTX 3060`) jumped from **`1,539`** → **`1,993` ("Excellent", `19.94 FPS`, +9.6% above average)** in **3DMark Steel Nomad** at `77.0 °C` peak (`1,852 MHz @ 850 mV`):

![3DMark Steel Nomad 1993 score at 1852 MHz 850 mV](evidence/screenshots/highlights/04-steel-nomad-1993-850mv.jpg)

---

## Do I Have This Exact Bug?

Plug in your AC charger, open **[GPU-Z](https://www.techpowerup.com/gpuz/)** (Sensors tab) or **HWiNFO64** under a 3D load, and check for all three signs:

1. **Core clock pinned at `~210 MHz`** (sometimes `210–308 MHz`) while **GPU Temp is cool** (`35–60 °C`).
2. **Impossible frozen wattage** — typically **`752.67 W` / `752.7 W`**, **`624 W`**, or `> 250 W` even sitting on the desktop.
3. **`PerfCap Reason: Pwr`** (`SW Power Cap: Active`).

Run **`dell-nv-210mhz-fix.exe diagnose`** (100% read-only, no Admin rights needed) to confirm automatically in 5 seconds.

---

## Quick Start (4 Steps)

1. **[Download `dell-210mhz-toolkit-v2.2.0-win64.zip`](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/releases/latest)** and extract it anywhere.
2. Plug in your **AC power adapter** and run **`dell-nv-210mhz-fix.exe`**.
3. Press **`1`** (**Diagnose**) to verify your VBIOS topology passes, then press **`2`** (**Apply**) to install the reversible registry override *(auto-elevates and arms a **60-second dead-man rollback** + boot rollback)*.
4. *(Recommended)* Run **`ab-clean-curve.exe`** for a cool **`850 mV` / `800 mV`** MSI Afterburner curve, and press **`4`** in `dell-nv-210mhz-fix.exe` to enable the **87 °C thermal watchdog**.

<details>
<summary><b>CLI Commands & Flags (Administrator PowerShell)</b></summary>

```powershell
# Read-only diagnosis / anonymized Markdown issue report (no Admin required)
.\bin\dell-nv-210mhz-fix.exe diagnose
.\bin\dell-nv-210mhz-fix.exe diagnose --report

# Check if a driver update wiped the override (exit 0 = active, 2 = missing)
.\bin\dell-nv-210mhz-fix.exe check-reapply

# Apply on Dell / Alienware RTX 30-series (default)
.\bin\dell-nv-210mhz-fix.exe apply

# Apply on non-Dell RTX 30-series (ASUS TUF, MSI, HP, Tongfang, etc.)
.\bin\dell-nv-210mhz-fix.exe apply --allow-non-dell

# Apply on verified Turing Mobile (RTX 2060/2070/2080 or GTX 1660 Ti Mobile)
.\bin\dell-nv-210mhz-fix.exe apply --allow-non-dell --allow-turing

# Optional custom telemetry weights or legacy v1 constant-rail fallback
.\bin\dell-nv-210mhz-fix.exe apply --msvdd-weight 125 --nvvdd-weight 150
.\bin\dell-nv-210mhz-fix.exe apply --static-6w

# Revert cleanly to stock hardware VBIOS
.\bin\dell-nv-210mhz-fix.exe rollback
```

Full step-by-step guides: [Toolkit README](dell-210mhz-toolkit/README.md) • [Guide 01 — 210 MHz Fix](dell-210mhz-toolkit/docs/01-DELL-NVIDIA-210MHZ-FIX.md) • [Guide 02 — Clean Afterburner Curve](dell-210mhz-toolkit/docs/02-CLEAN-AFTERBURNER-UNDERVOLT.md)

</details>

---

## Supported GPUs & Safety

| Architecture | Supported Mobile GPUs | Opt-In Flag | Registry Cap |
| :--- | :--- | :--- | :--- |
| **Ampere (`GA10x`)** | RTX 3050, 3050 Ti, 3060, 3070, 3070 Ti, 3080, 3080 Ti | Dell default / `--allow-non-dell` | `<= 512 KiB` |
| **Turing (`TU10x` / `TU116`)** | RTX 2060, 2070, 2080 (incl. Super) & GTX 1660 Ti Mobile | `--allow-turing` *(+ `--allow-non-dell` if non-Dell)* | `<= 512 KiB` |
| **Ada (`AD10x`)** | RTX 4050, 4060, 4070, 4080, 4090 Mobile *(offline-verified, awaiting live confirmation)* | See [`experimental/rtx-40-ada`](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/tree/experimental/rtx-40-ada) branch | `<= 1 MiB` *(exp.)* |

**Why it's safe:**
- **Zero permanent GPU flashing:** Reads your laptop's own running VBIOS via NVAPI, patches only Power Topology / sense slopes in RAM, and writes a reversible Windows `REG_BINARY vbios` driver override.
- **Triple rollback protection:** **60-second dead-man timer** (auto-reverts if you don't confirm display stability), **boot rollback task** (uses `S-1-5-18` SID + UTF-16LE XML so non-English Windows works cleanly), and **1-click `rollback`** (or Safe Mode / DDU restore).
- **Automatic live silicon telemetry (`v2.2`):** Rewires `C0` (`Board Power`) and `C1`/`C11` (`GPU Chip`) onto healthy `MSVDD` + `NVVDD` rails (`1.00×const + 1.25×MSVDD + 1.50×NVVDD` on Ampere; `1.00×const + 1.60×NVVDD` on Turing), restoring real wattage & native Dynamic Boost — or falling back cleanly to `--static-6w` if silicon channels are absent.

---

## Verified Systems & Results

| Laptop | GPU & PCI ID | Driver | Before → After (`@ 850 mV` flat cap) |
| :--- | :--- | :--- | :--- |
| **Dell G15 5510** *(live)* | RTX 3060 (`GA106`, `10DE:2520`, Subsys `1028:0A64`) | `610.62` | `752.7 W / 210 MHz` → **`1,800–1,852 MHz`** (`1,993` Steel Nomad, `77 °C` peak) |
| **Hansung TFG5577XG** *(live)* | RTX 3070 (`GA104`, `10DE:249D`, Subsys `1D05:1113`) | `621.24` | [`624 W / 210 MHz`](evidence/screenshots/community/hansung-tfg5577xg-rtx3070/01-diagnose-before-624w.png) → [**`1,710 MHz @ 850 mV`**](evidence/screenshots/community/hansung-tfg5577xg-rtx3070/02-gpuz-after-1710mhz-850mv.png) (`70.7 °C` GPU) |
| **ASUS TUF F17 (`FX706HEB`)** *(live)* | RTX 3050 Ti (`GA107`, `10DE:25A0`, Subsys `1043:142C`) | `576.80` | `752.7 W / 210–308 MHz` → **`1,800 MHz @ 850 mV`** |
| **Offline `build-offline` (`14/14`)** | Dell, ASUS, HP, MSI (`1660 Ti`, `2060–2080`, `3050–3080`) | — | All 14 reference Mobile VBIOS & dual-bank SPI `.rom` images verified `<= 512 KiB` |

- **Live `v2.1+` wattage verification (`Dell G15 5510`, Driver `610.62`):** **`24.8 W`** idle (`13.1 W` Chip + `11.7 W` `PWR_SRC`) → **`62.7–72.1 W`** gaming (`850 mV`, `71 °C`) → **`125.9–130.6 W` (`140.15 W` peak)** stock Dynamic Boost modulation without dropping back to `210 MHz`.
- **Related diagnosis (Issue #1):** **ASUS TUF F15 (`FX506HCB`, RTX 3050 `GA107`)** matched the identical `752.673 W` / `22.715 V` broken rail fault while retaining live `NVVDD` telemetry.

---

## FAQ

**How does this fix `752.67 W` / `624 W` / `NCP45491` power rail faults?**
Laptops affected by this bug have an open/drifted external current-sense shunt resistor or faulty power-monitor (`NCP45491` / `class-5`) channel pinning `8-Pin #1` / `MVDDC` to an impossible constant value. Instead of letting that broken reading choke `Board Power (C0)` against TGP (`SW Power Cap: Active`), `dell-nv-210mhz-fix.exe` scales the broken `class-5` slopes (`4096 -> 32`) and rewires `Board Power` onto the GPU's healthy on-die/VRM `MSVDD` + `NVVDD` rails.

**Will this void hardware warranty or permanently modify my VBIOS?**
No hardware SPI flashing occurs. It only sets a Windows registry `REG_BINARY vbios` value inside your NVIDIA display driver key. Running `rollback` or cleanly reinstalling drivers removes it completely.

**Why did my GPU go back to `210 MHz` after updating NVIDIA drivers?**
Clean driver installs reset the driver registry key. Run `dell-nv-210mhz-fix.exe check-reapply` (returns exit code `2` if missing) and re-run Option `2` (`apply`) in seconds.

**Should I use `v2.2` Live Telemetry or `--static-6w`?**
Use default **v2.2 Live Telemetry** so GPU-Z wattage and stock TGP/Dynamic Boost throttling keep working normally. Only use `--static-6w` (Option `6`) if your unit has faulty internal `NVVDD` telemetry — and always pair `--static-6w` with a flat `800–850 mV` Afterburner curve and the 87 °C thermal watchdog.

---

## Repository Map & Investigation Archive

| Location | What's Inside |
| :--- | :--- |
| [`dell-210mhz-toolkit/`](dell-210mhz-toolkit/README.md) | Standalone executables (`dell-nv-210mhz-fix.exe`, `ab-clean-curve.exe`), C11 source (`build.ps1`), and user guides. |
| [`evidence/INVESTIGATION-README.md`](evidence/INVESTIGATION-README.md) | **Archived previous README** (full investigation summary, legacy `GPU-Slope-Switch.cmd` instructions, and v1 `6.1 W` screenshots). |
| [`RTX-Mobile-P8-Lock-Writeup.md`](RTX-Mobile-P8-Lock-Writeup.md) | Deep-dive technical diagnosis and reverse-engineering write-up. |
| [`evidence/`](evidence/README.md) | Raw VBIOS captures, kernel/NVML debugging logs, benchmarks, and highlight screenshots. |
| [`tools/`](tools/README.md) | Legacy machine-specific switch (`1028:0A64`) and read-only research probes. |
| [`llms.txt`](llms.txt) | Machine-readable spec (symptoms, hardware scope, CLI commands) for AI assistants and search indexing. |

---

## License, Safety & Support

- **License:** [GNU General Public License v3.0 (GPL-3.0)](LICENSE) — 100% free and open source; modified or redistributed binaries/code must remain open source under GPLv3.
- **Safety Disclaimer:** `dell-nv-210mhz-fix` modifies GPU power-topology relationships and current-correction slopes in a Windows driver registry override (no permanent VBIOS flash) to bypass a frozen-power telemetry lock. Pair with an `800–850 mV` voltage/frequency cap (`ab-clean-curve.exe`), enable the 87 °C thermal guard, and monitor temperatures on AC power.
- **Support:** If this project saved your laptop from a motherboard replacement, optional support is welcome via **[GitHub Sponsors](https://github.com/sponsors/SimphiweGithub)**.
