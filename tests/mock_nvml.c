/* Test-only NVML ABI. The real PCI and telemetry checks live in linux_gpu.c. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int initialized;
static int mode(const char *key) { return !strcmp(getenv("MOCK_MODE"), key); }

int nvmlInit_v2(void) {
    assert(!initialized);
    assert(!mode("suspended") && !mode("unknown") && !mode("unbound"));
    if (mode("incompatible") || mode("override-incompatible")) return 18;
    if (mode("driver-not-loaded")) return 9;
    initialized = 1;
    return 0;
}
#ifndef INCOMPLETE
int nvmlShutdown(void) { assert(initialized); initialized = 0; return 0; }
#endif
__attribute__((destructor)) static void unloaded(void) { assert(!initialized); }

int nvmlDeviceGetHandleByPciBusId_v2(const char *bus, void **handle) {
    assert(initialized && !strcmp(bus, "0000:01:00.0"));
    *handle = &initialized;
    return mode("permission") ? 4 : 0;
}
typedef struct {
    char legacy[16];
    unsigned int domain, bus, device, id, subsystem;
    char bdf[32];
} mock_pci_t;
int nvmlDeviceGetPciInfo_v3(void *handle, mock_pci_t *info) {
    assert(handle == &initialized);
    info->bus = 1;
    strcpy(info->bdf, mode("wrong-bdf") ? "00000000:01:00.1" : "00000000:01:00.0");
    info->id = mode("unsupported") ? 0x123410de : 0x256010de;
    info->subsystem = mode("wrong-subsystem") ? 0xdead17aa : 0x3a8017aa;
    return 0;
}
int nvmlDeviceGetPowerUsage(void *handle, unsigned int *out) {
    assert(handle == &initialized && !mode("wrong-bdf") && !mode("wrong-subsystem"));
    *out = 752670;
    return mode("partial") ? 3 : 0;
}
int nvmlDeviceGetClockInfo(void *handle, unsigned int clock, unsigned int *out) {
    assert(handle == &initialized);
    *out = clock == 0 ? 210 : 405;
    return 0;
}
int nvmlDeviceGetTemperature(void *handle, unsigned int sensor, unsigned int *out) {
    assert(handle == &initialized && sensor == 0);
    *out = 37;
    return 0;
}
int nvmlDeviceGetCurrentClocksEventReasons(void *handle, unsigned long long *out) {
    assert(handle == &initialized);
    *out = 4;
    return 0;
}
int nvmlDeviceGetPowerSource(void *handle, unsigned int *source) {
    assert(handle == &initialized);
    *source = 2;
    return 0;
}
int nvmlDeviceGetPowerManagementLimitConstraints(void *handle, unsigned int *min, unsigned int *max) {
    assert(handle == &initialized);
    *min = 1000;
    *max = 130000;
    return 0;
}
int nvmlDeviceGetPowerManagementDefaultLimit(void *handle, unsigned int *out) {
    assert(handle == &initialized);
    *out = 80000;
    return 0;
}
int nvmlDeviceGetEnforcedPowerLimit(void *handle, unsigned int *out) {
    assert(handle == &initialized);
    *out = 55000;
    return 0;
}
int nvmlDeviceGetPerformanceState(void *handle, unsigned int *out) {
    assert(handle == &initialized);
    *out = 8;
    return 0;
}
typedef struct { unsigned int gpu, memory; } mock_util_t;
int nvmlDeviceGetUtilizationRates(void *handle, mock_util_t *rates) {
    assert(handle == &initialized);
    rates->gpu = 0;
    rates->memory = 100;
    return 0;
}
