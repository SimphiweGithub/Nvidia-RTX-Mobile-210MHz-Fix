# NVIDIA RTX Mobile `210 MHz` Power-Cap Workaround & Clean Undervolt Curve Kit

> **[Download Latest Release (`v2.2.0` `.zip` + `SHA256SUMS.txt`)](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/releases/latest)** • Sibling fix: **[Dell G15 5510 CPU Undervolt Unlock](https://github.com/SimphiweGithub/Dell-G15-5510-CPU-Undervolt-Unlock)** • Experimental RTX 40-series: **[`experimental/rtx-40-ada`](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/tree/experimental/rtx-40-ada)**

Standalone Windows executables and C11 source tools for **Dell / Alienware laptops (default)**, **non-Dell Ampere Mobile laptops (`--allow-non-dell`)**, and **Turing Mobile laptops (`--allow-turing`)** stuck at **`210 MHz` (`SW Power Cap: Active`)** on modern NVIDIA drivers due to frozen implausible board-power telemetry (e.g., `~752.67 W` or `624 W` at idle).

## Tools Included

| Executable | Purpose | Reversible? |
| :--- | :--- | :--- |
| [`bin/dell-nv-210mhz-fix.exe`](bin/dell-nv-210mhz-fix.exe) | Dynamic NVAPI VBIOS parser, **v2.1 Full Live Telemetry** (`Board` `C0` = `1.00×const + 1.25×MSVDD + 1.50×NVVDD`, `GPU Chip` `C1`/`C11` = `1.00×MSVDD + 1.00×NVVDD`, `PWR_SRC` `C12` = `C0 - C11`, with automatic & `--static-6w` v1 fallback), broken `class-5` slope scaling (`4096 -> 32`), EFI GOP relocator (`< 512 KiB`), and `REG_BINARY vbios` registry override manager (**no permanent GPU SPI flash**). Includes **60-second dead-man rollback**, **boot rollback**, and optional **87 °C thermal watchdog**. | **Yes** — 1-click `rollback`, dead-man auto-rollback, or Safe Mode |
| [`bin/ab-clean-curve.exe`](bin/ab-clean-curve.exe) | Clean MSI Afterburner VF-curve inspector & generator (`800 mV` Cool / `850 mV` Balanced / Custom) built from `[Profile1]` stock data—eliminating the stale-base `800 mV` clamping bug and `+28 MHz` thermal-bin overshoot. | **Yes** — automatic `.cfg` backup & `restore` command |

## Supported Hardware

- **Platform:** Dell / Alienware laptops by default (`SMBIOS Dell/Alienware` or PCI Subsystem Vendor `0x1028`). **Non-Dell RTX 30-series (`GA10x`) laptops** whose live VBIOS passes `diagnose`'s strict power-topology check are supported via explicit opt-in (`apply --allow-non-dell` or confirming the prompt in interactive Option `2`).
- **GPU (main `v2.2.0`):**
  - **Ampere Mobile (`GA10x`, `0x2410–0x25FF`):** RTX 3050 / 3050 Ti / 3060 / 3070 / 3070 Ti / 3080 / 3080 Ti Laptop GPU
  - **Turing Mobile (`TU10x` / `TU116`, opt-in via `--allow-turing`):** RTX 2060 / 2070 / 2080 (incl. Super) & GTX 1660 Ti Laptop GPU (`425–430 KiB` relocated `v2 Live NVVDD TGP`, dual-bank SPI `.rom` dumps supported)
  - **Ada Mobile (`AD10x`, RTX 4050–4090):** maintained on separate [`experimental/rtx-40-ada`](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/tree/experimental/rtx-40-ada) branch (`1 MiB` registry cap, awaiting live hardware confirmation)
- **OS / Driver:** Windows 10/11 x64, NVIDIA R510+ through R621+ drivers (verified on `576.80`, `610.62`, and `621.24`)

### Confirmed Working Systems

| Laptop | GPU & PCI ID | Driver | Before → After (`@ 850 mV` flat cap) |
| :--- | :--- | :--- | :--- |
| **Dell G15 5510** *(default)* | RTX 3060 Laptop (`GA106`, `10DE:2520`, Subsys `1028:0A64`) | `610.62` | `752.7 W / 210 MHz` → **`1,800–1,852 MHz @ 850 mV`** (`1,993` Steel Nomad, `77 °C` peak) |
| **Hansung TFG5577XG** *(non-Dell opt-in)* | RTX 3070 Laptop (`GA104`, `10DE:249D`, Subsys `1D05:1113`) | `621.24` | `624 W / 210 MHz` → **`1,710 MHz @ 850 mV`** (`95%` load, `70.7 °C` GPU / `77.1 °C` hotspot) |
| **ASUS TUF Gaming F17 (`FX706HEB`)** *(non-Dell opt-in)* | RTX 3050 Ti Laptop (`GA107`, `10DE:25A0`, Subsys `1043:142C`) | `576.80` | `752.7 W / 210–308 MHz` → **`1,800 MHz @ 850 mV`** (`~6.1 W` spoofed, full boost restored) |

> **Related diagnosis (Issue #1):** An **ASUS TUF F15 (`FX506HCB`, RTX 3050 `GA107`)** also reported the identical `752.673 W` / `22.715 V` broken rail fault signature while keeping live `NVVDD` output telemetry.

> [!IMPORTANT]
> **v2.1 Full Live Telemetry vs. v1 `--static-6w` Fallback:**
> By default, **v2.1** detects your GPU's healthy on-die/VRM silicon sensors (`ch[18]` `MSVDD` + `ch[19]` `NVVDD`) and rewires `Board` (`ch[0]`), `GPU Chip` (`ch[1]`/`ch[11]`), and `PWR_SRC` (`ch[12]`) in unused `rel[]` slots so NVIDIA drivers/GPU-Z report live power across all healthy rails (e.g. `24.8 W Board = 13.1 W Chip + 11.7 W PWR_SRC` at idle → `~63–72 W` @ `850 mV` gaming → `~126–140 W` stock Dynamic Boost) and restore native TGP power protection. If a GPU lacks healthy `class=1` silicon sensors (or if you prefer the original flat constant-rail workaround via `--static-6w` / menu Option `6`), **pair with a flat `800 mV` or `850 mV` curve in `ab-clean-curve.exe`**, enable the **87 °C thermal watchdog**, and run only on AC power.

> **Offline cross-die topology verification:** `build-offline` (v2.2) passed across **14 reference Mobile VBIOS images**: Dell, ASUS, HP, and MSI **Ampere** (`RTX 3050 / 3050 Ti GA107`, `RTX 3060 GA106`, `RTX 3070 / 3070 Ti / 3080 8GB & 16GB GA104`), plus **Turing** (`GTX 1660 Ti TU116`, `RTX 2060 / 2070 / 2080 TU106/TU104`).

## Quick Start

1. **Diagnose or Export Anonymized Issue Report (Read-Only, No Admin Required):**
   ```powershell
   .\bin\dell-nv-210mhz-fix.exe diagnose
   .\bin\dell-nv-210mhz-fix.exe diagnose --report
   ```
2. **Check If Driver Update Wiped Override (`0` = active, `2` = missing):**
   ```powershell
   .\bin\dell-nv-210mhz-fix.exe check-reapply
   ```
3. **Apply GPU Fix + Clean Undervolt Curve:**
   - [Guide 01 — Dell NVIDIA 210 MHz Fix (`apply`, `--msvdd-weight`, `rollback`, Thermal Guard, Safe Mode)](docs/01-DELL-NVIDIA-210MHZ-FIX.md)
   - [Guide 02 — Clean Afterburner Undervolt Curve (`800 mV` / `850 mV`)](docs/02-CLEAN-AFTERBURNER-UNDERVOLT.md)

## Building from Source

Zero external dependencies — compiles cleanly with [Zig](https://ziglang.org/) (`0.16+`):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1
```

## License

Licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see [LICENSE](LICENSE). Free and open source; modified or redistributed versions must remain open source under GPLv3.

**GPU Power-Telemetry & Thermal Safety Disclaimer:** `dell-nv-210mhz-fix` modifies GPU power-topology relationships and current-correction slopes in a Windows driver registry override (not permanent VBIOS flash) to bypass a faulty frozen-power telemetry lock. In v2 Live `NVVDD` TGP mode, board power is estimated from `MSVDD` + `NVVDD` silicon rails (`1.00×const + 1.25×MSVDD + 1.50×NVVDD`); in `--static-6w` mode, reported power stays flat (`~6.1 W`) and stock TGP throttling is bypassed. Users should pair it with a flat voltage/frequency cap (`ab-clean-curve` / MSI Afterburner) and monitor GPU temperatures on AC power.

## Support

This toolkit is and will always remain **100% free and open source (GPL-3.0)**. If it saved your laptop and you'd like to say thanks, optional support is welcome via **[GitHub Sponsors](https://github.com/sponsors/SimphiweGithub)**.
