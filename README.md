# [EXPERIMENTAL BRANCH: `experimental/rtx-40-ada`] NVIDIA RTX Mobile `210 MHz` (`752 W`) Fix

> [!WARNING]
> **Experimental RTX 40-Series (`AD10x` Mobile) Branch (`v2.3-ada-exp`):** Live testing on an RTX 4050 Laptop GPU (`10DE:28A1`, Driver `621.47`) confirmed that `nvlddmkm` still enforces a hard **`512 KiB` (`524,288 B`)** ceiling on `REG_BINARY vbios` overrides for Ada (`AD10x`). `v2.3-ada-exp` now implements a **universal `<= 512 KiB` Ada Mobile relocator** (`r_low` -> legacy zero area, `VFE` slides below `0x80000`, `r_tail` -> dead debug-silicon `FWSEC_DBG` `0x45` slot — skipped unconditionally on production-fused GPUs in NVIDIA's `kern_vbios.c`, while leaving `FWSEC_PROD` `0x85` 100% untouched) plus **`--reboot-apply` + `confirm`** for `616.x+ / 621.x` drivers.
> - **Offline verification (`build-offline`):** Passed `18/18` (`6` SPI bank0 + `6` simulated live NVAPI + `6` `--static-6w`) across ASUS, MSI, and Clevo RTX `4050 / 4060 / 4070 / 4080 / 4090 Mobile` VBIOS images (`518,656 B`–`519,680 B`, **`4.6–5.6 KiB` under `512 KiB`**) with `v2.1 Full Live Telemetry + GPU Chip + PWR_SRC`, zero unexplained references, zero checksum errors, and untouched `FWSEC_PROD` (`0x85`).
> - **How to test safely (Driver `>= 616.x` / `621.x`):**
>   1. Run `dell-nv-210mhz-fix.exe diagnose --report` first.
>   2. Run as Admin: `dell-nv-210mhz-fix.exe apply --allow-experimental-ada --reboot-apply` (add `--allow-non-dell` if non-Dell). This stages the `<= 512 KiB` override and arms a **3-minute post-boot auto-rollback task**.
>   3. Perform a full **Windows Restart** (`Start -> Restart`; do not use Fast Startup Shut Down).
>   4. Within **3 minutes** of login, check `dell-nv-210mhz-fix.exe diagnose` and run `dell-nv-210mhz-fix.exe confirm` (Admin) to disarm auto-rollback. If the display is unusable, wait 3 minutes and Windows automatically deletes `vbios` and restores stock.
> - **Looking for stable Turing (`RTX 20` / `GTX 1660 Ti`) & Ampere (`RTX 30`)?** Switch back to [`main` / Latest Release (`v2.2.0`)](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/releases/latest).

# NVIDIA RTX Mobile `210 MHz` (`752 W` Power Telemetry) Fix & Investigation

> **[Download Latest Release (`v2.2.0` standalone `.zip`)](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/releases/latest)** — no need to clone the full `evidence/` archive.
>
> **RTX 40-series (`AD10x` Mobile) testers:** See the separate [`experimental/rtx-40-ada`](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/tree/experimental/rtx-40-ada) branch (`4050`–`4090 Mobile` parser with `1 MiB` registry ceiling, awaiting live RTX 40 hardware verification).
>
> **Dell G15 5510 owners:** Also see **[Dell G15 5510 CPU Undervolt Unlock (`EC 0x0E9A` + `CpuSetup`)](https://github.com/SimphiweGithub/Dell-G15-5510-CPU-Undervolt-Unlock)** if ThrottleStop / Intel FIVR keeps re-locking after BIOS Recovery.

This project documents a Dell G15 5510 RTX 3060 Laptop GPU that reported implausible power readings and remained near `210 MHz` on modern NVIDIA drivers, and ships a standalone Windows toolkit that dynamically restores live silicon power telemetry, native TGP protection, and clean voltage-capped Afterburner curves across affected **RTX 30-series (Ampere `GA10x`)** and **RTX 20-series / GTX 1660 Ti (Turing `TU10x`/`TU116`, `--allow-turing`)** laptops.

## Standalone RTX Mobile Toolkit (`dell-210mhz-toolkit/`)

For **Dell / Alienware RTX 30-series** laptops by default — **non-Dell RTX 30-series (`GA10x`) laptops** via `--allow-non-dell`, and offline-verified **Turing Mobile (`RTX 2060/2070/2080` + `GTX 1660 Ti Mobile`)** laptops via `--allow-turing` (or interactive Option `2`) — hitting the `210 MHz` `SW Power Cap: Active` bug with frozen impossible wattage (`> 250 W` at idle), use the standalone zero-dependency Windows executables in [`dell-210mhz-toolkit/`](dell-210mhz-toolkit/README.md):

- **[`dell-nv-210mhz-fix.exe`](dell-210mhz-toolkit/bin/dell-nv-210mhz-fix.exe)** *(v2.2.0 Full Live Telemetry)* — Dynamically reads each laptop's **own running VBIOS** via NVAPI (plus single/dual-bank SPI `.rom` support in `build-offline`), parses BIT + Power Budget (`0x30`) + Power Topology (`0x20`), rewires `C0` (`Board Power Draw`) to **healthy live silicon rails (`1.00×const + 1.25×MSVDD + 1.50×NVVDD` on Ampere, or `1.00×const + 1.60×NVVDD` on Turing)** and `C1`/`C11` (`GPU Chip Power Draw`) to **pure live silicon (`1.00×MSVDD + 1.00×NVVDD`)** (keeping `C12` `PWR_SRC = Board - GPU Chip` live too, restoring **live wattage telemetry and native TGP / Dynamic Boost protection** on modern drivers, with automatic & `--static-6w` fallback to v1), scales broken `class-5` slopes (`4096 -> 32`), strips the EFI GOP gap below `512 KiB`, writes a reversible `REG_BINARY vbios` driver override (**no permanent GPU SPI flash**), and arms a **60-second dead-man rollback**, **boot rollback**, and optional **87 °C thermal watchdog**.
- **[`ab-clean-curve.exe`](dell-210mhz-toolkit/bin/ab-clean-curve.exe)** — Clean MSI Afterburner VF-curve generator (`1,702 MHz @ 800 mV` Cool / `1,850 MHz @ 850 mV` Balanced / Custom) built directly from `[Profile1]` stock data so you avoid the stale-base `800 mV` clamping bug and `+28 MHz` thermal-bin overshoot.

**Start here for the toolkit:** [Toolkit README](dell-210mhz-toolkit/README.md) • [Guide 01 — 210 MHz Fix](dell-210mhz-toolkit/docs/01-DELL-NVIDIA-210MHZ-FIX.md) • [Guide 02 — Clean Afterburner Curve](dell-210mhz-toolkit/docs/02-CLEAN-AFTERBURNER-UNDERVOLT.md)

### Live `v2.1` Restoration Verified (`Dell G15 5510`, Driver `610.62`)

- **GPU-Z live split (`v2.1` idle):** **`24.8 W` Board Power** = **`13.1 W` GPU Chip (`MSVDD + NVVDD`)** + **`11.7 W` `PWR_SRC` (VRAM + VRM + board)** (`8-Pin #1` & `MVDDC` stay muted at `1/128` for `8 A` policy safety).
- **Gaming (`850 mV` Profile 5, Clair Obscur: Expedition 33):** `62.7–72.1 W` Board Power (`1,800 MHz` core / `7,301 MHz` memory / `71 °C`, `SW Power Cap: Not Active`)
- **Unlimited-FPS stock curve test (`1.081 V`):** climbed to **`125.9–130.6 W` (`140.15 W` peak)** and cleanly engaged native voltage/clock modulation (`1,920 MHz @ 1.081 V → 1,387 MHz @ 0.763 V → 1,920 MHz`), without dropping to `210 MHz`.
- Also offline-verified (`build-offline` v2.2) across **14 reference Mobile VBIOS images**:
  - **Ampere (`GA10x`):** Dell, ASUS, HP, and MSI (`RTX 3050 / 3050 Ti GA107`, `RTX 3060 GA106`, `RTX 3070 / 3070 Ti / 3080 8GB & 16GB GA104`).
  - **Turing (`TU10x` / `TU116`, `--allow-turing`):** ASUS (`GTX 1660 Ti Mobile`, `RTX 2060 / 2070 / 2080 Mobile`, dual-bank SPI dumps -> `425–430 KiB` `v2 Live NVVDD TGP`).

### Confirmed Working Systems

| Laptop | GPU & PCI ID | Driver | Before → After (`@ 850 mV` flat cap) |
| :--- | :--- | :--- | :--- |
| **Dell G15 5510** *(default)* | RTX 3060 Laptop (`GA106`, `10DE:2520`, Subsys `1028:0A64`) | `610.62` | `752.7 W / 210 MHz` → **`1,800–1,852 MHz @ 850 mV`** (`1,993` Steel Nomad, `77 °C` peak) |
| **Hansung TFG5577XG** *(non-Dell opt-in)* | RTX 3070 Laptop (`GA104`, `10DE:249D`, Subsys `1D05:1113`) | `621.24` | `624 W / 210 MHz` → **`1,710 MHz @ 850 mV`** (`95%` load, `70.7 °C` GPU / `77.1 °C` hotspot) |
| **ASUS TUF Gaming F17 (`FX706HEB`)** *(non-Dell opt-in)* | RTX 3050 Ti Laptop (`GA107`, `10DE:25A0`, Subsys `1043:142C`) | `576.80` | `752.7 W / 210–308 MHz` → **`1,800 MHz @ 850 mV`** (`~6.1 W` spoofed, full boost restored) |

> **Related diagnosis (Issue #1):** An **ASUS TUF F15 (`FX506HCB`, RTX 3050 `GA107`)** also reported the identical `752.673 W` / `22.715 V` broken rail fault signature while keeping live `NVVDD` output telemetry.

---

<details>
<summary>Legacy Machine-Specific Switch (<code>tools/GPU-Slope-Switch.cmd</code> — Dell G15 5510 Archive)</summary>

[Historical results and limitations](evidence/analysis/slope-override-results-2026-11-11.md). This legacy switch is **machine-specific** to the investigated Dell G15 5510 (`10DE:2520`, Subsys `1028:0A64`) using the older static `6.1 W` image; for all Dell & non-Dell RTX 30-series units, use `dell-nv-210mhz-fix.exe` above.

1. Keep the repository's folders together. In File Explorer open `tools` and double-click [GPU-Slope-Switch.cmd](tools/GPU-Slope-Switch.cmd).
2. Choose **1** for Status, **2** to Enable the override, **3** to Disable it, or **Q** to quit.
3. For Enable or Disable, type `Enable` or `Disable` when prompted and approve Administrator elevation. The switch restarts the GPU device.
4. Loads [this hash-checked static-6W image](evidence/runs/OFFLINE-ONLY-current-slope-relocated-20261110.bin) via driver registry override (does not flash VBIOS).

</details>

## Results at a glance

- Before the image override: approximately 210 MHz core with the old manual +1000 MHz offset removed, alongside a fixed, implausible power reading (`752.7 W`), scoring **1,539** in 3DMark Steel Nomad at `~1,200 MHz` (`+1000 MHz` floor shift).
- After the override (stock curve): boost reached `1,935–1,980 MHz` @ `1.081 V` (`1,793` Steel Nomad, `~84.3 °C` peak).
- Legacy Profile 4 (`800 mV` stale-base curve): earlier `1,900 MHz @ 825 mV` targets clamped to `800 mV` (`1,740–1,747 MHz`) because the cloned profile carried stale `2,212 MHz` base values above `800 mV`. Dialed down to `1,702 MHz @ 800 mV` (`7,300 MHz` memory) as the ultra-cool preset.
- Clean stock-based Profile 5 (`1,852 MHz @ 850 mV`, `7,301 MHz` memory, via `ab-clean-curve.exe`): **3DMark Steel Nomad scored `1,993` ("Excellent", `19.94 FPS`, +9.6% above the `1,818` same-hardware average)** at **`77.0 °C` peak** (`68.2 °C` avg — `7.3 °C` cooler than stock `1.081 V`).

## Screenshots

**Before:** GPU-Z reported a fixed, implausible 752.7 W board-power reading and a 210 MHz core clock. This screenshot was taken at low load; other tests recorded the same power reading under load.

![GPU-Z showing the implausible power readings and 210 MHz core clock](evidence/screenshots/highlights/01-before-invalid-power.png)

**With the override:** the render test showed 1935 MHz core and 1750.2 MHz memory. This is one observation, not a sustained stability result. The 6.1 W and other altered power readings are spoofed, and the screenshot shows a GPU temperature of 78.7 °C.

![GPU-Z render test showing restored core and memory clocks](evidence/screenshots/highlights/02-boost-and-memory-under-load.png)

**Clean `850 mV` curve + slope override (`1,993` Steel Nomad):** building Profile 5 cleanly from `[Profile1]` unlocked `850 mV` (`1,852 MHz` core / `7,301 MHz` memory), reaching **1,993 ("Excellent", `19.94 FPS`)** at `77.0 °C` peak.

![3DMark Steel Nomad 1993 score at 1852 MHz 850 mV](evidence/screenshots/highlights/04-steel-nomad-1993-850mv.jpg)

**v2.1 Full Live Telemetry (GPU-Z):** rewiring `C0` (`Board Power`), `C1`/`C11` (`GPU Chip Power`), and keeping `C12` (`PWR_SRC = Board - GPU Chip`) live on healthy silicon rails restores live, self-consistent wattage (`24.8 W Board = 13.1 W GPU Chip + 11.7 W PWR_SRC` at idle, right after the GPU restart gap visible on the graphs).

![GPU-Z showing v2.1 live Board Power, GPU Chip Power, and PWR_SRC Power telemetry](evidence/screenshots/highlights/05-v21-live-telemetry-gpuz.png)

The [GPU-Z specification screenshot](evidence/screenshots/highlights/03-gpu-specifications.png) records the GPU, driver, VBIOS version, and memory details from the investigation.

## Common Symptoms & FAQ

**How do I know if my laptop has this exact `210 MHz` bug?**
Open **GPU-Z** (Sensors tab) or **HWiNFO64** while plugged into AC power and running a 3D load:
- **GPU Clock** is stuck at **`210 MHz`** (sometimes `210–308 MHz`) even though **GPU Temperature** is cool (`35–60 °C`).
- **Board Power Draw** reports an impossible frozen number — most commonly **`752.67 W` / `752.7 W`**, **`624 W`**, or anything `> 250 W` at idle — and **PerfCap Reason** stays locked on **`Pwr`** (`SW Power Cap: Active`).
- Run `dell-nv-210mhz-fix.exe diagnose --report` (100% read-only) to confirm automatically before changing anything.

**Does this flash my GPU VBIOS chip or risk bricking my motherboard?**
**No.** `dell-nv-210mhz-fix.exe` never flashes the physical SPI ROM chip. It patches a copy of your own VBIOS in RAM and writes it to Windows' reversible driver registry override (`REG_BINARY vbios`), backed by a **60-second dead-man rollback** and boot rollback task. Running `remove` (or reinstalling drivers with DDU) restores stock immediately.

**Does it work on non-Dell laptops (ASUS TUF, MSI, HP, Lenovo, Tongfang/Hansung) or RTX 20 / GTX 1660 Ti Mobile?**
**Yes.** Affected **NVIDIA RTX 30-series Mobile (`GA10x`: RTX 3050, 3050 Ti, 3060, 3070, 3070 Ti, 3080)** laptops work with `--allow-non-dell` (or interactive Option `2`), and verified **Turing Mobile (`RTX 2060 / 2070 / 2080` & `GTX 1660 Ti Mobile`)** laptops work with `--allow-turing` (plus `--allow-non-dell` if non-Dell). Need **RTX 40-series (`AD10x` Mobile)** testing? Try the dedicated [`experimental/rtx-40-ada`](https://github.com/SimphiweGithub/Nvidia-RTX-Mobile-210MHz-Fix/tree/experimental/rtx-40-ada) branch.

**Why did my GPU revert to `210 MHz` after a Windows or NVIDIA driver update?**
A clean NVIDIA driver install replaces the GPU driver registry key. Run `dell-nv-210mhz-fix.exe check-reapply` to detect whether the override was cleared and reapply it cleanly from your current VBIOS.

## Find your way around

| Location | Purpose |
| --- | --- |
| [`dell-210mhz-toolkit/`](dell-210mhz-toolkit/README.md) | Standalone Dell RTX 30-series executables (`dell-nv-210mhz-fix.exe`, `ab-clean-curve.exe`), C11 source, and user guides. |
| [`llms.txt`](llms.txt) | Concise machine-readable project specification (symptoms, scope, CLI commands, and safety gates) for AI assistants and search crawlers. |
| [tools/](tools/README.md) | The machine-specific on/off switch, read-only captures, and historical experiment scripts. |
| [evidence/](evidence/README.md) | Results, analysis, raw captures, and the image required by the switch. |
| [Investigation write-up](RTX-Mobile-P8-Lock-Writeup.md) | Historical diagnosis and background; later findings are linked at the top. |
| [Slope override results](evidence/analysis/slope-override-results-2026-11-11.md) | Current observations, limitations, and unresolved questions. |

Some scripts and records are retained as investigation history. A script's presence does not mean it is a supported installer or safe to run on a different GPU. Existing paths are kept in place because the legacy switch and research scripts refer to them.

## License

Licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see [LICENSE](LICENSE). This project is 100% free and open source; any modified or redistributed versions must remain open source under GPLv3.

**GPU Power-Telemetry & Thermal Safety Disclaimer:** `dell-nv-210mhz-fix` modifies GPU power-topology relationships and current-correction slopes in a Windows driver registry override (not permanent VBIOS flash) to bypass a faulty frozen-power telemetry lock (`~752 W` / `210 MHz` SW Power Cap). In v2 Live `NVVDD` TGP mode, board power is estimated from on-die/VRM `MSVDD` + `NVVDD` silicon rails (`1.00×const + 1.25×MSVDD + 1.50×NVVDD`); in `--static-6w` fallback mode, reported power stays flat at `~6.1 W` and stock TGP throttling is bypassed. Users are still strongly advised to pair the fix with a flat voltage/frequency cap (via `ab-clean-curve` / MSI Afterburner), enable the 87 °C thermal guard, and monitor GPU temperatures on AC power.

## Support

This project is and will always remain **100% free and open source (GPL-3.0)**. If it saved your laptop from a motherboard replacement and you'd like to say thanks, optional support is welcome via **[GitHub Sponsors](https://github.com/sponsors/SimphiweGithub)**.
