# Guide 01 — Fixing the Dell RTX 30-Series `210 MHz` Power-Cap Lock (`dell-nv-210mhz-fix.exe`)

## 1. Confirm You Have This Exact Bug

Run **Diagnose** (double-click `bin\dell-nv-210mhz-fix.exe` → Option `1`, or run `bin\dell-nv-210mhz-fix.exe diagnose`):

You have this bug if all of the following match:
- Your laptop is a **Dell** or **Alienware** with an **RTX 30-series Laptop GPU** (`GA10x`).
- Under load (gaming or benchmark), core clock is pinned at **`210 MHz`** (or only moves via fixed `+MHz` offsets).
- `SW Power Cap Flag` says **`ACTIVE`**.
- `Reported Power` is frozen at an absurdly high number (commonly **`600–800 W`** at idle, e.g. `752.67 W` on a `95 W` / `115 W` laptop GPU).
- `Parse Failed` does **not** occur — VBIOS topology prints `TGP row=...`, `constant rail ch=...`, and one or more `Class-5 Sense Ch` entries with `slope=4096`.

---

## 2. How `dell-nv-210mhz-fix.exe` Fixes It Safely

1. **No GPU Flashing:** Reads your laptop's **own running VBIOS** straight from the NVIDIA driver via `nvapi64.dll` (so it preserves your exact board ID, fan tables, memory timings, and TGP).
2. **Dynamic Topology Patch:**
   - Rewires the TGP board-power channel (`C0`) to its static constant-power rail (e.g., `C10`, `6.1 W`).
   - Scales `curr_corr_slope` on the faulty `class-5` current-sense channels (`4096 -> 32`, i.e., `1/128`) and updates derived channel relations + 8-bit ROM checksum.
3. **EFI GOP Gap Relocation:** Strips the intervening EFI GOP image (`code_type = 0x03`) so the patched VBIOS shrinks below NVIDIA driver's **`524,288`-byte (`512 KiB`)** registry override buffer ceiling.
4. **Triple Rollback Protection:**
   - Backs up your untouched stock VBIOS to `bin\backups\stock-vbios-backup.bin`.
   - Arms a **`+2 minute` dead-man timer** AND a **`SYSTEM @ONSTART` boot-time rollback** task *before* writing `HKLM\...\00xx\vbios` and restarting the GPU via `pnputil`.
   - Requires typing **`YES`** within 60 seconds after the display comes back; if your screen stays black or you close the window, Windows automatically deletes the override and restores stock VBIOS!

---

## 3. Step-by-Step Instructions

1. Plug in your **Dell AC charger**.
2. Save and close all open games/apps (screen will flicker briefly during GPU driver restart).
3. Double-click `bin\dell-nv-210mhz-fix.exe` (or open **Administrator PowerShell**) and run Option **`2` (`Apply 210 MHz Slope Fix`)**.
4. When your desktop returns (~2–5 seconds), verify the output says `Post-restart NVAPI readback: MATCH` and type **`YES`** + Enter within 60 seconds to disarm the dead-man rollback.
5. **Recommended:** Choose Option **`4` (`Enable 87 C Thermal Watchdog`)** — if your GPU ever hits `>= 87 °C` for 15 seconds continuously, it automatically removes the override.
6. **Mandatory Next Step:** Proceed immediately to [02 — Clean Afterburner Undervolt Curve Guide](02-CLEAN-AFTERBURNER-UNDERVOLT.md) so the GPU doesn't boost all the way up to hot `1.08 V` spikes!

---

## 4. Reverting & Emergency Safe Mode Recovery

- **Normal uninstall:** Run `bin\dell-nv-210mhz-fix.exe rollback` (or Option `3` in the menu).
- **If Windows ever fails to display on boot (Safe Mode recovery):**
  1. Hold **Shift** while clicking Restart (or power-cycle 3 times to enter Windows Recovery) → **Troubleshoot → Advanced options → Startup Settings → Restart → Press `4` (Safe Mode)**.
  2. Open **Command Prompt (Admin)** or PowerShell and delete the `vbios` value (or run `dell-nv-210mhz-fix.exe rollback`):
     ```cmd
     reg delete "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\0001" /v vbios /f
     ```
     *(Check `\0000`, `\0001`, `\0002` with `reg query ... /v MatchingDeviceId` to match `pci\ven_10de`.)*
