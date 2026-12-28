#include "vbios.h"
#include "sha256.h"
#include <stdio.h>
#include <stdlib.h>

static int read_rom_image_len(const uint8_t *buf, size_t limit, size_t pos, size_t *out_ilen) {
    if (pos + 0x20u > limit) return 0;
    uint16_t sig = rd_u16(buf + pos);
    if (sig != 0xAA55u && sig != 0x4E56u) return 0;
    uint16_t pcir_rel = rd_u16(buf + pos + 0x18u);
    if (pcir_rel >= 0x200u || pos + (size_t)pcir_rel + 0x18u > limit) return 0;
    if (memcmp(buf + pos + pcir_rel, "PCIR", 4) != 0 &&
        memcmp(buf + pos + pcir_rel, "NPDS", 4) != 0) {
        return 0;
    }
    size_t ilen = (size_t)rd_u16(buf + pos + pcir_rel + 16u) * 512u;
    for (size_t off = pos + pcir_rel; off + 16u <= limit && off < pos + pcir_rel + 0x60u; off += 4u) {
        if (memcmp(buf + off, "NPDE", 4) == 0) {
            uint16_t nblk = rd_u16(buf + off + 8u);
            if (nblk > 0) {
                size_t nlen = (size_t)nblk * 512u;
                if (pos + nlen <= limit) ilen = nlen;
            }
            break;
        }
    }
    if (ilen < 512u || pos + ilen > limit) return 0;
    *out_ilen = ilen;
    return 1;
}

int verify_rom_image_checksums(const uint8_t *buf, size_t len, size_t *out_imgs, size_t *out_ok) {
    if (out_imgs) *out_imgs = 0;
    if (out_ok)   *out_ok = 0;
    if (!buf || len < 512u) return 0;

    size_t pos = 0, imgs = 0, ok = 0;
    while (pos + 0x20u <= len) {
        size_t ilen = 0;
        if (!read_rom_image_len(buf, len, pos, &ilen)) break;
        ++imgs;
        uint32_t acc = 0;
        for (size_t k = pos; k < pos + ilen; ++k) acc += buf[k];
        if ((acc & 0xFFu) == 0u) ++ok;
        pos += ilen;
    }
    if (out_imgs) *out_imgs = imgs;
    if (out_ok)   *out_ok = ok;
    return (imgs > 0 && imgs == ok) ? 1 : 0;
}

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
            r1[0] = 1; r1[1] = out_info->msvdd_ch; wr_i32(r1 + 2, w_ms);
            r2[0] = 1; r2[1] = out_info->nvvdd_ch; wr_i32(r2 + 2, w_nv);
            c0[14] = (uint8_t)s;
            c0[15] = (uint8_t)(s + 2);
        } else {
            int32_t w_nv_only = (nvvdd_pct == 150) ? 6554 : (int32_t)((nvvdd_pct * 4096 + 50) / 100);
            uint8_t *r1 = work + rel_base + (size_t)(s + 1) * rel_sz;
            memset(r1, 0, rel_sz);
            r1[0] = 1; r1[1] = out_info->nvvdd_ch; wr_i32(r1 + 2, w_nv_only);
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
                cr0[0] = 1; cr0[1] = out_info->msvdd_ch; wr_i32(cr0 + 2, 4096);
                cr1[0] = 1; cr1[1] = out_info->nvvdd_ch; wr_i32(cr1 + 2, 4096);
                chip_last = (uint8_t)(cs + 1);
            } else {
                uint8_t *cr0 = work + rel_base + (size_t)cs * rel_sz;
                memset(cr0, 0, rel_sz);
                cr0[0] = 1; cr0[1] = out_info->nvvdd_ch; wr_i32(cr0 + 2, 4096);
            }
            for (size_t i = 0; i < out_info->chip_channel_count; ++i) {
                uint8_t *cc = work + ch_base + (size_t)out_info->chip_channels[i] * ch_sz;
                cc[14] = chip_first;
                cc[15] = chip_last;
                if (out_info->has_c12_rewire && out_info->chip_channels[i] == out_info->c12_sub_ch) {
                    skip_c12_rewire = 1;
                }
            }
            used_chip_live = 1;
        }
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

    /* 2. Rewire derived C12 if present and not kept live by v2.1: C12 = +1.00*mem_sense + 1.00*const_channel */
    if (out_info->has_c12_rewire && !skip_c12_rewire) {
        uint8_t *c12 = work + ch_base + (size_t)out_info->c12_idx * ch_sz;
        uint8_t *r0  = work + rel_base + (size_t)c12[14] * rel_sz;
        uint8_t *r1  = work + rel_base + (size_t)c12[15] * rel_sz;
        r0[1] = out_info->c12_mem_sense;
        wr_i32(r0 + 2, 4096);
        r1[1] = out_info->const_channel;
        wr_i32(r1 + 2, 4096);
    }

    /* 3. Scale curr_corr_slope (+6 dword) from 4096 -> 32 (1/128) on discovered class-5 sense channels */
    for (size_t i = 0; i < out_info->sense_channel_count; ++i) {
        uint8_t *tc = work + ch_base + (size_t)out_info->sense_channels[i] * ch_sz;
        uint32_t slope = rd_u32(tc + 6);
        if (slope != 4096u) {
            free(work);
            snprintf(err, err_sz, "Unexpected curr_corr_slope=%u on class-5 channel %u (expected 4096)",
                     slope, out_info->sense_channels[i]);
            return 0;
        }
        wr_u32(tc + 6, 32u);
    }

    /* 3b. Opt-in only (--mute-hw-threshold): raise HW_THRESHOLD (class=5) policies targeting
     *     muted class-5 INA3221 sense channels (e.g. pol[9]->ch[5] on Ampere/Ada, pol[7]->ch[3]
     *     on Turing) when a degraded shunt falsely trips EXT_POWER_BRAKE (50% NDIV slowdown).
     *     Default (mute_hw_threshold == 0) leaves all HW_THRESHOLD policies untouched. */
    if (mute_hw_threshold) {
        uint8_t b_hs  = work[out_info->budget_offset + 1];
        uint8_t b_rs  = work[out_info->budget_offset + 2];
        uint8_t b_cnt = work[out_info->budget_offset + 3];
        for (uint8_t pi = 0; pi < b_cnt; ++pi) {
            uint8_t *prow = work + out_info->budget_offset + b_hs + (size_t)pi * b_rs;
            if ((prow[0] & 0x0Fu) != 5u) continue;
            uint8_t pch = prow[1];
            int is_broken_sense = 0;
            for (size_t si = 0; si < out_info->sense_channel_count; ++si) {
                if (out_info->sense_channels[si] == pch) {
                    is_broken_sense = 1;
                    break;
                }
            }
            if (!is_broken_sense) continue;
            if (rd_u32(prow + 6)  < 100000u) wr_u32(prow + 6,  100000u);
            if (rd_u32(prow + 10) < 100000u) wr_u32(prow + 10, 100000u);
        }
    }

    /* 4. Trim raw SPI flash dumps (legacy_base > 0) before any >= 64 KiB erased 0xFF gap,
     *    then repair each modified PCI/NPDS image's own tail 8-bit checksum byte. */
    size_t eff_len = (out_info->bank_end > 0 && out_info->bank_end <= src_len) ? out_info->bank_end : src_len;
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

    size_t pos = out_info->legacy_base;
    while (pos + 0x20u <= eff_len) {
        size_t ilen = 0;
        if (!read_rom_image_len(work, eff_len, pos, &ilen)) break;

        int dirty = 0;
        int32_t img_delta = 0;
        uint32_t orig_sum = 0;
        for (size_t k = pos; k < pos + ilen - 1u; ++k) {
            if (work[k] != src[k]) dirty = 1;
            img_delta += (int32_t)work[k] - (int32_t)src[k];
            orig_sum += src[k];
        }
        orig_sum += src[pos + ilen - 1u];

        if (dirty) {
            work[pos + ilen - 1u] = (uint8_t)(((int32_t)src[pos + ilen - 1u] - img_delta) & 0xFF);
            if ((orig_sum & 0xFFu) == 0u) {
                uint32_t new_sum = 0;
                for (size_t k = pos; k < pos + ilen; ++k) new_sum += work[k];
                if ((new_sum & 0xFFu) != 0u) {
                    free(work);
                    snprintf(err, err_sz, "Image checksum repair failed at 0x%zx", pos);
                    return 0;
                }
            }
        }
        pos += ilen;
    }

    int uncovered_dirty = 0;
    for (size_t k = pos; k < eff_len; ++k) {
        if (work[k] != src[k]) { uncovered_dirty = 1; break; }
    }
    if (uncovered_dirty && eff_len > 0) {
        int32_t delta_sum = 0;
        for (size_t k = 0; k < eff_len - 1u; ++k) {
            delta_sum += (int32_t)work[k] - (int32_t)src[k];
        }
        work[eff_len - 1u] = (uint8_t)(((int32_t)src[eff_len - 1u] - delta_sum) & 0xFF);
    }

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

    /* 6. Universal <= 512 KiB Ada Mobile relocation */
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

int patch_and_relocate_vbios(
    const uint8_t *src, size_t src_len,
    int prefer_live_tgp,
    int msvdd_pct,
    int nvvdd_pct,
    uint8_t **out_buf, size_t *out_len,
    vbios_analysis_t *out_info,
    int *out_used_live_tgp,
    char *err, size_t err_sz
) {
    return patch_and_relocate_vbios_ex(src, src_len, prefer_live_tgp, msvdd_pct, nvvdd_pct,
                                         0, out_buf, out_len, out_info, out_used_live_tgp,
                                         err, err_sz);
}

int dry_run_patch_vbios(
    const uint8_t *src, size_t src_len,
    int prefer_live_tgp,
    int msvdd_pct,
    int nvvdd_pct,
    vbios_dry_run_t *out
) {
    memset(out, 0, sizeof(*out));
    uint8_t *patched = NULL;
    size_t patched_len = 0;
    vbios_analysis_t info, post;
    int used_live = 0;
    char err[256] = {0};

    if (!patch_and_relocate_vbios(src, src_len, prefer_live_tgp, msvdd_pct, nvvdd_pct,
                                  &patched, &patched_len, &info, &used_live, err, sizeof(err))) {
        snprintf(out->err, sizeof(out->err), "%s", err);
        return 0;
    }
    if (!verify_rom_image_checksums(patched, patched_len, &out->images_checked, &out->images_ok)) {
        snprintf(out->err, sizeof(out->err), "Post-patch checksum verification failed (%zu/%zu images OK)",
                 out->images_ok, out->images_checked);
        free(patched);
        return 0;
    }
    if (!analyze_vbios(patched, patched_len, &post, err, sizeof(err)) || post.already_patched == 0) {
        snprintf(out->err, sizeof(out->err), "Post-patch re-analysis failed (%.200s)",
                 err[0] ? err : "not detected as patched");
        free(patched);
        return 0;
    }

    sha256_hex(patched, patched_len, out->patched_sha256);
    out->ok             = 1;
    out->patched_len    = patched_len;
    out->used_live_tgp  = used_live;
    out->used_ada_reloc = (is_ada_mobile_did(info.pci_device) && src_len - info.legacy_base - info.efi_gap + info.legacy_len != patched_len) ? 1 : 0;
    free(patched);
    return 1;
}

int verify_gsp_override_payload(
    const uint8_t *data, size_t size,
    uint16_t expected_vid, uint16_t expected_did,
    size_t *out_legacy_offset,
    char *err, size_t err_sz
) {
    if (out_legacy_offset) *out_legacy_offset = 0;
    if (!data || size < 0x200u || size > MAX_REG_VBIOS_SIZE) {
        if (err && err_sz) {
            snprintf(err, err_sz, "Payload size %zu bytes outside 512 B..%u B GSP limit",
                     size, MAX_REG_VBIOS_SIZE);
        }
        return 0;
    }
    size_t found = 0, selected = 0;
    for (size_t off = 0; off + 0x200u <= size; off += 0x200u) {
        if (data[off] != 0x55u || data[off + 1] != 0xAAu) continue;
        uint16_t rel = rd_u16(data + off + 0x18u);
        if (rel > size - off - 0x18u) continue;
        size_t pcir = off + rel;
        if (memcmp(data + pcir, "PCIR", 4) != 0 || data[pcir + 0x14u] != 0x00u) continue;
        uint16_t vid = rd_u16(data + pcir + 4u);
        uint16_t did = rd_u16(data + pcir + 6u);
        size_t img_len = (size_t)rd_u16(data + pcir + 0x10u) * 512u;
        if (vid != expected_vid || did != expected_did) {
            if (err && err_sz) {
                snprintf(err, err_sz, "Legacy image PCI ID %04X:%04X does not match %04X:%04X",
                         vid, did, expected_vid, expected_did);
            }
            return 0;
        }
        if (img_len == 0 || img_len > size - off || rel > img_len || img_len - rel < 0x18u) {
            if (err && err_sz) snprintf(err, err_sz, "Invalid legacy image length at 0x%zx", off);
            return 0;
        }
        uint32_t sum = 0;
        for (size_t j = 0; j < img_len; ++j) sum += data[off + j];
        if ((sum & 0xFFu) != 0u) {
            if (err && err_sz) snprintf(err, err_sz, "Legacy image checksum failed at 0x%zx", off);
            return 0;
        }
        selected = off;
        if (++found > 1u) {
            if (err && err_sz) snprintf(err, err_sz, "Payload contains multiple legacy PCI images (expected exactly 1)");
            return 0;
        }
    }
    if (found != 1u) {
        if (err && err_sz) snprintf(err, err_sz, "Payload contains no valid legacy PCI image");
        return 0;
    }
    if (out_legacy_offset) *out_legacy_offset = selected;
    return 1;
}
