# Guide 01 — Fixing the Dell RTX 30-Series `210 MHz` Power-Cap Lock (`dell-nv-210mhz-fix.exe`)

## 1. Confirm You Have This Exact Bug

Run **Diagnose** (double-click `bin\dell-nv-210mhz-fix.exe` → Option `1`, or run `bin\dell-nv-210mhz-fix.exe diagnose`):

You have this bug if all of the following match:
- Your laptop is a **Dell** or **Alienware** with an **RTX 30-series Laptop GPU** (`GA10x`).
- Under load (gaming or benchmark), core clock is pinned at **`210 MHz`** (or only moves via fixed `+MHz` offsets).
- `SW Power Cap Flag` says **`ACTIVE`**.
- `Reported Power` is frozen at an absurdly high number (commonly **`600–800 W`** at idle, e.g. `752.67 W` on a `95 W` / `115 W` laptop GPU).
- `Parse Failed` does **not** occur — VBIOS topology prints `TGP row=...`, `constant rail ch=...`, `Class-5 Sense Ch` entries with `slope=4096`, and (for v2 Live TGP) `Live Silicon Ch` + `v2 Live TGP READY`.

---

## 2. How `dell-nv-210mhz-fix.exe` Fixes It Safely

1. **No GPU Flashing:** Reads your laptop's **own running VBIOS** straight from the NVIDIA driver via `nvapi64.dll` (so it preserves your exact board ID, fan tables, memory timings, and TGP).
2. **Dynamic Topology Patch (v2.1 Full Live Telemetry + Automatic v1 Fallback):**
   - **v2.1 Full Live Telemetry (default when `Live Silicon Ch` + free `rel[]` slots exist):** Leaves shared relationships untouched and writes into unused `rel[]` slots (`rel[15..19]`):
     - `C0` (`Board Power Draw`) → `1.00×const + 1.25×MSVDD + 1.50×NVVDD` (restores **live wattage + native NVIDIA TGP protection**)
     - `C1` & `C11` (`GPU Chip Power Draw`) → pure physical silicon `1.00×MSVDD + 1.00×NVVDD` (which also makes stock `C12` `PWR_SRC = C0 - C11` live VRAM + VRM + board overhead, e.g. GPU-Z `24.8 W Board = 13.1 W Chip + 11.7 W PWR_SRC`)
   - **v1 Static-6W Fallback (automatic if no live silicon channels, or forced via `--static-6w` / Option `6`):** Points `C0` directly to the constant-power rail (`~6.1 W`) if the `NVVDD` sensor itself is faulty.
   - In **both modes**, scales broken `class-5` input rails `ch[3]`/`ch[5]` (`4096 -> 32`, keeping `pol[9]`'s `8 A` cap muted) and updates the 8-bit ROM checksum.
3. **EFI GOP Gap Relocation:** Strips the intervening EFI GOP image (`code_type = 0x03`) so the patched VBIOS shrinks below NVIDIA driver's **`524,288`-byte (`512 KiB`)** registry override buffer ceiling.
4. **Triple Rollback Protection:**
   - Backs up your untouched stock VBIOS to `bin\backups\stock-vbios-backup.bin`.
   - Arms a **`+2 minute` dead-man timer** AND a **`SYSTEM @ONSTART` boot-time rollback** task *before* writing `HKLM\...\00xx\vbios` and restarting the GPU via `pnputil`.
   - Requires typing **`YES`** within 60 seconds after the display comes back; if your screen stays black or you close the window, Windows automatically deletes the override and restores stock VBIOS!

---

## 3. Step-by-Step Instructions

1. Plug in your **Dell AC charger**.
2. Save and close all open games/apps (screen will flicker briefly during GPU driver restart).
3. Double-click `bin\dell-nv-210mhz-fix.exe` (or open **Administrator PowerShell**) and run Option **`2` (`Apply 210 MHz Fix — v2 Live NVVDD TGP`)**.
   *(Use **Option `6`** or `apply --static-6w` only if your laptop's `NVVDD` silicon sensor is also faulty.)*
4. When your desktop returns (~2–5 seconds), verify the output says `Post-restart NVAPI readback: MATCH` and type **`YES`** + Enter within 60 seconds to disarm the dead-man rollback.
5. **Recommended:** Choose Option **`4` (`Enable 87 C Thermal Watchdog`)** — if your GPU ever hits `>= 87 °C` for 15 seconds continuously, it automatically removes the override.
6. **Recommended (Required if using v1 `--static-6w`):** Proceed to [02 — Clean Afterburner Undervolt Curve Guide](02-CLEAN-AFTERBURNER-UNDERVOLT.md) for a cooler/quieter flat `850 mV` curve (~`16 °C` cooler in heavy UE5 loads)!

---

## 4. Reverting & Emergency Safe Mode Recovery

- **Normal uninstall:** Run `bin\dell-nv-210mhz-fix.exe rollback` (or Option `3` in the menu).
- **After an NVIDIA driver update / clean install:** Clean driver installs clear the `00xx\vbios` registry override. Run `bin\dell-nv-210mhz-fix.exe check-reapply` to check status (exits `0` if active, `2` if absent), then re-run `apply` (or `apply --allow-non-dell`).
- **Reporting a new laptop or issue:** Run `bin\dell-nv-210mhz-fix.exe diagnose --report` and paste the anonymized Markdown block into a GitHub issue.
- **Optional live-TGP weight tuning:** Advanced users on different GPU memory/TGP tiers can override the default `125%` `MSVDD` and `150%` `NVVDD` multipliers via `--msvdd-weight <50..250>` and `--nvvdd-weight <50..250>` on `apply` or `build-offline`.
- **If Windows ever fails to display on boot (Safe Mode recovery):**
  1. Hold **Shift** while clicking Restart (or power-cycle 3 times to enter Windows Recovery) → **Troubleshoot → Advanced options → Startup Settings → Restart → Press `4` (Safe Mode)**.
  2. Open **Command Prompt (Admin)** or PowerShell and delete the `vbios` value (or run `dell-nv-210mhz-fix.exe rollback`):
     ```cmd
     reg delete "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\0001" /v vbios /f
     ```
     *(Check `\0000`, `\0001`, `\0002` with `reg query ... /v MatchingDeviceId` to match `pci\ven_10de`.)*
