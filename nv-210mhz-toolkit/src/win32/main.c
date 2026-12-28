#include "common_win32.h"
#include "win_gpu.h"
#include "win_safety.h"
#include "../core/vbios.h"
#include "../core/sha256.h"

#define TOOL_VERSION "v3.2.3"

static void sanitize_ver_component(const char *in, char *out, size_t out_sz) {
    size_t pos = 0;
    if (!out || out_sz == 0) return;
    if (in) {
        for (const char *p = in; *p && pos + 1 < out_sz; ++p) {
            unsigned char ch = (unsigned char)*p;
            out[pos++] = (isalnum(ch) || ch == '.' || ch == '_' || ch == '-') ? (char)ch : '_';
        }
    }
    if (pos == 0 && out_sz > 5) {
        memcpy(out, "stock", 5);
        pos = 5;
    }
    out[pos] = '\0';
}

static int dump_live_vbios_to_file(const live_gpu_ctx_t *ctx) {
    if (!ctx->nvapi_ok || !ctx->live_vbios || ctx->live_vbios_len == 0) {
        fprintf(stderr, "ERROR: No live VBIOS available from NVAPI to dump.\n");
        return 0;
    }
    wchar_t exe_dir[MAX_PATH], out_path[MAX_PATH];
    if (!get_exe_dir_w(exe_dir, MAX_PATH)) {
        fprintf(stderr, "ERROR: Could not determine executable directory.\n");
        return 0;
    }
    char clean_ver[64];
    sanitize_ver_component(ctx->vbios_ver, clean_ver, sizeof(clean_ver));
    wchar_t wver[64] = {0};
    MultiByteToWideChar(CP_UTF8, 0, clean_ver, -1, wver, 64);

    int n = _snwprintf(out_path, MAX_PATH, L"%s\\stock-vbios-%04X-%s.bin",
                       exe_dir, ctx->pci_did, wver[0] ? wver : L"stock");
    if (n <= 0 || n >= MAX_PATH || !write_file_bytes_w(out_path, ctx->live_vbios, ctx->live_vbios_len)) {
        fprintf(stderr, "ERROR: Failed to write VBIOS dump file.\n");
        return 0;
    }
    printf("Stock VBIOS dumped  : %ls (%zu bytes, SHA-256: %s)\n",
           out_path, ctx->live_vbios_len, ctx->live_vbios_sha256);
    return 1;
}

static int cmd_diagnose(int report_mode, int dump_vbios) {
    live_gpu_ctx_t ctx;
    gather_live_context(&ctx);

    vbios_dry_run_t dry;
    memset(&dry, 0, sizeof(dry));
    int ran_dry = 0;
    if (ctx.vbios_parsed && !ctx.analysis.already_patched) {
        ran_dry = 1;
        dry_run_patch_vbios(ctx.live_vbios, ctx.live_vbios_len, 1, 125, 150, &dry);
    }

    if (report_mode) {
        printf("### Diagnostic Report (`nv-210mhz-fix.exe diagnose --report` %s)\n", TOOL_VERSION);
        printf("- **Laptop:** %s %s (BIOS `%s`)\n",
               ctx.smbios.sys_manufacturer[0] ? ctx.smbios.sys_manufacturer : "(unknown)",
               ctx.smbios.sys_product[0] ? ctx.smbios.sys_product : "(unknown)",
               ctx.smbios.bios_version);
        if (!ctx.nvapi_ok) {
            printf("- **GPU:** Not detected via NVAPI\n");
            free_live_context(&ctx);
            return 1;
        }
        printf("- **GPU:** %s (`%04X:%04X`, Subsys `%04X:%04X`, Family `%s`)\n",
               ctx.gpu_name, ctx.pci_vid, ctx.pci_did, ctx.subsys_vid, ctx.subsys_did,
               gpu_family_name(ctx.family));
        printf("- **Driver / VBIOS:** `%s` / `%s` (`%zu` B)\n",
               ctx.nvml_ok ? ctx.driver_ver : "unavailable", ctx.vbios_ver, ctx.live_vbios_len);
        if (ctx.nvml_ok) {
            printf("- **Live Telemetry:** `%u` MHz / `%u` MHz mem, `%u C`, `%.2f W` (Limit `%.2f W`), `SW Power Cap: %s` (`0x%llx`)\n",
                   ctx.gfx_mhz, ctx.mem_mhz, ctx.temp_c, ctx.power_mw / 1000.0, ctx.limit_mw / 1000.0,
                   (ctx.event_reasons & 0x4ULL) ? "ACTIVE" : "Not Active",
                   (unsigned long long)ctx.event_reasons);
        }
        if (ctx.vbios_parsed) {
            const vbios_analysis_t *a = &ctx.analysis;
            printf("- **TGP Policy (`pol[%u]->ch[%u]`):** `%.0f / %.0f / %.0f W`, const `ch[%u]`\n",
                   a->tgp_row, a->tgp_channel,
                   a->tgp_min_mw / 1000.0, a->tgp_rated_mw / 1000.0, a->tgp_max_mw / 1000.0,
                   a->const_channel);
            printf("- **Class-5 Sense:**");
            for (size_t i = 0; i < a->sense_channel_count; ++i) {
                printf(" `ch[%u](%d)`", a->sense_channels[i], a->sense_slopes[i]);
            }
            printf("\n- **Live Silicon (`class=1`):** ");
            if (a->has_live_nvvdd) {
                if (a->has_msvdd) {
                    printf("`ch[%u](%d,dev%u=0x%02X)` + `ch[%u](%d,dev%u=0x%02X)`",
                           a->msvdd_ch, a->msvdd_slope, a->msvdd_dev_idx, a->msvdd_dev_type,
                           a->nvvdd_ch, a->nvvdd_slope, a->nvvdd_dev_idx, a->nvvdd_dev_type);
                } else {
                    printf("`ch[%u](%d,dev%u=0x%02X)`",
                           a->nvvdd_ch, a->nvvdd_slope, a->nvvdd_dev_idx, a->nvvdd_dev_type);
                }
                printf(", `C12`=%s, free `rel`=%d (cnt=%d)\n",
                       a->has_c12_rewire ? "YES" : "No", a->free_rel_start, a->free_rel_count);
            } else {
                printf("None\n");
            }
            if (ran_dry) {
                if (dry.ok) {
                    printf("- **Dry-Run Preflight:** `PASS` (`%zu` B, `%zu/%zu` checksums OK, `%s`, SHA-256 `%s`)\n",
                           dry.patched_len, dry.images_ok, dry.images_checked,
                           dry.used_live_tgp ? "v2 Live TGP" : "v1 Static-6W", dry.patched_sha256);
                } else {
                    printf("- **Dry-Run Preflight:** `FAIL` (`%s`)\n", dry.err);
                }
            }
            printf("- **Status:** `%s`\n",
                   a->already_patched == 2 ? "V2 LIVE NVVDD TGP" :
                   a->already_patched == 1 ? "V1 STATIC 6W" : "UNPATCHED STOCK");
        } else {
            printf("- **Parse Error:** `%s`\n", ctx.analysis_err);
        }
        if (dump_vbios) dump_live_vbios_to_file(&ctx);
        free_live_context(&ctx);
        return 0;
    }

    printf("=================================================================\n");
    printf(" NVIDIA Mobile 210 MHz Diagnostic %s (Read-Only)\n", TOOL_VERSION);
    printf("=================================================================\n");
    printf("System Manufacturer : %s\n", ctx.smbios.sys_manufacturer[0] ? ctx.smbios.sys_manufacturer : "(unknown)");
    printf("System Product      : %s\n", ctx.smbios.sys_product[0] ? ctx.smbios.sys_product : "(unknown)");
    printf("System BIOS         : %s (%s)\n", ctx.smbios.bios_version, ctx.smbios.bios_vendor);

    if (!ctx.nvapi_ok) {
        printf("\n[ERROR] No NVIDIA GPU detected via nvapi64.dll.\n");
        free_live_context(&ctx);
        return 1;
    }

    printf("\n--- GPU & Driver ---\n");
    printf("GPU Name            : %s\n", ctx.gpu_name);
    printf("PCI Vendor:Device   : %04X:%04X (Subsys %04X:%04X)\n",
           ctx.pci_vid, ctx.pci_did, ctx.subsys_vid, ctx.subsys_did);
    printf("Mobile GPU Gate     : %s (%s)\n",
           ctx.is_supported_mobile ? "PASS" : "FAIL",
           gpu_family_name(ctx.family));
    int drv_major = (ctx.nvml_ok && ctx.driver_ver[0]) ? atoi(ctx.driver_ver) : 0;
    printf("Driver Version      : %s%s\n",
           ctx.nvml_ok ? ctx.driver_ver : "(NVML unavailable)",
           drv_major >= 616 ? " (>= 616.x - use Reboot-Apply mode)" : "");
    printf("Live VBIOS Version  : %s\n", ctx.vbios_ver);
    printf("Live VBIOS Size     : %zu bytes\n", ctx.live_vbios_len);
    printf("Live VBIOS SHA-256  : %s\n", ctx.live_vbios_sha256);

    if (ctx.nvml_ok) {
        int sw_pwr_cap = (ctx.event_reasons & 0x0000000000000004ULL) != 0;
        printf("\n--- Live Telemetry (NVML) ---\n");
        printf("Core / Memory Clock : %u MHz / %u MHz\n", ctx.gfx_mhz, ctx.mem_mhz);
        printf("Temperature         : %u C\n", ctx.temp_c);
        printf("Reported Power      : %.2f W (Limit: %.2f W)\n", ctx.power_mw / 1000.0, ctx.limit_mw / 1000.0);
        printf("SW Power Cap Flag   : %s (reasons=0x%llx)\n",
               sw_pwr_cap ? "ACTIVE" : "Not Active", (unsigned long long)ctx.event_reasons);
    }

    if (ctx.reg_found) {
        printf("\n--- Windows Registry & PnP ---\n");
        printf("PnP InstanceId      : %ls\n", ctx.reg.instance_id);
        printf("Registry Key        : HKLM\\%ls\n", ctx.reg.full_reg_subkey);
        if (ctx.reg_vbios_exists) {
            printf("Registry 'vbios'    : PRESENT (%zu bytes, SHA-256: %s)\n",
                   ctx.reg_vbios_bytes, ctx.reg_vbios_sha256);
        } else {
            printf("Registry 'vbios'    : Absent (running stock hardware VBIOS)\n");
        }
    }

    printf("\n--- VBIOS Power Topology Analysis ---\n");
    if (ctx.vbios_parsed) {
        const vbios_analysis_t *a = &ctx.analysis;
        printf("Legacy ROM          : base=0x%zx len=%zu bytes\n", a->legacy_base, a->legacy_len);
        printf("EFI GOP Gap         : %zu bytes\n", a->efi_gap);
        printf("Power Budget / Topo : 0x%zx / 0x%zx (TGP row=%u -> ch=%u, %.0f/%.0f/%.0f W)\n",
               a->budget_offset, a->topo_offset, a->tgp_row, a->tgp_channel,
               a->tgp_min_mw / 1000.0, a->tgp_rated_mw / 1000.0, a->tgp_max_mw / 1000.0);
        printf("Power Sensors Table : %s", a->sensors_verified ? "Verified (v0x20)" : "Unavailable");
        if (a->sensors_verified) printf(" @ 0x%zx", a->sensors_offset);
        printf("\nC0 Relations        : [%u..%u], constant rail ch=%u\n",
               a->c0_rel_first, a->c0_rel_last, a->const_channel);
        printf("Class-5 Sense Ch    :");
        for (size_t i = 0; i < a->sense_channel_count; ++i) {
            printf(" ch[%u](slope=%d)", a->sense_channels[i], a->sense_slopes[i]);
        }
        printf("\nLive Silicon Ch     : ");
        if (a->has_live_nvvdd) {
            if (a->has_msvdd) {
                printf("ch[%u](slope=%d,dev%u=0x%02X) ch[%u](slope=%d,dev%u=0x%02X)",
                       a->msvdd_ch, a->msvdd_slope, a->msvdd_dev_idx, a->msvdd_dev_type,
                       a->nvvdd_ch, a->nvvdd_slope, a->nvvdd_dev_idx, a->nvvdd_dev_type);
            } else {
                printf("ch[%u](slope=%d,dev%u=0x%02X)",
                       a->nvvdd_ch, a->nvvdd_slope, a->nvvdd_dev_idx, a->nvvdd_dev_type);
            }
            if (a->free_rel_start >= 0) {
                if (a->has_chip_live_slots && a->chip_channel_count > 0) {
                    printf(" | chip=");
                    for (size_t i = 0; i < a->chip_channel_count; ++i) {
                        printf("%sch[%u]", i ? "," : "", a->chip_channels[i]);
                    }
                    printf(" | free rel[%d..%d] -> v2.1 Full Live Telemetry READY",
                           a->free_rel_start, a->free_rel_start + a->free_rel_count - 1);
                } else {
                    printf(" | free rel[%d..%d] -> v2 Live TGP READY",
                           a->free_rel_start, a->free_rel_start + a->free_rel_count - 1);
                }
            } else {
                printf(" | no free rel slots (v1 static-6w fallback)");
            }
        } else {
            printf("Not detected (v1 static-6w fallback)");
        }
        printf("\nC12 Rewire Match    : %s", a->has_c12_rewire ? "YES" : "No");
        if (a->has_c12_rewire) printf(" (ch[%u] using sense ch[%u])", a->c12_idx, a->c12_mem_sense);
        if (ran_dry) {
            if (dry.ok) {
                printf("\nDry-Run Preflight   : PASS (%zu B <= 512 KiB, %zu/%zu image checksums OK%s)\n",
                       dry.patched_len, dry.images_ok, dry.images_checked,
                       dry.used_ada_reloc ? ", FWSEC_DBG reloc" : "");
                printf("Dry-Run SHA-256     : %s", dry.patched_sha256);
            } else {
                printf("\nDry-Run Preflight   : FAIL (%s)", dry.err);
            }
        }
        printf("\nFix Status          : %s\n",
               a->already_patched == 2 ? "V2 LIVE NVVDD TGP FIX ACTIVE IN LIVE VBIOS" :
               a->already_patched == 1 ? "V1 STATIC 6W FIX ACTIVE IN LIVE VBIOS" :
                                         "UNPATCHED STOCK VBIOS");
    } else {
        printf("Parse Failed        : %s\n", ctx.analysis_err);
    }

    if (dump_vbios) {
        printf("\n");
        dump_live_vbios_to_file(&ctx);
    }

    free_live_context(&ctx);
    return 0;
}

static int cmd_check_reapply(void) {
    live_gpu_ctx_t ctx;
    gather_live_context(&ctx);
    if (!ctx.nvapi_ok) {
        fprintf(stderr, "ERROR: No NVIDIA GPU detected via nvapi64.dll.\n");
        free_live_context(&ctx);
        return 1;
    }
    if (ctx.vbios_parsed && ctx.analysis.already_patched != 0) {
        printf("ACTIVE: %s override is active (SHA-256=%s, power=%.2f W, clk=%u MHz).\n",
               ctx.analysis.already_patched == 2 ? "v2 Live NVVDD TGP" : "v1 Static-6W",
               ctx.live_vbios_sha256,
               ctx.nvml_ok ? (ctx.power_mw / 1000.0) : -1.0,
               ctx.nvml_ok ? ctx.gfx_mhz : 0);
        free_live_context(&ctx);
        return 0;
    }
    printf("MISSING: Stock hardware VBIOS is active (override absent or wiped by driver update).\n"
           "         Re-run 'nv-210mhz-fix.exe reapply' to restore the fix.\n");
    free_live_context(&ctx);
    return 2;
}

static int cmd_build_offline(const wchar_t *in_path, const wchar_t *out_path, int force_static_6w, int msvdd_pct, int nvvdd_pct, int mute_hw_threshold) {
    size_t in_len = 0;
    uint8_t *in_buf = read_file_bytes_w(in_path, &in_len);
    if (!in_buf) {
        fprintf(stderr, "ERROR: Failed to read %ls\n", in_path);
        return 1;
    }
    char in_sha[65], out_sha[65], err[256];
    sha256_hex(in_buf, in_len, in_sha);

    uint8_t *out_buf = NULL;
    size_t out_len = 0;
    vbios_analysis_t info;
    int used_live = 0;
    if (mute_hw_threshold) {
        printf("[WARN] --mute-hw-threshold enabled: raising INA3221 HW_THRESHOLD on broken sense rails to 100A.\n");
    }
    if (!patch_and_relocate_vbios_ex(in_buf, in_len, !force_static_6w, msvdd_pct, nvvdd_pct, mute_hw_threshold,
                                     &out_buf, &out_len, &info, &used_live, err, sizeof(err))) {
        fprintf(stderr, "ERROR: %s\n", err);
        free(in_buf);
        return 1;
    }
    if (!write_file_bytes_w(out_path, out_buf, out_len)) {
        fprintf(stderr, "ERROR: Failed to write %ls\n", out_path);
        free(in_buf);
        free(out_buf);
        return 1;
    }
    sha256_hex(out_buf, out_len, out_sha);
    printf("Input  : %zu bytes (SHA-256: %s)\n", in_len, in_sha);
    printf("Output : %zu bytes (SHA-256: %s)\n", out_len, out_sha);
    printf("Mode   : %s\n",
           used_live == 2 ? "v2.1 Live NVVDD TGP + GPU Chip + PWR_SRC" :
           used_live == 1 ? "v2 Live NVVDD TGP" :
                            "v1 Static-6W Fallback");
    if (used_live) {
        int c0_last = info.free_rel_start + (info.has_msvdd ? 2 : 1);
        if (info.has_msvdd) {
            printf("Patches: ch[%u] rel[%d..%d]->const ch[%u]+%.2fx ch[%u]+%.2fx ch[%u]",
                   info.tgp_channel, info.free_rel_start, c0_last,
                   info.const_channel, msvdd_pct / 100.0, info.msvdd_ch, nvvdd_pct / 100.0, info.nvvdd_ch);
        } else {
            double nv_f = (nvvdd_pct == 150) ? 1.60 : (nvvdd_pct / 100.0);
            printf("Patches: ch[%u] rel[%d..%d]->const ch[%u]+%.2fx ch[%u]",
                   info.tgp_channel, info.free_rel_start, c0_last,
                   info.const_channel, nv_f, info.nvvdd_ch);
        }
        if (used_live == 2 && info.chip_channel_count > 0) {
            printf("; chip ");
            for (size_t i = 0; i < info.chip_channel_count; ++i) {
                printf("%sch[%u]", i ? "," : "", info.chip_channels[i]);
            }
            printf("->rel[%d..%d]", c0_last + 1, info.free_rel_start + info.free_rel_count - 1);
        }
        printf("; slopes:");
    } else {
        printf("Patches: ch[%u] rel[%u..%u]->const ch[%u]; slopes:",
               info.tgp_channel, info.c0_rel_first, info.c0_rel_last, info.const_channel);
    }
    for (size_t i = 0; i < info.sense_channel_count; ++i) {
        printf(" ch[%u](%d->32)", info.sense_channels[i], info.sense_slopes[i]);
    }
    if (info.has_c12_rewire && used_live != 2) {
        printf("; ch[%u](ch[%u]+ch[%u])", info.c12_idx, info.c12_mem_sense, info.const_channel);
    }
    printf("\n");
    free(in_buf);
    free(out_buf);
    return 0;
}

static int cmd_rollback(int is_auto) {
    if (!is_running_as_admin()) {
        fprintf(stderr, "ERROR: Administrator privileges required for rollback.\n");
        return 1;
    }
    live_gpu_ctx_t ctx;
    gather_live_context(&ctx);
    if (!ctx.reg_found) {
        reg_delete_all_nvidia_vbios();
    } else {
        long del_rc = 0;
        reg_delete_vbios(ctx.reg.full_reg_subkey, &del_rc);
        printf("Removed registry 'vbios' override (rc=%ld).\n", del_rc);
    }

    clear_rollback_tasks();

    if (ctx.reg_found) {
        char log[2048];
        printf("Restarting GPU %ls back to stock VBIOS...\n", ctx.reg.instance_id);
        if (!restart_gpu_device_pnp(ctx.reg.instance_id, log, sizeof(log))) {
            fprintf(stderr, "WARNING: pnputil restart returned non-zero (%s). Reboot Windows to unload override.\n", log);
        } else {
            printf("GPU restarted cleanly back to stock.\n");
        }
    }
    (void)is_auto;
    free_live_context(&ctx);
    return 0;
}

static int cmd_confirm(void) {
    if (!is_running_as_admin()) {
        fprintf(stderr, "ERROR: Administrator rights required for confirm.\n");
        return 1;
    }
    live_gpu_ctx_t ctx;
    gather_live_context(&ctx);
    if (!ctx.nvapi_ok) {
        fprintf(stderr, "ERROR: No NVIDIA GPU detected via nvapi64.dll.\n");
        free_live_context(&ctx);
        return 1;
    }
    if (!ctx.reg_vbios_exists) {
        fprintf(stderr, "ERROR: No registry 'vbios' override is present (already rolled back or not applied).\n");
        free_live_context(&ctx);
        return 1;
    }
    int sha_match = (strcmp(ctx.live_vbios_sha256, ctx.reg_vbios_sha256) == 0);
    int topo_patched = (ctx.vbios_parsed && ctx.analysis.already_patched != 0);
    if (!sha_match && !topo_patched) {
        fprintf(stderr,
                "ERROR: Live GPU VBIOS is still stock (live SHA-256=%s, registry SHA-256=%s).\n"
                "       If you have not restarted Windows yet (not Fast Startup Shut Down), restart now.\n"
                "       If you ALREADY restarted Windows and it still did not load, run 'rollback' to clean up.\n",
                ctx.live_vbios_sha256, ctx.reg_vbios_sha256);
        free_live_context(&ctx);
        return 1;
    }
    clear_rollback_tasks();
    printf("SUCCESS: Live VBIOS override confirmed (%s, power=%.2f W, clk=%u MHz, reasons=0x%llx).\n",
           sha_match ? "SHA-256 MATCH" : "patched topology active",
           ctx.nvml_ok ? (ctx.power_mw / 1000.0) : -1.0,
           ctx.nvml_ok ? ctx.gfx_mhz : 0,
           (unsigned long long)ctx.event_reasons);
    printf("         Auto-rollback scheduled tasks have been disarmed.\n");
    free_live_context(&ctx);
    return 0;
}

static int cmd_apply(int force_static_6w, int msvdd_pct, int nvvdd_pct, int reboot_apply, int no_prompt, int mute_hw_threshold) {
    if (!is_running_as_admin()) {
        fprintf(stderr, "ERROR: Administrator rights required. Re-run from Admin terminal.\n");
        return 1;
    }
    int has_bat = 0, pct = -1;
    if (!is_ac_power_online(&has_bat, &pct)) {
        fprintf(stderr, "ERROR: AC power adapter must be plugged in before applying GPU override.\n");
        return 1;
    }

    live_gpu_ctx_t ctx;
    gather_live_context(&ctx);
    if (!ctx.nvapi_ok || !ctx.is_supported_mobile || !ctx.reg_found) {
        fprintf(stderr, "ERROR: Hardware gate failed (NVIDIA=%d, SupportedMobile=%d [DID=0x%04X], Reg=%d).\n",
                ctx.nvapi_ok, ctx.is_supported_mobile, ctx.pci_did, ctx.reg_found);
        free_live_context(&ctx);
        return 1;
    }
    printf("[INFO] Target GPU: %s (%04X:%04X, %s%s).\n",
           ctx.gpu_name, ctx.pci_vid, ctx.pci_did, gpu_family_name(ctx.family),
           ctx.family == GPU_FAMILY_ADA_MOBILE ? ", <= 512 KiB FWSEC_DBG reloc" : "");

    if (ctx.reg_vbios_exists) {
        fprintf(stderr, "ERROR: Registry key already has a 'vbios' override (%zu bytes, SHA-256=%s). Disable it first.\n",
                ctx.reg_vbios_bytes, ctx.reg_vbios_sha256);
        free_live_context(&ctx);
        return 1;
    }
    if (!ctx.vbios_parsed || ctx.analysis.already_patched) {
        fprintf(stderr, "ERROR: Cannot build patch from live VBIOS (%s).\n",
                ctx.analysis.already_patched ? "already patched" : ctx.analysis_err);
        free_live_context(&ctx);
        return 1;
    }

    uint8_t *patched = NULL;
    size_t patched_len = 0;
    vbios_analysis_t pinfo;
    int used_live_tgp = 0;
    char err[256];
    if (mute_hw_threshold) {
        printf("[WARN] --mute-hw-threshold enabled: raising INA3221 HW_THRESHOLD on broken sense rails to 100A\n"
               "       (live TGP pol[2] and silicon HW_THRESHOLD stay active).\n");
    }
    if (!patch_and_relocate_vbios_ex(ctx.live_vbios, ctx.live_vbios_len, !force_static_6w, msvdd_pct, nvvdd_pct, mute_hw_threshold,
                                     &patched, &patched_len, &pinfo, &used_live_tgp, err, sizeof(err))) {
        fprintf(stderr, "ERROR: Patch failed: %s\n", err);
        free_live_context(&ctx);
        return 1;
    }
    if (!verify_rom_image_checksums(patched, patched_len, NULL, NULL) ||
        !verify_gsp_override_payload(patched, patched_len, ctx.pci_vid, ctx.pci_did, NULL, err, sizeof(err))) {
        fprintf(stderr, "ERROR: Post-patch verification failed: %s\n", err[0] ? err : "checksum mismatch");
        free(patched);
        free_live_context(&ctx);
        return 1;
    }

    char patched_sha[65];
    sha256_hex(patched, patched_len, patched_sha);

    wchar_t exe_path[MAX_PATH], exe_dir[MAX_PATH], bak_dir[MAX_PATH], bak_file[MAX_PATH], pat_file[MAX_PATH];
    GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    get_exe_dir_w(exe_dir, MAX_PATH);
    _snwprintf(bak_dir, MAX_PATH, L"%s\\backups", exe_dir);
    ensure_dir_w(bak_dir);
    _snwprintf(bak_file, MAX_PATH, L"%s\\stock-vbios-backup.bin", bak_dir);
    _snwprintf(pat_file, MAX_PATH, L"%s\\patched-relocated-vbios.bin", bak_dir);

    if (!write_file_bytes_w(bak_file, ctx.live_vbios, ctx.live_vbios_len) ||
        !write_file_bytes_w(pat_file, patched, patched_len)) {
        fprintf(stderr, "ERROR: Failed to write backup files in %ls\n", bak_dir);
        free(patched);
        free_live_context(&ctx);
        return 1;
    }
    write_emergency_undo_cmd(bak_dir, ctx.reg.full_reg_subkey);

    printf("Stock VBIOS backed up (%zu bytes, SHA-256: %s)\n", ctx.live_vbios_len, ctx.live_vbios_sha256);
    printf("Patched VBIOS built  (%zu bytes, SHA-256: %s)\n", patched_len, patched_sha);
    printf("Emergency undo script: %ls\\EMERGENCY-UNDO.cmd\n", bak_dir);
    printf("Patch Mode           : %s\n",
           used_live_tgp ? "v2 Live NVVDD TGP (real-time GPU wattage + native TGP protection)"
                         : "v1 Static-6W Fallback (constant rail; requires Afterburner voltage cap)");

    int drv_major = ctx.driver_ver[0] ? atoi(ctx.driver_ver) : 0;
    uint32_t tgp_max_mw = ctx.analysis.tgp_max_mw;
    char task_err[1024] = {0};
    if (reboot_apply) {
        printf("Registering 3-minute post-boot dead-man rollback task (reboot-apply mode)...\n");
        if (!create_reboot_rollback_task(exe_path, task_err, sizeof(task_err))) {
            fprintf(stderr, "ERROR: Failed to register Windows boot rollback task (%s); aborting before registry write.\n",
                    task_err[0] ? task_err : "unknown error");
            free(patched);
            free_live_context(&ctx);
            return 1;
        }
    } else {
        printf("Registering dead-man + boot rollback tasks...\n");
        if (!create_rollback_tasks(exe_path, task_err, sizeof(task_err))) {
            fprintf(stderr, "ERROR: Failed to register Windows scheduled rollback tasks (%s); aborting before registry write.\n",
                    task_err[0] ? task_err : "unknown error");
            free(patched);
            free_live_context(&ctx);
            return 1;
        }
    }

    long reg_rc = 0;
    if (!reg_write_vbios(ctx.reg.full_reg_subkey, patched, patched_len, &reg_rc)) {
        fprintf(stderr, "ERROR: Failed to write registry 'vbios' (%ld).\n", reg_rc);
        clear_rollback_tasks();
        free(patched);
        free_live_context(&ctx);
        return 1;
    }

    int ex = 0; char rsha[65]; size_t rbytes = 0;
    reg_get_vbios_info(ctx.reg.full_reg_subkey, &ex, rsha, &rbytes);
    if (!ex || strcmp(rsha, patched_sha) != 0) {
        fprintf(stderr, "ERROR: Registry readback mismatch! Rolling back.\n");
        free(patched);
        free_live_context(&ctx);
        cmd_rollback(1);
        return 1;
    }

    if (reboot_apply) {
        free(patched);
        free_live_context(&ctx);
        printf("\n=================================================================\n");
        printf(" REBOOT-APPLY STAGED (3-minute post-boot auto-rollback armed!)\n");
        printf("=================================================================\n");
        printf(" 1. Perform a full Windows RESTART now (Start -> Restart).\n");
        printf("    Do NOT use Shut Down if Windows Fast Startup is enabled.\n");
        printf(" 2. After login, you have 3 MINUTES to check telemetry:\n");
        printf("      nv-210mhz-fix.exe diagnose\n");
        printf(" 3. If it works, run as Administrator to make it permanent:\n");
        printf("      nv-210mhz-fix.exe confirm\n");
        printf(" 4. If the display is blank or unusable, wait 3 minutes and\n");
        printf("    Windows will automatically delete 'vbios' and restore stock.\n");
        printf("=================================================================\n");
        return 0;
    }

    char pnplog[2048];
    printf("Restarting GPU device (screen may flicker briefly)...\n");
    if (!restart_gpu_device_pnp(ctx.reg.instance_id, pnplog, sizeof(pnplog))) {
        fprintf(stderr, "ERROR: GPU device restart failed (%s). Auto-rolling back!\n", pnplog);
        free(patched);
        free_live_context(&ctx);
        cmd_rollback(1);
        return 1;
    }

    free(patched);
    free_live_context(&ctx);

    Sleep(1500);
    live_gpu_ctx_t post;
    gather_live_context(&post);
    int verified = (post.nvapi_ok && strcmp(post.live_vbios_sha256, patched_sha) == 0);
    uint32_t ceil_mw = 220000u;
    int v2_health_ok = 1;
    if (verified && used_live_tgp && post.nvml_ok) {
        v2_health_ok = check_v2_health_ok(post.power_mw, post.event_reasons, post.gfx_mhz, tgp_max_mw, &ceil_mw);
    }
    printf("Post-restart NVAPI readback: %s (SHA-256=%s, power=%.2fW, clk=%u MHz, reasons=0x%llx)\n",
           verified ? "MATCH" : "MISMATCH",
           post.live_vbios_sha256,
           post.nvml_ok ? (post.power_mw / 1000.0) : -1.0,
           post.nvml_ok ? post.gfx_mhz : 0,
           (unsigned long long)post.event_reasons);
    free_live_context(&post);

    if (!verified) {
        fprintf(stderr, "ERROR: Driver did not load the override VBIOS after PnP GPU restart. Rolling back.\n");
        if (drv_major >= 616) {
            fprintf(stderr,
                    "\n[NOTE] NVIDIA %d.x drivers cache VBIOS in default mode until a full Windows restart.\n"
                    "       Re-run 'apply' with --reboot-apply to stage the <= 512 KiB override across a\n"
                    "       Windows restart (with automatic 3-minute post-boot rollback protection).\n\n",
                    drv_major);
        }
        cmd_rollback(1);
        return 1;
    }
    if (!v2_health_ok) {
        fprintf(stderr,
                "ERROR: Live NVVDD sensor sanity check failed after restart (ceiling=%.1f W; re-run with --static-6w / Option 8).\n"
                "       Auto-rolling back to stock VBIOS.\n",
                ceil_mw / 1000.0);
        cmd_rollback(1);
        return 1;
    }

    if (no_prompt) {
        mark_confirm_pending(exe_path);
        printf("\nCONFIRMATION PENDING (120-second dead-man rollback timer armed).\n");
        printf("Click 'Confirm Fix' in the GUI or run 'nv-210mhz-fix.exe confirm' to keep the fix.\n");
        return 0;
    }

    printf("\n=================================================================\n");
    printf(" CONFIRMATION REQUIRED (Dead-man timer armed!)\n");
    printf(" Type YES and press Enter within 60 seconds to keep the fix.\n");
    printf(" If your display is unusable or you wait, it auto-rolls back.\n");
    printf("=================================================================\n");
    printf("Keep fix? (type YES): ");
    fflush(stdout);

    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    DWORD start_tick = GetTickCount();
    char line[64] = {0};
    int confirmed = 0;
    while (GetTickCount() - start_tick < 60000u) {
        if (WaitForSingleObject(hIn, 250) == WAIT_OBJECT_0) {
            if (fgets(line, sizeof(line), stdin)) {
                size_t n = strlen(line);
                while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
                for (size_t i = 0; i < n; ++i) line[i] = (char)toupper((unsigned char)line[i]);
                if (strcmp(line, "YES") == 0) confirmed = 1;
                break;
            }
        }
    }

    if (confirmed) {
        clear_rollback_tasks();
        printf("\nSUCCESS: Override confirmed and dead-man timers removed.\n");
        if (used_live_tgp) {
            printf("Native TGP power protection and live GPU wattage telemetry are active.\n");
            printf("NEXT STEP (RECOMMENDED): Run ab-clean-curve.exe (Option 9) for a cool 850 mV curve.\n");
        } else {
            printf("WARNING (--static-6w active): Stock TGP throttling is bypassed.\n");
            printf("NEXT IMPORTANT STEP: Run ab-clean-curve.exe (Option 9) to cap GPU voltage (800-850 mV)\n");
            printf("and enable Option 6 (87 C thermal watchdog).\n");
        }
        return 0;
    } else {
        printf("\nNo confirmation received - rolling back automatically...\n");
        return cmd_rollback(1);
    }
}

static int cmd_reapply(int force_static_6w, int msvdd_pct, int nvvdd_pct, int reboot_apply, int no_prompt, int mute_hw_threshold) {
    if (!is_running_as_admin()) {
        fprintf(stderr, "ERROR: Administrator rights required. Re-run from Admin terminal.\n");
        return 1;
    }
    int has_bat = 0, pct = -1;
    if (!is_ac_power_online(&has_bat, &pct)) {
        fprintf(stderr, "ERROR: AC power adapter must be plugged in before re-applying GPU override.\n");
        return 1;
    }

    live_gpu_ctx_t ctx;
    gather_live_context(&ctx);
    if (!ctx.nvapi_ok || !ctx.is_supported_mobile) {
        fprintf(stderr, "ERROR: Hardware gate failed (NVIDIA=%d, SupportedMobile=%d [DID=0x%04X]).\n",
                ctx.nvapi_ok, ctx.is_supported_mobile, ctx.pci_did);
        free_live_context(&ctx);
        return 1;
    }
    if (ctx.vbios_parsed && ctx.analysis.already_patched != 0) {
        printf("ACTIVE: %s override is already active (SHA-256=%s).\n",
               ctx.analysis.already_patched == 2 ? "v2 Live NVVDD TGP" : "v1 Static-6W",
               ctx.live_vbios_sha256);
        free_live_context(&ctx);
        return 0;
    }

    wchar_t exe_dir[MAX_PATH], bak_file[MAX_PATH];
    if (!get_exe_dir_w(exe_dir, MAX_PATH) ||
        _snwprintf(bak_file, MAX_PATH, L"%s\\backups\\stock-vbios-backup.bin", exe_dir) <= 0) {
        fprintf(stderr, "ERROR: Could not resolve backup path.\n");
        free_live_context(&ctx);
        return 1;
    }

    size_t bak_len = 0;
    uint8_t *bak_buf = read_file_bytes_w(bak_file, &bak_len);
    if (!bak_buf) {
        fprintf(stderr, "ERROR: Missing saved stock backup (%ls). Run 'apply' fresh instead.\n", bak_file);
        free_live_context(&ctx);
        return 1;
    }
    char bak_sha[65];
    sha256_hex(bak_buf, bak_len, bak_sha);
    free(bak_buf);

    if (strcmp(bak_sha, ctx.live_vbios_sha256) != 0) {
        fprintf(stderr,
                "ERROR: Saved stock backup SHA-256 (%s) does not match live stock VBIOS (%s).\n"
                "       Run 'apply' fresh rather than reapplying an older backup.\n",
                bak_sha, ctx.live_vbios_sha256);
        free_live_context(&ctx);
        return 1;
    }

    int drv_major = (ctx.nvml_ok && ctx.driver_ver[0]) ? atoi(ctx.driver_ver) : 0;
    if (drv_major >= 616 && !reboot_apply) {
        printf("[INFO] Driver %s (>= 616.x) detected - enabling --reboot-apply automatically.\n",
               ctx.driver_ver);
        reboot_apply = 1;
    }
    free_live_context(&ctx);
    return cmd_apply(force_static_6w, msvdd_pct, nvvdd_pct, reboot_apply, no_prompt, mute_hw_threshold);
}

static int cmd_guard_loop(void) {
    nvml_api_t nvml;
    int loaded = 0;
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (load_nvml(&nvml)) {
            if (nvml.get_temp) { loaded = 1; break; }
            if (nvml.shutdown) nvml.shutdown();
            FreeLibrary(nvml.mod);
        }
        Sleep(5000);
    }
    if (!loaded) return 1;

    wchar_t exe_dir[MAX_PATH], log_path[MAX_PATH];
    get_exe_dir_w(exe_dir, MAX_PATH);
    _snwprintf(log_path, MAX_PATH, L"%s\\backups\\thermal-guard.log", exe_dir);

    int hot_streak = 0;
    for (;;) {
        void *dev = NULL;
        uint32_t temp = 0;
        if (nvml.get_handle(0, &dev) == 0 && nvml.get_temp(dev, 0, &temp) == 0) {
            if (temp >= 87u) {
                if (++hot_streak >= 5) {
                    FILE *fp = _wfopen(log_path, L"a");
                    if (fp) {
                        fprintf(fp, "THERMAL GUARD TRIGGERED at %u C (5 samples). Removing registry vbios override.\n", temp);
                        fclose(fp);
                    }
                    cmd_rollback(1);
                    break;
                }
            } else {
                hot_streak = 0;
            }
        }
        Sleep(3000);
    }
    if (nvml.shutdown) nvml.shutdown();
    FreeLibrary(nvml.mod);
    return 0;
}

static int cmd_toggle_guard(int enable) {
    if (!is_running_as_admin()) {
        fprintf(stderr, "ERROR: Administrator rights required.\n");
        return 1;
    }
    if (!enable) {
        disable_thermal_guard_task();
        printf("Thermal watchdog task (%ls) removed.\n", TASK_THERMAL_GUARD);
        return 0;
    }
    wchar_t exe_path[MAX_PATH];
    GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    char out[1024] = {0};
    if (!enable_thermal_guard_task(exe_path, out, sizeof(out))) {
        fprintf(stderr, "ERROR: Failed to register thermal guard task (%s)\n", out[0] ? out : "unknown error");
        return 1;
    }
    printf("Thermal watchdog enabled (polls NVML every 3s; auto-rolls back if GPU >= 87 C for 15s).\n");
    return 0;
}

static void launch_afterburner_helper(void) {
    wchar_t exe_dir[MAX_PATH], ab_path[MAX_PATH];
    if (!get_exe_dir_w(exe_dir, MAX_PATH) ||
        _snwprintf(ab_path, MAX_PATH, L"%s\\ab-clean-curve.exe", exe_dir) <= 0) {
        fprintf(stderr, "ERROR: Could not resolve ab-clean-curve.exe path.\n");
        return;
    }
    if (GetFileAttributesW(ab_path) == INVALID_FILE_ATTRIBUTES) {
        fprintf(stderr, "ERROR: %ls not found next to nv-210mhz-fix.exe.\n", ab_path);
        return;
    }
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    if (!CreateProcessW(ab_path, NULL, NULL, NULL, FALSE, 0, NULL, exe_dir, &si, &pi)) {
        fprintf(stderr, "ERROR: Failed to launch %ls (%lu).\n", ab_path, GetLastError());
        return;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

static int parse_weight_pct_w(const wchar_t *s, int *out_pct) {
    wchar_t *end = NULL;
    long v = wcstol(s, &end, 10);
    if (!s || !*s || (end && *end != L'\0') || v < 50 || v > 250) return 0;
    *out_pct = (int)v;
    return 1;
}

static int is_compat_opt_in_flag(const wchar_t *arg) {
    return (_wcsicmp(arg, L"--allow-non-dell") == 0 ||
            _wcsicmp(arg, L"--allow-turing") == 0 ||
            _wcsicmp(arg, L"--allow-experimental-ada") == 0);
}

static int parse_apply_flags(
    int argc, wchar_t **argv,
    int *out_reboot, int *out_no_prompt, int *out_static_6w, int *out_msvdd_pct, int *out_nvvdd_pct,
    int *out_mute_hw_thresh
) {
    *out_reboot = 0;
    *out_no_prompt = 0;
    *out_static_6w = 0;
    *out_msvdd_pct = 125;
    *out_nvvdd_pct = 150;
    *out_mute_hw_thresh = 0;
    for (int i = 2; i < argc; ++i) {
        if (is_compat_opt_in_flag(argv[i])) {
            /* Universal mobile gate in v3.0: kept as silent backwards-compatible aliases */
        } else if (_wcsicmp(argv[i], L"--reboot-apply") == 0) {
            *out_reboot = 1;
        } else if (_wcsicmp(argv[i], L"--no-prompt") == 0) {
            *out_no_prompt = 1;
        } else if (_wcsicmp(argv[i], L"--static-6w") == 0) {
            *out_static_6w = 1;
        } else if (_wcsicmp(argv[i], L"--mute-hw-threshold") == 0) {
            *out_mute_hw_thresh = 1;
        } else if (_wcsicmp(argv[i], L"--msvdd-weight") == 0 && i + 1 < argc) {
            if (!parse_weight_pct_w(argv[++i], out_msvdd_pct)) {
                fprintf(stderr, "ERROR: --msvdd-weight must be 50..250.\n");
                return 0;
            }
        } else if (_wcsicmp(argv[i], L"--nvvdd-weight") == 0 && i + 1 < argc) {
            if (!parse_weight_pct_w(argv[++i], out_nvvdd_pct)) {
                fprintf(stderr, "ERROR: --nvvdd-weight must be 50..250.\n");
                return 0;
            }
        } else {
            return -1;
        }
    }
    return 1;
}

static void print_usage(void) {
    printf("nv-210mhz-fix.exe - NVIDIA Mobile 210 MHz Power Telemetry Fix (%s)\n\n", TOOL_VERSION);
    printf("Usage:\n");
    printf("  nv-210mhz-fix.exe                       Interactive menu\n");
    printf("  nv-210mhz-fix.exe diagnose [--report] [--dump-vbios]\n");
    printf("  nv-210mhz-fix.exe check-reapply         Exit 0 if active, 2 if wiped by driver update\n");
    printf("  nv-210mhz-fix.exe apply [--reboot-apply] [--static-6w] [--msvdd-weight <pct>] [--nvvdd-weight <pct>] [--mute-hw-threshold]\n");
    printf("  nv-210mhz-fix.exe reapply [--reboot-apply] [--static-6w] [--msvdd-weight <pct>] [--nvvdd-weight <pct>] [--mute-hw-threshold]\n");
    printf("  nv-210mhz-fix.exe confirm               Confirm reboot-applied override & disarm auto-rollback (Admin)\n");
    printf("  nv-210mhz-fix.exe rollback [--auto]     Remove override & restart back to stock VBIOS (Admin)\n");
    printf("  nv-210mhz-fix.exe enable-guard          Install 87 C background rollback watchdog (Admin)\n");
    printf("  nv-210mhz-fix.exe disable-guard         Remove 87 C background rollback watchdog (Admin)\n");
    printf("  nv-210mhz-fix.exe build-offline [--static-6w] [--msvdd-weight <pct>] [--nvvdd-weight <pct>] [--mute-hw-threshold] <in.bin> <out.bin>\n");
}

int wmain(int argc, wchar_t **argv) {
    if (argc >= 2) {
        if (_wcsicmp(argv[1], L"--help") == 0 || _wcsicmp(argv[1], L"-h") == 0 || _wcsicmp(argv[1], L"help") == 0) {
            print_usage();
            return 0;
        }
        if (_wcsicmp(argv[1], L"report") == 0) return cmd_diagnose(1, 0);
        if (_wcsicmp(argv[1], L"diagnose") == 0) {
            int rep = 0, dump = 0;
            for (int i = 2; i < argc; ++i) {
                if (_wcsicmp(argv[i], L"--report") == 0) rep = 1;
                else if (_wcsicmp(argv[i], L"--dump-vbios") == 0) dump = 1;
                else { print_usage(); return 1; }
            }
            return cmd_diagnose(rep, dump);
        }
        if (_wcsicmp(argv[1], L"check-reapply") == 0) return cmd_check_reapply();
        if (_wcsicmp(argv[1], L"confirm") == 0) return cmd_confirm();
        if (_wcsicmp(argv[1], L"apply") == 0 || _wcsicmp(argv[1], L"reapply") == 0) {
            int reboot_apply = 0, no_prompt = 0, force_static_6w = 0, msvdd_pct = 125, nvvdd_pct = 150, mute_hw_thresh = 0;
            int prc = parse_apply_flags(argc, argv, &reboot_apply, &no_prompt, &force_static_6w, &msvdd_pct, &nvvdd_pct, &mute_hw_thresh);
            if (prc <= 0) {
                if (prc < 0) print_usage();
                return 1;
            }
            if (_wcsicmp(argv[1], L"reapply") == 0) {
                return cmd_reapply(force_static_6w, msvdd_pct, nvvdd_pct, reboot_apply, no_prompt, mute_hw_thresh);
            }
            return cmd_apply(force_static_6w, msvdd_pct, nvvdd_pct, reboot_apply, no_prompt, mute_hw_thresh);
        }
        if (_wcsicmp(argv[1], L"rollback") == 0) {
            int is_auto = (argc >= 3 && _wcsicmp(argv[2], L"--auto") == 0);
            return cmd_rollback(is_auto);
        }
        if (_wcsicmp(argv[1], L"guard-loop") == 0) return cmd_guard_loop();
        if (_wcsicmp(argv[1], L"enable-guard") == 0) return cmd_toggle_guard(1);
        if (_wcsicmp(argv[1], L"disable-guard") == 0) return cmd_toggle_guard(0);
        if (_wcsicmp(argv[1], L"build-offline") == 0) {
            int force_static_6w = 0, msvdd_pct = 125, nvvdd_pct = 150, mute_hw_thresh = 0;
            const wchar_t *in_p = NULL, *out_p = NULL;
            for (int i = 2; i < argc; ++i) {
                if (_wcsicmp(argv[i], L"--static-6w") == 0) force_static_6w = 1;
                else if (_wcsicmp(argv[i], L"--mute-hw-threshold") == 0) mute_hw_thresh = 1;
                else if (_wcsicmp(argv[i], L"--msvdd-weight") == 0 && i + 1 < argc) {
                    if (!parse_weight_pct_w(argv[++i], &msvdd_pct)) { fprintf(stderr, "ERROR: --msvdd-weight must be 50..250.\n"); return 1; }
                } else if (_wcsicmp(argv[i], L"--nvvdd-weight") == 0 && i + 1 < argc) {
                    if (!parse_weight_pct_w(argv[++i], &nvvdd_pct)) { fprintf(stderr, "ERROR: --nvvdd-weight must be 50..250.\n"); return 1; }
                } else if (!in_p) in_p = argv[i];
                else if (!out_p) out_p = argv[i];
                else { print_usage(); return 1; }
            }
            if (in_p && out_p) return cmd_build_offline(in_p, out_p, force_static_6w, msvdd_pct, nvvdd_pct, mute_hw_thresh);
        }
        print_usage();
        return 1;
    }

    for (;;) {
        printf("\n=== NVIDIA Mobile 210 MHz Fix %s (%s) ===\n",
               TOOL_VERSION, is_running_as_admin() ? "Administrator" : "Standard User");
        printf("1. Diagnose GPU, VBIOS Topology & Dry-Run Preflight (Read-Only)\n");
        printf("2. Apply 210 MHz Fix (Live Silicon Telemetry + Auto-Rollback)\n");
        printf("3. Re-Apply After Driver Update (Verifies Saved Stock Backup)\n");
        printf("4. Disable Fix & Restore Stock VBIOS (Rollback)\n");
        printf("5. Confirm Reboot-Applied Fix (Disarm 3-Minute Boot Auto-Rollback)\n");
        printf("6. Enable 87 C Thermal Watchdog\n");
        printf("7. Disable Thermal Watchdog\n");
        printf("8. Apply v1 Static 6W Fallback (if NVVDD sensor faulty)\n");
        printf("9. Launch Undervolt Curve Builder (ab-clean-curve.exe)\n");
        printf("D. Dump Stock VBIOS to File (Read-Only)\n");
        printf("Q. Quit\n");
        printf("Choice: ");
        fflush(stdout);

        char buf[32] = {0};
        if (!fgets(buf, sizeof(buf), stdin)) break;
        char c = (char)toupper((unsigned char)buf[0]);
        if (c == 'Q') break;
        if (c == '1') {
            cmd_diagnose(0, 0);
        } else if (c == 'D') {
            cmd_diagnose(0, 1);
        } else if (c == '9') {
            launch_afterburner_helper();
        } else if (c == '2' || c == '3' || c == '8') {
            int is_reapply = (c == '3');
            int force_static_6w = (c == '8');
            live_gpu_ctx_t pre;
            gather_live_context(&pre);
            if (!pre.nvapi_ok || !pre.is_supported_mobile || !pre.vbios_parsed || pre.analysis.already_patched) {
                printf("\n[ERROR] Cannot apply on this system (%s).\n",
                       !pre.nvapi_ok ? "no NVIDIA GPU via NVAPI" :
                       !pre.is_supported_mobile ? "unsupported GPU (requires GTX 1650-1660 Ti / RTX 20 / 30 / 40 Mobile)" :
                       pre.analysis.already_patched ? "fix already active" :
                       pre.analysis_err);
                free_live_context(&pre);
                continue;
            }
            int drv_major = (pre.nvml_ok && pre.driver_ver[0]) ? atoi(pre.driver_ver) : 0;
            int reboot_apply = 0;
            printf("\n[INFO] Detected: %s (%04X:%04X, %s).\n",
                   pre.gpu_name, pre.pci_vid, pre.pci_did, gpu_family_name(pre.family));
            if (drv_major >= 616) {
                printf("[INFO] Driver %s (>= 616.x) detected - default mode requires a full Windows restart.\n"
                       "       Use Reboot-Apply mode (3-minute post-boot auto-rollback)? [Y/n]: ",
                       pre.driver_ver);
                fflush(stdout);
                char rans[32] = {0};
                if (!fgets(rans, sizeof(rans), stdin) || toupper((unsigned char)rans[0]) != 'N') {
                    reboot_apply = 1;
                }
            }
            free_live_context(&pre);
            if (!is_running_as_admin()) {
                printf("Requesting Administrator elevation...\n");
                wchar_t elev_args[256];
                wcscpy(elev_args, is_reapply ? L"reapply" : L"apply");
                if (reboot_apply) wcscat_s(elev_args, 256, L" --reboot-apply");
                if (force_static_6w) wcscat_s(elev_args, 256, L" --static-6w");
                if (!relaunch_as_admin(elev_args)) {
                    printf("Elevation declined or failed.\n");
                }
            } else if (is_reapply) {
                cmd_reapply(force_static_6w, 125, 150, reboot_apply, 0, 0);
            } else {
                cmd_apply(force_static_6w, 125, 150, reboot_apply, 0, 0);
            }
        } else if (c == '4' || c == '5' || c == '6' || c == '7') {
            if (!is_running_as_admin()) {
                printf("Requesting Administrator elevation...\n");
                const wchar_t *arg = (c == '4') ? L"rollback" :
                                     (c == '5') ? L"confirm" :
                                     (c == '6') ? L"enable-guard" : L"disable-guard";
                if (!relaunch_as_admin(arg)) {
                    printf("Elevation declined or failed.\n");
                }
            } else {
                if (c == '4') cmd_rollback(0);
                else if (c == '5') cmd_confirm();
                else if (c == '6') cmd_toggle_guard(1);
                else cmd_toggle_guard(0);
            }
        }
    }
    pause_if_interactive();
    return 0;
}

int main(void) {
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int rc = wmain(argc, argv);
    if (argv) LocalFree(argv);
    return rc;
}
