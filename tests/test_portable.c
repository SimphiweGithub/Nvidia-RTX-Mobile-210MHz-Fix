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
    assert(is_ada_mobile_did(0x28A1) && is_ada_mobile_did(0x2820) && !is_ada_mobile_did(0x2560));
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

    /* Ada-style dual-rail regression: both MSVDD (ch[18]) and NVVDD (ch[19]) with slope=4096 must both be detected. */
    {
        uint8_t *ada_sim = malloc(n);
        assert(ada_sim);
        memcpy(ada_sim, data, n);
        vbios_analysis_t orig_a;
        assert(parse(ada_sim, n, &orig_a) && orig_a.has_msvdd && orig_a.has_live_nvvdd);
        uint8_t t_hs  = ada_sim[orig_a.topo_offset + 1];
        uint8_t ch_sz = ada_sim[orig_a.topo_offset + 2];
        size_t nv_off = orig_a.topo_offset + t_hs + (size_t)orig_a.nvvdd_ch * ch_sz;
        /* Mutate ch[19] slope from Ampere 16384 -> Ada 4096 */
        ada_sim[nv_off + 6] = 0x00;
        ada_sim[nv_off + 7] = 0x10;
        ada_sim[nv_off + 8] = 0x00;
        ada_sim[nv_off + 9] = 0x00;
        vbios_analysis_t ada_a;
        assert(parse(ada_sim, n, &ada_a));
        assert(ada_a.has_msvdd && ada_a.msvdd_ch == orig_a.msvdd_ch && ada_a.msvdd_slope == 4096);
        assert(ada_a.has_live_nvvdd && ada_a.nvvdd_ch == orig_a.nvvdd_ch && ada_a.nvvdd_slope == 4096);
        free(ada_sim);
    }

    /* Unstripped / oversized / truncated payloads must fail GSP check. */
    assert(!verify_gsp_override_payload(data, n, 0x10de, 0x2520, &legacy_off, err, sizeof(err)));
    assert(!verify_gsp_override_payload(data, 0x100, 0x10de, 0x2520, &legacy_off, err, sizeof(err)));
    assert(!verify_gsp_override_payload(NULL, 0, 0x10de, 0x2520, &legacy_off, err, sizeof(err)));

    free(data);
    puts("PASS: SHA-256, PCI families, upstream readback, dual banks, patching, GSP verify, corruption and 2400 mutations");
}
