#include "vbios.h"
#include <stdio.h>

static int is_zero_rel(const uint8_t *p, uint8_t rel_sz) {
    for (uint8_t i = 0; i < rel_sz; ++i) {
        if (p[i] != 0) return 0;
    }
    return 1;
}

static size_t translate_bit_ptr(const vbios_analysis_t *a, uint32_t logical) {
    return a->legacy_base + (size_t)logical + ((size_t)logical > a->legacy_len ? a->efi_gap : 0u);
}

int analyze_vbios(const uint8_t *rom, size_t rom_len, vbios_analysis_t *out, char *err, size_t err_sz) {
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

    uint32_t ptr_sensors = rd_u32(rom + p_tok_off + 0x28);
    uint32_t ptr_budget  = rd_u32(rom + p_tok_off + 0x2C);
    uint32_t ptr_topo    = rd_u32(rom + p_tok_off + 0x3C);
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

    /* Validate optional Power Sensors Table (BIT[P]+0x28, v0x20 Turing/Ampere/Ada or v0x30 Blackwell) */
    uint8_t s_ver = 0, s_hs = 0, s_esz = 0, s_cnt = 0;
    size_t sensors_off = 0;
    if (ptr_sensors) {
        size_t soff = translate_bit_ptr(out, ptr_sensors);
        if (soff + 4u <= rom_len && (rom[soff] == 0x20u || rom[soff] == 0x30u) &&
            rom[soff + 1u] >= 4u && rom[soff + 2u] >= 1u &&
            soff + rom[soff + 1u] + (size_t)rom[soff + 2u] * rom[soff + 3u] <= rom_len) {
            sensors_off = soff;
            s_ver = rom[soff];
            s_hs  = rom[soff + 1u];
            s_esz = rom[soff + 2u];
            s_cnt = rom[soff + 3u];
            out->sensors_offset   = soff;
            out->sensors_verified = 1;
        }
    }

    /* Validate Power Budget / Policy table (v0x30 Turing/Ampere/Ada or v0x40 Blackwell) */
    uint8_t b_ver = rom[out->budget_offset + 0];
    uint8_t b_hs  = rom[out->budget_offset + 1];
    uint8_t b_rs  = rom[out->budget_offset + 2];
    uint8_t b_cnt = rom[out->budget_offset + 3];
    if (b_ver == 0x30) {
        if (b_hs < 14 || b_rs < 14 ||
            out->budget_offset + b_hs + (size_t)b_rs * b_cnt > rom_len) {
            snprintf(err, err_sz, "Unsupported Power Budget table (ver=0x%02X hs=%u rs=%u)", b_ver, b_hs, b_cnt);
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
    } else if (b_ver == 0x40) {
        if (b_hs < 24 || b_rs < 25 ||
            out->budget_offset + b_hs + (size_t)b_rs * b_cnt > rom_len) {
            snprintf(err, err_sz, "Unsupported Blackwell Power Policy v0x40 (hs=%u rs=%u)", b_hs, b_rs);
            return 0;
        }
        uint8_t tgp_idx = rom[out->budget_offset + 23];
        if (tgp_idx >= b_cnt) {
            snprintf(err, err_sz, "Blackwell TGP policy row index %u out of range (%u)", tgp_idx, b_cnt);
            return 0;
        }
        const uint8_t *tgp_row = rom + out->budget_offset + b_hs + (size_t)tgp_idx * b_rs;
        if ((tgp_row[0] & 0x0Fu) != 1) {
            snprintf(err, err_sz, "Blackwell TGP policy row %u has unexpected type (0x%02X)", tgp_idx, tgp_row[0]);
            return 0;
        }
        out->tgp_row      = tgp_idx;
        out->tgp_channel  = tgp_row[5];
        out->tgp_min_mw   = rd_u32(tgp_row + 13);
        out->tgp_rated_mw = rd_u32(tgp_row + 17);
        out->tgp_max_mw   = rd_u32(tgp_row + 21);
    } else {
        snprintf(err, err_sz, "Unsupported Power Budget table (ver=0x%02X hs=%u rs=%u)", b_ver, b_hs, b_rs);
        return 0;
    }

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
        if (rf > rl || rl >= rel_cnt) {
            snprintf(err, err_sz, "Invalid class-2 channel %u relationship range [%u..%u]", ch, rf, rl);
            return 0;
        }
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

    /* Check if C12 (or another class-2 channel referencing TGP channel +4096 and a sum channel -4096,
     * in either relationship order — Ampere uses (+TGP, -sub) while Ada uses (-sub, +TGP)) exists */
    for (uint8_t ch = 0; ch < ch_cnt; ++ch) {
        const uint8_t *rec = rom + ch_base + (size_t)ch * ch_sz;
        if (ch == out->tgp_channel || rec[0] != 2) continue;
        uint8_t rf = rec[14], rl = rec[15];
        if ((uint8_t)(rf + 1u) != rl || rl >= rel_cnt) continue;
        const uint8_t *r0 = rom + rel_base + (size_t)rf * rel_sz;
        const uint8_t *r1 = rom + rel_base + (size_t)rl * rel_sz;
        if (r0[0] != 1 || r1[0] != 1) continue;
        uint8_t sub_ch = 0xFFu;
        if (r0[1] == out->tgp_channel && rd_i32(r0 + 2) == 4096 &&
            r1[1] < ch_cnt && rd_i32(r1 + 2) == -4096) {
            sub_ch = r1[1];
        } else if (r1[1] == out->tgp_channel && rd_i32(r1 + 2) == 4096 &&
                   r0[1] < ch_cnt && rd_i32(r0 + 2) == -4096) {
            sub_ch = r0[1];
        }
        if (sub_ch != 0xFFu) {
            const uint8_t *sub = rom + ch_base + (size_t)sub_ch * ch_sz;
            if (sub[0] == 2 && sub[14] <= sub[15] && sub[15] < rel_cnt) {
                for (uint8_t sr = sub[14]; sr <= sub[15]; ++sr) {
                    const uint8_t *srel = rom + rel_base + (size_t)sr * rel_sz;
                    if (srel[0] == 1 && rd_i32(srel + 2) < 0 && srel[1] < ch_cnt &&
                        rom[ch_base + (size_t)srel[1] * ch_sz] == 5) {
                        out->has_c12_rewire = 1;
                        out->c12_idx        = ch;
                        out->c12_mem_sense  = srel[1];
                        out->c12_sub_ch     = sub_ch;
                        break;
                    }
                }
            }
        }
    }

    /* Discover GPU Chip Power class-2 channels (ch[1]/ch[11] on Ampere/Ada, ch[4]/ch[5] on Blackwell)
     * summing class-5 +4096 and -4096 in either relationship order */
    for (uint8_t ch = 0; ch < ch_cnt; ++ch) {
        if (ch == out->tgp_channel || (out->has_c12_rewire && ch == out->c12_idx)) continue;
        const uint8_t *rec = rom + ch_base + (size_t)ch * ch_sz;
        if (rec[0] != 2) continue;
        uint8_t rf = rec[14], rl = rec[15];
        if ((uint8_t)(rf + 1u) != rl || rl >= rel_cnt) continue;
        const uint8_t *r0 = rom + rel_base + (size_t)rf * rel_sz;
        const uint8_t *r1 = rom + rel_base + (size_t)rl * rel_sz;
        int32_t w0 = rd_i32(r0 + 2), w1 = rd_i32(r1 + 2);
        if (r0[0] == 1 && r1[0] == 1 && r0[1] < ch_cnt && r1[1] < ch_cnt &&
            ((w0 == 4096 && w1 == -4096) || (w0 == -4096 && w1 == 4096)) &&
            rom[ch_base + (size_t)r0[1] * ch_sz] == 5 &&
            rom[ch_base + (size_t)r1[1] * ch_sz] == 5) {
            if (out->chip_channel_count < 4) {
                out->chip_channels[out->chip_channel_count++] = ch;
            }
        }
    }

    /* Discover live on-die/VRM silicon sensors (class=1, rail=0x01: MSVDD + NVVDD),
     * cross-checking against Power Sensors Table (dev_type != disabled/INA219/INA3221).
     * Ampere: slope=4096 MSVDD (ch[18]), slope=16384 NVVDD (ch[19]).
     * Ada:    slope=4096 for both MSVDD (ch[18], dev[5]) and NVVDD (ch[19], dev[6]).
     * Blackwell (Sensors v0x30): NVVDD comes FIRST (dev[9], bytes[5..6]=14 02),
     *   MSVDD comes SECOND (dev[10], bytes[5..6]=07 04); classify by sensor signature!
     * Turing: single slope=4096 channel (ch[19], dev[6]) promoted to NVVDD below. */
    for (uint8_t ch = 0; ch < ch_cnt; ++ch) {
        const uint8_t *rec = rom + ch_base + (size_t)ch * ch_sz;
        if (rec[0] == 1 && rec[1] == 0x01) {
            uint8_t dev_idx  = rec[14];
            uint8_t dev_type = 0xFFu;
            const uint8_t *dev_rec = NULL;
            if (out->sensors_verified) {
                if (dev_idx >= s_cnt) continue;
                dev_rec  = rom + sensors_off + s_hs + (size_t)dev_idx * s_esz;
                dev_type = dev_rec[0];
                if (dev_type == 0x00u || dev_type == 0x01u || dev_type == 0x03u) continue;
            }
            int32_t slope = rd_i32(rec + 6);
            if (s_ver == 0x30u && dev_rec && s_esz >= 7u && slope == 4096) {
                if (dev_rec[5] == 0x14u && dev_rec[6] == 0x02u && !out->has_live_nvvdd) {
                    out->has_live_nvvdd = 1;
                    out->nvvdd_ch       = ch;
                    out->nvvdd_slope    = slope;
                    out->nvvdd_dev_idx  = dev_idx;
                    out->nvvdd_dev_type = dev_type;
                    continue;
                } else if (dev_rec[5] == 0x07u && dev_rec[6] == 0x04u && !out->has_msvdd) {
                    out->has_msvdd      = 1;
                    out->msvdd_ch       = ch;
                    out->msvdd_slope    = slope;
                    out->msvdd_dev_idx  = dev_idx;
                    out->msvdd_dev_type = dev_type;
                    continue;
                }
            }
            if (slope == 4096 && !out->has_msvdd) {
                out->has_msvdd      = 1;
                out->msvdd_ch       = ch;
                out->msvdd_slope    = slope;
                out->msvdd_dev_idx  = dev_idx;
                out->msvdd_dev_type = dev_type;
            } else if ((slope > 4096 && (!out->has_live_nvvdd || slope > out->nvvdd_slope)) ||
                       (slope == 4096 && out->has_msvdd && !out->has_live_nvvdd)) {
                out->has_live_nvvdd = 1;
                out->nvvdd_ch       = ch;
                out->nvvdd_slope    = slope;
                out->nvvdd_dev_idx  = dev_idx;
                out->nvvdd_dev_type = dev_type;
            }
        }
    }
    if (!out->has_live_nvvdd && out->has_msvdd) {
        out->has_live_nvvdd = 1;
        out->nvvdd_ch       = out->msvdd_ch;
        out->nvvdd_slope    = out->msvdd_slope;
        out->nvvdd_dev_idx  = out->msvdd_dev_idx;
        out->nvvdd_dev_type = out->msvdd_dev_type;
        out->has_msvdd      = 0;
        out->msvdd_ch       = 0;
        out->msvdd_slope    = 0;
        out->msvdd_dev_idx  = 0;
        out->msvdd_dev_type = 0;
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
