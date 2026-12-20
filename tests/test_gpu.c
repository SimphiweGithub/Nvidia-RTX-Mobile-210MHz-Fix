#include "linux_gpu.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static int mode(const char *key) { return !strcmp(getenv("MOCK_MODE"), key); }

int main(void) {
    live_gpu_ctx_t c;
    int found = gather_live_context(&c);
    assert(c.status[0]);
    if (mode("empty") || mode("ambiguous") || mode("malformed")) {
        assert(!found && !c.nvml_ok);
        return 0;
    }
    assert(found && !strcmp(c.bdf, "0000:01:00.0"));
    assert(c.pci_vid == 0x10de && c.subsys_vid == 0x17aa && c.subsys_did == 0x3a80);
    assert(!c.is_dell_platform && c.is_supported_mobile == !mode("unsupported"));
    assert(!strcmp(c.smbios.sys_manufacturer, "LENOVO"));
    assert(c.ac_online == (mode("battery") ? 0 : mode("no-ac") ? -1 : 1));
    assert(c.limit_mw == UINT32_MAX); /* intentionally absent symbol */
    if (mode("override") || mode("override-incompatible")) {
        assert(c.vbios_override_active == 1 && c.vbios_override_bytes == 484864);
    } else {
        assert(c.vbios_override_active == 0 && c.vbios_override_bytes == 0);
    }
    if (mode("suspended") || mode("unknown") || mode("unbound")) {
        assert(!c.nvml_ok && !c.gpu_name[0]);
    } else {
        assert(!strcmp(c.vbios_ver, "94.06.13.40.81"));
        assert(!strcmp(c.gpu_name, "GeForce RTX 3060 Laptop GPU"));
        assert(!strcmp(c.driver_ver, "620.73.04"));
    }
    if (mode("ok") || mode("override") || mode("partial") || mode("unsupported") || mode("battery") || mode("no-ac")) {
        assert(c.nvml_ok && c.pstate == 8 && c.utilization == 0);
        assert(c.default_mw == 80000 && c.enforced_mw == 55000 && c.max_mw == 130000);
        assert(c.gfx_mhz == 210 && c.mem_mhz == 405 && c.temp_c == 37);
        assert(c.event_reasons == 4 && c.power_mw == (mode("partial") ? UINT32_MAX : 752670));
        assert(!strcmp(c.power_source, "Undersized"));
    } else {
        assert(!c.nvml_ok && c.utilization == UINT32_MAX && c.power_mw == UINT32_MAX && c.event_reasons == UINT64_MAX);
        if (mode("incompatible")) assert(strstr(c.status, "reboot or align") != NULL);
        if (mode("override-incompatible")) assert(strstr(c.status, "nvbios system status") != NULL);
        if (mode("driver-not-loaded")) assert(strstr(c.status, "driver not loaded (9)") != NULL);
    }
    return 0;
}
