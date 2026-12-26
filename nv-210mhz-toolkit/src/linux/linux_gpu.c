/* Read-only Linux equivalent of the Win32 live-context gatherer. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "linux_gpu.h"
#include "gpu_ids.h"
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef GPU_TEST
#define ROOT "."
#define NVML "./libmock.so"
#else
#define ROOT ""
#define NVML "libnvidia-ml.so.1"
#endif

#define PCI ROOT "/sys/bus/pci/devices"
#define DMI ROOT "/sys/class/dmi/id"
#define SUPPLIES ROOT "/sys/class/power_supply"

static int read_attr(const char *dir, const char *key, char *out, size_t size) {
    char path[512];
    if (snprintf(path, sizeof(path), "%s/%s", dir, key) >= (int)sizeof(path)) return 0;
    FILE *fp = fopen(path, "re");
    if (!fp) return 0;
    int ok = fgets(out, (int)size, fp) != NULL;
    if (ok && !strchr(out, '\n') && !feof(fp)) ok = 0;
    fclose(fp);
    if (!ok) out[0] = 0;
    out[strcspn(out, "\r\n")] = 0;
    return ok && *out;
}

/* Keep untrusted DMI and device strings safe for the terminal and Markdown. */
static void clean(char *s) {
    for (; *s; ++s) {
        if ((unsigned char)*s < 32 || (unsigned char)*s > 126 ||
            strchr("`[]<>*|\\", *s)) *s = '?';
    }
}

static int mains_online(void) {
    DIR *dir = opendir(SUPPLIES);
    if (!dir) return -1;
    int online = -1, unknown = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        char base[384], buf[64];
        if (entry->d_name[0] == '.') continue;
        snprintf(base, sizeof(base), SUPPLIES "/%s", entry->d_name);
        if (!read_attr(base, "type", buf, sizeof(buf)) || strcmp(buf, "Mains")) continue;
        if (!read_attr(base, "online", buf, sizeof(buf))) unknown = 1;
        else if (!strcmp(buf, "1")) { online = 1; break; }
        else if (!strcmp(buf, "0")) online = 0;
        else unknown = 1;
    }
    closedir(dir);
    return unknown && online == 0 ? -1 : online;
}

static int pci_attr(const char *base, const char *key, unsigned int *out) {
    char buf[32];
    size_t digits = !strcmp(key, "class") ? 6 : 4;
    if (!read_attr(base, key, buf, sizeof(buf)) || strncmp(buf, "0x", 2) ||
        strlen(buf + 2) != digits || strspn(buf + 2, "0123456789abcdefABCDEF") != digits)
        return 0;
    *out = (unsigned int)strtoul(buf, NULL, 16);
    return 1;
}

static int valid_bdf(const char *id) {
    static const char hex[] = "0123456789abcdefABCDEF";
    return strlen(id) == 12 && id[4] == ':' && id[7] == ':' && id[10] == '.' &&
           strspn(id, hex) == 4 && strspn(id + 5, hex) == 2 && strspn(id + 8, hex) == 2 &&
           id[8] <= '1' && id[11] >= '0' && id[11] <= '7';
}

/* AMD integrated graphics and NVIDIA HDMI audio are not candidates. Never
 * pick index zero in an ambiguous configuration, even when a peer sleeps. */
static int select_gpu(live_gpu_ctx_t *c) {
    DIR *dir = opendir(PCI);
    if (!dir) {
        strcpy(c->status, "Cannot read PCI devices");
        return 0;
    }
    int found = 0;
    struct dirent *entry;
    strcpy(c->status, "Incomplete PCI identity");
    for (;;) {
        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            if (errno) goto fail;
            break;
        }
        const char *id = entry->d_name;
        if (id[0] == '.') continue;
        char base[384];
        unsigned int vendor, cls, device, subvendor, subdevice;
        snprintf(base, sizeof(base), PCI "/%s", id);
        if (!pci_attr(base, "vendor", &vendor)) goto fail;
        if (vendor != TARGET_VENDOR_NVIDIA) continue;
        if (!pci_attr(base, "class", &cls)) goto fail;
        if ((cls >> 16) != 3) continue;
        if (found) {
            strcpy(c->status, "Multiple NVIDIA display devices, target ambiguous");
            goto fail;
        }
        if (!valid_bdf(id) ||
            !pci_attr(base, "device", &device) ||
            !pci_attr(base, "subsystem_vendor", &subvendor) ||
            !pci_attr(base, "subsystem_device", &subdevice)) goto fail;
        memcpy(c->bdf, id, 13);
        c->pci_vid = (uint16_t)vendor;
        c->pci_did = (uint16_t)device;
        c->subsys_vid = (uint16_t)subvendor;
        c->subsys_did = (uint16_t)subdevice;
        found = 1;
    }
    closedir(dir);
    if (!found) strcpy(c->status, "No NVIDIA display device found");
    return found;
fail:
    closedir(dir);
    return 0;
}

static void read_vbios_override_status(live_gpu_ctx_t *c) {
    char dwords[512] = {0}, global[256] = {0};
    if (!read_attr(ROOT "/sys/module/nvidia/parameters", "NVreg_RegistryDwordsPerDevice",
                   dwords, sizeof(dwords)))
        return;
    if (read_attr(ROOT "/sys/module/nvidia/parameters", "NVreg_RegistryDwords",
                  global, sizeof(global)) &&
        strstr(global, "RmLinuxVbiosOverrideDisable=1"))
        return;
    if (!strstr(dwords, c->bdf) || !strstr(dwords, "RmLinuxVbiosOverride=2"))
        return;
    c->vbios_override_active = 1;
    const char *sz = strstr(dwords, "RmLinuxVbiosOverrideSize=");
    if (sz) {
        char *end = NULL;
        unsigned long v = strtoul(sz + 25, &end, 10);
        if (end && end != sz + 25 && v > 0 && v <= 64UL * 1024UL * 1024UL)
            c->vbios_override_bytes = (uint32_t)v;
    }
}

static void read_nvidia_info(live_gpu_ctx_t *c) {
    char path[128], line[512];
    snprintf(path, sizeof(path), ROOT "/proc/driver/nvidia/gpus/%s/information", c->bdf);
    FILE *fp = fopen(path, "re");
    if (!fp) return;
    while (fgets(line, sizeof(line), fp)) {
        char *value = strchr(line, ':');
        if (!value) continue;
        *value++ = 0;
        value += strspn(value, " \t");
        value[strcspn(value, "\r\n")] = 0;
        if (!strcmp(line, "Model") && strlen(value) < sizeof(c->gpu_name))
            strcpy(c->gpu_name, value);
        if (!strcmp(line, "Video BIOS") && strlen(value) < sizeof(c->vbios_ver))
            strcpy(c->vbios_ver, value);
    }
    fclose(fp);
}

/* Public nvml.h ABI subset. PCI v3 contains both the legacy and full BDF.
 */
typedef struct nvmlDevice_st *device_t;
typedef struct {
    char legacy[16];
    unsigned int domain, bus, device, vendor_device, subsystem;
    char bdf[32];
} pci_info_t;
typedef struct { unsigned int gpu, memory; } utilization_t;
_Static_assert(sizeof(pci_info_t) == 68, "Unexpected nvmlPciInfo_t layout");

static int pci_matches(const live_gpu_ctx_t *c, const pci_info_t *pci) {
    char long_id[32];
    snprintf(long_id, sizeof(long_id), "0000%s", c->bdf);
    return memchr(pci->bdf, 0, sizeof(pci->bdf)) &&
           (!strcasecmp(pci->bdf, long_id) || !strcasecmp(pci->bdf, c->bdf)) &&
           pci->vendor_device == (((unsigned)c->pci_did << 16) | c->pci_vid) &&
           pci->subsystem == (((unsigned)c->subsys_did << 16) | c->subsys_vid);
}

/* Linux x86_64 uses the same representation for object and function pointers.
 * Copy the POSIX dlsym result without aliasing or a non-C11 pointer cast. */
static void resolve(void *lib, const char *symbol, void *function) {
    _Static_assert(sizeof(void *) == sizeof(void (*)(void)), "Unexpected pointer size");
    void *address = dlsym(lib, symbol);
    memcpy(function, &address, sizeof(address));
}

static void query_uint(void *lib, device_t dev, const char *name, uint32_t *out) {
    int (*get)(device_t, unsigned int *);
    resolve(lib, name, &get);
    unsigned int value;
    if (get && !get(dev, &value)) *out = value;
}

static void query_string(void *lib, device_t dev, const char *name, char *out, size_t size) {
    int (*get)(device_t, char *, unsigned int);
    resolve(lib, name, &get);
    char value[128] = {0};
    if (get && !get(dev, value, sizeof(value)) && value[0] &&
        strnlen(value, sizeof(value)) < size) strcpy(out, value);
}

static void read_telemetry(void *lib, device_t dev, live_gpu_ctx_t *c) {
    int (*driver)(char *, unsigned int);
    resolve(lib, "nvmlSystemGetDriverVersion", &driver);
    int (*clock)(device_t, unsigned int, unsigned int *);
    resolve(lib, "nvmlDeviceGetClockInfo", &clock);
    int (*temp)(device_t, unsigned int, unsigned int *);
    resolve(lib, "nvmlDeviceGetTemperature", &temp);
    int (*util)(device_t, utilization_t *);
    resolve(lib, "nvmlDeviceGetUtilizationRates", &util);
    int (*limits)(device_t, unsigned int *, unsigned int *);
    resolve(lib, "nvmlDeviceGetPowerManagementLimitConstraints", &limits);
    int (*reasons)(device_t, unsigned long long *);
    resolve(lib, "nvmlDeviceGetCurrentClocksEventReasons", &reasons);
    if (!reasons) resolve(lib, "nvmlDeviceGetCurrentClocksThrottleReasons", &reasons);

    unsigned int min, v;
    unsigned long long mask;
    utilization_t data;
    char version[sizeof(c->driver_ver)] = {0};
    if (driver && !driver(version, sizeof(version)) && version[0] && memchr(version, 0, sizeof(version)))
        strcpy(c->driver_ver, version);
    query_string(lib, dev, "nvmlDeviceGetName", c->gpu_name, sizeof(c->gpu_name));
    query_string(lib, dev, "nvmlDeviceGetVbiosVersion", c->vbios_ver, sizeof(c->vbios_ver));
    if (clock && !clock(dev, 0, &v)) c->gfx_mhz = v;
    if (clock && !clock(dev, 2, &v)) c->mem_mhz = v;
    if (temp && !temp(dev, 0, &v)) c->temp_c = v;
    if (util && !util(dev, &data)) c->utilization = data.gpu;
    if (limits && !limits(dev, &min, &v)) c->max_mw = v;
    if (reasons && !reasons(dev, &mask)) c->event_reasons = mask;
    query_uint(lib, dev, "nvmlDeviceGetPowerUsage", &c->power_mw);
    query_uint(lib, dev, "nvmlDeviceGetPowerManagementLimit", &c->limit_mw);
    query_uint(lib, dev, "nvmlDeviceGetPowerManagementDefaultLimit", &c->default_mw);
    query_uint(lib, dev, "nvmlDeviceGetEnforcedPowerLimit", &c->enforced_mw);
    query_uint(lib, dev, "nvmlDeviceGetPerformanceState", &c->pstate);
    uint32_t source = UINT32_MAX;
    query_uint(lib, dev, "nvmlDeviceGetPowerSource", &source);
    if (source == 0) strcpy(c->power_source, "AC");
    if (source == 1) strcpy(c->power_source, "Battery");
    if (source == 2) strcpy(c->power_source, "Undersized");
}

static void load_nvml(live_gpu_ctx_t *c) {
    /* An MPS locality view can return several handles for the same BDF. */
    const char *mps = getenv("NVML_MPS_DEVICE_ENUMERATION");
    if (mps && strcmp(mps, "0")) {
        strcpy(c->status, "Skipped NVML (ambiguous MPS locality view)");
        return;
    }
    void *lib = dlopen(NVML, RTLD_NOW | RTLD_LOCAL);
    if (!lib) { strcpy(c->status, "NVML library unavailable"); return; }
    int (*init)(void);
    resolve(lib, "nvmlInit_v2", &init);
    int (*shutdown)(void);
    resolve(lib, "nvmlShutdown", &shutdown);
    int (*by_bus)(const char *, device_t *);
    resolve(lib, "nvmlDeviceGetHandleByPciBusId_v2", &by_bus);
    int (*info)(device_t, pci_info_t *);
    resolve(lib, "nvmlDeviceGetPciInfo_v3", &info);
    if (!init || !shutdown || !by_bus || !info) {
        strcpy(c->status, "Incompatible NVML library");
        dlclose(lib);
        return;
    }

    device_t dev = NULL;
    pci_info_t pci = {0};
    /* Use lazy v2 after checking for one active NVIDIA display adapter.
     * NO_ATTACH left that device undiscoverable on the Legion R620 driver. */
    int rc = init();
    if (rc == 18) { /* NVML_ERROR_LIB_RM_VERSION_MISMATCH */
        if (c->vbios_override_active) {
            strcpy(c->status, "NVML/driver version mismatch (18) - run nvbios system status / post-install");
        } else {
            strcpy(c->status, "NVML/driver version mismatch (18) - reboot or align NVIDIA driver packages");
        }
    } else if (rc == 9) { /* NVML_ERROR_DRIVER_NOT_LOADED */
        strcpy(c->status, "NVIDIA kernel driver not loaded (9)");
    } else if (rc) {
        snprintf(c->status, sizeof(c->status), "NVML initialization failed (%d)", rc);
    } else {
        rc = by_bus(c->bdf, &dev);
        if (!rc && dev) rc = info(dev, &pci);
        if (rc || !dev) {
            snprintf(c->status, sizeof(c->status), "NVML PCI lookup failed (%d)", rc);
        } else if (!pci_matches(c, &pci)) {
            strcpy(c->status, "NVML PCI identity mismatch");
        } else {
            c->nvml_ok = 1;
            strcpy(c->status, "NVML device verified");
            read_telemetry(lib, dev, c);
        }
        shutdown();
    }
    dlclose(lib);
}

int gather_live_context(live_gpu_ctx_t *c) {
    memset(c, 0, sizeof(*c));
    c->power_mw = c->limit_mw = c->enforced_mw = c->default_mw = c->max_mw = UINT32_MAX;
    c->gfx_mhz = c->mem_mhz = c->temp_c = c->pstate = c->utilization = UINT32_MAX;
    c->event_reasons = UINT64_MAX;
    c->ac_online = mains_online();
    read_attr(DMI, "sys_vendor", c->smbios.sys_manufacturer, sizeof(c->smbios.sys_manufacturer));
    read_attr(DMI, "product_name", c->smbios.sys_product, sizeof(c->smbios.sys_product));
    read_attr(DMI, "bios_vendor", c->smbios.bios_vendor, sizeof(c->smbios.bios_vendor));
    read_attr(DMI, "bios_version", c->smbios.bios_version, sizeof(c->smbios.bios_version));
    clean(c->smbios.sys_manufacturer);
    clean(c->smbios.sys_product);
    clean(c->smbios.bios_vendor);
    clean(c->smbios.bios_version);
    if (!select_gpu(c)) return 0;
    c->is_dell_platform = strcasestr(c->smbios.sys_manufacturer, "Dell") ||
                          strcasestr(c->smbios.sys_manufacturer, "Alienware") ||
                          c->subsys_vid == SUBSYS_VENDOR_DELL;
    c->is_ampere_mobile = is_ampere_mobile_did(c->pci_did);
    c->is_turing_mobile = is_turing_mobile_did(c->pci_did);
    c->is_ada_mobile = is_ada_mobile_did(c->pci_did);
    c->is_supported_mobile = c->is_ampere_mobile || c->is_turing_mobile || c->is_ada_mobile || is_blackwell_mobile_did(c->pci_did);

    char base[96], link[128], target[256];
    snprintf(base, sizeof(base), PCI "/%s", c->bdf);
    snprintf(link, sizeof(link), "%s/driver", base);
    ssize_t n = readlink(link, target, sizeof(target));
    if (n < 0 || (size_t)n == sizeof(target)) {
        strcpy(c->status, "NVIDIA driver not detected");
        return 1;
    }
    target[n] = 0;
    const char *leaf = strrchr(target, '/');
    if (!leaf || strcmp(leaf, "/nvidia")) {
        strcpy(c->status, "NVIDIA driver not bound");
        return 1;
    }
    read_attr(ROOT "/sys/module/nvidia", "version", c->driver_ver, sizeof(c->driver_ver));
    read_vbios_override_status(c);
    read_attr(base, "power/runtime_status", c->runtime_status, sizeof(c->runtime_status));
    clean(c->runtime_status);
    if (!strcmp(c->runtime_status, "active")) {
        read_nvidia_info(c);
        load_nvml(c);
    } else {
        strcpy(c->status, "Skipped NVML and procfs (GPU inactive or runtime state unknown)");
    }
    clean(c->driver_ver);
    clean(c->gpu_name);
    clean(c->vbios_ver);
    return 1;
}
