#include "win_gpu.h"
#include <initguid.h>
#include <setupapi.h>
#include <devguid.h>

const wchar_t *DISPLAY_CLASS_REG_PATH =
    L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";

int load_nvapi(nvapi_api_t *api) {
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
    if (api->init() != 0) {
        FreeLibrary(api->mod);
        api->mod = NULL;
        return 0;
    }
    return 1;
}

int load_nvml(nvml_api_t *api) {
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
    if (!api->get_reasons) {
        api->get_reasons = (fn_nvml_u64_out_t)(void *)GetProcAddress(api->mod, "nvmlDeviceGetCurrentClocksThrottleReasons");
    }
    if (!api->init || !api->get_count || !api->get_handle) {
        FreeLibrary(api->mod);
        api->mod = NULL;
        return 0;
    }
    if (api->init() != 0) {
        FreeLibrary(api->mod);
        api->mod = NULL;
        return 0;
    }
    return 1;
}

static int wcs_contains_ci(const wchar_t *haystack, const wchar_t *needle) {
    if (!haystack || !needle || !*needle) return 0;
    size_t nlen = wcslen(needle);
    for (const wchar_t *p = haystack; *p; ++p) {
        if (_wcsnicmp(p, needle, nlen) == 0) return 1;
    }
    return 0;
}

int find_nvidia_gpu_registry_target(uint16_t target_did, gpu_reg_target_t *out, char *err, size_t err_sz) {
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
        if (!wcs_contains_ci(inst, L"VEN_10DE")) continue;
        if (!SetupDiGetDeviceRegistryPropertyW(devs, &did_data, SPDRP_DRIVER, NULL, (PBYTE)drv, sizeof(drv), NULL)) continue;
        SetupDiGetDeviceRegistryPropertyW(devs, &did_data, SPDRP_HARDWAREID, NULL, (PBYTE)hwid, sizeof(hwid), NULL);

        const wchar_t *bs = wcsrchr(drv, L'\\');
        const wchar_t *sub = bs ? (bs + 1) : drv;
        wchar_t dev_pat[32];
        _snwprintf(dev_pat, 32, L"DEV_%04X", target_did);
        if (target_did != 0 && !wcs_contains_ci(inst, dev_pat) && !wcs_contains_ci(hwid, dev_pat)) continue;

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

int reg_get_vbios_info(const wchar_t *full_subkey, int *out_exists, char out_sha256[65], size_t *out_bytes) {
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

int reg_write_vbios(const wchar_t *full_subkey, const uint8_t *buf, size_t len, long *out_rc) {
    HKEY sk = NULL;
    LONG orc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, full_subkey, 0, KEY_READ | KEY_SET_VALUE, &sk);
    if (orc != ERROR_SUCCESS) {
        if (out_rc) *out_rc = orc;
        return 0;
    }
    LONG wrc = RegSetValueExW(sk, L"vbios", 0, REG_BINARY, buf, (DWORD)len);
    RegCloseKey(sk);
    if (out_rc) *out_rc = wrc;
    return wrc == ERROR_SUCCESS;
}

int reg_delete_vbios(const wchar_t *full_subkey, long *out_rc) {
    HKEY sk = NULL;
    LONG orc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, full_subkey, 0, KEY_SET_VALUE, &sk);
    if (orc != ERROR_SUCCESS) {
        if (out_rc) *out_rc = orc;
        return 0;
    }
    LONG drc = RegDeleteValueW(sk, L"vbios");
    RegCloseKey(sk);
    if (out_rc) *out_rc = drc;
    return (drc == ERROR_SUCCESS || drc == ERROR_FILE_NOT_FOUND);
}

void reg_delete_all_nvidia_vbios(void) {
    HKEY root = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, DISPLAY_CLASS_REG_PATH, 0, KEY_READ, &root) != ERROR_SUCCESS) return;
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

int restart_gpu_device_pnp(const wchar_t *instance_id, char *out_log, size_t out_log_sz) {
    wchar_t cmd[512];
    _snwprintf(cmd, 512, L"pnputil.exe /restart-device \"%s\"", instance_id);
    DWORD exit_code = 1;
    if (!run_cmd_capture_w(cmd, &exit_code, out_log, out_log_sz)) return 0;
    return exit_code == 0;
}

int gather_live_context(live_gpu_ctx_t *ctx) {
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

    ctx->family = ctx->nvapi_ok ? classify_mobile_gpu_did(ctx->pci_vid, ctx->pci_did) : GPU_FAMILY_UNKNOWN;
    ctx->is_supported_mobile = (ctx->nvapi_ok && ctx->family != GPU_FAMILY_UNKNOWN);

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

void free_live_context(live_gpu_ctx_t *ctx) {
    if (ctx->live_vbios) {
        free(ctx->live_vbios);
        ctx->live_vbios = NULL;
    }
}
