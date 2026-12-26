#ifndef NV_CORE_GPU_IDS_H
#define NV_CORE_GPU_IDS_H

#include <stdint.h>

#define TARGET_VENDOR_NVIDIA 0x10DEu
#define SUBSYS_VENDOR_DELL   0x1028u
#define AMPERE_DEV_MIN       0x2410u
#define AMPERE_DEV_MAX       0x25FFu
#define MAX_REG_VBIOS_SIZE           0x80000u   /* 512 KiB hard driver/GSP registry buffer cap (Turing/Ampere/Ada) */
#define MAX_REG_VBIOS_SIZE_BLACKWELL 0x400000u  /* 4 MiB GSP registry buffer cap (Blackwell GB20x) */
#define NVAPI_VBIOS_MAX_BUF          0xFA000u   /* Max buffer size accepted by NvAPI_GPU_GetVBIOSImage */

typedef enum {
    GPU_FAMILY_UNKNOWN = 0,
    GPU_FAMILY_TURING_MOBILE,
    GPU_FAMILY_AMPERE_MOBILE,
    GPU_FAMILY_ADA_MOBILE,
    GPU_FAMILY_BLACKWELL_MOBILE
} gpu_family_t;

static inline int is_ampere_mobile_did(uint16_t did) {
    return (did >= AMPERE_DEV_MIN && did <= AMPERE_DEV_MAX);
}

static inline int is_turing_mobile_did(uint16_t did) {
    /* Verified Turing Mobile families:
     *   TU104/TU106: RTX 2060/2070/2080/Super Mobile
     *   TU116M/BM:   GTX 1660 Ti Mobile (0x2191, 0x21D1) & GTX 1650 Ti Mobile (0x2192)
     *   TU117M/BM:   GTX 1650 / 1650 Max-Q / 1650 Ti / Refresh Mobile (excludes MX450/MX550) */
    switch (did) {
        case 0x1F91u: case 0x1F92u: case 0x1F94u: case 0x1F95u:
        case 0x1F96u: case 0x1F99u: case 0x1F9Du:
        case 0x1FD9u: case 0x1FDDu:
        case 0x2191u: case 0x2192u: case 0x21D1u:
            return 1;
        default:
            return ((did >= 0x1E90u && did <= 0x1EF7u) ||
                    (did >= 0x1F10u && did <= 0x1F55u));
    }
}

static inline int is_ada_mobile_did(uint16_t did) {
    /* Ada Lovelace Mobile (AD10x):
     *   GeForce:     RTX 4050/4060/4070/4080/4090 Laptop GPU
     *   Workstation: RTX 500/1000/2000/3000/3500/4000/5000 Ada Generation Laptop GPU */
    switch (did) {
        case 0x2717u: case 0x2730u: case 0x2757u: case 0x27A0u:
        case 0x27BAu: case 0x27BBu: case 0x27E0u:
        case 0x2820u: case 0x2838u: case 0x2860u: case 0x28A0u: case 0x28A1u:
        case 0x28B8u: case 0x28B9u: case 0x28BAu: case 0x28BBu:
        case 0x28E0u: case 0x28E1u:
            return 1;
        default:
            return 0;
    }
}

static inline int is_blackwell_mobile_did(uint16_t did) {
    /* Blackwell Mobile (GB20x):
     *   GeForce:     RTX 5050/5060/5070/5070 Ti/5080/5090 Laptop GPU
     *   Workstation: RTX PRO 500/1000/2000/3000/4000/5000 Blackwell Laptop GPU */
    switch (did) {
        case 0x2C18u: case 0x2C19u: case 0x2C38u: case 0x2C39u:
        case 0x2C58u: case 0x2C59u: case 0x2D18u: case 0x2D19u:
        case 0x2D39u: case 0x2D58u: case 0x2D59u: case 0x2D98u:
        case 0x2DB8u: case 0x2DB9u: case 0x2DD8u: case 0x2F18u:
        case 0x2F38u: case 0x2F58u:
            return 1;
        default:
            return 0;
    }
}

static inline uint32_t max_reg_vbios_size_for_did(uint16_t did) {
    return is_blackwell_mobile_did(did) ? MAX_REG_VBIOS_SIZE_BLACKWELL : MAX_REG_VBIOS_SIZE;
}

static inline gpu_family_t classify_mobile_gpu_did(uint16_t vid, uint16_t did) {
    if (vid != TARGET_VENDOR_NVIDIA) return GPU_FAMILY_UNKNOWN;
    if (is_ampere_mobile_did(did))    return GPU_FAMILY_AMPERE_MOBILE;
    if (is_turing_mobile_did(did))    return GPU_FAMILY_TURING_MOBILE;
    if (is_ada_mobile_did(did))       return GPU_FAMILY_ADA_MOBILE;
    if (is_blackwell_mobile_did(did)) return GPU_FAMILY_BLACKWELL_MOBILE;
    return GPU_FAMILY_UNKNOWN;
}

static inline const char *gpu_family_name(gpu_family_t fam) {
    switch (fam) {
        case GPU_FAMILY_TURING_MOBILE:    return "Turing Mobile (TU10x/TU116/TU117)";
        case GPU_FAMILY_AMPERE_MOBILE:    return "Ampere Mobile (GA10x)";
        case GPU_FAMILY_ADA_MOBILE:       return "Ada Lovelace Mobile (AD10x)";
        case GPU_FAMILY_BLACKWELL_MOBILE: return "Blackwell Mobile (GB20x)";
        default:                          return "Unsupported";
    }
}

#endif /* NV_CORE_GPU_IDS_H */
