# Guide 02 — Clean MSI Afterburner Undervolt Curve (`ab-clean-curve.exe`)

## Why You MUST Cap GPU Voltage After Fixing the `210 MHz` Lock

On the stock VF curve with the power-slope override active, your RTX 30-series GPU can boost up to **`1,935–1,980 MHz @ 1.081 V`** without TGP power throttling, quickly pushing laptop heatsink temperatures into the mid-80s °C.

By flattening the curve at **`800 mV` (`~1,702 MHz`)** or **`850 mV` (`~1,850 MHz`)**, dynamic power ($P \propto V^2 f$) drops by **35–45%** while keeping 95–100% of real-world gaming FPS.

## Why Not Just Drag Points in MSI Afterburner?

Two common traps happen when editing curves manually or importing old profiles:
1. **Stale-base clamping (`800 mV` wall):** Copying or editing a profile whose saved `VFCurve` carries stale base frequencies (such as `2,212 MHz` above `800 mV` paired with large negative offsets) causes the NVIDIA driver to evaluate every point above `800 mV` *lower* than `800 mV` and clamp the entire card permanently to `800 mV`.
2. **Temperature-bin shift (`+28 MHz`):** If your stock curve was captured hot (`~78 °C`), normal `60–70 °C` gaming runs two boost bins (`~28–30 MHz`) higher—often causing `1,850` targets to hit `1,880 MHz` and crash (`nvlddmkm` 153 / `DXGI_ERROR_DEVICE_HUNG`).

`ab-clean-curve.exe` avoids both traps by reading your unmodified `[Profile1]` stock VF table directly, compensating `+28 MHz`, and building a strictly monotonic ramp from `700 mV` to your target plateau.

---

## Step-by-Step Setup

1. **Prepare Stock Baseline in MSI Afterburner (Once):**
   - Open **MSI Afterburner**.
   - Click slot **`1`**, click **Reset** (`↺`), click **Apply** (`✓`), and click **Save** (`💾`) → click **`1`**.
   - *(This guarantees `[Profile1]` holds your GPU's real unmodified stock VF table.)*
2. **Inspect Your Profiles (Read-Only):**
   ```powershell
   .\bin\ab-clean-curve.exe inspect
   ```
   It will report every slot and flag any stale-base curve bug.
3. **Install Recommended Presets:**
   - **Cool Daily Preset (`~1,702 MHz @ 800 mV`, `+300 MHz` mem) in Slot 4:**
     ```powershell
     .\bin\ab-clean-curve.exe build --slot 4 --mv 800 --mhz 1702 --mem-mhz 300
     ```
   - **Balanced Performance Preset (`~1,850 MHz @ 850 mV`, `+300 MHz` mem) in Slot 5:**
     ```powershell
     .\bin\ab-clean-curve.exe build --slot 5 --mv 850 --mhz 1850 --mem-mhz 300
     ```
4. Open **MSI Afterburner**, click **`4`** or **`5`**, and click **Apply** (`✓`).
   *(Optionally enable **"Apply overclocking at system startup"** once you verify stability in a game or 3DMark Steel Nomad.)*
