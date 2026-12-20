# NVIDIA Mobile `210 MHz` Power-Cap Workaround & Clean Undervolt Curve Kit (`v3.1.1`)

> **[Download Latest Release (`v3.1.1` Windows `.zip` + Linux `.tar.gz`)](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/releases/latest)** • Sibling fix: **[Dell G15 5510 CPU Undervolt Unlock](https://github.com/SimphiweGithub/Dell-G15-5510-CPU-Undervolt-Unlock)**

Standalone Windows executables and modular C11 source tools (`src/core/` + `src/win32/`) for **NVIDIA laptop GPUs** (Dell, Alienware, ASUS, MSI, HP, Lenovo, Tongfang/Avell/Monster, Clevo, etc.) stuck at **`210 MHz` / `300 MHz` (`SW Power Cap: Active`)** on modern NVIDIA drivers due to frozen implausible board-power telemetry (e.g., `~752.67 W`, `624 W`, `~590 W`, or `~169 W` at idle).

## Tools Included

| Executable | Purpose | Reversible? |
| :--- | :--- | :--- |
| [`bin/nv-210mhz-fix.exe`](bin/nv-210mhz-fix.exe) | Dynamic NVAPI VBIOS parser, Power Sensors Table (`0x20`) verifier, in-memory **dry-run preflight** & `--dump-vbios`, **Live Silicon Telemetry** (`Board` `C0` = `1.00×const + 1.25×MSVDD + 1.50×NVVDD`, `GPU Chip` `C1`/`C11` = `1.00×MSVDD + 1.00×NVVDD`, `PWR_SRC` `C12` = `C0 - C11`, with automatic & `--static-6w` v1 fallback), broken `class-5` slope scaling (`4096 -> 32`), `<= 512 KiB` relocator (`FWSEC_DBG` `0x45` relocation on Ada Mobile with `FWSEC_PROD` `0x85` untouched, plus per-image `PCIR`/`NPDS` checksum repair), `reapply` after driver updates, and `REG_BINARY vbios` registry override manager (**no permanent GPU SPI flash**). Includes **TGP-scaled post-restart sanity check**, **60-second dead-man rollback**, **`--reboot-apply` / `confirm` 3-minute post-boot rollback** for `616.x+` drivers, auto-generated **`backups\EMERGENCY-UNDO.cmd`**, and optional **87 °C thermal watchdog**. | **Yes** — 1-click `rollback`, `EMERGENCY-UNDO.cmd`, dead-man auto-rollback, or Safe Mode |
| [`bin/ab-clean-curve.exe`](bin/ab-clean-curve.exe) | Clean MSI Afterburner VF-curve inspector & generator (`800 mV` Cool / `850 mV` Balanced / Custom) built from `[Profile1]` stock data—eliminating the stale-base `800 mV` clamping bug and `+28 MHz` thermal-bin overshoot. | **Yes** — automatic `.cfg` backup & `restore` command |

## Supported Hardware

- **Platform:** **Universal** — works on any Windows laptop OEM (Dell/Alienware, ASUS, MSI, HP, Lenovo, Tongfang/Avell/Monster, Clevo) whose live VBIOS passes `diagnose`'s strict power-topology & dry-run preflight checks. *(Legacy `--allow-non-dell`, `--allow-turing`, and `--allow-experimental-ada` flags are kept as silent no-op aliases.)*
- **GPU (`v3.0.0`):**
  - **Ada Mobile (`AD10x`, RTX 4050 / 4060 / 4070 / 4080 / 4090 Laptop GPU):** universal `<= 512 KiB` relocation into the unused `FWSEC_DBG` (`0x45`) slot (`FWSEC_PROD` `0x85` untouched) + `--reboot-apply` / `confirm` for `616.x+` drivers
  - **Ampere Mobile (`GA10x`, `0x2410–0x25FF`):** RTX 3050 / 3050 Ti / 3060 / 3070 / 3070 Ti / 3080 / 3080 Ti Laptop GPU
  - **Turing Mobile (`TU10x` / `TU116` / `TU117`):** RTX 2060 / 2070 / 2080 (incl. Super) & GTX 1650 / 1650 Max-Q / 1650 Ti / 1660 Ti Mobile (`282–430 KiB` relocated `v2 Live NVVDD TGP`, dual-bank SPI `.rom` dumps & trailing `NBSI` `0x70` images supported)
- **OS / Driver:** Windows 10/11 x64, NVIDIA R510+ through R621+ drivers (verified on `576.80`, `610.62`, `610.74`, `621.24`, and `621.47`)

### Confirmed Working Systems

| Laptop | GPU & PCI ID | Driver | Before → After |
| :--- | :--- | :--- | :--- |
| **Avell STORM BS** *(Tongfang)* | RTX 4050 Laptop (`AD107`, `10DE:28A1`, Subsys `1D05:1243`) | `621.47` | `~590 W / 210 MHz` → **`2,370 MHz / 8,001 MHz`** (`8.66–14.12 W` live idle, `800 mV` curve, `--reboot-apply`) |
| **Dell G15 5510** | RTX 3060 Laptop (`GA106`, `10DE:2520`, Subsys `1028:0A64`) | `610.62` | `752.7 W / 210 MHz` → **`1,800–1,852 MHz @ 850 mV`** (`1,993` Steel Nomad, `77 °C` peak) |
| **Dell G15 5515** | RTX 3060 Laptop (`GA106`, `10DE:2560`, Subsys `1028:0A6E`) | `621.01` | `632–638 W / 210 MHz` → **`1,680–1,930 MHz` @ full `130 W` TGP** (`6–17 W` idle, `37–60 °C`, Chinese Win11, `--reboot-apply`) |
| **Eluktronics MAX-17 (2022)** *(Tongfang)* | RTX 3070 Ti Laptop (`GA104`, 150 W) | `621.47` | `752.07 W / 210 MHz` → **`22.93 W` idle / `107.78 W` in-game** (*Dragon's Dogma 2* `15–27` → **`69–115 FPS`**, `--reboot-apply`) |
| **Hansung TFG5577XG** | RTX 3070 Laptop (`GA104`, `10DE:249D`, Subsys `1D05:1113`) | `621.24` | `624 W / 210 MHz` → **`1,710 MHz @ 850 mV`** (`95%` load, `70.7 °C` GPU / `77.1 °C` hotspot) |
| **Monster Tulpar T7 V21.8** *(Tongfang)* | RTX 3070 Laptop (`GA104`, `10DE:249D`, Subsys `1D05:1147`) | `621.47` | `752.67 W / 210 MHz` → **`1,620 MHz @ 800 mV`** (`7–17 W` idle, `36–55 W` in-game, `68 °C` GPU, `--reboot-apply`) |
| **MSI GE76 Raider 11UE** | RTX 3060 Laptop (`GA106`, `10DE:2520`, Subsys `1462:1305`) | `621.47` | `752.67 W / 210 MHz` → **`1,702 MHz`** (`20.73 W` live idle, `--reboot-apply`) |
| **Lenovo Legion 5 Pro (`82JQ`)** *(Linux)* | RTX 3060 Laptop (`GA106M`, `10DE:2560`, Subsys `17AA:3A80`) | `620.73.04` *(Fedora 45 `nvidia-open`)* | `752.7 W / 210 MHz` → **`1,747–1,875 MHz` @ full `130 W` TGP** (`56.2 °C`, `0 Xid`, Secure Boot & SELinux on) |
| **ASUS TUF Gaming F17 (`FX706HEB`)** | RTX 3050 Ti Laptop (`GA107`, `10DE:25A0`, Subsys `1043:142C`) | `576.80` | `752.7 W / 210–308 MHz` → **`1,800 MHz @ 850 mV`** (`~6.1 W` spoofed, full boost restored) |
| **MSI GF63 Thin 11SC** | GTX 1650 Max-Q (`TU117M`, `10DE:1F9D`, Subsys `1462:132E`) | `610.74` | `168.7 W / 300 MHz` → **`1,350 MHz` in-game** (`2.6 W` idle, `11.7 W` @ 54% load, `40.8 °C`) |

> **Related diagnosis:** **ASUS TUF F15 (`FX506HCB`, RTX 3050 `GA107`)** (Issue #1) matched the identical `752.673 W` / `22.715 V` broken rail fault signature while keeping live `NVVDD` output telemetry.

> [!IMPORTANT]
> **Live Silicon Telemetry vs. `--static-6w` Fallback:**
> By default, `nv-210mhz-fix.exe` cross-checks `BIT[P]+0x28` (Power Sensors Table `0x20`) to verify healthy on-die/VRM silicon sensors (`type=0x02`, `MSVDD` + `NVVDD`) and rewires `Board` (`ch[0]`), `GPU Chip` (`ch[1]`/`ch[11]`), and `PWR_SRC` (`ch[12]`) in unused `rel[]` slots so NVIDIA drivers/GPU-Z report live power across all healthy rails and restore native TGP power protection. If a GPU lacks healthy `class=1` silicon sensors (or if you prefer the original flat constant-rail workaround via `--static-6w` / menu Option `8`), **pair with a flat `800 mV` or `850 mV` curve in `ab-clean-curve.exe`**, enable the **87 °C thermal watchdog**, and run only on AC power.

## Quick Start

1. **Diagnose, Run Dry-Run Preflight, or Dump Stock VBIOS (Read-Only, No Admin Required):**
   ```powershell
   .\bin\nv-210mhz-fix.exe diagnose
   .\bin\nv-210mhz-fix.exe diagnose --report
   .\bin\nv-210mhz-fix.exe diagnose --dump-vbios
   ```
2. **Check If Driver Update Wiped Override (`0` = active, `2` = missing) & Re-Apply:**
   ```powershell
   .\bin\nv-210mhz-fix.exe check-reapply
   .\bin\nv-210mhz-fix.exe reapply
   ```
3. **Apply GPU Fix + Clean Undervolt Curve:**
   - [Guide 01 — NVIDIA Mobile 210 MHz Fix (`apply`, `reapply`, `rollback`, `EMERGENCY-UNDO.cmd`, Safe Mode)](docs/01-NVIDIA-210MHZ-FIX.md)
   - [Guide 02 — Clean Afterburner Undervolt Curve (`800 mV` / `850 mV`)](docs/02-CLEAN-AFTERBURNER-UNDERVOLT.md)

## Building from Source

Zero external dependencies — compiles cleanly with [Zig](https://ziglang.org/) (`0.16+`):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1
```

## License

Licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see [LICENSE](LICENSE). Free and open source; modified or redistributed versions must remain open source under GPLv3.

**GPU Power-Telemetry & Thermal Safety Disclaimer:** `nv-210mhz-fix` modifies GPU power-topology relationships and current-correction slopes in a Windows driver registry override (not permanent VBIOS flash) to bypass a faulty frozen-power telemetry lock. In Live Silicon Telemetry mode, board power is estimated from verified `MSVDD` + `NVVDD` silicon rails (`1.00×const + 1.25×MSVDD + 1.50×NVVDD`); in `--static-6w` mode, reported power stays flat (`~6.1 W`) and stock TGP throttling is bypassed. Users should pair it with a flat voltage/frequency cap (`ab-clean-curve` / MSI Afterburner) and monitor GPU temperatures on AC power.

## Support

This toolkit is and will always remain **100% free and open source (GPL-3.0)**. If it saved your laptop and you'd like to say thanks, optional support is welcome via **[GitHub Sponsors](https://github.com/sponsors/SimphiweGithub)**.
