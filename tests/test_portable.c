#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "sha256.h"
#include "vbios.h"
#include "thermal_guard.h"

static int parse(const uint8_t *data, size_t size, vbios_analysis_t *a) {
    char error[256] = "";
    int ok = analyze_vbios(data, size, a, error, sizeof(error));
    assert(ok || error[0]);
    return ok;
}

static void repair_rom_checksums(uint8_t *buf, size_t len) {
    size_t pos = 0;
    while (pos + 0x20u <= len) {
        uint16_t sig = rd_u16(buf + pos);
        if (sig != 0xAA55u && sig != 0x4E56u) break;
        uint16_t pcir = rd_u16(buf + pos + 0x18u);
        if (pcir >= 0x200u || pos + pcir + 0x18u > len) break;
        size_t ilen = (size_t)rd_u16(buf + pos + pcir + 16u) * 512u;
        for (size_t o = pos + pcir; o + 16u <= len && o < pos + pcir + 0x60u; o += 4u) {
            if (memcmp(buf + o, "NPDE", 4) == 0) {
                uint16_t nb = rd_u16(buf + o + 8u);
                if (nb > 0 && pos + (size_t)nb * 512u <= len) ilen = (size_t)nb * 512u;
                break;
            }
        }
        if (ilen < 512u || pos + ilen > len) break;
        uint32_t s = 0;
        for (size_t k = pos; k < pos + ilen - 1u; ++k) s += buf[k];
        buf[pos + ilen - 1u] = (uint8_t)((0x100u - (s & 0xFFu)) & 0xFFu);
        pos += ilen;
    }
}

int main(void) {
    int streak = 0;
    for (int i = 0; i < 4; i++) assert(!guard_triggered(&streak, 87));
    assert(!guard_triggered(&streak, 86));
    for (int i = 0; i < 4; i++) assert(!guard_triggered(&streak, 88));
    assert(!guard_triggered(&streak, UINT32_MAX));
    assert(guard_triggered(&streak, 87));
    char hash[65];
    sha256_hex("abc", 3, hash);
    assert(!strcmp(hash, "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD"));
    assert(is_ampere_mobile_did(0x2560) && !is_ampere_mobile_did(0x2600));
    assert(is_turing_mobile_did(0x2191) && is_turing_mobile_did(0x1F9D) && !is_turing_mobile_did(0x2560));
    assert(is_ada_mobile_did(0x28A1) && is_ada_mobile_did(0x2820) && is_ada_mobile_did(0x2730) && is_ada_mobile_did(0x27BA) && !is_ada_mobile_did(0x2560));
    assert(is_blackwell_mobile_did(0x2C58) && is_blackwell_mobile_did(0x2D18) && is_blackwell_mobile_did(0x2F18) && !is_blackwell_mobile_did(0x2820));
    assert(max_reg_vbios_size_for_did(0x2C58) == MAX_REG_VBIOS_SIZE_BLACKWELL);
    assert(max_reg_vbios_size_for_did(0x2820) == MAX_REG_VBIOS_SIZE);
    size_t n = 609792;
    uint8_t *data = malloc(n * 3);
    FILE *file = fopen("evidence/runs/nvapi-running-vbios-20261109.bin", "rb");
    assert(data && file && fread(data, 1, n, file) == n && fgetc(file) == EOF);
    fclose(file);
    sha256_hex(data, n, hash);
    assert(!strcmp(hash, "34C6676BECEF4CED24308274E4537F59B5CF0E23B64659BCE6F07325DEBEA3AE"));
    vbios_analysis_t a;
    assert(parse(data, n, &a));
    assert(a.pci_device == 0x2520 && a.pci_vendor == 0x10de);
    assert(a.legacy_len == 65024 && a.efi_gap == 93184 && !a.dual_bank);
    assert(a.tgp_rated_mw == 115000 && a.tgp_max_mw == 140000 && a.tgp_row == 2);
    assert(a.has_live_nvvdd && a.has_msvdd && !a.already_patched);
    size_t topo = a.topo_offset;
    assert(!parse(NULL, 0, &a) && !parse(data, 4095, &a));
    assert(!parse(data, topo + 5, &a));
    data[201] ^= 1;
    assert(!parse(data, n, &a));
    data[201] ^= 1;
    memcpy(data+n, data, n);
    memcpy(data+2*n, data, n);
    assert(parse(data, 2*n, &a) && a.dual_bank && a.bank_end == n);
    assert(!parse(data, 3*n, &a));
    /* A second legacy image cannot supply missing first-bank tables. */
    memcpy(data + 204800, data + 2*n, n);
    assert(!parse(data, n + 204800, &a));
    memcpy(data, data + 2*n, n);
    size_t pair = topo + 6 + 26 + 14;
    data[pair] = 255;
    data[pair+1] = 0;
    assert(!parse(data, n, &a));
    memcpy(data, data + 2*n, n);
    /* Seeded truncation and mutation sweep over topology records. */
    for (size_t i = 0; i < 2400; i++) {
        size_t pos = topo + i;
        data[pos] ^= 0xff;
        (void)parse(data, i % 2 ? n : pos + 1, &a);
        data[pos] ^= 0xff;
    }
    assert(parse(data, n, &a));

    /* Verify exact byte-for-byte parity with upstream Windows build.ps1 golden hashes. */
    uint8_t *out = NULL;
    size_t out_len = 0, legacy_off = 99;
    int used_live = 0;
    char err[256] = "";
    assert(patch_and_relocate_vbios(data, n, 1, 125, 150, &out, &out_len, &a, &used_live, err, sizeof(err)));
    assert(out && out_len == 516608 && used_live == 2);
    sha256_hex(out, out_len, hash);
    assert(!strcmp(hash, "E9D259D4A047649CDE378DAB26723959CCFF398660406159B31BCEABEB7B6D9F"));
    assert(verify_gsp_override_payload(out, out_len, 0x10de, 0x2520, &legacy_off, err, sizeof(err)));
    assert(legacy_off == 0);
    assert(!verify_gsp_override_payload(out, out_len, 0x10de, 0x2560, &legacy_off, err, sizeof(err)));
    assert(parse(out, out_len, &a) && a.already_patched == 2);
    /* Already-patched input must be refused. */
    uint8_t *again = NULL;
    size_t again_len = 0;
    assert(!patch_and_relocate_vbios(out, out_len, 1, 125, 150, &again, &again_len, &a, &used_live, err, sizeof(err)));
    assert(again == NULL && again_len == 0);
    /* Corrupted checksum in patched payload must fail GSP check. */
    out[201] ^= 1;
    assert(!verify_gsp_override_payload(out, out_len, 0x10de, 0x2520, &legacy_off, err, sizeof(err)));
    out[201] ^= 1;
    free(out);
    out = NULL;

    /* Static-6W fallback matches upstream v1 golden hash byte-for-byte. */
    assert(patch_and_relocate_vbios(data, n, 0, 125, 150, &out, &out_len, &a, &used_live, err, sizeof(err)));
    assert(out && out_len == 516608 && used_live == 0);
    sha256_hex(out, out_len, hash);
    assert(!strcmp(hash, "8BCEBB313011F95CF879751BF11685E58495CE02C2A7D3F946CD60B5C4754153"));
    assert(verify_gsp_override_payload(out, out_len, 0x10de, 0x2520, &legacy_off, err, sizeof(err)));
    assert(parse(out, out_len, &a) && a.already_patched == 1);
    free(out);
    out = NULL;

    /* Custom weights produce a distinct valid payload. */
    assert(patch_and_relocate_vbios(data, n, 1, 100, 140, &out, &out_len, &a, &used_live, err, sizeof(err)));
    assert(out && out_len == 516608 && used_live == 2);
    sha256_hex(out, out_len, hash);
    assert(strcmp(hash, "E9D259D4A047649CDE378DAB26723959CCFF398660406159B31BCEABEB7B6D9F") != 0);
    assert(verify_gsp_override_payload(out, out_len, 0x10de, 0x2520, &legacy_off, err, sizeof(err)));
    assert(parse(out, out_len, &a) && a.already_patched == 2);
    free(out);
    out = NULL;

    /* Dual-bank input trims Bank 1 and matches the exact single-bank v2 golden hash. */
    memcpy(data + n, data, n);
    assert(patch_and_relocate_vbios(data, 2 * n, 1, 125, 150, &out, &out_len, &a, &used_live, err, sizeof(err)));
    assert(out && out_len == 516608 && a.dual_bank);
    sha256_hex(out, out_len, hash);
    assert(!strcmp(hash, "E9D259D4A047649CDE378DAB26723959CCFF398660406159B31BCEABEB7B6D9F"));
    free(out);
    out = NULL;

    /* Ada-style dual-rail + reversed ch[12] + extra class-5 ch[27] full invariant test. */
    {
        uint8_t *ada_sim = malloc(n);
        assert(ada_sim);
        memcpy(ada_sim, data, n);
        vbios_analysis_t orig_a;
        assert(parse(ada_sim, n, &orig_a) && orig_a.has_msvdd && orig_a.has_live_nvvdd && orig_a.has_c12_rewire);
        uint8_t t_hs   = ada_sim[orig_a.topo_offset + 1];
        uint8_t ch_sz  = ada_sim[orig_a.topo_offset + 2];
        uint8_t ch_cnt = ada_sim[orig_a.topo_offset + 3];
        uint8_t rel_sz = ada_sim[orig_a.topo_offset + 4];
        size_t ch_base  = orig_a.topo_offset + t_hs;
        size_t rel_base = ch_base + (size_t)ch_sz * ch_cnt;
        /* 1) Mutate ch[19] slope from Ampere 16384 -> Ada 4096 */
        size_t nv_off = ch_base + (size_t)orig_a.nvvdd_ch * ch_sz;
        wr_i32(ada_sim + nv_off + 6, 4096);
        /* 2) Reverse ch[12] relationship order: (-sub, +TGP) as on Ada */
        const uint8_t *c12_rec = ada_sim + ch_base + (size_t)orig_a.c12_idx * ch_sz;
        uint8_t *cr0 = ada_sim + rel_base + (size_t)c12_rec[14] * rel_sz;
        uint8_t *cr1 = ada_sim + rel_base + (size_t)c12_rec[15] * rel_sz;
        uint8_t tmp_rel[64];
        assert(rel_sz <= sizeof(tmp_rel));
        memcpy(tmp_rel, cr0, rel_sz);
        memcpy(cr0, cr1, rel_sz);
        memcpy(cr1, tmp_rel, rel_sz);
        /* 3) Add an extra unreferenced class-5 channel at ch[27] (as on RTX 4050/4060) */
        assert(ch_cnt > 27 && ada_sim[ch_base + 27u * ch_sz] == 0);
        memcpy(ada_sim + ch_base + 27u * ch_sz, ada_sim + ch_base + 3u * ch_sz, ch_sz);
        repair_rom_checksums(ada_sim, n);

        vbios_analysis_t ada_a;
        assert(parse(ada_sim, n, &ada_a));
        assert(ada_a.has_msvdd && ada_a.msvdd_ch == orig_a.msvdd_ch && ada_a.msvdd_slope == 4096);
        assert(ada_a.has_live_nvvdd && ada_a.nvvdd_ch == orig_a.nvvdd_ch && ada_a.nvvdd_slope == 4096);
        assert(ada_a.has_c12_rewire && ada_a.c12_idx == orig_a.c12_idx);
        assert(ada_a.sense_channel_count == orig_a.sense_channel_count + 1);

        /* Patch v2 live and assert exact wired topology & all class-5 slopes == 32 */
        uint8_t *p_v2 = NULL; size_t p_v2_len = 0; int p_live = 0;
        assert(patch_and_relocate_vbios(ada_sim, n, 1, 125, 150, &p_v2, &p_v2_len, &ada_a, &p_live, err, sizeof(err)));
        assert(p_live == 2 && verify_rom_image_checksums(p_v2, p_v2_len, NULL, NULL));
        vbios_analysis_t post_v2;
        assert(parse(p_v2, p_v2_len, &post_v2) && post_v2.already_patched == 2);
        size_t p_ch_base  = post_v2.topo_offset + p_v2[post_v2.topo_offset + 1];
        size_t p_rel_base = p_ch_base + (size_t)p_v2[post_v2.topo_offset + 2] * p_v2[post_v2.topo_offset + 3];
        uint8_t p_rel_sz  = p_v2[post_v2.topo_offset + 4];
        const uint8_t *p_c0 = p_v2 + p_ch_base + (size_t)post_v2.tgp_channel * ch_sz;
        assert(p_c0[15] == (uint8_t)(p_c0[14] + 2));
        const uint8_t *pr0 = p_v2 + p_rel_base + (size_t)p_c0[14] * p_rel_sz;
        const uint8_t *pr1 = p_v2 + p_rel_base + (size_t)(p_c0[14] + 1) * p_rel_sz;
        const uint8_t *pr2 = p_v2 + p_rel_base + (size_t)(p_c0[14] + 2) * p_rel_sz;
        assert(pr0[1] == post_v2.const_channel && rd_i32(pr0 + 2) == 4096);
        assert(pr1[1] == orig_a.msvdd_ch && rd_i32(pr1 + 2) == 5120);
        assert(pr2[1] == orig_a.nvvdd_ch && rd_i32(pr2 + 2) == 6144);
        assert(rd_i32(p_v2 + p_ch_base + 3u * ch_sz + 6) == 32);
        assert(rd_i32(p_v2 + p_ch_base + 5u * ch_sz + 6) == 32);
        assert(rd_i32(p_v2 + p_ch_base + 27u * ch_sz + 6) == 32);
        free(p_v2);

        /* Patch v1 static fallback and assert reversed ch[12] gets BOTH weights +4096 */
        uint8_t *p_v1 = NULL; size_t p_v1_len = 0;
        assert(patch_and_relocate_vbios(ada_sim, n, 0, 125, 150, &p_v1, &p_v1_len, &ada_a, &p_live, err, sizeof(err)));
        assert(p_live == 0 && verify_rom_image_checksums(p_v1, p_v1_len, NULL, NULL));
        vbios_analysis_t post_v1;
        assert(parse(p_v1, p_v1_len, &post_v1) && post_v1.already_patched == 1);
        size_t v1_ch_base  = post_v1.topo_offset + p_v1[post_v1.topo_offset + 1];
        size_t v1_rel_base = v1_ch_base + (size_t)p_v1[post_v1.topo_offset + 2] * p_v1[post_v1.topo_offset + 3];
        uint8_t v1_rel_sz  = p_v1[post_v1.topo_offset + 4];
        const uint8_t *v1_c12 = p_v1 + v1_ch_base + (size_t)orig_a.c12_idx * ch_sz;
        const uint8_t *vr0 = p_v1 + v1_rel_base + (size_t)v1_c12[14] * v1_rel_sz;
        const uint8_t *vr1 = p_v1 + v1_rel_base + (size_t)v1_c12[15] * v1_rel_sz;
        assert(vr0[1] == orig_a.c12_mem_sense && rd_i32(vr0 + 2) == 4096);
        assert(vr1[1] == orig_a.const_channel && rd_i32(vr1 + 2) == 4096);
        assert(rd_i32(p_v1 + v1_ch_base + 27u * ch_sz + 6) == 32);
        free(p_v1);
        free(ada_sim);
    }

    /* Turing single-rail regression: ch[18] disabled, ch[19] slope=4096 -> promoted to NVVDD at 1.60x (6554). */
    {
        uint8_t *tur_sim = malloc(n);
        assert(tur_sim);
        memcpy(tur_sim, data, n);
        vbios_analysis_t orig_a;
        assert(parse(tur_sim, n, &orig_a));
        uint8_t t_hs   = tur_sim[orig_a.topo_offset + 1];
        uint8_t ch_sz  = tur_sim[orig_a.topo_offset + 2];
        size_t ch_base = orig_a.topo_offset + t_hs;
        tur_sim[ch_base + (size_t)orig_a.msvdd_ch * ch_sz] = 0; /* disable MSVDD */
        wr_i32(tur_sim + ch_base + (size_t)orig_a.nvvdd_ch * ch_sz + 6, 4096);
        repair_rom_checksums(tur_sim, n);
        vbios_analysis_t tur_a;
        assert(parse(tur_sim, n, &tur_a));
        assert(!tur_a.has_msvdd && tur_a.has_live_nvvdd && tur_a.nvvdd_ch == orig_a.nvvdd_ch);
        uint8_t *p_tur = NULL; size_t p_tur_len = 0; int p_live = 0;
        assert(patch_and_relocate_vbios(tur_sim, n, 1, 125, 150, &p_tur, &p_tur_len, &tur_a, &p_live, err, sizeof(err)));
        assert(p_live >= 1 && verify_rom_image_checksums(p_tur, p_tur_len, NULL, NULL));
        vbios_analysis_t post_t;
        assert(parse(p_tur, p_tur_len, &post_t) && post_t.already_patched == 2);
        size_t pt_ch_base  = post_t.topo_offset + p_tur[post_t.topo_offset + 1];
        size_t pt_rel_base = pt_ch_base + (size_t)p_tur[post_t.topo_offset + 2] * p_tur[post_t.topo_offset + 3];
        uint8_t pt_rel_sz  = p_tur[post_t.topo_offset + 4];
        const uint8_t *pt_c0 = p_tur + pt_ch_base + (size_t)post_t.tgp_channel * ch_sz;
        assert(pt_c0[15] == (uint8_t)(pt_c0[14] + 1));
        const uint8_t *tr0 = p_tur + pt_rel_base + (size_t)pt_c0[14] * pt_rel_sz;
        const uint8_t *tr1 = p_tur + pt_rel_base + (size_t)(pt_c0[14] + 1) * pt_rel_sz;
        assert(tr0[1] == post_t.const_channel && rd_i32(tr0 + 2) == 4096);
        assert(tr1[1] == orig_a.nvvdd_ch && rd_i32(tr1 + 2) == 6554);
        free(p_tur);
        free(tur_sim);
    }

    /* Vix Editor compatibility: raised Power Policy TGP limits + already-stripped EFI GOP input must be preserved. */
    {
        size_t stripped_len = n - 93184u;
        uint8_t *vix_sim = malloc(stripped_len);
        assert(vix_sim);
        memcpy(vix_sim, data, 65024u);
        memcpy(vix_sim + 65024u, data + 65024u + 93184u, stripped_len - 65024u);
        vbios_analysis_t va;
        assert(parse(vix_sim, stripped_len, &va) && va.efi_gap == 0);
        uint8_t b_hs = vix_sim[va.budget_offset + 1];
        uint8_t b_rs = vix_sim[va.budget_offset + 2];
        size_t tgp_off = va.budget_offset + b_hs + (size_t)va.tgp_row * b_rs;
        /* Simulate Vix Editor raising TGP rated=140W, max=165W */
        wr_u32(vix_sim + tgp_off + 6, 140000u);
        wr_u32(vix_sim + tgp_off + 10, 165000u);
        repair_rom_checksums(vix_sim, stripped_len);

        uint8_t *p_vix = NULL; size_t p_vix_len = 0; int p_live = 0;
        assert(patch_and_relocate_vbios(vix_sim, stripped_len, 1, 125, 130, &p_vix, &p_vix_len, &va, &p_live, err, sizeof(err)));
        assert(p_vix && p_vix_len == stripped_len && p_live == 2);
        assert(verify_rom_image_checksums(p_vix, p_vix_len, NULL, NULL));
        assert(verify_gsp_override_payload(p_vix, p_vix_len, 0x10de, 0x2520, &legacy_off, err, sizeof(err)));
        vbios_analysis_t post_vix;
        assert(parse(p_vix, p_vix_len, &post_vix) && post_vix.already_patched == 2);
        assert(post_vix.tgp_rated_mw == 140000u && post_vix.tgp_max_mw == 165000u);
        free(p_vix);
        free(vix_sim);
    }

    /* Unstripped / oversized / truncated payloads must fail GSP check. */
    assert(!verify_gsp_override_payload(data, n, 0x10de, 0x2520, &legacy_off, err, sizeof(err)));
    assert(!verify_gsp_override_payload(data, 0x100, 0x10de, 0x2520, &legacy_off, err, sizeof(err)));
    assert(!verify_gsp_override_payload(NULL, 0, 0x10de, 0x2520, &legacy_off, err, sizeof(err)));

    free(data);
    puts("PASS: SHA-256, PCI families, upstream readback, dual banks, patching, GSP verify, corruption and 2400 mutations");
}
