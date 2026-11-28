/*
 * ab-clean-curve.c
 *
 * Clean MSI Afterburner Voltage/Frequency curve inspector & generator for
 * RTX 30-series GPUs. Builds monotonic straight-ramp + flat-plateau curves
 * directly from [Profile1]'s real stock VF table (avoiding the stale-base
 * negative-delta bug that traps GPUs at 800 mV).
 */

#include "common_win32.h"
#include <math.h>
#include <tlhelp32.h>

#define VF_HDR_VERSION   0x20000u
#define VF_BYTES         3224u
#define VF_MAX_POINTS    256u
#define MACM_SIG         0x4D41434Du
#define MACM_VER         0x20003u
#define MACM_ENTRY_SIZE  3760u

typedef struct {
    float mv;
    float base_mhz;
    float delta_mhz;
} vf_point_t;

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int hex_to_bytes(const char *hex, uint8_t *out, size_t max_out, size_t *out_len) {
    size_t n = strlen(hex);
    while (n > 0 && (hex[n - 1] == '\r' || hex[n - 1] == '\n' || hex[n - 1] == ' ')) --n;
    if ((n & 1u) != 0 || n / 2 > max_out) return 0;
    for (size_t i = 0; i < n; i += 2) {
        int hi = hex_nibble(hex[i]), lo = hex_nibble(hex[i + 1]);
        if (hi < 0 || lo < 0) return 0;
        out[i / 2] = (uint8_t)((hi << 4) | lo);
    }
    *out_len = n / 2;
    return 1;
}

static void bytes_to_hex_upper(const uint8_t *in, size_t len, char *out) {
    static const char hx[] = "0123456789ABCDEF";
    for (size_t i = 0; i < len; ++i) {
        out[i * 2 + 0] = hx[(in[i] >> 4) & 0xF];
        out[i * 2 + 1] = hx[in[i] & 0xF];
    }
    out[len * 2] = '\0';
}

static int find_profiles_dir(const wchar_t *override_dir, wchar_t *out_dir, size_t cch) {
    if (override_dir && override_dir[0]) {
        wcsncpy(out_dir, override_dir, cch - 1);
        out_dir[cch - 1] = L'\0';
        return GetFileAttributesW(out_dir) != INVALID_FILE_ATTRIBUTES;
    }
    const wchar_t *candidates[] = {
        L"C:\\Program Files (x86)\\MSI Afterburner\\Profiles",
        L"C:\\Program Files\\MSI Afterburner\\Profiles"
    };
    for (size_t i = 0; i < 2; ++i) {
        DWORD attr = GetFileAttributesW(candidates[i]);
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
            wcsncpy(out_dir, candidates[i], cch - 1);
            out_dir[cch - 1] = L'\0';
            return 1;
        }
    }
    return 0;
}

static int find_nvidia_cfg_in_dir(const wchar_t *dir, wchar_t *out_path, size_t cch) {
    wchar_t pattern[MAX_PATH];
    _snwprintf(pattern, MAX_PATH, L"%s\\VEN_10DE&*.cfg", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    _snwprintf(out_path, cch, L"%s\\%s", dir, fd.cFileName);
    FindClose(h);
    return 1;
}

static int stop_afterburner_if_running(void) {
    int stopped_any = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 1;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"MSIAfterburner.exe") == 0) {
                HANDLE hp = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
                if (!hp) {
                    CloseHandle(snap);
                    return 0;
                }
                if (!TerminateProcess(hp, 0)) {
                    CloseHandle(hp);
                    CloseHandle(snap);
                    return 0;
                }
                WaitForSingleObject(hp, 5000);
                CloseHandle(hp);
                stopped_any = 1;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    if (stopped_any) Sleep(300);
    return 1;
}

typedef struct {
    char name[64];
    size_t start_off;  /* offset of "[Section]" line start */
    size_t end_off;    /* offset where next section starts (or EOF) */
    int has_core;
    long core_khz;
    int has_mem;
    long mem_khz;
    int has_vf;
    uint8_t vf_bytes[VF_BYTES];
    size_t vf_len;
    uint32_t vf_ver;
    uint32_t vf_count;
    uint32_t vf_reserved;
    vf_point_t pts[VF_MAX_POINTS];
} cfg_section_t;

static int parse_cfg_sections(const char *text, size_t len, cfg_section_t *secs, size_t max_secs, size_t *out_cnt) {
    *out_cnt = 0;
    size_t pos = 0;
    cfg_section_t *cur = NULL;
    while (pos < len) {
        size_t line_start = pos;
        size_t line_end = pos;
        while (line_end < len && text[line_end] != '\n') ++line_end;
        size_t trimmed_end = line_end;
        while (trimmed_end > line_start && (text[trimmed_end - 1] == '\r' || text[trimmed_end - 1] == ' ')) {
            --trimmed_end;
        }
        size_t llen = trimmed_end - line_start;
        if (llen >= 3 && text[line_start] == '[' && text[trimmed_end - 1] == ']') {
            if (cur) cur->end_off = line_start;
            if (*out_cnt >= max_secs) break;
            cur = &secs[(*out_cnt)++];
            memset(cur, 0, sizeof(*cur));
            cur->start_off = line_start;
            cur->end_off   = len;
            size_t nlen = (llen - 2 < 63) ? (llen - 2) : 63;
            memcpy(cur->name, text + line_start + 1, nlen);
            cur->name[nlen] = '\0';
        } else if (cur && llen > 0) {
            if (llen > 13 && strncmp(text + line_start, "CoreClkBoost=", 13) == 0 && llen > 13) {
                cur->has_core = 1;
                cur->core_khz = strtol(text + line_start + 13, NULL, 10);
            } else if (llen > 12 && strncmp(text + line_start, "MemClkBoost=", 12) == 0 && llen > 12) {
                cur->has_mem = 1;
                cur->mem_khz = strtol(text + line_start + 12, NULL, 10);
            } else if (llen > 8 && strncmp(text + line_start, "VFCurve=", 8) == 0 && llen > 8) {
                char *tmp = (char *)malloc(llen - 8 + 1);
                if (tmp) {
                    memcpy(tmp, text + line_start + 8, llen - 8);
                    tmp[llen - 8] = '\0';
                    if (hex_to_bytes(tmp, cur->vf_bytes, VF_BYTES, &cur->vf_len) && cur->vf_len >= 12) {
                        memcpy(&cur->vf_ver, cur->vf_bytes + 0, 4);
                        memcpy(&cur->vf_count, cur->vf_bytes + 4, 4);
                        memcpy(&cur->vf_reserved, cur->vf_bytes + 8, 4);
                        if (cur->vf_count <= VF_MAX_POINTS && 12u + 12u * cur->vf_count <= cur->vf_len) {
                            cur->has_vf = 1;
                            for (uint32_t i = 0; i < cur->vf_count; ++i) {
                                memcpy(&cur->pts[i].mv, cur->vf_bytes + 12 + 12 * i + 0, 4);
                                memcpy(&cur->pts[i].base_mhz, cur->vf_bytes + 12 + 12 * i + 4, 4);
                                memcpy(&cur->pts[i].delta_mhz, cur->vf_bytes + 12 + 12 * i + 8, 4);
                            }
                        }
                    }
                    free(tmp);
                }
            }
        }
        pos = (line_end < len) ? (line_end + 1) : len;
    }
    return *out_cnt > 0;
}

static const cfg_section_t *find_section(const cfg_section_t *secs, size_t cnt, const char *name) {
    for (size_t i = 0; i < cnt; ++i) {
        if (_stricmp(secs[i].name, name) == 0) return &secs[i];
    }
    return NULL;
}

static int lookup_point(const cfg_section_t *sec, float mv, vf_point_t *out) {
    for (uint32_t i = 0; i < sec->vf_count; ++i) {
        if (fabsf(sec->pts[i].mv - mv) < 0.05f) {
            *out = sec->pts[i];
            return 1;
        }
    }
    return 0;
}

static void inspect_live_macm(void) {
    HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, L"MACMSharedMemory");
    if (!h) {
        printf("\nLive MACMSharedMemory  : Offline (Afterburner not running)\n");
        return;
    }
    const uint8_t *view = (const uint8_t *)MapViewOfFile(h, FILE_MAP_READ, 0, 0, 0);
    if (!view) { CloseHandle(h); return; }

    uint32_t hdr[9];
    memcpy(hdr, view, sizeof(hdr));
    if (hdr[0] == MACM_SIG && hdr[1] == MACM_VER && hdr[2] == 36 && hdr[3] >= 1 && hdr[3] <= 16 && hdr[4] == MACM_ENTRY_SIZE) {
        printf("\nLive MACMSharedMemory  : ACTIVE (%u GPU(s))\n", hdr[3]);
        for (uint32_t g = 0; g < hdr[3]; ++g) {
            const uint8_t *entry = view + hdr[2] + g * hdr[4];
            char gpu_id[261] = {0};
            memcpy(gpu_id, entry + 3500, 260);
            uint32_t c_off = 276, c_cnt = 0;
            memcpy(&c_cnt, entry + c_off + 8, 4);
            if (!strstr(gpu_id, "VEN_10DE") || c_cnt == 0 || c_cnt > 256) continue;
            uint32_t lock_idx = 0;
            memcpy(&lock_idx, entry + c_off + 12 + 256 * 12, 4);
            printf("  Live GPU: %s (locked_point=%u)\n", gpu_id, lock_idx);
            const float mvs[] = {700.0f, 800.0f, 825.0f, 850.0f, 900.0f};
            for (size_t k = 0; k < 5; ++k) {
                for (uint32_t p = 0; p < c_cnt; ++p) {
                    uint32_t uv = 0, khz = 0; int32_t okhz = 0;
                    memcpy(&uv, entry + c_off + 12 + p * 12 + 0, 4);
                    memcpy(&khz, entry + c_off + 12 + p * 12 + 4, 4);
                    memcpy(&okhz, entry + c_off + 12 + p * 12 + 8, 4);
                    if (fabsf((uv / 1000.0f) - mvs[k]) < 0.5f) {
                        printf("    %6.1f mV : stock=%.1f MHz, offset=%+.1f MHz => active=%.1f MHz\n",
                               uv / 1000.0, khz / 1000.0, okhz / 1000.0, (khz + (int32_t)okhz) / 1000.0);
                        break;
                    }
                }
            }
        }
    }
    UnmapViewOfFile(view);
    CloseHandle(h);
}

static int cmd_inspect(const wchar_t *override_dir) {
    wchar_t dir[MAX_PATH], cfg_path[MAX_PATH];
    if (!find_profiles_dir(override_dir, dir, MAX_PATH)) {
        fprintf(stderr, "ERROR: MSI Afterburner Profiles folder not found.\n");
        return 1;
    }
    if (!find_nvidia_cfg_in_dir(dir, cfg_path, MAX_PATH)) {
        fprintf(stderr, "ERROR: No VEN_10DE&*.cfg file found in %ls\n", dir);
        return 1;
    }
    size_t raw_len = 0;
    uint8_t *raw = read_file_bytes_w(cfg_path, &raw_len);
    if (!raw) {
        fprintf(stderr, "ERROR: Cannot read %ls\n", cfg_path);
        return 1;
    }

    cfg_section_t secs[16];
    size_t sec_cnt = 0;
    parse_cfg_sections((const char *)raw, raw_len, secs, 16, &sec_cnt);

    printf("Config File : %ls (%zu bytes)\n\n", cfg_path, raw_len);
    const cfg_section_t *stock = find_section(secs, sec_cnt, "Profile1");
    vf_point_t stock800 = {0}, stock825 = {0}, stock850 = {0}, stock900 = {0};
    int have_stock = (stock && stock->has_vf &&
                      lookup_point(stock, 800.0f, &stock800) &&
                      lookup_point(stock, 825.0f, &stock825) &&
                      lookup_point(stock, 850.0f, &stock850) &&
                      lookup_point(stock, 900.0f, &stock900));

    for (int slot = 1; slot <= 5; ++slot) {
        char name[16];
        snprintf(name, sizeof(name), "Profile%d", slot);
        const cfg_section_t *s = find_section(secs, sec_cnt, name);
        if (!s) {
            printf("[%s] (empty)\n", name);
            continue;
        }
        printf("[%s] Core=%ld kHz | Mem=%+ld MHz | Curve=%s (%u pts)\n",
               s->name, s->has_core ? s->core_khz : 0L,
               s->has_mem ? s->mem_khz / 1000L : 0L,
               s->has_vf ? "OK" : "NONE", s->vf_count);
        if (s->has_vf) {
            vf_point_t p800, p825, p850, p900;
            int stale_bug = 0;
            if (have_stock && lookup_point(s, 825.0f, &p825) && fabsf(p825.base_mhz - stock825.base_mhz) > 100.0f) {
                stale_bug = 1;
            }
            if (lookup_point(s, 800.0f, &p800) && lookup_point(s, 850.0f, &p850) && lookup_point(s, 900.0f, &p900)) {
                float r800 = (have_stock ? stock800.base_mhz : p800.base_mhz) + p800.delta_mhz;
                float r850 = (have_stock ? stock850.base_mhz : p850.base_mhz) + p850.delta_mhz;
                float r900 = (have_stock ? stock900.base_mhz : p900.base_mhz) + p900.delta_mhz;
                printf("  800mV=%.0f (real %.0f) | 850mV=%.0f (real %.0f) | 900mV=%.0f (real %.0f)\n",
                       p800.base_mhz + p800.delta_mhz, r800,
                       p850.base_mhz + p850.delta_mhz, r850,
                       p900.base_mhz + p900.delta_mhz, r900);
                if (stale_bug && (r850 + 5.0f < r800 || r900 + 5.0f < r800)) {
                    printf("  [!] WARNING: Stale saved base (%.0f vs stock %.0f at 825mV) -> clamps above 800 mV!\n",
                           p825.base_mhz, stock825.base_mhz);
                } else if (stale_bug) {
                    printf("  [~] Note: Saved base shifted by global CoreClkBoost offset (%+ld MHz).\n",
                           s->has_core ? s->core_khz / 1000L : 0L);
                } else if (slot > 1) {
                    printf("  [OK] Clean stock-based VF table.\n");
                }
            }
        }
    }

    inspect_live_macm();
    free(raw);
    return 0;
}

static int cmd_build(
    const wchar_t *override_dir,
    int slot,
    float target_mv,
    float live_target_mhz,
    float thermal_comp_mhz,
    int mem_mhz
) {
    if (slot < 2 || slot > 5) {
        fprintf(stderr, "ERROR: Slot must be between 2 and 5.\n");
        return 1;
    }
    if (target_mv < 750.0f || target_mv > 1000.0f) {
        fprintf(stderr, "ERROR: Target voltage must be between 750 and 1000 mV.\n");
        return 1;
    }
    if (live_target_mhz < 1200.0f || live_target_mhz > 2200.0f) {
        fprintf(stderr, "ERROR: Target clock must be between 1200 and 2200 MHz.\n");
        return 1;
    }
    if (mem_mhz < 0 || mem_mhz > 1000) {
        fprintf(stderr, "ERROR: Memory offset must be 0..1000 MHz.\n");
        return 1;
    }

    int is_live_dir = (!override_dir || !override_dir[0]);
    if (is_live_dir) {
        if (!is_running_as_admin()) {
            fprintf(stderr, "ERROR: Administrator rights required to update live MSI Afterburner Profiles.\n");
            return 1;
        }
        if (!stop_afterburner_if_running()) {
            fprintf(stderr, "ERROR: Failed to close MSIAfterburner.exe cleanly.\n");
            return 1;
        }
    }

    wchar_t dir[MAX_PATH], cfg_path[MAX_PATH];
    if (!find_profiles_dir(override_dir, dir, MAX_PATH) ||
        !find_nvidia_cfg_in_dir(dir, cfg_path, MAX_PATH)) {
        fprintf(stderr, "ERROR: Could not locate VEN_10DE&*.cfg in target Profiles folder.\n");
        return 1;
    }

    size_t raw_len = 0;
    uint8_t *raw = read_file_bytes_w(cfg_path, &raw_len);
    if (!raw) {
        fprintf(stderr, "ERROR: Cannot read %ls\n", cfg_path);
        return 1;
    }

    cfg_section_t secs[16];
    size_t sec_cnt = 0;
    parse_cfg_sections((const char *)raw, raw_len, secs, 16, &sec_cnt);

    const cfg_section_t *p1 = find_section(secs, sec_cnt, "Profile1");
    if (!p1 || !p1->has_vf || p1->vf_ver != VF_HDR_VERSION || p1->core_khz != 0 || p1->mem_khz != 0) {
        fprintf(stderr, "ERROR: [Profile1] must be an unmodified stock curve (Core=0, Mem=0). Open Afterburner -> Profile 1 -> Reset -> Save.\n");
        free(raw);
        return 1;
    }
    for (uint32_t i = 0; i < p1->vf_count; ++i) {
        if (fabsf(p1->pts[i].delta_mhz) > 0.05f) {
            fprintf(stderr, "ERROR: [Profile1] has non-zero VF deltas (at %.2f mV: %.2f). Reset Profile 1 first.\n",
                    p1->pts[i].mv, p1->pts[i].delta_mhz);
            free(raw);
            return 1;
        }
    }

    vf_point_t pt700, pt_target;
    if (!lookup_point(p1, 700.0f, &pt700) || !lookup_point(p1, target_mv, &pt_target)) {
        fprintf(stderr, "ERROR: Requested voltage %.2f mV not on Afterburner VF grid (use multiples of 6.25 mV, e.g., 800, 825, 850, 875).\n",
                target_mv);
        free(raw);
        return 1;
    }

    float saved_target = live_target_mhz - thermal_comp_mhz;
    if (saved_target <= pt700.base_mhz) {
        fprintf(stderr, "ERROR: Adjusted target %.1f MHz must exceed 700 mV stock %.1f MHz.\n",
                saved_target, pt700.base_mhz);
        free(raw);
        return 1;
    }

    uint8_t new_vf[VF_BYTES];
    memcpy(new_vf, p1->vf_bytes, VF_BYTES);
    float prev_total = -1.0f;
    for (uint32_t i = 0; i < p1->vf_count; ++i) {
        float mv = p1->pts[i].mv;
        float mhz = p1->pts[i].base_mhz;
        float delta = 0.0f;
        if (mv <= 700.0f) {
            delta = 0.0f;
        } else if (mv < target_mv) {
            float interp = pt700.base_mhz + (saved_target - pt700.base_mhz) * (mv - 700.0f) / (target_mv - 700.0f);
            delta = interp - mhz;
        } else {
            delta = saved_target - mhz;
        }
        float total = mhz + delta;
        if (total + 0.01f < prev_total) {
            fprintf(stderr, "ERROR: Curve monotonicity check failed at %.2f mV\n", mv);
            free(raw);
            return 1;
        }
        prev_total = total;
        memcpy(new_vf + 12 + 12 * i + 8, &delta, 4);
    }

    char vf_hex[VF_BYTES * 2 + 1];
    bytes_to_hex_upper(new_vf, p1->vf_len, vf_hex);

    /* Backup original cfg into <exe_dir>\backups\ */
    wchar_t exe_dir[MAX_PATH], bak_dir[MAX_PATH], bak_path[MAX_PATH];
    get_exe_dir_w(exe_dir, MAX_PATH);
    _snwprintf(bak_dir, MAX_PATH, L"%s\\backups", exe_dir);
    ensure_dir_w(bak_dir);
    _snwprintf(bak_path, MAX_PATH, L"%s\\afterburner-gpu-before-slot%d.bak.cfg", bak_dir, slot);
    if (GetFileAttributesW(bak_path) == INVALID_FILE_ATTRIBUTES) {
        write_file_bytes_w(bak_path, raw, raw_len);
    }

    char slot_name[16];
    snprintf(slot_name, sizeof(slot_name), "Profile%d", slot);
    const cfg_section_t *existing = find_section(secs, sec_cnt, slot_name);

    int has_crlf = (strstr((const char *)raw, "\r\n") != NULL);
    const char *nl = has_crlf ? "\r\n" : "\n";

    char new_section[VF_BYTES * 2 + 256];
    int sec_len = snprintf(new_section, sizeof(new_section),
        "[%s]%sFormat=2%sCoreClkBoost=0%sVFCurve=%s%sMemClkBoost=%d%s",
        slot_name, nl, nl, nl, vf_hex, nl, mem_mhz * 1000, nl);

    size_t out_cap = raw_len + (size_t)sec_len + 16;
    uint8_t *out_buf = (uint8_t *)malloc(out_cap);
    if (!out_buf) { free(raw); return 1; }

    size_t out_pos = 0;
    if (existing) {
        memcpy(out_buf + out_pos, raw, existing->start_off);
        out_pos += existing->start_off;
        memcpy(out_buf + out_pos, new_section, (size_t)sec_len);
        out_pos += (size_t)sec_len;
        if (existing->end_off < raw_len) {
            memcpy(out_buf + out_pos, raw + existing->end_off, raw_len - existing->end_off);
            out_pos += raw_len - existing->end_off;
        }
    } else {
        memcpy(out_buf, raw, raw_len);
        out_pos = raw_len;
        if (out_pos > 0 && out_buf[out_pos - 1] != '\n') {
            memcpy(out_buf + out_pos, nl, strlen(nl));
            out_pos += strlen(nl);
        }
        memcpy(out_buf + out_pos, new_section, (size_t)sec_len);
        out_pos += (size_t)sec_len;
    }

    if (!write_file_bytes_w(cfg_path, out_buf, out_pos)) {
        fprintf(stderr, "ERROR: Failed to write %ls\n", cfg_path);
        free(raw);
        free(out_buf);
        return 1;
    }

    wchar_t marker_path[MAX_PATH];
    _snwprintf(marker_path, MAX_PATH, L"%s\\Profile%d.cfg", dir, slot);
    const char *marker_data = "[Settings]\r\nProfileContents=1\r\n";
    if (!write_file_bytes_w(marker_path, marker_data, strlen(marker_data))) {
        fprintf(stderr, "ERROR: Failed to write %ls\n", marker_path);
        free(raw);
        free(out_buf);
        return 1;
    }

    char out_sha[65];
    sha256_hex(out_buf, out_pos, out_sha);
    printf("SUCCESS: Built clean [Profile%d] from [Profile1] stock table.\n", slot);
    printf("  Target Voltage : %.2f mV\n", target_mv);
    printf("  Target Clock   : ~%.0f MHz live (saved %.0f MHz base + %.0f MHz thermal comp)\n",
           live_target_mhz, saved_target, thermal_comp_mhz);
    printf("  Memory Offset  : +%d MHz\n", mem_mhz);
    printf("  Config File    : %ls (%zu bytes, SHA-256: %s)\n", cfg_path, out_pos, out_sha);
    printf("  Marker File    : %ls\n", marker_path);
    printf("Open MSI Afterburner, click slot %d, and click Apply.\n", slot);

    free(raw);
    free(out_buf);
    return 0;
}

static int cmd_restore(const wchar_t *override_dir, int slot) {
    int is_live_dir = (!override_dir || !override_dir[0]);
    if (is_live_dir) {
        if (!is_running_as_admin()) {
            fprintf(stderr, "ERROR: Administrator rights required to restore live MSI Afterburner Profiles.\n");
            return 1;
        }
        if (!stop_afterburner_if_running()) {
            fprintf(stderr, "ERROR: Failed to close MSIAfterburner.exe cleanly.\n");
            return 1;
        }
    }
    wchar_t dir[MAX_PATH], cfg_path[MAX_PATH], exe_dir[MAX_PATH], bak_path[MAX_PATH];
    if (!find_profiles_dir(override_dir, dir, MAX_PATH) ||
        !find_nvidia_cfg_in_dir(dir, cfg_path, MAX_PATH)) {
        fprintf(stderr, "ERROR: Could not locate VEN_10DE&*.cfg in target Profiles folder.\n");
        return 1;
    }
    get_exe_dir_w(exe_dir, MAX_PATH);
    _snwprintf(bak_path, MAX_PATH, L"%s\\backups\\afterburner-gpu-before-slot%d.bak.cfg", exe_dir, slot);
    size_t bak_len = 0;
    uint8_t *bak = read_file_bytes_w(bak_path, &bak_len);
    if (!bak) {
        fprintf(stderr, "ERROR: Backup not found at %ls\n", bak_path);
        return 1;
    }
    int ok = write_file_bytes_w(cfg_path, bak, bak_len);
    free(bak);
    if (!ok) {
        fprintf(stderr, "ERROR: Failed to restore %ls\n", cfg_path);
        return 1;
    }
    wchar_t marker_path[MAX_PATH];
    _snwprintf(marker_path, MAX_PATH, L"%s\\Profile%d.cfg", dir, slot);
    DeleteFileW(marker_path);
    printf("SUCCESS: Restored %ls from %ls\n", cfg_path, bak_path);
    return 0;
}

static void print_usage(void) {
    printf("ab-clean-curve.exe — Clean Stock-Based MSI Afterburner Curve Generator\n\n");
    printf("Usage:\n");
    printf("  ab-clean-curve.exe                                    Interactive menu\n");
    printf("  ab-clean-curve.exe inspect [--profiles-dir <dir>]     Inspect saved & live curves\n");
    printf("  ab-clean-curve.exe build --slot <2-5> --mv <800|825|850|875> --mhz <clock>\n");
    printf("                     [--mem-mhz 300] [--thermal-comp 28] [--profiles-dir <dir>]\n");
    printf("  ab-clean-curve.exe restore --slot <2-5> [--profiles-dir <dir>]\n");
}

int wmain(int argc, wchar_t **argv) {
    if (argc >= 2) {
        const wchar_t *pdir = NULL;
        int slot = 5, mem = 300;
        float mv = 850.0f, mhz = 1850.0f, tcomp = 28.0f;
        for (int i = 2; i < argc; ++i) {
            if (_wcsicmp(argv[i], L"--profiles-dir") == 0 && i + 1 < argc) pdir = argv[++i];
            else if (_wcsicmp(argv[i], L"--slot") == 0 && i + 1 < argc) slot = _wtoi(argv[++i]);
            else if (_wcsicmp(argv[i], L"--mv") == 0 && i + 1 < argc) mv = (float)_wtof(argv[++i]);
            else if (_wcsicmp(argv[i], L"--mhz") == 0 && i + 1 < argc) mhz = (float)_wtof(argv[++i]);
            else if (_wcsicmp(argv[i], L"--mem-mhz") == 0 && i + 1 < argc) mem = _wtoi(argv[++i]);
            else if (_wcsicmp(argv[i], L"--thermal-comp") == 0 && i + 1 < argc) tcomp = (float)_wtof(argv[++i]);
        }
        if (_wcsicmp(argv[1], L"inspect") == 0) return cmd_inspect(pdir);
        if (_wcsicmp(argv[1], L"build") == 0) return cmd_build(pdir, slot, mv, mhz, tcomp, mem);
        if (_wcsicmp(argv[1], L"restore") == 0) return cmd_restore(pdir, slot);
        print_usage();
        return 1;
    }

    for (;;) {
        printf("\n=== Clean MSI Afterburner Undervolt Curve Tool (%s) ===\n",
               is_running_as_admin() ? "Administrator" : "Standard User");
        printf("1. Inspect Existing Afterburner Profiles & Live Curve (Read-Only)\n");
        printf("2. Install Cool Preset into Slot 4   (1702 MHz @ 800 mV, +300 Mem)\n");
        printf("3. Install Balanced Preset into Slot 5 (1850 MHz @ 850 mV, +300 Mem)\n");
        printf("4. Custom Slot / Voltage / Clock\n");
        printf("Q. Quit\n");
        printf("Choice: ");
        fflush(stdout);

        char buf[64] = {0};
        if (!fgets(buf, sizeof(buf), stdin)) break;
        char c = (char)toupper((unsigned char)buf[0]);
        if (c == 'Q') break;
        if (c == '1') {
            cmd_inspect(NULL);
        } else if (c == '2' || c == '3' || c == '4') {
            int slot = (c == '2') ? 4 : 5;
            float mv = (c == '2') ? 800.0f : 850.0f;
            float mhz = (c == '2') ? 1702.0f : 1850.0f;
            int mem = 300;
            if (c == '4') {
                printf("Slot (2-5): "); fflush(stdout);
                if (fgets(buf, sizeof(buf), stdin)) slot = atoi(buf);
                printf("Voltage mV (e.g. 800, 825, 850, 875): "); fflush(stdout);
                if (fgets(buf, sizeof(buf), stdin)) mv = (float)atof(buf);
                printf("Target live clock MHz (e.g. 1702, 1850): "); fflush(stdout);
                if (fgets(buf, sizeof(buf), stdin)) mhz = (float)atof(buf);
                printf("Memory offset MHz (0-500, default 300): "); fflush(stdout);
                if (fgets(buf, sizeof(buf), stdin)) mem = atoi(buf);
            }
            if (!is_running_as_admin()) {
                wchar_t args[256];
                _snwprintf(args, 256, L"build --slot %d --mv %.2f --mhz %.1f --mem-mhz %d", slot, mv, mhz, mem);
                if (!relaunch_as_admin(args)) printf("Elevation declined or failed.\n");
            } else {
                cmd_build(NULL, slot, mv, mhz, 28.0f, mem);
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
