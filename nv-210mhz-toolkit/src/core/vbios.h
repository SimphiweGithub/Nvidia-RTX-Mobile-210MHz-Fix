#ifndef NV_CORE_VBIOS_H
#define NV_CORE_VBIOS_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "gpu_ids.h"

static inline uint16_t rd_u16(const uint8_t *p) {
    uint16_t v;
    memcpy(&v, p, 2);
    return v;
}
static inline uint32_t rd_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}
static inline int32_t rd_i32(const uint8_t *p) {
    int32_t v;
    memcpy(&v, p, 4);
    return v;
}
static inline void wr_u16(uint8_t *p, uint16_t v) {
    memcpy(p, &v, 2);
}
static inline void wr_u32(uint8_t *p, uint32_t v) {
    memcpy(p, &v, 4);
}
static inline void wr_i32(uint8_t *p, int32_t v) {
    memcpy(p, &v, 4);
}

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
    size_t sensors_offset;
    int sensors_verified;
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
    uint8_t msvdd_dev_idx;
    uint8_t msvdd_dev_type;
    uint8_t nvvdd_dev_idx;
    uint8_t nvvdd_dev_type;
    int free_rel_start;
    int free_rel_count;
    int has_chip_live_slots;
    int already_patched; /* 0 = stock, 1 = v1 static-6W, 2 = v2 live-NVVDD TGP */
} vbios_analysis_t;

typedef struct {
    int ok;
    size_t patched_len;
    char patched_sha256[65];
    int used_live_tgp;
    int used_ada_reloc;
    size_t images_checked;
    size_t images_ok;
    char err[256];
} vbios_dry_run_t;

int analyze_vbios(const uint8_t *rom, size_t rom_len, vbios_analysis_t *out, char *err, size_t err_sz);
int verify_rom_image_checksums(const uint8_t *buf, size_t len, size_t *out_imgs, size_t *out_ok);
int relocate_ada_mobile_to_512k(
    const uint8_t *raw, size_t raw_len,
    const vbios_analysis_t *info,
    uint8_t **out_buf, size_t *out_len,
    char *err, size_t err_sz
);
int patch_and_relocate_vbios_ex(
    const uint8_t *src, size_t src_len,
    int prefer_live_tgp,
    int msvdd_pct,
    int nvvdd_pct,
    int mute_hw_threshold,
    uint8_t **out_buf, size_t *out_len,
    vbios_analysis_t *out_info,
    int *out_used_live_tgp,
    char *err, size_t err_sz
);
int patch_and_relocate_vbios(
    const uint8_t *src, size_t src_len,
    int prefer_live_tgp,
    int msvdd_pct,
    int nvvdd_pct,
    uint8_t **out_buf, size_t *out_len,
    vbios_analysis_t *out_info,
    int *out_used_live_tgp,
    char *err, size_t err_sz
);
int dry_run_patch_vbios(
    const uint8_t *src, size_t src_len,
    int prefer_live_tgp,
    int msvdd_pct,
    int nvvdd_pct,
    vbios_dry_run_t *out
);
int verify_gsp_override_payload(
    const uint8_t *data, size_t size,
    uint16_t expected_vid, uint16_t expected_did,
    size_t *out_legacy_offset,
    char *err, size_t err_sz
);

#endif /* NV_CORE_VBIOS_H */
