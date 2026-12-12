/*
 * dell-nv-210mhz-fix.c
 *
 * Standalone Win64 CLI & interactive utility for Dell / Alienware RTX 30-series
 * laptops (NVIDIA Ampere GA10x Mobile) affected by the frozen-power telemetry
 * 210 MHz SW Power Cap bug on modern drivers.
 *
 * Dynamically queries the live VBIOS via NVAPI, parses BIT + Power Topology +
 * Power Budget tables, rewires C0 to healthy live silicon sensors (MSVDD +
 * NVVDD -> real live wattage & native TGP throttling, falling back to v1
 * static constant rail when absent or with --static-6w), scales broken
 * class-5 input slopes 1/128, strips the EFI GOP gap for the 512 KiB registry
 * override limit, and stages an automatic dead-man + boot rollback.
 */

#include "common_win32.h"
#include <initguid.h>
#include <setupapi.h>
#include <devguid.h>

#define TARGET_VENDOR_NVIDIA 0x10DEu
#define SUBSYS_VENDOR_DELL   0x1028u
#define AMPERE_DEV_MIN       0x2410u
#define AMPERE_DEV_MAX       0x25FFu
#define MAX_REG_VBIOS_SIZE     0x80000u  /* 512 KiB hard driver/GSP registry buffer cap (Turing/Ampere/Ada) */
#define NVAPI_VBIOS_MAX_BUF    0xFA000u  /* Max buffer size accepted by NvAPI_GPU_GetVBIOSImage */

static int is_ampere_mobile_did(uint16_t did) {
    return (did >= AMPERE_DEV_MIN && did <= AMPERE_DEV_MAX);
}

static int is_turing_mobile_did(uint16_t did) {
    /* Verified Turing Mobile families: TU104/TU106 (RTX 2060/2070/2080/Super) + TU116 (GTX 1660 Ti Mobile) */
    return ((did >= 0x1E90u && did <= 0x1EF7u) ||
            (did >= 0x1F10u && did <= 0x1F55u) ||
            did == 0x2191u || did == 0x21D1u);
}

static int is_ada_mobile_did(uint16_t did) {
    /* Ada Lovelace Mobile (AD10x: RTX 4050/4060/4070/4080/4090 Laptop GPU) */
    switch (did) {
        case 0x2717u: case 0x2757u: case 0x27A0u: case 0x27E0u:
        case 0x2820u: case 0x2860u: case 0x28A0u: case 0x28A1u:
        case 0x28E0u: case 0x28E1u:
            return 1;
        default:
            return 0;
    }
}

static const wchar_t *DISPLAY_CLASS_REG_PATH =
    L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
static const wchar_t *TASK_ROLLBACK_TIMER = L"DellNv210RollbackTimer";
static const wchar_t *TASK_ROLLBACK_BOOT  = L"DellNv210BootRollback";
static const wchar_t *TASK_THERMAL_GUARD  = L"DellNv210ThermalGuard";

/* ---------------- Dynamic NVAPI & NVML Typedefs ---------------- */

typedef struct {
    uint32_t version;
    uint32_t size;
    void    *buffer;
} nvapi_vbios_image_t;

typedef struct {
    char busIdLegacy[16];
    uint32_t domain;
    uint32_t bus;
    uint32_t device;
    uint32_t pciDeviceId;
    uint32_t pciSubSystemId;
    char busId[32];
} nvml_pci_info_v3_t;

typedef void *(*fn_nvapi_qi_t)(uint32_t id);
typedef int (*fn_nvapi_init_t)(void);
typedef int (*fn_nvapi_enum_t)(void **handles, uint32_t *count);
typedef int (*fn_nvapi_str_t)(void *gpu, char *name);
typedef int (*fn_nvapi_pci_t)(void *gpu, uint32_t *dev_id, uint32_t *subsys_id, uint32_t *rev_id, uint32_t *ext_dev_id);
typedef int (*fn_nvapi_vbios_t)(void *gpu, nvapi_vbios_image_t *img);

typedef int (*fn_nvml_init_t)(void);
typedef int (*fn_nvml_shutdown_t)(void);
typedef int (*fn_nvml_drv_ver_t)(char *ver, uint32_t len);
typedef int (*fn_nvml_count_t)(uint32_t *cnt);
typedef int (*fn_nvml_handle_t)(uint32_t idx, void **dev);
typedef int (*fn_nvml_name_t)(void *dev, char *name, uint32_t len);
typedef int (*fn_nvml_pci_t)(void *dev, nvml_pci_info_v3_t *pci);
typedef int (*fn_nvml_u32_out_t)(void *dev, uint32_t *val);
typedef int (*fn_nvml_temp_t)(void *dev, uint32_t sensor_type, uint32_t *temp);
typedef int (*fn_nvml_clock_t)(void *dev, uint32_t clock_type, uint32_t *mhz);
typedef int (*fn_nvml_u64_out_t)(void *dev, uint64_t *val);

typedef struct {
    HMODULE mod;
    fn_nvapi_init_t init;
    fn_nvapi_enum_t enum_gpus;
    fn_nvapi_str_t  get_name;
    fn_nvapi_pci_t  get_pci;
    fn_nvapi_str_t  get_vbios_ver;
    fn_nvapi_vbios_t get_vbios_image;
} nvapi_api_t;

typedef struct {
    HMODULE mod;
    fn_nvml_init_t init;
    fn_nvml_shutdown_t shutdown;
    fn_nvml_drv_ver_t get_driver_ver;
    fn_nvml_count_t get_count;
    fn_nvml_handle_t get_handle;
    fn_nvml_name_t get_name;
    fn_nvml_pci_t get_pci;
    fn_nvml_u32_out_t get_power;
    fn_nvml_u32_out_t get_power_limit;
    fn_nvml_temp_t get_temp;
    fn_nvml_clock_t get_clock;
    fn_nvml_u64_out_t get_reasons;
} nvml_api_t;

static int load_nvapi(nvapi_api_t *api) {
    memset(api, 0, sizeof(*api));
    wchar_t sysdir[MAX_PATH], path[MAX_PATH];
    GetSystemDirectoryW(sysdir, MAX_PATH);
    _snwprintf(path, MAX_PATH, L"%s\\nvapi64.dll", sysdir);
    api->mod = LoadLibraryW(path);
    if (!api->mod) return 0;
    fn_nvapi_qi_t qi = (fn_nvapi_qi_t)(void *)GetProcAddress(api->mod, "nvapi_QueryInterface");
    if (!qi) { FreeLibrary(api->mod); api->mod = NULL; return 0; }
    api->init            = (fn_nvapi_init_t)(void *)qi(0x0150E828u);
    api->enum_gpus       = (fn_nvapi_enum_t)(void *)qi(0xE5AC921Fu);
    api->get_name        = (fn_nvapi_str_t)(void *)qi(0xCEEE8E9Fu);
    api->get_pci         = (fn_nvapi_pci_t)(void *)qi(0x2DDFB66Eu);
    api->get_vbios_ver   = (fn_nvapi_str_t)(void *)qi(0xA561FD7Du);
    api->get_vbios_image = (fn_nvapi_vbios_t)(void *)qi(0xFC13EE11u);
    if (!api->init || !api->enum_gpus || !api->get_pci || !api->get_vbios_image) {
        FreeLibrary(api->mod);
        api->mod = NULL;
        return 0;
    }
    return api->init() == 0;
}

static int load_nvml(nvml_api_t *api) {
    memset(api, 0, sizeof(*api));
    wchar_t path[MAX_PATH];
    GetSystemDirectoryW(path, MAX_PATH);
    wcscat(path, L"\\nvml.dll");
    api->mod = LoadLibraryW(path);
    if (!api->mod) {
        wchar_t pf[MAX_PATH];
        if (GetEnvironmentVariableW(L"ProgramW6432", pf, MAX_PATH) ||
            GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH)) {
            _snwprintf(path, MAX_PATH, L"%s\\NVIDIA Corporation\\NVSMI\\nvml.dll", pf);
            api->mod = LoadLibraryW(path);
        }
    }
    if (!api->mod) return 0;
    api->init            = (fn_nvml_init_t)(void *)GetProcAddress(api->mod, "nvmlInit_v2");
    api->shutdown        = (fn_nvml_shutdown_t)(void *)GetProcAddress(api->mod, "nvmlShutdown");
    api->get_driver_ver  = (fn_nvml_drv_ver_t)(void *)GetProcAddress(api->mod, "nvmlSystemGetDriverVersion");
    api->get_count       = (fn_nvml_count_t)(void *)GetProcAddress(api->mod, "nvmlDeviceGetCount_v2");
    api->get_handle      = (fn_nvml_handle_t)(void *)GetProcAddress(api->mod, "nvmlDeviceGetHandleByIndex_v2");
    api->get_name        = (fn_nvml_name_t)(void *)GetProcAddress(api->mod, "nvmlDeviceGetName");
    api->get_pci         = (fn_nvml_pci_t)(void *)GetProcAddress(api->mod, "nvmlDeviceGetPciInfo_v3");
    api->get_power       = (fn_nvml_u32_out_t)(void *)GetProcAddress(api->mod, "nvmlDeviceGetPowerUsage");
    api->get_power_limit = (fn_nvml_u32_out_t)(void *)GetProcAddress(api->mod, "nvmlDeviceGetPowerManagementLimit");
    api->get_temp        = (fn_nvml_temp_t)(void *)GetProcAddress(api->mod, "nvmlDeviceGetTemperature");
    api->get_clock       = (fn_nvml_clock_t)(void *)GetProcAddress(api->mod, "nvmlDeviceGetClockInfo");
    api->get_reasons     = (fn_nvml_u64_out_t)(void *)GetProcAddress(api->mod, "nvmlDeviceGetCurrentClocksEventReasons");
    if (!api->init || !api->get_count || !api->get_handle) {
        FreeLibrary(api->mod);
        api->mod = NULL;
        return 0;
    }
    return api->init() == 0;
}

static uint16_t rd_u16(const uint8_t *p) {
    uint16_t v;
    memcpy(&v, p, 2);
    return v;
}
static uint32_t rd_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}
static int32_t rd_i32(const uint8_t *p) {
    int32_t v;
    memcpy(&v, p, 4);
    return v;
}
static void wr_u16(uint8_t *p, uint16_t v) {
    memcpy(p, &v, 2);
}
static void wr_u32(uint8_t *p, uint32_t v) {
    memcpy(p, &v, 4);
}
static void wr_i32(uint8_t *p, int32_t v) {
    memcpy(p, &v, 4);
}

/* ---------------- Dynamic Ampere VBIOS Analyzer & Patcher ---------------- */

typedef struct {
    size_t legacy_base;
    size_t legacy_len;
    size_t efi_gap;
    size_t bank_end;
    int dual_bank;
    uint16_t pci_vendor;
    uint16_t pci_device;
    size_t bit_offset;
    size_t budget_offset;
    size_t topo_offset;
    uint8_t tgp_row;
    uint8_t tgp_channel;
    uint32_t tgp_min_mw;
    uint32_t tgp_rated_mw;
    uint32_t tgp_max_mw;
    uint8_t const_channel;
    uint8_t sense_channels[8];
    size_t sense_channel_count;
    int32_t sense_slopes[8];
    uint8_t c0_rel_first;
    uint8_t c0_rel_last;
    int has_c12_rewire;
    uint8_t c12_idx;
    uint8_t c12_mem_sense;
    uint8_t c12_sub_ch;
    uint8_t chip_channels[4];
    size_t chip_channel_count;
    int has_live_nvvdd;
    int has_msvdd;
    uint8_t msvdd_ch;
    uint8_t nvvdd_ch;
    int32_t msvdd_slope;
    int32_t nvvdd_slope;
    int free_rel_start;
    int free_rel_count;
    int has_chip_live_slots;
    int already_patched; /* 0 = stock, 1 = v1 static-6W, 2 = v2 live-NVVDD TGP */
} vbios_analysis_t;

static int is_zero_rel(const uint8_t *p, uint8_t rel_sz) {
    for (uint8_t i = 0; i < rel_sz; ++i) {
        if (p[i] != 0) return 0;
    }
    return 1;
}

static size_t translate_bit_ptr(const vbios_analysis_t *a, uint32_t logical) {
    return a->legacy_base + (size_t)logical + ((size_t)logical > a->legacy_len ? a->efi_gap : 0u);
}

static int analyze_vbios(const uint8_t *rom, size_t rom_len, vbios_analysis_t *out, char *err, size_t err_sz) {
    memset(out, 0, sizeof(*out));
    if (!rom || rom_len < 0x1000) {
        snprintf(err, err_sz, "VBIOS buffer too small (%zu bytes)", rom_len);
        return 0;
    }

    int found_legacy = 0;
    for (size_t off = 0; off + 0x40 <= rom_len; off += 0x200) {
        if (rom[off] != 0x55 || rom[off + 1] != 0xAA) continue;
        uint16_t pcir_rel = rd_u16(rom + off + 0x18);
        if (off + pcir_rel + 0x18 > rom_len) continue;
        if (memcmp(rom + off + pcir_rel, "PCIR", 4) != 0) continue;
        uint16_t vid = rd_u16(rom + off + pcir_rel + 4);
        uint16_t did = rd_u16(rom + off + pcir_rel + 6);
        size_t img_len = (size_t)rd_u16(rom + off + pcir_rel + 16) * 512u;
        uint8_t code_type = rom[off + pcir_rel + 20];
        if (code_type == 0x00 && vid == TARGET_VENDOR_NVIDIA) {
            if (img_len == 0 || off + img_len > rom_len) continue;
            uint32_t s = 0;
            for (size_t k = 0; k < img_len; ++k) s += rom[off + k];
            if ((s & 0xFFu) != 0) continue;
            if (found_legacy == 1) {
                if (vid == out->pci_vendor && did == out->pci_device && img_len == out->legacy_len) {
                    out->bank_end = off;
                    out->dual_bank = 1;
                    found_legacy = 2;
                    continue;
                }
                snprintf(err, err_sz, "Multiple mismatched NVIDIA legacy PCI ROM images found");
                return 0;
            }
            if (found_legacy >= 2) {
                snprintf(err, err_sz, "More than two NVIDIA legacy PCI ROM images found");
                return 0;
            }
            found_legacy = 1;
            out->legacy_base = off;
            out->legacy_len  = img_len;
            out->bank_end    = rom_len;
            out->pci_vendor  = vid;
            out->pci_device  = did;
        }
    }
    if (!found_legacy) {
        snprintf(err, err_sz, "No valid NVIDIA legacy PCI ROM image found");
        return 0;
    }

    size_t after_legacy = out->legacy_base + out->legacy_len;
    if (after_legacy + 0x20 <= rom_len && rom[after_legacy] == 0x55 && rom[after_legacy + 1] == 0xAA) {
        uint16_t pcir2 = rd_u16(rom + after_legacy + 0x18);
        if (after_legacy + pcir2 + 0x18 <= rom_len &&
            memcmp(rom + after_legacy + pcir2, "PCIR", 4) == 0 &&
            rom[after_legacy + pcir2 + 20] == 0x03) {
            size_t efi_len = (size_t)rd_u16(rom + after_legacy + pcir2 + 16) * 512u;
            if (efi_len == 0 || after_legacy + efi_len > rom_len) {
                snprintf(err, err_sz, "Invalid EFI GOP image length");
                return 0;
            }
            out->efi_gap = efi_len;
        }
    }

    /* Locate BIT header inside legacy image */
    static const uint8_t bit_sig[6] = {0xFF, 0xB8, 'B', 'I', 'T', 0x00};
    int found_bit = 0;
    for (size_t off = out->legacy_base; off + 12 <= out->legacy_base + out->legacy_len; ++off) {
        if (memcmp(rom + off, bit_sig, 6) == 0) {
            uint16_t bver = rd_u16(rom + off + 6);
            uint8_t hlen = rom[off + 8];
            uint8_t rlen = rom[off + 9];
            uint8_t cnt  = rom[off + 10];
            if (bver != 0x0100 || hlen < 12 || rlen < 6 || off + hlen + (size_t)rlen * cnt > rom_len) continue;
            uint32_t s = 0;
            for (size_t k = 0; k < hlen; ++k) s += rom[off + k];
            if ((s & 0xFFu) != 0) continue;
            out->bit_offset = off;
            found_bit = 1;
            break;
        }
    }
    if (!found_bit) {
        snprintf(err, err_sz, "BIT directory signature not found");
        return 0;
    }

    uint8_t hlen = rom[out->bit_offset + 8];
    uint8_t rlen = rom[out->bit_offset + 9];
    uint8_t cnt  = rom[out->bit_offset + 10];
    size_t p_tok_off = 0, p_tok_sz = 0;
    for (uint8_t i = 0; i < cnt; ++i) {
        const uint8_t *t = rom + out->bit_offset + hlen + (size_t)i * rlen;
        if (t[0] == 'P' && t[1] == 2) {
            p_tok_sz  = rd_u16(t + 2);
            p_tok_off = out->legacy_base + rd_u16(t + 4);
            break;
        }
    }
    if (!p_tok_off || p_tok_sz < 0x40 || p_tok_off + p_tok_sz > rom_len) {
        snprintf(err, err_sz, "BIT P v2 token missing or truncated");
        return 0;
    }

    uint32_t ptr_budget = rd_u32(rom + p_tok_off + 0x2C);
    uint32_t ptr_topo   = rd_u32(rom + p_tok_off + 0x3C);
    if (!ptr_budget || !ptr_topo) {
        snprintf(err, err_sz, "BIT P missing Power Budget or Power Topology pointers");
        return 0;
    }
    out->budget_offset = translate_bit_ptr(out, ptr_budget);
    out->topo_offset   = translate_bit_ptr(out, ptr_topo);
    if (out->budget_offset + 16 > rom_len || out->topo_offset + 6 > rom_len) {
        snprintf(err, err_sz, "Power tables point past end of ROM");
        return 0;
    }

    /* Validate Power Budget table v0x30 */
    uint8_t b_ver = rom[out->budget_offset + 0];
    uint8_t b_hs  = rom[out->budget_offset + 1];
    uint8_t b_rs  = rom[out->budget_offset + 2];
    uint8_t b_cnt = rom[out->budget_offset + 3];
    if (b_ver != 0x30 || b_hs < 14 || b_rs < 14 ||
        out->budget_offset + b_hs + (size_t)b_rs * b_cnt > rom_len) {
        snprintf(err, err_sz, "Unsupported Power Budget table (ver=0x%02X hs=%u rs=%u)", b_ver, b_hs, b_rs);
        return 0;
    }
    uint8_t tgp_idx = rom[out->budget_offset + 10];
    if (rom[out->budget_offset + 11] == 0xFF && rom[out->budget_offset + 12] == 0xFF &&
        rom[out->budget_offset + 13] == 2 && (tgp_idx == 0xFF || tgp_idx == 2)) {
        tgp_idx = rom[out->budget_offset + 13];
    }
    if (tgp_idx >= b_cnt) {
        snprintf(err, err_sz, "TGP policy row index %u out of range (%u)", tgp_idx, b_cnt);
        return 0;
    }
    const uint8_t *tgp_row = rom + out->budget_offset + b_hs + (size_t)tgp_idx * b_rs;
    if ((tgp_row[0] & 0x0Fu) != 1 || (tgp_row[0] & 0x10u) != 0) {
        snprintf(err, err_sz, "TGP policy row %u has unexpected type/units (0x%02X)", tgp_idx, tgp_row[0]);
        return 0;
    }
    out->tgp_row      = tgp_idx;
    out->tgp_channel  = tgp_row[1];
    out->tgp_min_mw   = rd_u32(tgp_row + 2);
    out->tgp_rated_mw = rd_u32(tgp_row + 6);
    out->tgp_max_mw   = rd_u32(tgp_row + 10);

    /* Validate Power Topology table v0x20 */
    uint8_t t_ver    = rom[out->topo_offset + 0];
    uint8_t t_hs     = rom[out->topo_offset + 1];
    uint8_t ch_sz    = rom[out->topo_offset + 2];
    uint8_t ch_cnt   = rom[out->topo_offset + 3];
    uint8_t rel_sz   = rom[out->topo_offset + 4];
    uint8_t rel_cnt  = rom[out->topo_offset + 5];
    size_t ch_base   = out->topo_offset + t_hs;
    size_t rel_base  = ch_base + (size_t)ch_sz * ch_cnt;
    if (t_ver != 0x20 || t_hs < 6 || ch_sz < 16 || rel_sz < 6 ||
        out->tgp_channel >= ch_cnt || rel_base + (size_t)rel_sz * rel_cnt > rom_len) {
        snprintf(err, err_sz, "Unsupported Power Topology table (ver=0x%02X ch_sz=%u ch_cnt=%u)", t_ver, ch_sz, ch_cnt);
        return 0;
    }

    const uint8_t *c0 = rom + ch_base + (size_t)out->tgp_channel * ch_sz;
    if (c0[0] != 2) {
        snprintf(err, err_sz, "TGP channel %u is class %u (expected class 2 sum)", out->tgp_channel, c0[0]);
        return 0;
    }
    out->c0_rel_first = c0[14];
    out->c0_rel_last  = c0[15];
    if (out->c0_rel_first > out->c0_rel_last || out->c0_rel_last >= rel_cnt) {
        snprintf(err, err_sz, "Invalid TGP channel relationship range [%u..%u]", out->c0_rel_first, out->c0_rel_last);
        return 0;
    }

    int found_const = 0;
    for (uint8_t r = out->c0_rel_first; r <= out->c0_rel_last; ++r) {
        const uint8_t *rel = rom + rel_base + (size_t)r * rel_sz;
        uint8_t target_ch = rel[1];
        if (rel[0] == 1 && target_ch < ch_cnt) {
            const uint8_t *tc = rom + ch_base + (size_t)target_ch * ch_sz;
            if (tc[0] == 4) {
                out->const_channel = target_ch;
                found_const = 1;
            }
        }
    }
    if (!found_const) {
        snprintf(err, err_sz, "Could not locate class-4 constant channel inside TGP channel %u", out->tgp_channel);
        return 0;
    }

    /* Collect all class-5 sense channels referenced by any class-2 sum channel */
    uint8_t seen[256];
    memset(seen, 0, sizeof(seen));
    for (uint8_t ch = 0; ch < ch_cnt; ++ch) {
        const uint8_t *rec = rom + ch_base + (size_t)ch * ch_sz;
        if (rec[0] != 2) continue;
        uint8_t rf = rec[14], rl = rec[15];
        if (rf > rl || rl >= rel_cnt) continue;
        for (uint8_t r = rf; r <= rl; ++r) {
            const uint8_t *rel = rom + rel_base + (size_t)r * rel_sz;
            uint8_t tch = rel[1];
            if (rel[0] == 1 && tch < ch_cnt && !seen[tch]) {
                const uint8_t *tc = rom + ch_base + (size_t)tch * ch_sz;
                if (tc[0] == 5) {
                    seen[tch] = 1;
                    if (out->sense_channel_count < 8) {
                        size_t idx = out->sense_channel_count++;
                        out->sense_channels[idx] = tch;
                        out->sense_slopes[idx] = rd_i32(tc + 6);
                    }
                }
            }
        }
    }
    /* Also scan any remaining class-5 channels (in case live v2.1 ROM detached them from class-2) */
    for (uint8_t ch = 0; ch < ch_cnt; ++ch) {
        if (seen[ch]) continue;
        const uint8_t *tc = rom + ch_base + (size_t)ch * ch_sz;
        if (tc[0] == 5) {
            seen[ch] = 1;
            if (out->sense_channel_count < 8) {
                size_t idx = out->sense_channel_count++;
                out->sense_channels[idx] = ch;
                out->sense_slopes[idx] = rd_i32(tc + 6);
            }
        }
    }
    if (out->sense_channel_count == 0) {
        snprintf(err, err_sz, "No class-5 current-sense channels found in power topology");
        return 0;
    }

    /* Check if C12 (or another class-2 channel referencing TGP channel +4096 and a sum channel -4096) exists */
    for (uint8_t ch = 0; ch < ch_cnt; ++ch) {
        const uint8_t *rec = rom + ch_base + (size_t)ch * ch_sz;
        if (ch == out->tgp_channel || rec[0] != 2) continue;
        uint8_t rf = rec[14], rl = rec[15];
        if ((uint8_t)(rf + 1u) != rl || rl >= rel_cnt) continue;
        const uint8_t *r0 = rom + rel_base + (size_t)rf * rel_sz;
        const uint8_t *r1 = rom + rel_base + (size_t)rl * rel_sz;
        if (r0[0] == 1 && r1[0] == 1 && r0[1] == out->tgp_channel && rd_i32(r0 + 2) == 4096 &&
            r1[1] < ch_cnt && rd_i32(r1 + 2) == -4096) {
            /* Pick the negative-weight class-5 sense channel from r1[1] (e.g. C3 from C11 = C5 - C3) */
            const uint8_t *sub = rom + ch_base + (size_t)r1[1] * ch_sz;
            if (sub[0] == 2 && sub[14] <= sub[15] && sub[15] < rel_cnt) {
                for (uint8_t sr = sub[14]; sr <= sub[15]; ++sr) {
                    const uint8_t *srel = rom + rel_base + (size_t)sr * rel_sz;
                    if (srel[0] == 1 && rd_i32(srel + 2) < 0 && srel[1] < ch_cnt &&
                        rom[ch_base + (size_t)srel[1] * ch_sz] == 5) {
                        out->has_c12_rewire = 1;
                        out->c12_idx        = ch;
                        out->c12_mem_sense  = srel[1];
                        out->c12_sub_ch     = r1[1];
                        break;
                    }
                }
            }
        }
    }

    /* Discover GPU Chip Power class-2 channels (ch[1], ch[11]) summing class-5 +4096 and -4096 */
    for (uint8_t ch = 0; ch < ch_cnt; ++ch) {
        if (ch == out->tgp_channel || (out->has_c12_rewire && ch == out->c12_idx)) continue;
        const uint8_t *rec = rom + ch_base + (size_t)ch * ch_sz;
        if (rec[0] != 2) continue;
        uint8_t rf = rec[14], rl = rec[15];
        if ((uint8_t)(rf + 1u) != rl || rl >= rel_cnt) continue;
        const uint8_t *r0 = rom + rel_base + (size_t)rf * rel_sz;
        const uint8_t *r1 = rom + rel_base + (size_t)rl * rel_sz;
        if (r0[0] == 1 && r1[0] == 1 && r0[1] < ch_cnt && r1[1] < ch_cnt &&
            rd_i32(r0 + 2) == 4096 && rd_i32(r1 + 2) == -4096 &&
            rom[ch_base + (size_t)r0[1] * ch_sz] == 5 &&
            rom[ch_base + (size_t)r1[1] * ch_sz] == 5) {
            if (out->chip_channel_count < 4) {
                out->chip_channels[out->chip_channel_count++] = ch;
            }
        }
    }

    /* Discover live on-die/VRM silicon sensors (class=1, rail=0x01: MSVDD 1x + NVVDD >1x) */
    for (uint8_t ch = 0; ch < ch_cnt; ++ch) {
        const uint8_t *rec = rom + ch_base + (size_t)ch * ch_sz;
        if (rec[0] == 1 && rec[1] == 0x01) {
            int32_t slope = rd_i32(rec + 6);
            if (slope == 4096 && !out->has_msvdd) {
                out->has_msvdd = 1;
                out->msvdd_ch = ch;
                out->msvdd_slope = slope;
            } else if (slope > 4096 && (!out->has_live_nvvdd || slope > out->nvvdd_slope)) {
                out->has_live_nvvdd = 1;
                out->nvvdd_ch = ch;
                out->nvvdd_slope = slope;
            }
        }
    }
    if (!out->has_live_nvvdd && out->has_msvdd) {
        out->has_live_nvvdd = 1;
        out->nvvdd_ch = out->msvdd_ch;
        out->nvvdd_slope = out->msvdd_slope;
        out->has_msvdd = 0;
        out->msvdd_ch = 0;
        out->msvdd_slope = 0;
    }

    /* Locate free contiguous all-zero unreferenced relationship slots for v2 C0 wiring */
    out->free_rel_start = -1;
    out->free_rel_count = 0;
    uint8_t used_rel[256];
    memset(used_rel, 0, sizeof(used_rel));
    int max_used_rel = -1;
    for (uint8_t ch = 0; ch < ch_cnt; ++ch) {
        const uint8_t *rec = rom + ch_base + (size_t)ch * ch_sz;
        if (rec[0] != 2) continue;
        uint8_t rf = rec[14], rl = rec[15];
        if (rf <= rl && rl < rel_cnt) {
            for (uint8_t r = rf; r <= rl; ++r) {
                used_rel[r] = 1;
                if ((int)r > max_used_rel) max_used_rel = (int)r;
            }
        }
    }
    if (out->has_live_nvvdd) {
        int c0_need = out->has_msvdd ? 3 : 2;
        int chip_need = (out->chip_channel_count > 0) ? (out->has_msvdd ? 2 : 1) : 0;
        int tries[2] = { c0_need + chip_need, c0_need };
        int try_cnt = (chip_need > 0) ? 2 : 1;
        for (int ti = 0; ti < try_cnt && out->free_rel_start < 0; ++ti) {
            int need = tries[ti];
            for (int pass = 0; pass < 2 && out->free_rel_start < 0; ++pass) {
                int start_min = (pass == 0) ? (max_used_rel + 1) : 0;
                int start_max = (pass == 0) ? ((int)rel_cnt - need) : (max_used_rel - need + 1);
                for (int s = start_min; s <= start_max; ++s) {
                    int ok = 1;
                    for (int k = 0; k < need; ++k) {
                        const uint8_t *rp = rom + rel_base + (size_t)(s + k) * rel_sz;
                        if (used_rel[s + k] || !is_zero_rel(rp, rel_sz)) { ok = 0; break; }
                    }
                    if (ok) {
                        out->free_rel_start = s;
                        out->free_rel_count = need;
                        out->has_chip_live_slots = (ti == 0 && chip_need > 0) ? 1 : 0;
                        break;
                    }
                }
            }
        }
    }

    /* Detect if already patched (v1 static-6W or v2 live-NVVDD TGP) */
    int all_slopes_32 = 1;
    for (size_t i = 0; i < out->sense_channel_count; ++i) {
        if (out->sense_slopes[i] != 32) all_slopes_32 = 0;
    }
    if (all_slopes_32 && out->efi_gap == 0) {
        if (out->c0_rel_first == out->c0_rel_last) {
            out->already_patched = 1;
        } else {
            int all_ok = 1, has_si = 0;
            for (uint8_t r = out->c0_rel_first; r <= out->c0_rel_last; ++r) {
                const uint8_t *rel = rom + rel_base + (size_t)r * rel_sz;
                uint8_t tch = rel[1];
                if (rel[0] != 1 || tch >= ch_cnt) { all_ok = 0; break; }
                const uint8_t *tc = rom + ch_base + (size_t)tch * ch_sz;
                if (tc[0] == 5) { all_ok = 0; break; }
                if (tc[0] == 1 && tc[1] == 0x01) has_si = 1;
            }
            if (all_ok && has_si) out->already_patched = 2;
        }
    }
    return 1;
}

/* ---------------- Universal <= 512 KiB Ada Mobile Relocator ---------------- */

typedef struct {
    size_t   start;
    size_t   length;
    uint8_t  type;
    uint16_t sig;
    size_t   ds;
    size_t   npde;
    int      has_npde;
    int      last;
} ada_rom_img_t;

typedef struct {
    size_t off;
    int    is_m;
} ada_ptr_site_t;

static uint32_t ada_reloc_addr(
    uint32_t val,
    uint32_t low0, uint32_t low1,
    uint32_t vfe0, uint32_t vfe1,
    uint32_t tail0, uint32_t tail1,
    uint32_t dest_low, uint32_t dest_tail
) {
    if (val >= low0 && val < low1) return val - low0 + dest_low;
    if (val >= vfe0 && val < vfe1) return val - (vfe0 - low0);
    if (val >= tail0 && val < tail1) return val - tail0 + dest_tail;
    return val;
}

static int ada_has_rom_hdr(const uint8_t *buf, size_t len, size_t at, uint16_t sig) {
    if (at + 0x1Au > len) return 0;
    size_t rel = rd_u16(buf + at + 0x18u);
    if (at + rel + 4u > len) return 0;
    if (sig == 0xAA55u) return memcmp(buf + at + rel, "PCIR", 4) == 0;
    return (memcmp(buf + at + rel, "PCIR", 4) == 0 || memcmp(buf + at + rel, "NPDS", 4) == 0);
}

static int relocate_ada_mobile_to_512k(
    const uint8_t *raw, size_t raw_len,
    const vbios_analysis_t *info,
    uint8_t **out_buf, size_t *out_len,
    char *err, size_t err_sz
) {
    *out_buf = NULL;
    *out_len = 0;

    /* 1. Walk logical PCI/NPDS/NPDE image chain starting at 0 (EFI GOP already stripped) */
    ada_rom_img_t imgs[8];
    size_t img_cnt = 0;
    size_t at = 0;
    while (img_cnt < 8u) {
        if (at + 0x1Au > raw_len) {
            snprintf(err, err_sz, "Ada reloc: image header outside buffer at 0x%zx", at);
            return 0;
        }
        uint16_t sig = rd_u16(raw + at);
        if (sig != 0xAA55u && sig != 0x4E56u) {
            snprintf(err, err_sz, "Ada reloc: unexpected ROM signature 0x%04X at 0x%zx", sig, at);
            return 0;
        }
        size_t ds = at + rd_u16(raw + at + 0x18u);
        if (ds + 0x18u > raw_len ||
            memcmp(raw + ds, sig == 0xAA55u ? "PCIR" : "NPDS", 4) != 0) {
            snprintf(err, err_sz, "Ada reloc: missing PCIR/NPDS structure at 0x%zx", at);
            return 0;
        }
        uint16_t blocks = rd_u16(raw + ds + 0x10u);
        int last = (raw[ds + 0x15u] & 0x80u) != 0;
        size_t npde = (ds + rd_u16(raw + ds + 0x0Au) + 0xFu) & ~(size_t)0xFu;
        int has_npde = 0;
        if (npde + 0x0Cu <= raw_len && memcmp(raw + npde, "NPDE", 4) == 0) {
            uint16_t rev = rd_u16(raw + npde + 4u);
            if (rev == 0x0100u || rev == 0x0101u) {
                has_npde = 1;
                blocks = rd_u16(raw + npde + 8u);
                if (rd_u16(raw + npde + 6u) >= 0x0Bu) {
                    last = (raw[npde + 0x0Au] & 0x80u) != 0;
                }
            }
        }
        size_t ilen = (size_t)blocks * 512u;
        if (ilen == 0 || at + ilen > raw_len) {
            snprintf(err, err_sz, "Ada reloc: invalid image length %zu at 0x%zx", ilen, at);
            return 0;
        }
        imgs[img_cnt].start    = at;
        imgs[img_cnt].length   = ilen;
        imgs[img_cnt].type     = raw[ds + 0x14u];
        imgs[img_cnt].sig      = sig;
        imgs[img_cnt].ds       = ds;
        imgs[img_cnt].npde     = npde;
        imgs[img_cnt].has_npde = has_npde;
        imgs[img_cnt].last     = last;
        img_cnt++;
        at += ilen;
        if (last) break;
    }

    if (img_cnt < 3u || imgs[0].type != 0x00u || imgs[0].sig != 0xAA55u || imgs[0].length != info->legacy_len) {
        snprintf(err, err_sz, "Ada reloc: unexpected ROM chain (count=%zu, first_type=0x%02X)",
                 img_cnt, img_cnt ? imgs[0].type : 0xFFu);
        return 0;
    }
    for (size_t i = 1; i < img_cnt; ++i) {
        if (imgs[i].type != 0xE0u || imgs[i].sig != 0x4E56u) {
            snprintf(err, err_sz, "Ada reloc: expansion image %zu is not NVIDIA 0xE0/NPDS", i);
            return 0;
        }
    }
    const ada_rom_img_t *last_img = &imgs[img_cnt - 1u];
    if (!last_img->has_npde) {
        snprintf(err, err_sz, "Ada reloc: final NPDS image missing NPDE header");
        return 0;
    }
    size_t view_len = at;
    size_t legacy_len = imgs[0].length;

    /* 2. Parse BIT tokens & collect all 32-bit pointer sites */
    size_t bit_off = info->bit_offset - info->legacy_base;
    static const uint8_t bit_sig[6] = {0xFF, 0xB8, 'B', 'I', 'T', 0x00};
    if (bit_off + 12u > legacy_len || memcmp(raw + bit_off, bit_sig, 6) != 0) {
        snprintf(err, err_sz, "Ada reloc: BIT header mismatch at 0x%zx", bit_off);
        return 0;
    }
    uint8_t b_hs = raw[bit_off + 8u];
    uint8_t b_ts = raw[bit_off + 9u];
    uint8_t b_cnt = raw[bit_off + 10u];
    size_t p_off = 0, p_sz = 0, c_off = 0, c_sz = 0, m_off = 0, m_sz = 0;
    size_t flcn_tok_off = 0, flcn_tok_sz = 0, i_off = 0, i_sz = 0;
    size_t tok_data[64];
    size_t tok_data_cnt = 0;
    for (uint8_t k = 0; k < b_cnt; ++k) {
        const uint8_t *t = raw + bit_off + b_hs + (size_t)k * b_ts;
        uint8_t tid = t[0], tver = t[1];
        uint16_t tsz = rd_u16(t + 2u);
        uint16_t td  = rd_u16(t + 4u);
        if (td > 0 && tok_data_cnt < 64u) tok_data[tok_data_cnt++] = td;
        if (tid == 'P' && tver == 2u) { p_off = td; p_sz = tsz; }
        else if (tid == 'C' && tver == 2u) { c_off = td; c_sz = tsz; }
        else if (tid == 'M' && tver == 2u) { m_off = td; m_sz = tsz; }
        else if (tid == 'p' && tver == 2u) { flcn_tok_off = td; flcn_tok_sz = tsz; }
        else if (tid == 'i' && tver == 2u) { i_off = td; i_sz = tsz; }
    }
    if (!p_off || p_sz < 0xECu || !c_off || c_sz < 4u || !m_off || m_sz < 9u ||
        !flcn_tok_off || flcn_tok_sz != 4u || !i_off || i_sz < 0x6Eu ||
        p_off + p_sz > legacy_len || c_off + c_sz > legacy_len ||
        m_off + m_sz > legacy_len || i_off + i_sz > legacy_len) {
        snprintf(err, err_sz, "Ada reloc: required BIT v2 tokens (P/C/M/p/i) missing or unexpected");
        return 0;
    }

    ada_ptr_site_t sites[256];
    size_t site_cnt = 0;
    for (size_t o = 0; o + 4u <= p_sz && site_cnt < 256u; o += 4u) {
        sites[site_cnt++] = (ada_ptr_site_t){p_off + o, 0};
    }
    for (size_t o = 0; o + 4u <= c_sz && site_cnt < 256u; o += 4u) {
        sites[site_cnt++] = (ada_ptr_site_t){c_off + o, 0};
    }
    for (size_t o = 5; o + 4u <= m_sz && site_cnt < 256u; o += 4u) {
        sites[site_cnt++] = (ada_ptr_site_t){m_off + o, 1};
    }
    if (site_cnt + 3u <= 256u) {
        sites[site_cnt++] = (ada_ptr_site_t){flcn_tok_off, 0};
        sites[site_cnt++] = (ada_ptr_site_t){i_off + 0x60u, 0};
        sites[site_cnt++] = (ada_ptr_site_t){i_off + 0x6Au, 0};
    }

    /* 3. Derive r_low, vfe, and r_tail dynamically from table headers */
    uint32_t rammap     = rd_u32(raw + p_off + 0x04u);
    uint32_t tweak      = rd_u32(raw + p_off + 0x08u);
    uint32_t vfe_s      = rd_u32(raw + p_off + 0x20u);
    uint32_t after_vfe  = rd_u32(raw + p_off + 0x28u);
    uint32_t before_vfe = rd_u32(raw + p_off + 0xE8u);
    if (rammap + 6u > view_len || raw[rammap] != 0x11u) {
        snprintf(err, err_sz, "Ada reloc: memory clock table header mismatch at 0x%x", rammap);
        return 0;
    }
    uint32_t rm_end = rammap + raw[rammap + 1u] +
        (uint32_t)raw[rammap + 5u] * ((uint32_t)raw[rammap + 2u] + (uint32_t)raw[rammap + 4u] * (uint32_t)raw[rammap + 3u]);
    if (rm_end != tweak || tweak >= vfe_s || before_vfe + 4u > view_len) {
        snprintf(err, err_sz, "Ada reloc: memory clock table does not end at tweak table (0x%x vs 0x%x)", rm_end, tweak);
        return 0;
    }
    uint32_t bv_end = before_vfe + raw[before_vfe + 1u] + (uint32_t)raw[before_vfe + 2u] * (uint32_t)raw[before_vfe + 3u];
    if (bv_end != vfe_s || vfe_s + 8u > view_len || after_vfe <= vfe_s || after_vfe >= view_len) {
        snprintf(err, err_sz, "Ada reloc: pre-VFE/VFE boundary mismatch");
        return 0;
    }
    if (raw[vfe_s] != 0x30u || raw[vfe_s + 2u] != 0x19u || raw[vfe_s + 4u] != 0x19u ||
        ((after_vfe - vfe_s - raw[vfe_s + 1u]) % 0x19u) != 0) {
        snprintf(err, err_sz, "Ada reloc: VFE v3 header/entry alignment mismatch");
        return 0;
    }

    size_t content_end = view_len - 1u;
    while (content_end > (size_t)after_vfe && raw[content_end - 1u] == 0xFFu) content_end--;
    size_t tail_pad = (view_len - 1u - content_end < 0x40u) ? (view_len - 1u - content_end) : 0x40u;
    size_t tail_copy_end = content_end + tail_pad;
    size_t r_low_sz  = (size_t)(vfe_s - tweak);
    size_t vfe_sz    = (size_t)(after_vfe - vfe_s);
    size_t r_tail_sz = tail_copy_end - (size_t)after_vfe;

    /* 4. Anchor legacy zero area on BIT[M] zero tables */
    uint32_t min_m_zero = UINT32_MAX;
    for (size_t k = 0; k < site_cnt; ++k) {
        if (!sites[k].is_m) continue;
        uint32_t t = rd_u32(raw + sites[k].off);
        if (t > 0 && t < legacy_len && raw[t] == 0 && t < min_m_zero) min_m_zero = t;
    }
    if (min_m_zero == UINT32_MAX) {
        snprintf(err, err_sz, "Ada reloc: no BIT[M] zero table found in legacy ROM");
        return 0;
    }
    size_t z0 = min_m_zero, z1 = min_m_zero;
    while (z0 > 0 && raw[z0 - 1u] == 0) z0--;
    while (z1 < legacy_len && raw[z1] == 0) z1++;
    uint32_t max_res = min_m_zero;
    for (size_t k = 0; k < site_cnt; ++k) {
        if (!sites[k].is_m) continue;
        uint32_t t = rd_u32(raw + sites[k].off);
        if (t >= z0 && t < z1 && t > max_res) max_res = t;
    }
    const size_t DEST_GAP = 0x16D7u;
    const size_t DEST_END_MARGIN = 0x80u;
    size_t dest_low = (size_t)max_res + DEST_GAP;
    if (dest_low + r_low_sz + DEST_END_MARGIN > z1) {
        snprintf(err, err_sz, "Ada reloc: r_low (%zu B) does not fit legacy zero area (%zu B free)",
                 r_low_sz, (z1 > dest_low + DEST_END_MARGIN) ? (z1 - DEST_END_MARGIN - dest_low) : 0u);
        return 0;
    }

    /* 5. Locate dead FWSEC_DBG (app_id=0x45) slot in BIT[p] Falcon Ucode Table
     *    (skipped unconditionally on production silicon; FWSEC_PROD 0x85 stays untouched). */
    uint32_t falcon_ptr = rd_u32(raw + flcn_tok_off);
    if ((size_t)falcon_ptr + 6u > view_len) {
        snprintf(err, err_sz, "Ada reloc: BIT[p] Falcon table pointer out of range (0x%x)", falcon_ptr);
        return 0;
    }
    uint8_t f_hsz = raw[falcon_ptr + 1u];
    uint8_t f_esz = raw[falcon_ptr + 2u];
    uint8_t f_cnt = raw[falcon_ptr + 3u];
    if (f_hsz < 6u || f_esz < 6u || f_cnt == 0 || f_cnt > 64u ||
        (size_t)falcon_ptr + f_hsz + (size_t)f_cnt * f_esz > view_len) {
        snprintf(err, err_sz, "Ada reloc: invalid BIT[p] Falcon table header");
        return 0;
    }

    int dbg_idx = -1, prod_idx = -1;
    uint32_t dbg_start = 0, prod_start = 0;
    uint32_t desc_ptrs[64];
    size_t desc_cnt = 0;
    uint32_t min_desc = UINT32_MAX, max_desc = 0;
    for (uint8_t k = 0; k < f_cnt; ++k) {
        size_t eo = (size_t)falcon_ptr + f_hsz + (size_t)k * f_esz;
        uint8_t aid = raw[eo];
        uint32_t dp = rd_u32(raw + eo + 2u);
        if (aid != 0 && dp != 0) {
            if (dp >= tweak && dp < content_end) {
                snprintf(err, err_sz, "Ada reloc: Falcon app 0x%02X descriptor 0x%x lies inside moved region", aid, dp);
                return 0;
            }
            desc_ptrs[desc_cnt++] = dp;
            if (dp < min_desc) min_desc = dp;
            if (dp > max_desc) max_desc = dp;
        }
        if (aid == 0x45u) { dbg_idx = (int)k; dbg_start = dp; }
        else if (aid == 0x85u) { prod_idx = (int)k; prod_start = dp; }
    }
    if (dbg_idx < 0 || prod_idx < 0 || dbg_start < legacy_len || prod_start < legacy_len) {
        snprintf(err, err_sz, "Ada reloc: missing FWSEC_DBG (0x45) or FWSEC_PROD (0x85) in BIT[p]");
        return 0;
    }

    uint32_t dbg_end = UINT32_MAX;
    for (size_t k = 0; k < desc_cnt; ++k) {
        if (desc_ptrs[k] > dbg_start && desc_ptrs[k] < dbg_end) dbg_end = desc_ptrs[k];
    }
    if (dbg_end == UINT32_MAX || dbg_end > MAX_REG_VBIOS_SIZE || dbg_start + 0x2Cu > dbg_end) {
        snprintf(err, err_sz, "Ada reloc: invalid FWSEC_DBG bounds [0x%x..0x%x)", dbg_start, dbg_end);
        return 0;
    }
    uint32_t dbg_hdr_dw = rd_u32(raw + dbg_start);
    uint32_t dbg_stored = rd_u32(raw + dbg_start + 4u);
    if ((dbg_hdr_dw & 1u) == 0 || ((dbg_hdr_dw >> 8u) & 0xFFu) != 3u ||
        (size_t)dbg_start + 0x2Cu + dbg_stored > (size_t)dbg_end) {
        snprintf(err, err_sz, "Ada reloc: FWSEC_DBG descriptor is not a valid V3 ucode inside [0x%x..0x%x)",
                 dbg_start, dbg_end);
        return 0;
    }
    size_t dbg_avail = (size_t)(dbg_end - dbg_start);
    if (r_tail_sz > dbg_avail) {
        snprintf(err, err_sz, "Ada reloc: r_tail (%zu B) exceeds FWSEC_DBG capacity (%zu B)", r_tail_sz, dbg_avail);
        return 0;
    }
    size_t dest_tail = (size_t)dbg_start;

    /* 6. Verify VFE slide brings final NPDS image <= 512 KiB (0x80000) */
    size_t vfe_new_end = (size_t)tweak + vfe_sz;
    size_t last_logical = last_img->start;
    if (vfe_new_end + 1u <= last_logical) {
        snprintf(err, err_sz, "Ada reloc: VFE end 0x%zx precedes final NPDS start 0x%zx", vfe_new_end, last_logical);
        return 0;
    }
    size_t new_end = last_logical + (((vfe_new_end + 1u - last_logical) + 511u) & ~(size_t)511u);
    if (new_end > MAX_REG_VBIOS_SIZE) {
        snprintf(err, err_sz, "Ada reloc: relocated chain end 0x%zx still exceeds 512 KiB", new_end);
        return 0;
    }

    /* 7. Strict destination-window & unexplained-reference audit */
    for (size_t k = 0; k < tok_data_cnt; ++k) {
        size_t td = tok_data[k];
        if ((td >= dest_low && td < dest_low + r_low_sz) || (td >= dest_tail && td < dbg_end)) {
            snprintf(err, err_sz, "Ada reloc: BIT token data 0x%zx collides with destination window", td);
            return 0;
        }
    }
    uint32_t moved_starts[300];
    size_t moved_start_cnt = 0;
    moved_starts[moved_start_cnt++] = tweak;
    moved_starts[moved_start_cnt++] = vfe_s;
    moved_starts[moved_start_cnt++] = after_vfe;
    moved_starts[moved_start_cnt++] = (uint32_t)content_end;
    uint32_t ucode_hi = UINT32_MAX;
    for (size_t k = 0; k < site_cnt; ++k) {
        uint32_t t = rd_u32(raw + sites[k].off);
        if (!t) continue;
        if ((t >= dest_low && t < dest_low + r_low_sz) || (t >= dest_tail && t < dbg_end)) {
            snprintf(err, err_sz, "Ada reloc: BIT pointer 0x%x collides with destination window", t);
            return 0;
        }
        if (t > max_desc && t < ucode_hi) ucode_hi = t;
        if (t >= tweak && t < (uint32_t)content_end && moved_start_cnt < 300u) {
            moved_starts[moved_start_cnt++] = t;
        }
    }
    if (ucode_hi == UINT32_MAX) ucode_hi = tweak;

    /* Scan for any unexplained 32-bit reference to moved table starts (absolute or expansion-relative) */
    uint8_t *site_map = (uint8_t *)calloc(view_len, 1);
    if (!site_map) { snprintf(err, err_sz, "Out of memory"); return 0; }
    for (size_t k = 0; k < site_cnt; ++k) {
        if (sites[k].off < view_len) site_map[sites[k].off] = 1;
    }
    size_t npds1_s = imgs[1].start;
    size_t npds1_e = imgs[1].start + imgs[1].length;
    for (size_t pos = 0; pos + 4u <= view_len; ++pos) {
        if (site_map[pos]) continue;
        if (pos >= min_desc && pos < ucode_hi) continue;
        uint32_t v = rd_u32(raw + pos);
        if (v >= tweak && v < (uint32_t)content_end) {
            for (size_t m = 0; m < moved_start_cnt; ++m) {
                if (v == moved_starts[m]) {
                    free(site_map);
                    snprintf(err, err_sz, "Ada reloc: unexplained reference at 0x%zx -> 0x%x", pos, v);
                    return 0;
                }
            }
        }
        uint32_t v_rel = v + (uint32_t)legacy_len;
        if (v_rel >= tweak && v_rel < (uint32_t)content_end && !(pos >= npds1_s && pos < npds1_e)) {
            for (size_t m = 0; m < moved_start_cnt; ++m) {
                if (v_rel == moved_starts[m]) {
                    free(site_map);
                    snprintf(err, err_sz, "Ada reloc: unexplained expansion-relative ref at 0x%zx -> 0x%x", pos, v_rel);
                    return 0;
                }
            }
        }
    }
    free(site_map);

    /* 8. Render <= 512 KiB relocated image */
    uint8_t *out = (uint8_t *)malloc(new_end);
    if (!out) { snprintf(err, err_sz, "Out of memory"); return 0; }
    memcpy(out, raw, new_end);

    memset(out + dbg_start, 0xFF, dbg_avail);
    memcpy(out + dest_low, raw + tweak, r_low_sz);
    memcpy(out + dest_tail, raw + after_vfe, r_tail_sz);
    memcpy(out + tweak, raw + vfe_s, vfe_sz);
    memset(out + vfe_new_end, 0xFF, new_end - vfe_new_end);

    for (size_t k = 0; k < site_cnt; ++k) {
        uint32_t old_v = rd_u32(raw + sites[k].off);
        if (!old_v) continue;
        uint32_t new_v = ada_reloc_addr(
            old_v, tweak, vfe_s, vfe_s, after_vfe, after_vfe, (uint32_t)content_end,
            (uint32_t)dest_low, (uint32_t)dest_tail);
        if (new_v != old_v) wr_u32(out + sites[k].off, new_v);
    }

    /* Clear dead 0x45 (FWSEC_DBG) slot in relocated BIT[p] table; confirm 0x85 (FWSEC_PROD) untouched */
    uint32_t new_falcon_ptr = rd_u32(out + flcn_tok_off);
    size_t dbg_eo_new = (size_t)new_falcon_ptr + f_hsz + (size_t)dbg_idx * f_esz;
    size_t prod_eo_new = (size_t)new_falcon_ptr + f_hsz + (size_t)prod_idx * f_esz;
    if (dbg_eo_new + f_esz > new_end || prod_eo_new + f_esz > new_end ||
        out[dbg_eo_new] != 0x45u || rd_u32(out + dbg_eo_new + 2u) != dbg_start ||
        out[prod_eo_new] != 0x85u || rd_u32(out + prod_eo_new + 2u) != prod_start) {
        free(out);
        snprintf(err, err_sz, "Ada reloc: post-move BIT[p] verification failed");
        return 0;
    }
    memset(out + dbg_eo_new, 0, f_esz);

    /* Update final NPDS + NPDE 512-byte block length */
    uint16_t new_blocks = (uint16_t)((new_end - last_logical) / 512u);
    wr_u16(out + last_img->ds + 0x10u, new_blocks);
    wr_u16(out + last_img->npde + 0x08u, new_blocks);

    /* Recompute 8-bit checksums for Legacy (0..legacy_len) and final NPDS (last_logical..new_end) */
    size_t sum_ranges[2][2] = { {0, legacy_len}, {last_logical, new_end} };
    for (int r = 0; r < 2; ++r) {
        size_t s0 = sum_ranges[r][0], s1 = sum_ranges[r][1];
        out[s1 - 1u] = 0;
        uint32_t acc = 0;
        for (size_t k = s0; k < s1 - 1u; ++k) acc += out[k];
        out[s1 - 1u] = (uint8_t)((0u - acc) & 0xFFu);
    }

    /* 9. Final self-verification: checksums, unique BIT, no accidental 512B-aligned 55AA/VN headers */
    for (size_t i = 0; i < img_cnt; ++i) {
        size_t is0 = imgs[i].start;
        size_t is1 = (i + 1u == img_cnt) ? new_end : (imgs[i].start + imgs[i].length);
        uint32_t acc = 0;
        for (size_t k = is0; k < is1; ++k) acc += out[k];
        if ((acc & 0xFFu) != 0) {
            free(out);
            snprintf(err, err_sz, "Ada reloc: image %zu checksum non-zero (0x%02X)", i, acc & 0xFFu);
            return 0;
        }
    }
    int bit_hits = 0;
    for (size_t k = 0; k + 6u <= new_end; ++k) {
        if (memcmp(out + k, bit_sig, 6) == 0) bit_hits++;
    }
    if (bit_hits != 1) {
        free(out);
        snprintf(err, err_sz, "Ada reloc: expected unique BIT signature, found %d", bit_hits);
        return 0;
    }
    for (size_t o = 0x200u; o < new_end; o += 0x200u) {
        int is_start = 0;
        for (size_t i = 0; i < img_cnt; ++i) {
            if (imgs[i].start == o) { is_start = 1; break; }
        }
        if (is_start) continue;
        uint16_t s = rd_u16(out + o);
        if (s != 0xAA55u && s != 0x4E56u) continue;
        int preexisting_ok = (rd_u16(raw + o) == s &&
                              (s == 0xAA55u || o < legacy_len) &&
                              !ada_has_rom_hdr(raw, view_len, o, s) &&
                              !ada_has_rom_hdr(out, new_end, o, s));
        if (!preexisting_ok) {
            free(out);
            snprintf(err, err_sz, "Ada reloc: unexpected ROM signature 0x%04X at 0x%zx", s, o);
            return 0;
        }
    }

    *out_buf = out;
    *out_len = new_end;
    return 1;
}

static int patch_and_relocate_vbios(
    const uint8_t *src, size_t src_len,
    int prefer_live_tgp,
    int msvdd_pct,
    int nvvdd_pct,
    uint8_t **out_buf, size_t *out_len,
    vbios_analysis_t *out_info,
    int *out_used_live_tgp,
    char *err, size_t err_sz
) {
    *out_buf = NULL;
    *out_len = 0;
    if (out_used_live_tgp) *out_used_live_tgp = 0;
    if (msvdd_pct <= 0) msvdd_pct = 125;
    if (nvvdd_pct <= 0) nvvdd_pct = 150;

    if (!analyze_vbios(src, src_len, out_info, err, err_sz)) return 0;
    if (out_info->already_patched) {
        snprintf(err, err_sz, "Input VBIOS already appears patched (%s)",
                 out_info->already_patched == 2 ? "v2 live-NVVDD TGP" : "v1 static-6W");
        return 0;
    }

    uint8_t *work = (uint8_t *)malloc(src_len);
    if (!work) { snprintf(err, err_sz, "Out of memory"); return 0; }
    memcpy(work, src, src_len);

    uint8_t t_hs   = work[out_info->topo_offset + 1];
    uint8_t ch_sz  = work[out_info->topo_offset + 2];
    uint8_t ch_cnt = work[out_info->topo_offset + 3];
    uint8_t rel_sz = work[out_info->topo_offset + 4];
    size_t ch_base  = out_info->topo_offset + t_hs;
    size_t rel_base = ch_base + (size_t)ch_sz * ch_cnt;

    /* 1. Rewire C0 (TGP sum channel): v2 live silicon sensors (1.00*const + 1.25*MSVDD + 1.50*NVVDD)
     *    or v1 fallback (const_channel only). Never touches shared rel[1..2] when writing free slots. */
    uint8_t *c0 = work + ch_base + (size_t)out_info->tgp_channel * ch_sz;
    int used_live = 0;
    int used_chip_live = 0;
    int skip_c12_rewire = 0;
    if (prefer_live_tgp && out_info->has_live_nvvdd && out_info->free_rel_start >= 0) {
        int s = out_info->free_rel_start;
        int c0_need = out_info->has_msvdd ? 3 : 2;
        uint8_t *r0 = work + rel_base + (size_t)s * rel_sz;
        memset(r0, 0, rel_sz);
        r0[0] = 1; r0[1] = out_info->const_channel; wr_i32(r0 + 2, 4096);

        if (out_info->has_msvdd) {
            int32_t w_ms = (int32_t)((msvdd_pct * 4096 + 50) / 100);
            int32_t w_nv = (int32_t)((nvvdd_pct * 4096 + 50) / 100);
            uint8_t *r1 = work + rel_base + (size_t)(s + 1) * rel_sz;
            uint8_t *r2 = work + rel_base + (size_t)(s + 2) * rel_sz;
            memset(r1, 0, rel_sz);
            memset(r2, 0, rel_sz);
            r1[0] = 1; r1[1] = out_info->msvdd_ch; wr_i32(r1 + 2, w_ms); /* default 1.25x MSVDD */
            r2[0] = 1; r2[1] = out_info->nvvdd_ch; wr_i32(r2 + 2, w_nv); /* default 1.50x NVVDD */
            c0[14] = (uint8_t)s;
            c0[15] = (uint8_t)(s + 2);
        } else {
            int32_t w_nv_only = (nvvdd_pct == 150) ? 6554 : (int32_t)((nvvdd_pct * 4096 + 50) / 100);
            uint8_t *r1 = work + rel_base + (size_t)(s + 1) * rel_sz;
            memset(r1, 0, rel_sz);
            r1[0] = 1; r1[1] = out_info->nvvdd_ch; wr_i32(r1 + 2, w_nv_only); /* default 1.60x NVVDD */
            c0[14] = (uint8_t)s;
            c0[15] = (uint8_t)(s + 1);
        }

        if (out_info->has_chip_live_slots && out_info->chip_channel_count > 0) {
            int cs = s + c0_need;
            uint8_t chip_first = (uint8_t)cs;
            uint8_t chip_last  = (uint8_t)cs;
            if (out_info->has_msvdd) {
                uint8_t *cr0 = work + rel_base + (size_t)cs * rel_sz;
                uint8_t *cr1 = work + rel_base + (size_t)(cs + 1) * rel_sz;
                memset(cr0, 0, rel_sz);
                memset(cr1, 0, rel_sz);
                cr0[0] = 1; cr0[1] = out_info->msvdd_ch; wr_i32(cr0 + 2, 4096); /* 1.00x MSVDD */
                cr1[0] = 1; cr1[1] = out_info->nvvdd_ch; wr_i32(cr1 + 2, 4096); /* 1.00x NVVDD */
                chip_last = (uint8_t)(cs + 1);
            } else {
                uint8_t *cr0 = work + rel_base + (size_t)cs * rel_sz;
                memset(cr0, 0, rel_sz);
                cr0[0] = 1; cr0[1] = out_info->nvvdd_ch; wr_i32(cr0 + 2, 4096); /* 1.00x NVVDD */
            }
            for (size_t i = 0; i < out_info->chip_channel_count; ++i) {
                uint8_t *cc = work + ch_base + (size_t)out_info->chip_channels[i] * ch_sz;
                cc[14] = chip_first;
                cc[15] = chip_last;
                if (out_info->has_c12_rewire && out_info->chip_channels[i] == out_info->c12_sub_ch) {
                    skip_c12_rewire = 1; /* Leave C12 = ch[0] - ch[11] live for PWR_SRC */
                }
            }
            used_chip_live = 1;
        }
        used_live = 1;
        if (out_used_live_tgp) *out_used_live_tgp = used_chip_live ? 2 : 1;
    } else {
        uint8_t const_rel = 0;
        int found_const_rel = 0;
        for (uint8_t r = c0[14]; r <= c0[15]; ++r) {
            const uint8_t *rel = work + rel_base + (size_t)r * rel_sz;
            if (rel[0] == 1 && rel[1] == out_info->const_channel) {
                const_rel = r;
                found_const_rel = 1;
                break;
            }
        }
        if (!found_const_rel) {
            free(work);
            snprintf(err, err_sz, "Constant channel relation vanished");
            return 0;
        }
        c0[14] = const_rel;
        c0[15] = const_rel;
    }
    (void)used_live;

    /* 2. Rewire derived C12 if present and not kept live by v2.1: C12 = mem_sense + const_channel */
    if (out_info->has_c12_rewire && !skip_c12_rewire) {
        uint8_t *c12 = work + ch_base + (size_t)out_info->c12_idx * ch_sz;
        uint8_t *r0  = work + rel_base + (size_t)c12[14] * rel_sz;
        uint8_t *r1  = work + rel_base + (size_t)c12[15] * rel_sz;
        r0[1] = out_info->c12_mem_sense;
        r1[1] = out_info->const_channel;
        wr_i32(r1 + 2, 4096);
    }

    /* 3. Scale curr_corr_slope (+6 dword) from 4096 -> 32 (1/128) on discovered class-5 sense channels */
    for (size_t i = 0; i < out_info->sense_channel_count; ++i) {
        uint8_t *tc = work + ch_base + (size_t)out_info->sense_channels[i] * ch_sz;
        if (rd_u32(tc + 6) != 4096u) {
            free(work);
            snprintf(err, err_sz, "Unexpected curr_corr_slope=%u on class-5 channel %u (expected 4096)",
                     rd_u32(tc + 6), out_info->sense_channels[i]);
            return 0;
        }
        wr_u32(tc + 6, 32u);
    }

    /* 4. Repair tail 8-bit checksum byte at eff_len - 1 by subtracting exact edit delta */
    size_t eff_len = (out_info->bank_end > 0 && out_info->bank_end <= src_len) ? out_info->bank_end : src_len;

    /* On raw SPI flash dumps (legacy_base > 0), stop before any >= 64 KiB solid 0xFF erased-flash gap after power tables */
    if (out_info->legacy_base > 0) {
        size_t min_end = out_info->topo_offset > out_info->budget_offset ? out_info->topo_offset : out_info->budget_offset;
        min_end = (min_end + 0x1000u + 511u) & ~(size_t)511u;
        size_t run = 0, run_start = 0;
        for (size_t pos = min_end; pos + 512u <= eff_len; pos += 512u) {
            int all_ff = 1;
            for (size_t k = 0; k < 512u; ++k) {
                if (work[pos + k] != 0xFFu) { all_ff = 0; break; }
            }
            if (all_ff) {
                if (run == 0) run_start = pos;
                run += 512u;
                if (run >= 0x10000u) { eff_len = run_start; break; }
            } else {
                run = 0;
            }
        }
    }

    int32_t delta_sum = 0;
    for (size_t k = 0; k < eff_len - 1; ++k) {
        delta_sum += (int32_t)work[k] - (int32_t)src[k];
    }
    work[eff_len - 1] = (uint8_t)(((int32_t)src[eff_len - 1] - delta_sum) & 0xFF);

    /* 5. Strip any pre-legacy prefix, excise intervening EFI GOP gap, and trim duplicate Bank 1 if dual-bank */
    size_t after_legacy = out_info->legacy_base + out_info->legacy_len;
    size_t tail_start   = after_legacy + out_info->efi_gap;
    size_t tail_len     = eff_len - tail_start;
    size_t final_len    = out_info->legacy_len + tail_len;

    uint8_t *rel = (uint8_t *)malloc(final_len);
    if (!rel) { free(work); snprintf(err, err_sz, "Out of memory"); return 0; }
    memcpy(rel, work + out_info->legacy_base, out_info->legacy_len);
    memcpy(rel + out_info->legacy_len, work + tail_start, tail_len);
    free(work);

    /* 6. Universal <= 512 KiB Ada Mobile relocation:
     *    On AD10x laptops, the logical image (~562-565 KiB) exceeds nvlddmkm/GSP's hard
     *    512 KiB (0x80000) registry cap. Relocate r_low -> legacy zero area, slide VFE
     *    down below 0x80000, and relocate r_tail -> dead FWSEC_DBG (app_id=0x45) slot
     *    (skipped unconditionally on production silicon; FWSEC_PROD 0x85 stays untouched). */
    if (final_len > MAX_REG_VBIOS_SIZE && is_ada_mobile_did(out_info->pci_device)) {
        uint8_t *ada_buf = NULL;
        size_t ada_len = 0;
        if (!relocate_ada_mobile_to_512k(rel, final_len, out_info, &ada_buf, &ada_len, err, err_sz)) {
            free(rel);
            return 0;
        }
        free(rel);
        *out_buf = ada_buf;
        *out_len = ada_len;
        return 1;
    }

    if (final_len > MAX_REG_VBIOS_SIZE) {
        free(rel);
        snprintf(err, err_sz, "Relocated VBIOS (%zu bytes) exceeds 512 KiB (%u) limit",
                 final_len, MAX_REG_VBIOS_SIZE);
        return 0;
    }

    *out_buf = rel;
    *out_len = final_len;
    return 1;
}

/* ---------------- Registry & PnP GPU Discovery ---------------- */

typedef struct {
    wchar_t subkey_name[64];
    wchar_t full_reg_subkey[256];
    wchar_t instance_id[256];
    wchar_t matching_id[256];
    uint16_t pci_vid;
    uint16_t pci_did;
    uint16_t subsys_vid;
    uint16_t subsys_did;
} gpu_reg_target_t;

static int find_nvidia_gpu_registry_target(uint16_t target_did, gpu_reg_target_t *out, char *err, size_t err_sz) {
    memset(out, 0, sizeof(*out));
    HDEVINFO devs = SetupDiGetClassDevsW(&GUID_DEVCLASS_DISPLAY, L"PCI", NULL, DIGCF_PRESENT);
    if (devs == INVALID_HANDLE_VALUE) {
        snprintf(err, err_sz, "SetupDiGetClassDevsW failed (%lu)", GetLastError());
        return 0;
    }

    int matches = 0;
    SP_DEVINFO_DATA did_data;
    did_data.cbSize = sizeof(did_data);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(devs, i, &did_data); ++i) {
        wchar_t inst[256] = {0}, drv[128] = {0}, hwid[512] = {0};
        if (!SetupDiGetDeviceInstanceIdW(devs, &did_data, inst, 256, NULL)) continue;
        if (!wcsstr(inst, L"VEN_10DE") && !wcsstr(inst, L"ven_10de")) continue;
        if (!SetupDiGetDeviceRegistryPropertyW(devs, &did_data, SPDRP_DRIVER, NULL, (PBYTE)drv, sizeof(drv), NULL)) continue;
        SetupDiGetDeviceRegistryPropertyW(devs, &did_data, SPDRP_HARDWAREID, NULL, (PBYTE)hwid, sizeof(hwid), NULL);

        const wchar_t *bs = wcsrchr(drv, L'\\');
        const wchar_t *sub = bs ? (bs + 1) : drv;
        wchar_t dev_pat[32];
        _snwprintf(dev_pat, 32, L"DEV_%04X", target_did);
        if (target_did != 0 && !wcsstr(inst, dev_pat) && !wcsstr(hwid, dev_pat)) continue;

        /* Verify registry key exists & read MatchingDeviceId */
        wchar_t full_sub[256];
        _snwprintf(full_sub, 256, L"%s\\%s", DISPLAY_CLASS_REG_PATH, sub);
        HKEY hk = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, full_sub, 0, KEY_READ, &hk) != ERROR_SUCCESS) continue;
        wchar_t mid[256] = {0};
        DWORD msz = sizeof(mid);
        RegQueryValueExW(hk, L"MatchingDeviceId", NULL, NULL, (PBYTE)mid, &msz);
        RegCloseKey(hk);

        wcsncpy(out->subkey_name, sub, 63);
        wcsncpy(out->full_reg_subkey, full_sub, 255);
        wcsncpy(out->instance_id, inst, 255);
        wcsncpy(out->matching_id, mid, 255);
        ++matches;
        break;
    }
    SetupDiDestroyDeviceInfoList(devs);

    if (matches == 0) {
        snprintf(err, err_sz, "No active NVIDIA PCI display device found via SetupAPI");
        return 0;
    }
    return 1;
}

static int reg_get_vbios_info(const wchar_t *full_subkey, int *out_exists, char out_sha256[65], size_t *out_bytes) {
    *out_exists = 0;
    out_sha256[0] = '\0';
    *out_bytes = 0;
    HKEY hk = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, full_subkey, 0, KEY_READ, &hk) != ERROR_SUCCESS) return 0;
    DWORD type = 0, sz = 0;
    LONG rc = RegQueryValueExW(hk, L"vbios", NULL, &type, NULL, &sz);
    if (rc == ERROR_SUCCESS && sz > 0 && sz <= 4 * 1024 * 1024) {
        uint8_t *buf = (uint8_t *)malloc(sz);
        if (buf) {
            if (RegQueryValueExW(hk, L"vbios", NULL, &type, buf, &sz) == ERROR_SUCCESS && type == REG_BINARY) {
                *out_exists = 1;
                *out_bytes = sz;
                sha256_hex(buf, sz, out_sha256);
            }
            free(buf);
        }
    }
    RegCloseKey(hk);
    return 1;
}

static int restart_gpu_device_pnp(const wchar_t *instance_id, char *out_log, size_t out_log_sz) {
    wchar_t cmd[512];
    _snwprintf(cmd, 512, L"pnputil.exe /restart-device \"%s\"", instance_id);
    DWORD exit_code = 1;
    if (!run_cmd_capture_w(cmd, &exit_code, out_log, out_log_sz)) return 0;
    return exit_code == 0;
}

static void delete_scheduled_task_quiet(const wchar_t *task_name) {
    wchar_t cmd[256];
    DWORD code = 0;
    char buf[512];
    _snwprintf(cmd, 256, L"schtasks.exe /Delete /TN \"%s\" /F", task_name);
    run_cmd_capture_w(cmd, &code, buf, sizeof(buf));
}

static int xml_escape_w(const wchar_t *src, wchar_t *dst, size_t dst_cch) {
    size_t pos = 0;
    if (!dst || dst_cch == 0) return 0;
    if (!src) { dst[0] = L'\0'; return 1; }
    for (const wchar_t *p = src; *p; ++p) {
        const wchar_t *rep = NULL;
        wchar_t ch = *p;
        if (ch == L'&') rep = L"&amp;";
        else if (ch == L'<') rep = L"&lt;";
        else if (ch == L'>') rep = L"&gt;";
        else if (ch == L'"') rep = L"&quot;";
        else if (ch == L'\'') rep = L"&apos;";
        if (rep) {
            size_t rlen = wcslen(rep);
            if (pos + rlen >= dst_cch) return 0;
            memcpy(dst + pos, rep, rlen * sizeof(wchar_t));
            pos += rlen;
        } else {
            if (pos + 1 >= dst_cch) return 0;
            dst[pos++] = ch;
        }
    }
    dst[pos] = L'\0';
    return 1;
}

static int register_scheduled_task_xml_ex(
    const wchar_t *task_name,
    const wchar_t *exe_path,
    const wchar_t *args,
    const SYSTEMTIME *once_st,
    const wchar_t *boot_delay_iso,
    char *err_out,
    size_t err_out_sz
) {
    if (err_out && err_out_sz) err_out[0] = '\0';

    wchar_t esc_exe[MAX_PATH * 2];
    wchar_t esc_args[512];
    if (!xml_escape_w(exe_path, esc_exe, sizeof(esc_exe) / sizeof(esc_exe[0])) ||
        !xml_escape_w(args, esc_args, sizeof(esc_args) / sizeof(esc_args[0]))) {
        if (err_out && err_out_sz) snprintf(err_out, err_out_sz, "XML path escape overflow");
        return 0;
    }

    wchar_t trigger_xml[256];
    int tn = -1;
    if (once_st) {
        tn = _snwprintf(trigger_xml, 256,
            L"<TimeTrigger><StartBoundary>%04u-%02u-%02uT%02u:%02u:%02u</StartBoundary><Enabled>true</Enabled></TimeTrigger>",
            once_st->wYear, once_st->wMonth, once_st->wDay,
            once_st->wHour, once_st->wMinute, once_st->wSecond);
    } else if (boot_delay_iso && boot_delay_iso[0]) {
        tn = _snwprintf(trigger_xml, 256,
            L"<BootTrigger><Delay>%s</Delay><Enabled>true</Enabled></BootTrigger>",
            boot_delay_iso);
    } else {
        tn = _snwprintf(trigger_xml, 256, L"<BootTrigger><Enabled>true</Enabled></BootTrigger>");
    }
    if (tn < 0 || tn >= 256) {
        if (err_out && err_out_sz) snprintf(err_out, err_out_sz, "trigger XML overflow");
        return 0;
    }

    /* Task Scheduler 1.2 UTF-16LE XML with ISO-8601 boundary & S-1-5-18 LocalSystem SID
     * avoids schtasks /SD locale short-date mismatch and localized SYSTEM account names. */
    wchar_t xml_buf[4096];
    xml_buf[0] = (wchar_t)0xFEFFu;
    int xn = _snwprintf(xml_buf + 1, 4095,
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"  <Triggers>\r\n"
        L"    %s\r\n"
        L"  </Triggers>\r\n"
        L"  <Principals>\r\n"
        L"    <Principal id=\"Author\">\r\n"
        L"      <UserId>S-1-5-18</UserId>\r\n"
        L"      <RunLevel>HighestAvailable</RunLevel>\r\n"
        L"    </Principal>\r\n"
        L"  </Principals>\r\n"
        L"  <Settings>\r\n"
        L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
        L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
        L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
        L"    <AllowHardTerminate>true</AllowHardTerminate>\r\n"
        L"    <StartWhenAvailable>true</StartWhenAvailable>\r\n"
        L"    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>\r\n"
        L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
        L"    <Enabled>true</Enabled>\r\n"
        L"    <Hidden>false</Hidden>\r\n"
        L"    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>\r\n"
        L"  </Settings>\r\n"
        L"  <Actions Context=\"Author\">\r\n"
        L"    <Exec>\r\n"
        L"      <Command>%s</Command>\r\n"
        L"      <Arguments>%s</Arguments>\r\n"
        L"    </Exec>\r\n"
        L"  </Actions>\r\n"
        L"</Task>\r\n",
        trigger_xml, esc_exe, esc_args);
    if (xn < 0 || xn >= 4095) {
        if (err_out && err_out_sz) snprintf(err_out, err_out_sz, "task XML overflow");
        return 0;
    }

    wchar_t tmp_dir[MAX_PATH], xml_path[MAX_PATH];
    DWORD tlen = GetTempPathW(MAX_PATH, tmp_dir);
    if (tlen == 0 || tlen >= MAX_PATH) {
        if (err_out && err_out_sz) snprintf(err_out, err_out_sz, "GetTempPathW failed (%lu)", GetLastError());
        return 0;
    }
    int pn = _snwprintf(xml_path, MAX_PATH, L"%sdell-nv-task-%lu-%lu.xml",
                        tmp_dir, (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
    if (pn < 0 || pn >= MAX_PATH) {
        if (err_out && err_out_sz) snprintf(err_out, err_out_sz, "temp XML path overflow");
        return 0;
    }

    if (!write_file_bytes_w(xml_path, xml_buf, ((size_t)xn + 1u) * sizeof(wchar_t))) {
        if (err_out && err_out_sz) snprintf(err_out, err_out_sz, "failed to write temp task XML");
        return 0;
    }

    wchar_t cmd[1024];
    char out[1024] = {0};
    DWORD code = 1;
    int cn = _snwprintf(cmd, 1024, L"schtasks.exe /Create /TN \"%s\" /XML \"%s\" /F", task_name, xml_path);
    int ran = (cn > 0 && cn < 1024) ? run_cmd_capture_w(cmd, &code, out, sizeof(out)) : 0;
    DeleteFileW(xml_path);

    if (!ran || code != 0) {
        for (size_t i = 0; out[i]; ++i) {
            if (out[i] == '\r' || out[i] == '\n') out[i] = ' ';
        }
        size_t olen = strlen(out);
        while (olen > 0 && out[olen - 1] == ' ') out[--olen] = '\0';
        if (err_out && err_out_sz) {
            snprintf(err_out, err_out_sz, "schtasks exit=%lu%s%s",
                     (unsigned long)code, olen ? ": " : "", olen ? out : "");
        }
        return 0;
    }
    return 1;
}

static int register_scheduled_task_xml(
    const wchar_t *task_name,
    const wchar_t *exe_path,
    const wchar_t *args,
    const SYSTEMTIME *once_st,
    char *err_out,
    size_t err_out_sz
) {
    return register_scheduled_task_xml_ex(task_name, exe_path, args, once_st, NULL, err_out, err_out_sz);
}

static int create_rollback_tasks(const wchar_t *exe_path, char *err_out, size_t err_out_sz) {
    /* 1. Boot rollback task (LocalSystem SID @ONSTART) */
    if (!register_scheduled_task_xml(TASK_ROLLBACK_BOOT, exe_path, L"rollback --auto", NULL, err_out, err_out_sz)) {
        return 0;
    }

    /* 2. Dead-man timer task (+2 minutes from now, ISO-8601 local boundary) */
    SYSTEMTIME st;
    FILETIME ft;
    ULARGE_INTEGER uli;
    GetLocalTime(&st);
    SystemTimeToFileTime(&st, &ft);
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    uli.QuadPart += 120ULL * 10000000ULL;
    ft.dwLowDateTime = uli.LowPart;
    ft.dwHighDateTime = uli.HighPart;
    FileTimeToSystemTime(&ft, &st);

    if (!register_scheduled_task_xml(TASK_ROLLBACK_TIMER, exe_path, L"rollback --auto", &st, err_out, err_out_sz)) {
        delete_scheduled_task_quiet(TASK_ROLLBACK_BOOT);
        return 0;
    }
    return 1;
}

static int create_reboot_rollback_task(const wchar_t *exe_path, char *err_out, size_t err_out_sz) {
    /* For 616.x+/621.x drivers where a full Windows restart is required to load 'vbios':
     * arm ONLY the boot rollback task with a 3-minute post-boot delay (PT3M).
     * User verifies & runs 'confirm' within 3 minutes of login; otherwise auto-rolls back. */
    delete_scheduled_task_quiet(TASK_ROLLBACK_TIMER);
    return register_scheduled_task_xml_ex(TASK_ROLLBACK_BOOT, exe_path, L"rollback --auto", NULL, L"PT3M", err_out, err_out_sz);
}

static void clear_rollback_tasks(void) {
    delete_scheduled_task_quiet(TASK_ROLLBACK_TIMER);
    delete_scheduled_task_quiet(TASK_ROLLBACK_BOOT);
}

/* ---------------- Hardware & Live Snapshot Gatherer ---------------- */

typedef struct {
    smbios_info_t smbios;
    int is_dell_platform;

    int nvapi_ok;
    void *nvapi_gpu;
    char gpu_name[128];
    char vbios_ver[128];
    uint32_t dev_id;
    uint32_t subsys_id;
    uint16_t pci_vid;
    uint16_t pci_did;
    uint16_t subsys_vid;
    uint16_t subsys_did;
    int is_ampere_mobile;
    int is_turing_mobile;
    int is_ada_mobile;
    int is_supported_mobile;
    uint8_t *live_vbios;
    size_t live_vbios_len;
    char live_vbios_sha256[65];

    int nvml_ok;
    char driver_ver[64];
    uint32_t power_mw;
    uint32_t limit_mw;
    uint32_t temp_c;
    uint32_t gfx_mhz;
    uint32_t mem_mhz;
    uint64_t event_reasons;

    int reg_found;
    gpu_reg_target_t reg;
    int reg_vbios_exists;
    char reg_vbios_sha256[65];
    size_t reg_vbios_bytes;

    int vbios_parsed;
    vbios_analysis_t analysis;
    char analysis_err[256];
} live_gpu_ctx_t;

static int gather_live_context(live_gpu_ctx_t *ctx) {
    memset(ctx, 0, sizeof(*ctx));
    read_smbios_info(&ctx->smbios);

    nvapi_api_t nvapi;
    if (load_nvapi(&nvapi)) {
        void *gpus[64] = {0};
        uint32_t gcnt = 0;
        if (nvapi.enum_gpus(gpus, &gcnt) == 0 && gcnt > 0) {
            for (uint32_t i = 0; i < gcnt; ++i) {
                uint32_t did = 0, ss = 0, rev = 0, ext = 0;
                if (nvapi.get_pci(gpus[i], &did, &ss, &rev, &ext) == 0 && (did & 0xFFFFu) == TARGET_VENDOR_NVIDIA) {
                    ctx->nvapi_ok   = 1;
                    ctx->nvapi_gpu  = gpus[i];
                    ctx->dev_id     = did;
                    ctx->subsys_id  = ss;
                    ctx->pci_vid    = (uint16_t)(did & 0xFFFFu);
                    ctx->pci_did    = (uint16_t)(did >> 16);
                    ctx->subsys_vid = (uint16_t)(ss & 0xFFFFu);
                    ctx->subsys_did = (uint16_t)(ss >> 16);
                    if (nvapi.get_name) nvapi.get_name(gpus[i], ctx->gpu_name);
                    if (nvapi.get_vbios_ver) nvapi.get_vbios_ver(gpus[i], ctx->vbios_ver);

                    uint8_t *tmp = (uint8_t *)malloc(NVAPI_VBIOS_MAX_BUF);
                    if (tmp) {
                        nvapi_vbios_image_t img;
                        img.version = 0x00020010u;
                        img.size    = NVAPI_VBIOS_MAX_BUF;
                        img.buffer  = tmp;
                        if (nvapi.get_vbios_image(gpus[i], &img) == 0 && img.size > 0 && img.size <= NVAPI_VBIOS_MAX_BUF) {
                            ctx->live_vbios = (uint8_t *)malloc(img.size);
                            if (ctx->live_vbios) {
                                memcpy(ctx->live_vbios, tmp, img.size);
                                ctx->live_vbios_len = img.size;
                                sha256_hex(ctx->live_vbios, ctx->live_vbios_len, ctx->live_vbios_sha256);
                                ctx->vbios_parsed = analyze_vbios(
                                    ctx->live_vbios, ctx->live_vbios_len,
                                    &ctx->analysis, ctx->analysis_err, sizeof(ctx->analysis_err));
                            }
                        }
                        free(tmp);
                    }
                    break;
                }
            }
        }
        FreeLibrary(nvapi.mod);
    }

    ctx->is_dell_platform =
        (str_icontains(ctx->smbios.sys_manufacturer, "Dell") ||
         str_icontains(ctx->smbios.sys_manufacturer, "Alienware") ||
         ctx->subsys_vid == SUBSYS_VENDOR_DELL);

    ctx->is_ampere_mobile =
        (ctx->nvapi_ok && ctx->pci_vid == TARGET_VENDOR_NVIDIA && is_ampere_mobile_did(ctx->pci_did));
    ctx->is_turing_mobile =
        (ctx->nvapi_ok && ctx->pci_vid == TARGET_VENDOR_NVIDIA && is_turing_mobile_did(ctx->pci_did));
    ctx->is_ada_mobile =
        (ctx->nvapi_ok && ctx->pci_vid == TARGET_VENDOR_NVIDIA && is_ada_mobile_did(ctx->pci_did));
    ctx->is_supported_mobile = (ctx->is_ampere_mobile || ctx->is_turing_mobile || ctx->is_ada_mobile);

    nvml_api_t nvml;
    if (load_nvml(&nvml)) {
        uint32_t cnt = 0;
        if (nvml.get_driver_ver) nvml.get_driver_ver(ctx->driver_ver, sizeof(ctx->driver_ver));
        if (nvml.get_count(&cnt) == 0 && cnt > 0) {
            void *dev = NULL;
            if (nvml.get_handle(0, &dev) == 0) {
                ctx->nvml_ok = 1;
                if (nvml.get_power) nvml.get_power(dev, &ctx->power_mw);
                if (nvml.get_power_limit) nvml.get_power_limit(dev, &ctx->limit_mw);
                if (nvml.get_temp) nvml.get_temp(dev, 0, &ctx->temp_c);
                if (nvml.get_clock) {
                    nvml.get_clock(dev, 0, &ctx->gfx_mhz);
                    nvml.get_clock(dev, 2, &ctx->mem_mhz);
                }
                if (nvml.get_reasons) nvml.get_reasons(dev, &ctx->event_reasons);
            }
        }
        if (nvml.shutdown) nvml.shutdown();
        FreeLibrary(nvml.mod);
    }

    char reg_err[256];
    if (find_nvidia_gpu_registry_target(ctx->pci_did, &ctx->reg, reg_err, sizeof(reg_err))) {
        ctx->reg_found = 1;
        reg_get_vbios_info(ctx->reg.full_reg_subkey, &ctx->reg_vbios_exists,
                           ctx->reg_vbios_sha256, &ctx->reg_vbios_bytes);
    }
    return ctx->nvapi_ok;
}

static void free_live_context(live_gpu_ctx_t *ctx) {
    if (ctx->live_vbios) { free(ctx->live_vbios); ctx->live_vbios = NULL; }
}

/* ---------------- Subcommands ---------------- */

static int cmd_diagnose(int report_mode) {
    live_gpu_ctx_t ctx;
    gather_live_context(&ctx);

    if (report_mode) {
        printf("### Diagnostic Report (`dell-nv-210mhz-fix.exe diagnose --report`)\n");
        printf("- **Laptop:** %s %s (BIOS `%s`)\n",
               ctx.smbios.sys_manufacturer[0] ? ctx.smbios.sys_manufacturer : "(unknown)",
               ctx.smbios.sys_product[0] ? ctx.smbios.sys_product : "(unknown)",
               ctx.smbios.bios_version);
        printf("- **Platform Gate:** %s\n", ctx.is_dell_platform ? "Dell/Alienware" : "Non-Dell");
        if (!ctx.nvapi_ok) {
            printf("- **GPU:** Not detected via NVAPI\n");
            free_live_context(&ctx);
            return 1;
        }
        printf("- **GPU:** %s (`%04X:%04X`, Subsys `%04X:%04X`)\n",
               ctx.gpu_name, ctx.pci_vid, ctx.pci_did, ctx.subsys_vid, ctx.subsys_did);
        printf("- **Driver / VBIOS:** `%s` / `%s` (`%zu` B)\n",
               ctx.nvml_ok ? ctx.driver_ver : "unavailable", ctx.vbios_ver, ctx.live_vbios_len);
        if (ctx.nvml_ok) {
            printf("- **Live Telemetry:** `%u` MHz / `%u` MHz mem, `%u C`, `%.2f W`, `SW Power Cap: %s` (`0x%llx`)\n",
                   ctx.gfx_mhz, ctx.mem_mhz, ctx.temp_c, ctx.power_mw / 1000.0,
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
                if (a->has_msvdd) printf("`ch[%u](%d)` + `ch[%u](%d)`", a->msvdd_ch, a->msvdd_slope, a->nvvdd_ch, a->nvvdd_slope);
                else printf("`ch[%u](%d)`", a->nvvdd_ch, a->nvvdd_slope);
                printf(", `C12`=%s, free `rel`=%d (cnt=%d)\n",
                       a->has_c12_rewire ? "YES" : "No", a->free_rel_start, a->free_rel_count);
            } else {
                printf("None\n");
            }
            printf("- **Status:** `%s`\n",
                   a->already_patched == 2 ? "V2 LIVE NVVDD TGP" :
                   a->already_patched == 1 ? "V1 STATIC 6W" : "UNPATCHED STOCK");
        } else {
            printf("- **Parse Error:** `%s`\n", ctx.analysis_err);
        }
        free_live_context(&ctx);
        return 0;
    }

    printf("=================================================================\n");
    printf(" NVIDIA RTX Mobile 210 MHz Diagnostic v2.3-ada-exp (Read-Only)\n");
    printf("=================================================================\n");
    printf("System Manufacturer : %s\n", ctx.smbios.sys_manufacturer[0] ? ctx.smbios.sys_manufacturer : "(unknown)");
    printf("System Product      : %s\n", ctx.smbios.sys_product[0] ? ctx.smbios.sys_product : "(unknown)");
    printf("System BIOS         : %s (%s)\n", ctx.smbios.bios_version, ctx.smbios.bios_vendor);
    printf("Dell Platform Gate  : %s\n",
           ctx.is_dell_platform ? "PASS"
                                : "NON-DELL (opt-in supported via --allow-non-dell if topology passes)");

    if (!ctx.nvapi_ok) {
        printf("\n[ERROR] No NVIDIA GPU detected via nvapi64.dll.\n");
        free_live_context(&ctx);
        return 1;
    }

    printf("\n--- GPU & Driver ---\n");
    printf("GPU Name            : %s\n", ctx.gpu_name);
    printf("PCI Vendor:Device   : %04X:%04X (Subsys %04X:%04X)\n",
           ctx.pci_vid, ctx.pci_did, ctx.subsys_vid, ctx.subsys_did);
    printf("Mobile GPU Gate     : %s\n",
           ctx.is_ampere_mobile ? "PASS (Ampere GA10x Mobile)" :
           ctx.is_turing_mobile ? "PASS (Turing TU10x/TU116 Mobile — opt-in via --allow-turing)" :
           ctx.is_ada_mobile    ? "EXPERIMENTAL PASS (Ada AD10x Mobile — opt-in via --allow-experimental-ada)" :
                                  "FAIL (unsupported PCI Device ID)");
    printf("Driver Version      : %s\n", ctx.nvml_ok ? ctx.driver_ver : "(NVML unavailable)");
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
        printf("C0 Relations        : [%u..%u], constant rail ch=%u\n",
               a->c0_rel_first, a->c0_rel_last, a->const_channel);
        printf("Class-5 Sense Ch    :");
        for (size_t i = 0; i < a->sense_channel_count; ++i) {
            printf(" ch[%u](slope=%d)", a->sense_channels[i], a->sense_slopes[i]);
        }
        printf("\nLive Silicon Ch     : ");
        if (a->has_live_nvvdd) {
            if (a->has_msvdd) {
                printf("ch[%u](slope=%d) ch[%u](slope=%d)", a->msvdd_ch, a->msvdd_slope, a->nvvdd_ch, a->nvvdd_slope);
            } else {
                printf("ch[%u](slope=%d)", a->nvvdd_ch, a->nvvdd_slope);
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
        printf("\nFix Status          : %s\n",
               a->already_patched == 2 ? "V2 LIVE NVVDD TGP FIX ACTIVE IN LIVE VBIOS" :
               a->already_patched == 1 ? "V1 STATIC 6W FIX ACTIVE IN LIVE VBIOS" :
                                         "UNPATCHED STOCK VBIOS");
    } else {
        printf("Parse Failed        : %s\n", ctx.analysis_err);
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
           "         Re-run 'dell-nv-210mhz-fix.exe apply%s' to restore the fix.\n",
           ctx.is_dell_platform ? "" : " --allow-non-dell");
    free_live_context(&ctx);
    return 2;
}

static int cmd_build_offline(const wchar_t *in_path, const wchar_t *out_path, int force_static_6w, int msvdd_pct, int nvvdd_pct) {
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
    if (!patch_and_relocate_vbios(in_buf, in_len, !force_static_6w, msvdd_pct, nvvdd_pct, &out_buf, &out_len, &info, &used_live, err, sizeof(err))) {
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
        /* Fallback scan of all 00xx keys under DISPLAY_CLASS_REG_PATH with NVIDIA MatchingDeviceId */
        HKEY root = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, DISPLAY_CLASS_REG_PATH, 0, KEY_READ, &root) == ERROR_SUCCESS) {
            for (DWORD i = 0; i < 64; ++i) {
                wchar_t sub[16], full[256];
                _snwprintf(sub, 16, L"%04lu", i);
                _snwprintf(full, 256, L"%s\\%s", DISPLAY_CLASS_REG_PATH, sub);
                HKEY sk = NULL;
                if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, full, 0, KEY_READ | KEY_SET_VALUE, &sk) == ERROR_SUCCESS) {
                    wchar_t mid[256] = {0};
                    DWORD msz = sizeof(mid);
                    if (RegQueryValueExW(sk, L"MatchingDeviceId", NULL, NULL, (PBYTE)mid, &msz) == ERROR_SUCCESS &&
                        (wcsstr(mid, L"ven_10de") || wcsstr(mid, L"VEN_10DE"))) {
                        RegDeleteValueW(sk, L"vbios");
                    }
                    RegCloseKey(sk);
                }
            }
            RegCloseKey(root);
        }
    } else {
        HKEY sk = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, ctx.reg.full_reg_subkey, 0, KEY_SET_VALUE, &sk) == ERROR_SUCCESS) {
            LONG del = RegDeleteValueW(sk, L"vbios");
            RegCloseKey(sk);
            printf("Removed registry 'vbios' override (rc=%ld).\n", del);
        }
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

static int cmd_apply(int allow_non_dell, int allow_turing, int allow_ada, int force_static_6w, int msvdd_pct, int nvvdd_pct, int reboot_apply) {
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
    if (ctx.is_turing_mobile) {
        if (!allow_turing) {
            fprintf(stderr,
                    "ERROR: Turing Mobile GPU detected (%s, %04X:%04X).\n"
                    "       Turing (RTX 20 / GTX 1660 Ti Mobile) is offline-verified and requires explicit\n"
                    "       opt-in via --allow-turing (or interactive Option 2) with 60s auto-rollback.\n",
                    ctx.gpu_name, ctx.pci_vid, ctx.pci_did);
            free_live_context(&ctx);
            return 1;
        }
        printf("[WARN] Turing Mobile opt-in enabled (%s, %04X:%04X). 60s auto-rollback armed.\n",
               ctx.gpu_name, ctx.pci_vid, ctx.pci_did);
    }
    if (ctx.is_ada_mobile) {
        if (!allow_ada) {
            fprintf(stderr,
                    "ERROR: Experimental Ada Mobile GPU detected (%s, %04X:%04X).\n"
                    "       RTX 40-series Mobile uses experimental <= 512 KiB table relocation into the\n"
                    "       unused FWSEC_DBG (0x45) slot (FWSEC_PROD 0x85 stays untouched).\n"
                    "       Pass --allow-experimental-ada (or confirm interactive Option 2) with auto-rollback.\n",
                    ctx.gpu_name, ctx.pci_vid, ctx.pci_did);
            free_live_context(&ctx);
            return 1;
        }
        printf("[WARN] EXPERIMENTAL Ada Mobile opt-in enabled (%s, %04X:%04X, <= 512 KiB FWSEC_DBG relocation).\n"
               "       Auto-rollback armed.\n",
               ctx.gpu_name, ctx.pci_vid, ctx.pci_did);
    }
    if (!ctx.is_dell_platform) {
        if (!allow_non_dell) {
            fprintf(stderr,
                    "ERROR: Non-Dell system detected (%s %s, Subsys %04X:%04X).\n"
                    "       Run with --allow-non-dell (or interactive menu Option 2) after confirming\n"
                    "       'diagnose' shows a clean UNPATCHED STOCK VBIOS topology match.\n",
                    ctx.smbios.sys_manufacturer[0] ? ctx.smbios.sys_manufacturer : "(unknown)",
                    ctx.smbios.sys_product[0] ? ctx.smbios.sys_product : "(unknown)",
                    ctx.subsys_vid, ctx.subsys_did);
            free_live_context(&ctx);
            return 1;
        }
        printf("[WARN] Non-Dell %s opt-in enabled (%s %s, Subsys %04X:%04X).\n"
               "       Proceeding with strict VBIOS topology checks and auto-rollback.\n",
               ctx.is_ada_mobile ? "Ada Mobile" : ctx.is_turing_mobile ? "Turing Mobile" : "Ampere Mobile",
               ctx.smbios.sys_manufacturer[0] ? ctx.smbios.sys_manufacturer : "(unknown)",
               ctx.smbios.sys_product[0] ? ctx.smbios.sys_product : "(unknown)",
               ctx.subsys_vid, ctx.subsys_did);
    }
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
    if (!patch_and_relocate_vbios(ctx.live_vbios, ctx.live_vbios_len, !force_static_6w, msvdd_pct, nvvdd_pct, &patched, &patched_len, &pinfo, &used_live_tgp, err, sizeof(err))) {
        fprintf(stderr, "ERROR: Patch failed: %s\n", err);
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

    printf("Stock VBIOS backed up (%zu bytes, SHA-256: %s)\n", ctx.live_vbios_len, ctx.live_vbios_sha256);
    printf("Patched VBIOS built  (%zu bytes, SHA-256: %s)\n", patched_len, patched_sha);
    printf("Patch Mode           : %s\n",
           used_live_tgp ? "v2 Live NVVDD TGP (real-time GPU wattage + native TGP protection)"
                         : "v1 Static-6W Fallback (constant rail; requires Afterburner voltage cap)");

    int drv_major = ctx.driver_ver[0] ? atoi(ctx.driver_ver) : 0;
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

    HKEY sk = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, ctx.reg.full_reg_subkey, 0, KEY_READ | KEY_SET_VALUE, &sk) != ERROR_SUCCESS) {
        fprintf(stderr, "ERROR: Cannot open GPU registry key for write.\n");
        clear_rollback_tasks();
        free(patched);
        free_live_context(&ctx);
        return 1;
    }
    LONG wrc = RegSetValueExW(sk, L"vbios", 0, REG_BINARY, patched, (DWORD)patched_len);
    RegCloseKey(sk);
    if (wrc != ERROR_SUCCESS) {
        fprintf(stderr, "ERROR: RegSetValueExW failed (%ld).\n", wrc);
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
        printf("      dell-nv-210mhz-fix.exe diagnose\n");
        printf(" 3. If it works, run as Administrator to make it permanent:\n");
        printf("      dell-nv-210mhz-fix.exe confirm\n");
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
    int v2_health_ok = 1;
    if (verified && used_live_tgp && post.nvml_ok) {
        if (post.power_mw > 220000u || ((post.event_reasons & 0x0000000000000004ULL) != 0 && post.gfx_mhz <= 350u)) {
            v2_health_ok = 0;
        }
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
                "ERROR: Live NVVDD sensor sanity check failed after restart (re-run with --static-6w / Option 6).\n"
                "       Auto-rolling back to stock VBIOS.\n");
        cmd_rollback(1);
        return 1;
    }

    printf("\n=================================================================\n");
    printf(" CONFIRMATION REQUIRED (Dead-man timer armed!)\n");
    printf(" Type YES and press Enter within 60 seconds to keep the fix.\n");
    printf(" If your display is unusable or you wait, it auto-rolls back.\n");
    printf("=================================================================\n");
    printf("Keep fix? (type YES): ");
    fflush(stdout);

    /* Wait up to 60s for stdin input using WaitForSingleObject on console input */
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    DWORD start_tick = GetTickCount();
    char line[64] = {0};
    size_t lpos = 0;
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
            (void)lpos;
        }
    }

    if (confirmed) {
        clear_rollback_tasks();
        printf("\nSUCCESS: Override confirmed and dead-man timers removed.\n");
        if (used_live_tgp) {
            printf("Native TGP power protection and live GPU wattage telemetry are active.\n");
            printf("NEXT STEP (RECOMMENDED): Use ab-clean-curve.exe / MSI Afterburner (e.g., 850 mV) for cooler temps.\n");
        } else {
            printf("NEXT IMPORTANT STEP: Use ab-clean-curve.exe / MSI Afterburner to cap GPU voltage (e.g., 800-850 mV).\n");
        }
        return 0;
    } else {
        printf("\nNo confirmation received — rolling back automatically...\n");
        return cmd_rollback(1);
    }
}

static int cmd_guard_loop(void) {
    nvml_api_t nvml;
    if (!load_nvml(&nvml) || !nvml.get_temp) return 1;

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
        delete_scheduled_task_quiet(TASK_THERMAL_GUARD);
        printf("Thermal watchdog task (%ls) removed.\n", TASK_THERMAL_GUARD);
        return 0;
    }
    wchar_t exe_path[MAX_PATH];
    GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    char out[1024] = {0};
    if (!register_scheduled_task_xml(TASK_THERMAL_GUARD, exe_path, L"guard-loop", NULL, out, sizeof(out))) {
        fprintf(stderr, "ERROR: Failed to register thermal guard task (%s)\n", out[0] ? out : "unknown error");
        return 1;
    }
    printf("Thermal watchdog enabled (polls NVML every 3s; auto-rolls back if GPU >= 87 C for 15s).\n");
    return 0;
}

static int parse_weight_pct_w(const wchar_t *s, int *out_pct) {
    wchar_t *end = NULL;
    long v = wcstol(s, &end, 10);
    if (!s || !*s || (end && *end != L'\0') || v < 50 || v > 250) return 0;
    *out_pct = (int)v;
    return 1;
}

static void print_usage(void) {
    printf("dell-nv-210mhz-fix.exe — NVIDIA RTX Mobile 210 MHz Workaround (v2.3-ada-exp)\n\n");
    printf("Usage:\n");
    printf("  dell-nv-210mhz-fix.exe                       Interactive menu\n");
    printf("  dell-nv-210mhz-fix.exe diagnose [--report]   Read-only check (--report prints anonymized Markdown)\n");
    printf("  dell-nv-210mhz-fix.exe check-reapply         Exit 0 if override active, 2 if absent/wiped by driver update\n");
    printf("  dell-nv-210mhz-fix.exe apply [--allow-non-dell] [--allow-turing] [--allow-experimental-ada] [--reboot-apply] [--static-6w] [--msvdd-weight <pct>] [--nvvdd-weight <pct>]\n");
    printf("  dell-nv-210mhz-fix.exe confirm               Confirm reboot-applied override & disarm auto-rollback (Admin)\n");
    printf("  dell-nv-210mhz-fix.exe rollback [--auto]     Remove override & restart back to stock VBIOS (Admin)\n");
    printf("  dell-nv-210mhz-fix.exe enable-guard          Install 87 C background rollback watchdog (Admin)\n");
    printf("  dell-nv-210mhz-fix.exe disable-guard         Remove 87 C background rollback watchdog (Admin)\n");
    printf("  dell-nv-210mhz-fix.exe build-offline [--static-6w] [--msvdd-weight <pct>] [--nvvdd-weight <pct>] <in.bin> <out.bin>\n");
}

int wmain(int argc, wchar_t **argv) {
    if (argc >= 2) {
        if (_wcsicmp(argv[1], L"--help") == 0 || _wcsicmp(argv[1], L"-h") == 0 || _wcsicmp(argv[1], L"help") == 0) {
            print_usage();
            return 0;
        }
        if (_wcsicmp(argv[1], L"report") == 0) return cmd_diagnose(1);
        if (_wcsicmp(argv[1], L"diagnose") == 0) {
            int rep = (argc >= 3 && _wcsicmp(argv[2], L"--report") == 0);
            return cmd_diagnose(rep);
        }
        if (_wcsicmp(argv[1], L"check-reapply") == 0) return cmd_check_reapply();
        if (_wcsicmp(argv[1], L"confirm") == 0) return cmd_confirm();
        if (_wcsicmp(argv[1], L"apply") == 0) {
            int allow_non_dell = 0, allow_turing = 0, allow_ada = 0, reboot_apply = 0, force_static_6w = 0, msvdd_pct = 125, nvvdd_pct = 150;
            for (int i = 2; i < argc; ++i) {
                if (_wcsicmp(argv[i], L"--allow-non-dell") == 0) allow_non_dell = 1;
                else if (_wcsicmp(argv[i], L"--allow-turing") == 0) allow_turing = 1;
                else if (_wcsicmp(argv[i], L"--allow-experimental-ada") == 0) allow_ada = 1;
                else if (_wcsicmp(argv[i], L"--reboot-apply") == 0) reboot_apply = 1;
                else if (_wcsicmp(argv[i], L"--static-6w") == 0) force_static_6w = 1;
                else if (_wcsicmp(argv[i], L"--msvdd-weight") == 0 && i + 1 < argc) {
                    if (!parse_weight_pct_w(argv[++i], &msvdd_pct)) { fprintf(stderr, "ERROR: --msvdd-weight must be 50..250.\n"); return 1; }
                } else if (_wcsicmp(argv[i], L"--nvvdd-weight") == 0 && i + 1 < argc) {
                    if (!parse_weight_pct_w(argv[++i], &nvvdd_pct)) { fprintf(stderr, "ERROR: --nvvdd-weight must be 50..250.\n"); return 1; }
                } else { print_usage(); return 1; }
            }
            return cmd_apply(allow_non_dell, allow_turing, allow_ada, force_static_6w, msvdd_pct, nvvdd_pct, reboot_apply);
        }
        if (_wcsicmp(argv[1], L"rollback") == 0) {
            int is_auto = (argc >= 3 && _wcsicmp(argv[2], L"--auto") == 0);
            return cmd_rollback(is_auto);
        }
        if (_wcsicmp(argv[1], L"guard-loop") == 0) return cmd_guard_loop();
        if (_wcsicmp(argv[1], L"enable-guard") == 0) return cmd_toggle_guard(1);
        if (_wcsicmp(argv[1], L"disable-guard") == 0) return cmd_toggle_guard(0);
        if (_wcsicmp(argv[1], L"build-offline") == 0) {
            int force_static_6w = 0, msvdd_pct = 125, nvvdd_pct = 150;
            const wchar_t *in_p = NULL, *out_p = NULL;
            for (int i = 2; i < argc; ++i) {
                if (_wcsicmp(argv[i], L"--static-6w") == 0) force_static_6w = 1;
                else if (_wcsicmp(argv[i], L"--msvdd-weight") == 0 && i + 1 < argc) {
                    if (!parse_weight_pct_w(argv[++i], &msvdd_pct)) { fprintf(stderr, "ERROR: --msvdd-weight must be 50..250.\n"); return 1; }
                } else if (_wcsicmp(argv[i], L"--nvvdd-weight") == 0 && i + 1 < argc) {
                    if (!parse_weight_pct_w(argv[++i], &nvvdd_pct)) { fprintf(stderr, "ERROR: --nvvdd-weight must be 50..250.\n"); return 1; }
                } else if (!in_p) in_p = argv[i];
                else if (!out_p) out_p = argv[i];
                else { print_usage(); return 1; }
            }
            if (in_p && out_p) return cmd_build_offline(in_p, out_p, force_static_6w, msvdd_pct, nvvdd_pct);
        }
        print_usage();
        return 1;
    }

    for (;;) {
        printf("\n=== NVIDIA RTX Mobile 210 MHz Fix v2.3-ada-exp (%s) ===\n",
               is_running_as_admin() ? "Administrator" : "Standard User");
        printf("1. Diagnose GPU & VBIOS Topology (Read-Only)\n");
        printf("2. Apply 210 MHz Fix (v2.3-ada-exp <=512 KiB Live Telemetry + Auto-Rollback)\n");
        printf("3. Disable Fix & Restore Stock VBIOS\n");
        printf("4. Enable 87 C Thermal Watchdog\n");
        printf("5. Disable Thermal Watchdog\n");
        printf("6. Apply v1 Static 6W Fallback (if NVVDD sensor faulty)\n");
        printf("7. Confirm Reboot-Applied Fix (Disarm 3-Minute Boot Auto-Rollback)\n");
        printf("Q. Quit\n");
        printf("Choice: ");
        fflush(stdout);

        char buf[32] = {0};
        if (!fgets(buf, sizeof(buf), stdin)) break;
        char c = (char)toupper((unsigned char)buf[0]);
        if (c == 'Q') break;
        if (c == '1') {
            cmd_diagnose(0);
        } else if (c == '2' || c == '6') {
            int force_static_6w = (c == '6');
            live_gpu_ctx_t pre;
            gather_live_context(&pre);
            int allow_non_dell = 0, allow_turing = 0, allow_ada = 0, reboot_apply = 0;
            int drv_major = pre.driver_ver[0] ? atoi(pre.driver_ver) : 0;
            if (!pre.is_dell_platform || pre.is_turing_mobile || pre.is_ada_mobile) {
                if (!pre.nvapi_ok || !pre.is_supported_mobile || !pre.vbios_parsed || pre.analysis.already_patched) {
                    printf("\n[ERROR] Cannot apply on this system (%s).\n",
                           !pre.nvapi_ok ? "no NVIDIA GPU via NVAPI" :
                           !pre.is_supported_mobile ? "unsupported GPU (requires RTX 40 [exp] / 30 / 20 / GTX 1660 Ti Mobile)" :
                           pre.analysis.already_patched ? "fix already active" :
                           pre.analysis_err);
                    free_live_context(&pre);
                    continue;
                }
                printf("\n[WARN] %s %s detected (%s %s, %04X:%04X, Subsys %04X:%04X).\n"
                       "       VBIOS power topology matches%s. Continue with opt-in override\n"
                       "       (auto-rollback armed)? [y/N]: ",
                       pre.is_dell_platform ? "Dell" : "Non-Dell",
                       pre.is_ada_mobile ? "EXPERIMENTAL Ada Mobile" :
                       pre.is_turing_mobile ? "Turing Mobile" : "Ampere Mobile",
                       pre.smbios.sys_manufacturer[0] ? pre.smbios.sys_manufacturer : "(unknown)",
                       pre.smbios.sys_product[0] ? pre.smbios.sys_product : "(unknown)",
                       pre.pci_vid, pre.pci_did,
                       pre.subsys_vid, pre.subsys_did,
                       pre.is_ada_mobile ? " (EXPERIMENTAL <= 512 KiB FWSEC_DBG relocation)" : "");
                fflush(stdout);
                char ans[32] = {0};
                if (!fgets(ans, sizeof(ans), stdin) || toupper((unsigned char)ans[0]) != 'Y') {
                    printf("Aborted.\n");
                    free_live_context(&pre);
                    continue;
                }
                if (!pre.is_dell_platform) allow_non_dell = 1;
                if (pre.is_turing_mobile) allow_turing = 1;
                if (pre.is_ada_mobile) allow_ada = 1;
            }
            if (drv_major >= 616) {
                printf("\n[INFO] Driver %s (>= 616.x) detected — default mode requires a full Windows restart.\n"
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
                wchar_t elev_args[256] = L"apply";
                if (allow_non_dell) wcscat_s(elev_args, 256, L" --allow-non-dell");
                if (allow_turing) wcscat_s(elev_args, 256, L" --allow-turing");
                if (allow_ada) wcscat_s(elev_args, 256, L" --allow-experimental-ada");
                if (reboot_apply) wcscat_s(elev_args, 256, L" --reboot-apply");
                if (force_static_6w) wcscat_s(elev_args, 256, L" --static-6w");
                if (!relaunch_as_admin(elev_args)) {
                    printf("Elevation declined or failed.\n");
                }
            } else {
                cmd_apply(allow_non_dell, allow_turing, allow_ada, force_static_6w, 125, 150, reboot_apply);
            }
        } else if (c == '3' || c == '4' || c == '5' || c == '7') {
            if (!is_running_as_admin()) {
                printf("Requesting Administrator elevation...\n");
                const wchar_t *arg = (c == '3') ? L"rollback" :
                                     (c == '4') ? L"enable-guard" :
                                     (c == '5') ? L"disable-guard" : L"confirm";
                if (!relaunch_as_admin(arg)) {
                    printf("Elevation declined or failed.\n");
                }
            } else {
                if (c == '3') cmd_rollback(0);
                else if (c == '4') cmd_toggle_guard(1);
                else if (c == '5') cmd_toggle_guard(0);
                else cmd_confirm();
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
