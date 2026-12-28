/* Native Linux front end for the v3.2.1 C11 toolkit. */
#define _GNU_SOURCE
#include <dirent.h>
#include <linux/magic.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/vfs.h>
#include <sys/wait.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdlib.h>
#include <strings.h>
#include <unistd.h>
#include "linux_gpu.h"
#include "sha256.h"
#include "vbios.h"
#include <stdio.h>

#define DEFAULT_WORK_DIR "/var/lib/nv-210mhz-fix"

typedef struct {
    int allow_non_dell;
    int allow_turing;
    int force_static_6w;
    int msvdd_pct;
    int nvvdd_pct;
    int enable_hooks;
    int dry_run;
    int mute_hw_threshold;
    const char *vbios_path;
    const char *driver_source;
    const char *signing_key;
    const char *signing_cert;
    const char *kernel;
    const char *work_dir;
} linux_apply_opts_t;

static int is_running_as_admin(void) {
#ifdef DELL_NV_TEST_MODE
    const char *adm = getenv("DIAG_TEST_ADMIN");
    if (adm && strcmp(adm, "1") == 0) return 1;
#endif
    return geteuid() == 0;
}

static const char *hook_sysroot(void) {
#ifdef DELL_NV_TEST_MODE
    const char *root = getenv("DELL_NV_SYSROOT");
    if (root && *root) return root;
#endif
    return "";
}

static const char *known(const char *value) { return *value ? value : "unavailable"; }

typedef struct {
    char core[32], memory[32], temp[32], power[32], limit[32], enforced[32];
    char standard[32], maximum[32], usage[32], state[32], mask[32];
    const char *cap;
} readings_t;

static void watts(char dst[32], uint32_t mw) {
    if (mw == UINT32_MAX) strcpy(dst, "unavailable");
    else snprintf(dst, 32, "%.2f W", mw / 1000.0);
}

static void units(char dst[32], uint32_t value, const char *unit) {
    if (value == UINT32_MAX) strcpy(dst, "unavailable");
    else snprintf(dst, 32, "%u%s", value, unit);
}

static void format_readings(readings_t *r, const live_gpu_ctx_t *c) {
    units(r->core, c->gfx_mhz, " MHz");
    units(r->memory, c->mem_mhz, " MHz");
    units(r->temp, c->temp_c, " C");
    units(r->usage, c->utilization, "%");
    watts(r->power, c->power_mw);
    watts(r->limit, c->limit_mw);
    watts(r->enforced, c->enforced_mw);
    watts(r->standard, c->default_mw);
    watts(r->maximum, c->max_mw);
    if (c->pstate <= 15) snprintf(r->state, sizeof(r->state), "P%u", c->pstate);
    else strcpy(r->state, "unavailable");
    if (c->event_reasons == UINT64_MAX) {
        r->cap = "unavailable";
        strcpy(r->mask, "unavailable");
    } else {
        r->cap = (c->event_reasons & 4) ? "ACTIVE" : "Not Active";
        snprintf(r->mask, sizeof(r->mask), "0x%" PRIx64, c->event_reasons);
    }
}

static int cmd_diagnose(int report_mode) {
    live_gpu_ctx_t c;
    int found = gather_live_context(&c);
    const char *vendor = known(c.smbios.sys_manufacturer);
    const char *model = known(c.smbios.sys_product);
    const char *bios = known(c.smbios.bios_version);
    const char *gate = c.is_dell_platform ? "Dell/Alienware" : "Non-Dell";
    if (report_mode) {
        printf("### Diagnostic Report (`nv-210mhz-fix diagnose --report`)\n");
        printf("- **Laptop:** %s %s (BIOS `%s`)\n", vendor, model, bios);
    } else {
        puts("=================================================================");
        puts(" NVIDIA RTX Mobile 210 MHz Diagnostic Report v3.2.1 (Read-Only)");
        puts("=================================================================");
        printf("System Manufacturer : %s\nSystem Product      : %s\n", vendor, model);
        printf("System BIOS         : %s (%s)\n", bios, known(c.smbios.bios_vendor));
    }
    if (!found) {
        printf("%s%s\n", report_mode ? "- **GPU:** " : "[ERROR] ", c.status);
        return 1;
    }

    readings_t r;
    format_readings(&r, &c);
    const char *family = c.is_ada_mobile ? "Ada Lovelace AD10x Mobile" :
                         c.is_ampere_mobile ? "Ampere GA10x Mobile" :
                         c.is_turing_mobile ? "Turing TU10x/TU116/TU117 Mobile" : "unsupported";
    const char *ac = c.ac_online < 0 ? "unknown" : c.ac_online ? "online" : "offline";
    if (report_mode) {
        printf("- **Platform Gate:** %s (%s)\n", gate, family);
        printf("- **GPU:** %s (`%04X:%04X`, Subsys `%04X:%04X`)\n", known(c.gpu_name),
               c.pci_vid, c.pci_did, c.subsys_vid, c.subsys_did);
        printf("- **Driver / VBIOS:** `%s` / `%s`\n", known(c.driver_ver), known(c.vbios_ver));
        printf("- **Live Telemetry:** %s / %s mem, %s, %s, SW Power Cap: %s (`%s`)\n",
               r.core, r.memory, r.temp, r.power, r.cap, r.mask);
        printf("- **Power Limits:** %s current, %s enforced, %s default, %s maximum\n",
               r.limit, r.enforced, r.standard, r.maximum);
        printf("- **Status:** %s, %s utilization, AC %s, GPU source %s, runtime %s, %s\n",
               r.state, r.usage, ac, known(c.power_source), known(c.runtime_status), c.status);
        if (c.vbios_override_active) {
            printf("- **VBIOS Override:** Active in memory (`vix-loader`, %u bytes)\n",
                   c.vbios_override_bytes);
        } else {
            puts("- **VBIOS Override:** Not detected on stock driver (use `build-offline` or `apply` with `nvidia-linux-vbios-vix-loader`).");
        }
    } else {
        printf("Dell Platform Gate  : %s\n", gate);
        puts("\n--- GPU & Driver ---");
        printf("GPU Name            : %s\n", known(c.gpu_name));
        printf("PCI Vendor:Device   : %04X:%04X (Subsys %04X:%04X) at %s\n",
               c.pci_vid, c.pci_did, c.subsys_vid, c.subsys_did, c.bdf);
        printf("Mobile GPU Gate     : %s (%s)\n", c.is_supported_mobile ? "PASS" : "FAIL", family);
        printf("Driver Version      : %s\nLive VBIOS Version  : %s\n", known(c.driver_ver), known(c.vbios_ver));
        puts("\n--- Live Telemetry (NVML) ---");
        printf("NVML                : %s\n", c.status);
        printf("Core / Memory Clock : %s / %s\n", r.core, r.memory);
        printf("Temperature         : %s\n", r.temp);
        printf("Reported Power      : %s (Limit: %s)\n", r.power, r.limit);
        printf("Enforced/Default/Max: %s / %s / %s\n", r.enforced, r.standard, r.maximum);
        printf("SW Power Cap Flag   : %s (reasons=%s)\n", r.cap, r.mask);
        printf("P-State / GPU Util  : %s / %s\n", r.state, r.usage);
        printf("AC / GPU Source     : %s / %s\n", ac, known(c.power_source));
        printf("Runtime PM          : %s\n", known(c.runtime_status));
        puts("\n--- Linux VBIOS Override Status ---");
        if (c.vbios_override_active) {
            printf("In-Memory Override  : ACTIVE (nvidia-linux-vbios-vix-loader, %u bytes)\n",
                   c.vbios_override_bytes);
        } else {
            puts("In-Memory Override  : Not detected (stock driver).");
            puts("Recovery Path       : Use 'build-offline' or 'apply --vbios <stock.bin> --driver-source <dir>' via nvbios.");
        }
    }
    if ((c.ac_online == 1 && !strcmp(c.power_source, "Battery")) ||
        (c.ac_online == 0 && !strcmp(c.power_source, "AC")))
        puts("WARNING: Linux and NVIDIA power sources disagree. Verify the AC adapter and power state.");
    if (!strcmp(c.power_source, "Undersized"))
        puts("WARNING: NVIDIA reports an undersized power source.");
    if (c.event_reasons != UINT64_MAX && (c.event_reasons & (0x20 | 0x40 | 0x80)))
        puts("WARNING: Thermal slowdown or hardware power brake active. Stop GPU work.");
    /* A single sample cannot establish a persistent under-load clock lock. */
    if (c.power_mw != UINT32_MAX && c.max_mw && c.max_mw != UINT32_MAX &&
        c.power_mw > 2ULL * c.max_mw)
        puts("WARNING: Reported power is implausible (over twice the maximum limit).");
    if (c.gfx_mhz == 210)
        puts("210 MHz alone does not confirm a lock. Check utilization during ordinary GPU work.");
    return 0;
}

static int unsupported(const char *action) {
    fprintf(stderr, "ERROR: %s is unsupported on Linux (Windows-only feature). Native GPU thermal protection remains active.\n", action);
    return 1;
}

static int valid_path_arg(const char *p) {
    return p && *p && p[0] != '-' && strlen(p) < 3800;
}

static int valid_kernel_arg(const char *k) {
    if (!k || !*k || k[0] == '-' || strlen(k) > 128) return 0;
    for (const char *p = k; *p; ++p) {
        unsigned char ch = (unsigned char)*p;
        if (!(isalnum(ch) || ch == '.' || ch == '_' || ch == '+' || ch == '-')) return 0;
    }
    return 1;
}

static int is_regular_nonlink_file(const char *p) {
    struct stat st;
    return valid_path_arg(p) && lstat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static int is_existing_dir(const char *p) {
    struct stat st;
    return valid_path_arg(p) && stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int find_nvbios_bin(char *out, size_t out_sz) {
    const char *override = getenv("DELL_NV_NVBIOS");
    if (override && *override) {
        if (valid_path_arg(override) && access(override, X_OK) == 0) {
            if ((size_t)snprintf(out, out_sz, "%s", override) < out_sz) return 1;
        }
        return 0;
    }
    static const char *const defaults[] = {
        "/usr/local/bin/nvbios",
        "/usr/bin/nvbios"
    };
    for (size_t i = 0; i < sizeof(defaults) / sizeof(defaults[0]); ++i) {
        if (access(defaults[i], X_OK) == 0) {
            if ((size_t)snprintf(out, out_sz, "%s", defaults[i]) < out_sz) return 1;
        }
    }
    const char *path_env = getenv("PATH");
    if (!path_env) return 0;
    const char *cur = path_env;
    while (*cur) {
        const char *sep = strchr(cur, ':');
        size_t len = sep ? (size_t)(sep - cur) : strlen(cur);
        if (len > 0 && len + 10 < out_sz) {
            snprintf(out, out_sz, "%.*s/nvbios", (int)len, cur);
            if (access(out, X_OK) == 0) return 1;
        }
        if (!sep) break;
        cur = sep + 1;
    }
    return 0;
}

static void print_argv_plan(const char *step, char *const argv[]) {
    printf("[DRY-RUN] %s:", step);
    for (size_t i = 0; argv[i]; ++i) {
        printf(" %s", argv[i]);
    }
    putchar('\n');
}

static int run_argv(char *const argv[]) {
    fflush(stdout);
    fflush(stderr);
    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "ERROR: fork() failed: %s\n", strerror(errno));
        return 1;
    }
    if (pid == 0) {
        execv(argv[0], argv);
        fprintf(stderr, "ERROR: execv(%s) failed: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno == EINTR) continue;
        fprintf(stderr, "ERROR: waitpid() failed: %s\n", strerror(errno));
        return 1;
    }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) {
        fprintf(stderr, "ERROR: %s terminated by signal %d\n", argv[0], WTERMSIG(status));
        return 128 + WTERMSIG(status);
    }
    return 1;
}

static int read_regular_vbios(const char *input, uint8_t **out_data, size_t *out_len,
                              struct stat *out_st) {
    /* Pin the inode before opening for data. Never read a device or PCI ROM. */
    int pin = open(input, O_PATH | O_NOFOLLOW | O_CLOEXEC);
    struct stat st;
    struct statfs fs;
    int fd = -1;
    if (pin >= 0 && !fstat(pin, &st) && S_ISREG(st.st_mode) &&
        st.st_size > 0 && st.st_size <= 64 * 1024 * 1024 && !fstatfs(pin, &fs) &&
        fs.f_type != SYSFS_MAGIC && fs.f_type != PROC_SUPER_MAGIC &&
        fs.f_type != DEBUGFS_MAGIC && fs.f_type != TRACEFS_MAGIC) {
        char path[64];
        snprintf(path, sizeof(path), "/proc/self/fd/%d", pin);
        fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    }
    if (pin >= 0) close(pin);
    if (fd < 0) {
        fputs("ERROR: Expected a readable regular VBIOS file up to 64 MiB.\n", stderr);
        return 0;
    }
    size_t n = (size_t)st.st_size;
    uint8_t *data = malloc(n);
    size_t offset = 0;
    while (data && offset < n) {
        ssize_t count = read(fd, data + offset, n - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) break;
        offset += (size_t)count;
    }
    close(fd);
    if (!data || offset != n) {
        free(data);
        fputs("ERROR: Cannot read complete image.\n", stderr);
        return 0;
    }
    *out_data = data;
    *out_len = n;
    if (out_st) *out_st = st;
    return 1;
}

static int write_output_atomic(const char *output, const struct stat *in_st,
                               const uint8_t *buf, size_t len) {
    if (!output || !*output || output[strlen(output) - 1] == '/') {
        fputs("ERROR: Invalid output path.\n", stderr);
        return 0;
    }
    struct stat out_st;
    if (lstat(output, &out_st) == 0) {
        if (!S_ISREG(out_st.st_mode)) {
            fputs("ERROR: Output path exists and is not a regular file.\n", stderr);
            return 0;
        }
        if (in_st && out_st.st_dev == in_st->st_dev && out_st.st_ino == in_st->st_ino) {
            fputs("ERROR: Output path must differ from input file.\n", stderr);
            return 0;
        }
    } else if (errno != ENOENT) {
        fprintf(stderr, "ERROR: Cannot inspect output path: %s\n", strerror(errno));
        return 0;
    }

    const char *slash = strrchr(output, '/');
    size_t dir_len = slash ? (size_t)(slash - output + 1) : 0;
    char tmp_path[4096];
    if (dir_len + 32 >= sizeof(tmp_path)) {
        fputs("ERROR: Output path too long.\n", stderr);
        return 0;
    }
    snprintf(tmp_path, sizeof(tmp_path), "%.*s.dell-nv-210mhz-XXXXXX", (int)dir_len, output);
    int tfd = mkostemp(tmp_path, O_CLOEXEC);
    if (tfd < 0) {
        fprintf(stderr, "ERROR: Cannot create temporary output file: %s\n", strerror(errno));
        return 0;
    }
    size_t written = 0;
    while (written < len) {
        ssize_t n = write(tfd, buf + written, len - written);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            fprintf(stderr, "ERROR: Write failed: %s\n", n < 0 ? strerror(errno) : "short write");
            close(tfd);
            unlink(tmp_path);
            return 0;
        }
        written += (size_t)n;
    }
    if (fchmod(tfd, 0644) != 0 || fsync(tfd) != 0 || close(tfd) != 0) {
        fprintf(stderr, "ERROR: Finalizing output file failed: %s\n", strerror(errno));
        unlink(tmp_path);
        return 0;
    }
    if (rename(tmp_path, output) != 0) {
        fprintf(stderr, "ERROR: Publishing output file failed: %s\n", strerror(errno));
        unlink(tmp_path);
        return 0;
    }
    return 1;
}

static int ensure_work_dir(const char *dir) {
    if (!valid_path_arg(dir)) {
        fputs("ERROR: Invalid work directory path.\n", stderr);
        return 0;
    }
    struct stat st;
    if (lstat(dir, &st) == 0) {
        if (!S_ISDIR(st.st_mode)) {
            fprintf(stderr, "ERROR: Work directory '%s' exists and is not a real directory.\n", dir);
            return 0;
        }
        return 1;
    }
    if (errno != ENOENT) {
        fprintf(stderr, "ERROR: Cannot inspect work directory '%s': %s\n", dir, strerror(errno));
        return 0;
    }
    if (mkdir(dir, 0700) != 0) {
        fprintf(stderr, "ERROR: Cannot create work directory '%s': %s\n", dir, strerror(errno));
        return 0;
    }
    return 1;
}

/* Read-only check: never mutate vix-loader-owned trigger files (would break owned.json/rollback). */
static int hook_file_lacks_defer(const char *path) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > 16384) {
        close(fd);
        return 0;
    }
    char buf[16385];
    size_t total = 0;
    while (total < (size_t)st.st_size && total < sizeof(buf) - 1) {
        ssize_t n = read(fd, buf + total, sizeof(buf) - 1 - total);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        total += (size_t)n;
    }
    close(fd);
    buf[total] = '\0';

    const char *p = buf;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[1024];
        if (len < sizeof(line)) {
            memcpy(line, p, len);
            line[len] = '\0';
            const char *s = line;
            while (*s == ' ' || *s == '\t') ++s;
            if (*s != '#' && strstr(s, "lifecycle post-transaction") && !strstr(s, "--defer")) {
                return 1;
            }
        }
        p = nl ? nl + 1 : p + len;
    }
    return 0;
}

static void warn_if_legacy_vix_loader_hooks(void) {
    const char *root = hook_sysroot();
    static const char *const hooks[] = {
        "/etc/dnf/libdnf5-plugins/actions.d/nvidia-vbios.actions",
        "/etc/dnf/plugins/post-transaction-actions.d/nvidia-vbios.action"
    };
    for (size_t i = 0; i < sizeof(hooks) / sizeof(hooks[0]); ++i) {
        char path[4096];
        if ((size_t)snprintf(path, sizeof(path), "%s%s", root, hooks[i]) >= sizeof(path))
            continue;
        if (hook_file_lacks_defer(path)) {
            fprintf(stderr,
                    "WARNING: Detected legacy vix-loader hook without '--defer' (%s).\n"
                    "         vix-loader <= 0.1.10 can deadlock DNF/Akmods on Fedora and create 0600 depmod indexes.\n"
                    "         Upgrade nvidia-linux-vbios-vix-loader rather than editing its owned hook files directly.\n",
                    hooks[i]);
        }
    }
}

static void print_topology(const vbios_analysis_t *a) {
    const char *full = " -> v2.1 Full Live Telemetry READY";
    const char *live = " -> v2 Live TGP READY";
    const char *fallback = " (v1 static-6w fallback)";
    printf("Legacy ROM          : base=0x%zx len=%zu bytes\n", a->legacy_base, a->legacy_len);
    printf("EFI GOP Gap         : %zu bytes\n", a->efi_gap);
    printf("Power Budget / Topo : 0x%zx / 0x%zx (TGP row=%u -> ch=%u, %.0f/%.0f/%.0f W)\n",
           a->budget_offset, a->topo_offset, a->tgp_row, a->tgp_channel,
           a->tgp_min_mw / 1000.0, a->tgp_rated_mw / 1000.0, a->tgp_max_mw / 1000.0);
    if (a->sensors_verified) {
        printf("Power Sensors Table : Verified (v0x20) @ 0x%zx\n", a->sensors_offset);
    }
    printf("C0 Relations        : [%u..%u], constant rail ch=%u\n",
           a->c0_rel_first, a->c0_rel_last, a->const_channel);
    printf("Class-5 Sense Ch    :");
    for (size_t i = 0; i < a->sense_channel_count; ++i) {
        printf(" ch[%u](slope=%d)", a->sense_channels[i], a->sense_slopes[i]);
    }
    printf("\nLive Silicon Ch     : ");
    if (a->has_live_nvvdd) {
        if (a->has_msvdd) {
            printf("ch[%u](slope=%d,dev%u=0x%02X) ch[%u](slope=%d,dev%u=0x%02X)",
                   a->msvdd_ch, a->msvdd_slope, a->msvdd_dev_idx, a->msvdd_dev_type,
                   a->nvvdd_ch, a->nvvdd_slope, a->nvvdd_dev_idx, a->nvvdd_dev_type);
        } else {
            printf("ch[%u](slope=%d,dev%u=0x%02X)",
                   a->nvvdd_ch, a->nvvdd_slope, a->nvvdd_dev_idx, a->nvvdd_dev_type);
        }
        if (a->free_rel_start >= 0) {
            if (a->has_chip_live_slots && a->chip_channel_count > 0) {
                printf(" | chip=");
                for (size_t i = 0; i < a->chip_channel_count; ++i) {
                    printf("%sch[%u]", i ? "," : "", a->chip_channels[i]);
                }
                printf(" | free rel[%d..%d]%s",
                       a->free_rel_start, a->free_rel_start + a->free_rel_count - 1, full);
            } else {
                printf(" | free rel[%d..%d]%s",
                       a->free_rel_start, a->free_rel_start + a->free_rel_count - 1, live);
            }
        } else {
            printf(" | no free rel slots%s", fallback);
        }
    } else {
        printf("Not detected%s", fallback);
    }
    printf("\nC12 Rewire Match    : %s", a->has_c12_rewire ? "YES" : "No");
    if (a->has_c12_rewire) printf(" (ch[%u] using sense ch[%u])", a->c12_idx, a->c12_mem_sense);
}

static int cmd_build_offline(const char *input, const char *output, int fixed, int ms, int nv, int mute_hw_thresh) {
    uint8_t *data = NULL;
    size_t n = 0;
    struct stat st;
    if (!read_regular_vbios(input, &data, &n, &st)) return 1;

    vbios_analysis_t a, verify_a;
    char err[256], hash[65], out_hash[65];
    uint8_t *patched = NULL;
    size_t patched_len = 0, legacy_off = 0;
    int used_live = 0;

    sha256_hex(data, n, hash);
    if (mute_hw_thresh) {
        puts("[WARN] --mute-hw-threshold enabled: raising INA3221 HW_THRESHOLD on broken sense rails to 100A.");
    }
    if (!patch_and_relocate_vbios_ex(data, n, !fixed, ms, nv, mute_hw_thresh,
                                     &patched, &patched_len, &a, &used_live,
                                     err, sizeof(err))) {
        free(data);
        fprintf(stderr, "ERROR: Offline VBIOS patch failed: %s\n", err);
        return 1;
    }
    free(data);

    if (!verify_gsp_override_payload(patched, patched_len, a.pci_vendor, a.pci_device,
                                     &legacy_off, err, sizeof(err))) {
        free(patched);
        fprintf(stderr, "ERROR: Generated payload failed GSP/vix-loader check: %s\n", err);
        return 1;
    }
    if (!analyze_vbios(patched, patched_len, &verify_a, err, sizeof(err)) ||
        verify_a.already_patched != (used_live ? 2 : 1)) {
        free(patched);
        fprintf(stderr, "ERROR: Generated payload failed self-verification: %s\n",
                verify_a.already_patched ? "mode mismatch" : err);
        return 1;
    }
    if (!write_output_atomic(output, &st, patched, patched_len)) {
        free(patched);
        return 1;
    }

    sha256_hex(patched, patched_len, out_hash);
    free(patched);

    const char *mode_label = used_live == 2 ? "v2.1 Full Live Telemetry (Board + Chip + PWR_SRC)" :
                             used_live == 1 ? "v2 Live NVVDD TGP" : "v1 Static-6W Fallback";
    printf("Input  : %zu bytes (SHA-256: %s)\n", n, hash);
    printf("PCI Vendor:Device   : %04X:%04X (%s)\n", a.pci_vendor, a.pci_device,
           is_ada_mobile_did(a.pci_device) ? "Ada" :
           is_ampere_mobile_did(a.pci_device) ? "Ampere" :
           is_turing_mobile_did(a.pci_device) ? "Turing" : "unsupported");
    print_topology(&a);
    putchar('\n');
    printf("Output : %s (%zu bytes, SHA-256: %s)\n", output, patched_len, out_hash);
    printf("Mode   : %s\n", mode_label);
    printf("GSP/vix-loader check: PASS (1 legacy image at 0x%zx, <= 512 KiB, checksum OK)\n", legacy_off);
    puts("WARNING: This offline image attenuates class-5 current-sense feedback and estimates TGP from silicon rails.");
    puts("Do NOT flash it to GPU SPI storage. Load in memory only via nvidia-linux-vbios-vix-loader with a separate GRUB fallback entry.");
    return 0;
}

static int auto_discover_driver_source(char *out, size_t out_sz) {
    static const char *const roots[] = {
        "/usr/src",
        "/var/lib/dkms",
        "/usr/src/akmods"
    };
    for (size_t ri = 0; ri < sizeof(roots) / sizeof(roots[0]); ++ri) {
        DIR *d = opendir(roots[ri]);
        if (!d) continue;
        struct dirent *de;
        char best[PATH_MAX] = {0};
        while ((de = readdir(d)) != NULL) {
            if (de->d_name[0] == '.') continue;
            if (strncmp(de->d_name, "nvidia", 6) != 0 &&
                strncmp(de->d_name, "open-gpu-kernel-modules", 23) != 0) continue;
            char cand[PATH_MAX];
            if ((size_t)snprintf(cand, sizeof(cand), "%s/%s", roots[ri], de->d_name) >= sizeof(cand)) continue;
            if (!is_existing_dir(cand)) continue;
            char mk[PATH_MAX];
            if ((size_t)snprintf(mk, sizeof(mk), "%s/kernel-open/Makefile", cand) < sizeof(mk) &&
                access(mk, R_OK) == 0) {
                if (!best[0] || strcmp(cand, best) > 0) snprintf(best, sizeof(best), "%s", cand);
                continue;
            }
            if ((size_t)snprintf(mk, sizeof(mk), "%s/Makefile", cand) < sizeof(mk) &&
                access(mk, R_OK) == 0) {
                if (!best[0] || strcmp(cand, best) > 0) snprintf(best, sizeof(best), "%s", cand);
            }
        }
        closedir(d);
        if (best[0]) {
            if ((size_t)snprintf(out, out_sz, "%s", best) < out_sz) return 1;
        }
    }
    return 0;
}

static int auto_discover_mok_keys(const char **out_key, const char **out_cert) {
    static const struct { const char *key; const char *cert; } pairs[] = {
        { "/etc/pki/akmods/private/private_key.priv", "/etc/pki/akmods/certs/public_key.der" },
        { "/var/lib/shim-signed/mok/MOK.priv",        "/var/lib/shim-signed/mok/MOK.der" }
    };
    for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); ++i) {
        if (is_regular_nonlink_file(pairs[i].key) && is_regular_nonlink_file(pairs[i].cert)) {
            *out_key  = pairs[i].key;
            *out_cert = pairs[i].cert;
            return 1;
        }
    }
    return 0;
}

static int cmd_apply_linux(const linux_apply_opts_t *in_opts) {
    linux_apply_opts_t local_opts = *in_opts;
    linux_apply_opts_t *opts = &local_opts;
    char auto_drv[PATH_MAX] = {0};

    if (!opts->vbios_path) {
        fputs("ERROR: Linux apply requires --vbios <stock.bin> (and optional --driver-source <dir>).\n", stderr);
        fputs("       Tip: Dump full stock VBIOS via Windows NVAPI/GPU-Z/nvflash (Linux sysfs rom is truncated on Ampere).\n", stderr);
        fputs("       Pass --dry-run to validate gates, patch/verify the payload, and preview exact nvbios commands.\n", stderr);
        return 1;
    }
    if (!opts->driver_source) {
        if (!getenv("DIAG_TEST") && auto_discover_driver_source(auto_drv, sizeof(auto_drv))) {
            opts->driver_source = auto_drv;
            printf("[AUTO] Detected NVIDIA open driver source: %s\n", opts->driver_source);
        } else {
            fputs("ERROR: Could not auto-detect NVIDIA open driver source; pass --driver-source <open-gpu-kernel-modules-dir>.\n", stderr);
            return 1;
        }
    }
    if (!opts->signing_key && !opts->signing_cert && !getenv("DIAG_TEST")) {
        if (auto_discover_mok_keys(&opts->signing_key, &opts->signing_cert)) {
            printf("[AUTO] Detected Secure Boot MOK keys: %s / %s\n", opts->signing_key, opts->signing_cert);
        }
    }
    if (!valid_path_arg(opts->vbios_path) || !is_existing_dir(opts->driver_source)) {
        fputs("ERROR: Invalid --vbios path or --driver-source directory does not exist.\n", stderr);
        return 1;
    }
    if ((opts->signing_key != NULL) != (opts->signing_cert != NULL)) {
        fputs("ERROR: --signing-key and --signing-cert must be provided together.\n", stderr);
        return 1;
    }
    if (opts->signing_key && (!is_regular_nonlink_file(opts->signing_key) ||
                              !is_regular_nonlink_file(opts->signing_cert))) {
        fputs("ERROR: --signing-key and --signing-cert must be regular non-symlink files.\n", stderr);
        return 1;
    }

    char kver_buf[129] = {0};
    const char *kver = opts->kernel;
    if (!kver) {
        struct utsname un;
        if (uname(&un) != 0) {
            fprintf(stderr, "ERROR: Cannot determine running kernel release: %s\n", strerror(errno));
            return 1;
        }
        snprintf(kver_buf, sizeof(kver_buf), "%s", un.release);
        kver = kver_buf;
    }
    if (!valid_kernel_arg(kver)) {
        fputs("ERROR: Invalid --kernel value.\n", stderr);
        return 1;
    }

    const char *work_dir = opts->work_dir ? opts->work_dir : DEFAULT_WORK_DIR;
    if (!valid_path_arg(work_dir)) {
        fputs("ERROR: Invalid --work-dir path.\n", stderr);
        return 1;
    }

    char nvbios_bin[4096];
    if (!find_nvbios_bin(nvbios_bin, sizeof(nvbios_bin))) {
        fputs("ERROR: 'nvbios' (Panchovix/nvidia-linux-vbios-vix-loader) was not found.\n", stderr);
        fputs("       Install nvidia-linux-vbios-vix-loader first, or set DELL_NV_NVBIOS=/path/to/nvbios.\n", stderr);
        return 1;
    }

    if (!opts->dry_run && !is_running_as_admin()) {
        fputs("ERROR: Root privileges required to apply on Linux. Re-run with sudo (or pass --dry-run to preview).\n", stderr);
        return 1;
    }

    live_gpu_ctx_t c;
    if (!gather_live_context(&c)) {
        fprintf(stderr, "ERROR: %s\n", c.status);
        return 1;
    }
    if (!c.is_supported_mobile) {
        fprintf(stderr, "ERROR: Unsupported GPU (%04X:%04X). Requires RTX 40 / RTX 30 / RTX 20 / GTX 1650-1660 Ti Mobile.\n",
                c.pci_vid, c.pci_did);
        return 1;
    }
    if (c.ac_online != 1) {
        fputs("ERROR: AC power adapter must be plugged in before applying GPU override.\n", stderr);
        return 1;
    }
    (void)opts->allow_turing;
    (void)opts->allow_non_dell;

    uint8_t *stock = NULL;
    size_t stock_len = 0;
    struct stat stock_st;
    if (!read_regular_vbios(opts->vbios_path, &stock, &stock_len, &stock_st)) return 1;

    vbios_analysis_t a, verify_a;
    char err[256], stock_sha[65], patched_sha[65];
    uint8_t *patched = NULL;
    size_t patched_len = 0, legacy_off = 0;
    int used_live = 0;

    sha256_hex(stock, stock_len, stock_sha);
    if (opts->mute_hw_threshold) {
        puts("[WARN] --mute-hw-threshold enabled: raising INA3221 HW_THRESHOLD on broken sense rails to 100A.");
    }
    if (!patch_and_relocate_vbios_ex(stock, stock_len, !opts->force_static_6w,
                                     opts->msvdd_pct, opts->nvvdd_pct, opts->mute_hw_threshold,
                                     &patched, &patched_len, &a, &used_live,
                                     err, sizeof(err))) {
        free(stock);
        fprintf(stderr, "ERROR: VBIOS patch failed: %s\n", err);
        return 1;
    }
    if (a.pci_vendor != c.pci_vid || a.pci_device != c.pci_did) {
        free(stock);
        free(patched);
        fprintf(stderr, "ERROR: Stock VBIOS PCI ID (%04X:%04X) does not match live GPU (%04X:%04X).\n",
                a.pci_vendor, a.pci_device, c.pci_vid, c.pci_did);
        return 1;
    }
    if (!verify_gsp_override_payload(patched, patched_len, a.pci_vendor, a.pci_device,
                                     &legacy_off, err, sizeof(err))) {
        free(stock);
        free(patched);
        fprintf(stderr, "ERROR: Generated payload failed GSP/vix-loader check: %s\n", err);
        return 1;
    }
    if (!analyze_vbios(patched, patched_len, &verify_a, err, sizeof(err)) ||
        verify_a.already_patched != (used_live ? 2 : 1)) {
        free(stock);
        free(patched);
        fprintf(stderr, "ERROR: Generated payload failed self-verification: %s\n",
                verify_a.already_patched ? "mode mismatch" : err);
        return 1;
    }
    sha256_hex(patched, patched_len, patched_sha);

    char backup_path[4096], patched_path[4096], profile_dir[4096], profile_json[4096];
    if ((size_t)snprintf(backup_path, sizeof(backup_path), "%s/stock-vbios-backup.bin", work_dir) >= sizeof(backup_path) ||
        (size_t)snprintf(patched_path, sizeof(patched_path), "%s/patched-relocated-vbios.bin", work_dir) >= sizeof(patched_path) ||
        (size_t)snprintf(profile_dir, sizeof(profile_dir), "%s/profile", work_dir) >= sizeof(profile_dir) ||
        (size_t)snprintf(profile_json, sizeof(profile_json), "%s/profile/profile.json", work_dir) >= sizeof(profile_json)) {
        free(stock);
        free(patched);
        fputs("ERROR: Work directory path too long.\n", stderr);
        return 1;
    }

    const char *mode_label = used_live == 2 ? "v2.1 Full Live Telemetry (Board + Chip + PWR_SRC)" :
                             used_live == 1 ? "v2 Live NVVDD TGP" : "v1 Static-6W Fallback";
    printf("Target GPU          : %s (%04X:%04X at %s)\n", known(c.gpu_name), c.pci_vid, c.pci_did, c.bdf);
    printf("Stock VBIOS         : %zu bytes (SHA-256: %s)\n", stock_len, stock_sha);
    printf("Patched VBIOS       : %zu bytes (SHA-256: %s)\n", patched_len, patched_sha);
    printf("Patch Mode          : %s\n", mode_label);
    printf("GSP/vix-loader check: PASS (1 legacy image at 0x%zx, <= 512 KiB, checksum OK)\n", legacy_off);
    printf("Target Kernel       : %s\n", kver);
    printf("Loader Binary       : %s\n", nvbios_bin);

    char *prep_argv[16];
    int pi = 0;
    prep_argv[pi++] = nvbios_bin;
    prep_argv[pi++] = "system";
    prep_argv[pi++] = "prepare";
    prep_argv[pi++] = "--device";
    prep_argv[pi++] = c.bdf;
    prep_argv[pi++] = patched_path;
    prep_argv[pi++] = "--driver-source";
    prep_argv[pi++] = (char *)opts->driver_source;
    prep_argv[pi++] = "--output";
    prep_argv[pi++] = profile_dir;
    if (opts->signing_key && opts->signing_cert) {
        prep_argv[pi++] = "--signing-key";
        prep_argv[pi++] = (char *)opts->signing_key;
        prep_argv[pi++] = "--signing-certificate";
        prep_argv[pi++] = (char *)opts->signing_cert;
    }
    prep_argv[pi] = NULL;

    char *inst_argv[] = { nvbios_bin, "system", "install", NULL };
    char *enr_argv[]  = { nvbios_bin, "system", "enroll", "--profile", profile_json, NULL };
    char *rec_argv[]  = { nvbios_bin, "system", "reconcile", "--kernel", (char *)kver, NULL };
    char *ena_argv[]  = { nvbios_bin, "system", "enable", "--kernel", (char *)kver, NULL };

    if (opts->dry_run) {
        free(stock);
        free(patched);
        puts("\n[DRY-RUN] Verified payload and hardware gates. No files or system state were modified.");
        print_argv_plan("1. prepare", prep_argv);
        print_argv_plan("2. install", inst_argv);
        print_argv_plan("3. enroll", enr_argv);
        print_argv_plan("4. reconcile", rec_argv);
        if (opts->enable_hooks) print_argv_plan("5. enable", ena_argv);
        return 0;
    }

    if (!ensure_work_dir(work_dir) ||
        !write_output_atomic(backup_path, &stock_st, stock, stock_len) ||
        !write_output_atomic(patched_path, &stock_st, patched, patched_len)) {
        free(stock);
        free(patched);
        return 1;
    }
    free(stock);
    free(patched);

    puts("\n[1/4] Preparing nvbios profile...");
    int rc = run_argv(prep_argv);
    if (rc != 0) { fprintf(stderr, "ERROR: nvbios system prepare failed (exit %d).\n", rc); return 1; }

    puts("[2/4] Installing nvbios runtime...");
    rc = run_argv(inst_argv);
    if (rc != 0) { fprintf(stderr, "ERROR: nvbios system install failed (exit %d).\n", rc); return 1; }

    puts("[3/4] Enrolling VBIOS override profile...");
    rc = run_argv(enr_argv);
    if (rc != 0) { fprintf(stderr, "ERROR: nvbios system enroll failed (exit %d).\n", rc); return 1; }

    puts("[4/4] Building signed module and separate GRUB boot entry...");
    rc = run_argv(rec_argv);
    if (rc != 0) { fprintf(stderr, "ERROR: nvbios system reconcile failed (exit %d).\n", rc); return 1; }

    if (opts->enable_hooks) {
        puts("[5/5] Enabling automatic kernel/driver update hooks...");
        rc = run_argv(ena_argv);
        if (rc != 0) { fprintf(stderr, "ERROR: nvbios system enable failed (exit %d).\n", rc); return 1; }
        warn_if_legacy_vix_loader_hooks();
    }

    puts("\nSUCCESS: In-memory VBIOS override staged in a separate GRUB boot entry.");
    puts("Your original Linux boot entry remains intact as a fallback, and GPU SPI flash was NOT modified.");
    puts("Next step: reboot and select the '(VBIOS override)' boot entry, then run 'nv-210mhz-fix diagnose'.");
    return 0;
}

static int cmd_rollback_linux(int automatic, int uninstall, int dry_run) {
    (void)automatic;
    char nvbios_bin[4096];
    if (!find_nvbios_bin(nvbios_bin, sizeof(nvbios_bin))) {
        fputs("ERROR: 'nvbios' (Panchovix/nvidia-linux-vbios-vix-loader) was not found.\n", stderr);
        return 1;
    }
    const char *action = uninstall ? "uninstall" : "disable";
    if (dry_run && !is_running_as_admin()) {
        char *plan[] = { nvbios_bin, "system", (char *)action, "--dry-run", NULL };
        print_argv_plan("rollback (requires root to execute)", plan);
        return 0;
    }
    if (!is_running_as_admin()) {
        fputs("ERROR: Root privileges required to rollback on Linux. Re-run with sudo (or pass --dry-run to preview).\n", stderr);
        return 1;
    }
    char *argv[5];
    int i = 0;
    argv[i++] = nvbios_bin;
    argv[i++] = "system";
    argv[i++] = (char *)action;
    if (dry_run) argv[i++] = "--dry-run";
    argv[i] = NULL;

    int rc = run_argv(argv);
    if (rc != 0) {
        fprintf(stderr, "ERROR: nvbios system %s failed (exit %d).\n", action, rc);
        return 1;
    }
    if (!dry_run) {
        puts("\nRollback complete. Reboot into your normal Linux boot entry to unload the in-memory VBIOS override.");
    }
    return 0;
}

static int cmd_toggle_guard(int on) { return unsupported(on ? "enable-guard" : "disable-guard"); }
static int cmd_guard_loop(void) { return unsupported("guard-loop"); }

static int cmd_check_reapply(void) {
    live_gpu_ctx_t c;
    if (!gather_live_context(&c)) {
        fprintf(stderr, "ERROR: %s\n", c.status);
        return 1;
    }
    printf("GPU                 : %s (%04X:%04X at %s)\n", known(c.gpu_name), c.pci_vid, c.pci_did, c.bdf);
    if (c.vbios_override_active) {
        printf("In-Memory Override  : ACTIVE (nvidia-linux-vbios-vix-loader, %u bytes)\n", c.vbios_override_bytes);
    } else {
        puts("In-Memory Override  : NOT ACTIVE (stock driver or normal boot entry)");
    }
    char nvbios_bin[4096];
    if (find_nvbios_bin(nvbios_bin, sizeof(nvbios_bin)) && is_running_as_admin()) {
        char *argv[] = { nvbios_bin, "system", "status", NULL };
        puts("\n--- nvbios system status ---");
        return run_argv(argv) == 0 ? 0 : 1;
    }
    if (!c.vbios_override_active) {
        puts("Tip: Run 'sudo nvbios system status' to inspect update-hook readiness, or 'apply' to stage an override.");
    }
    return 0;
}

static void print_usage(void) {
    puts("nv-210mhz-fix - NVIDIA Mobile 210 MHz Workaround (v3.2.1 Universal Live Telemetry)\n");
    puts("Usage:");
    puts("  nv-210mhz-fix                       Interactive menu");
    puts("  nv-210mhz-fix diagnose [--report]   Read-only check (--report prints anonymized Markdown)");
    puts("  nv-210mhz-fix check-reapply         Inspect live override & nvbios readiness");
    puts("  nv-210mhz-fix apply --vbios <stock.bin> [--driver-source <dir>] [options]");
    puts("      [--static-6w] [--msvdd-weight <pct>] [--nvvdd-weight <pct>]");
    puts("      [--signing-key <priv> --signing-cert <der>] [--kernel <kver>]");
    puts("      [--work-dir <dir>] [--enable-hooks] [--dry-run]");
    puts("  nv-210mhz-fix rollback [--auto] [--uninstall] [--dry-run]");
    puts("  nv-210mhz-fix build-offline [--static-6w] [--msvdd-weight <pct>] [--nvvdd-weight <pct>] <in.bin> <out.bin>");
    puts("\nLinux: universal RTX 40 / 30 / 20 & GTX 1650-1660 Ti diagnose, offline builder, and in-memory apply/rollback via nvidia-linux-vbios-vix-loader.");
    puts("Windows Task Scheduler thermal guard commands (enable-guard/disable-guard/guard-loop) are Windows-only.");
}

#include "cli.h"

static int prompt_line(const char *prompt, char *buf, size_t size) {
    fputs(prompt, stdout);
    fflush(stdout);
    if (!fgets(buf, (int)size, stdin)) {
        buf[0] = 0;
        return 0;
    }
    buf[strcspn(buf, "\r\n")] = 0;
    return 1;
}

static void interactive_apply(int force_static_6w) {
    live_gpu_ctx_t pre;
    if (!gather_live_context(&pre) || !pre.is_supported_mobile) {
        printf("\n[ERROR] Cannot apply on this system (%s).\n",
               pre.status[0] ? pre.status : "unsupported GPU");
        return;
    }
    linux_apply_opts_t opts = {0};
    opts.force_static_6w = force_static_6w;
    opts.msvdd_pct = 125;
    opts.nvvdd_pct = 150;

    char ans[32];
    printf("\n[INFO] Detected: %s (%s %s, %04X:%04X, Subsys %04X:%04X).\n",
           known(pre.gpu_name),
           known(pre.smbios.sys_manufacturer), known(pre.smbios.sys_product),
           pre.pci_vid, pre.pci_did, pre.subsys_vid, pre.subsys_did);

    char vbios_buf[1024] = {0}, src_buf[1024] = {0}, key_buf[1024] = {0}, cert_buf[1024] = {0};
    if (!prompt_line("Stock VBIOS dump path (stock-vbios-backup.bin): ", vbios_buf, sizeof(vbios_buf)) || !*vbios_buf) {
        puts("Aborted.");
        return;
    }
    if (!prompt_line("open-gpu-kernel-modules source directory: ", src_buf, sizeof(src_buf)) || !*src_buf) {
        puts("Aborted.");
        return;
    }
    opts.vbios_path = vbios_buf;
    opts.driver_source = src_buf;

    if (prompt_line("Secure Boot MOK private key (optional, Enter to skip): ", key_buf, sizeof(key_buf)) && *key_buf) {
        if (!prompt_line("Secure Boot MOK DER certificate: ", cert_buf, sizeof(cert_buf)) || !*cert_buf) {
            puts("Aborted (certificate required with signing key).");
            return;
        }
        opts.signing_key = key_buf;
        opts.signing_cert = cert_buf;
    }
    if (prompt_line("Enable automatic kernel/driver update hooks (nvbios system enable)? [y/N]: ", ans, sizeof(ans)) &&
        toupper((unsigned char)ans[0]) == 'Y') {
        opts.enable_hooks = 1;
    }
    if (!is_running_as_admin()) {
        puts("Running as standard user -> executing --dry-run preview (re-run with sudo to apply).");
        opts.dry_run = 1;
    } else if (prompt_line("Run --dry-run preview first without modifying the system? [y/N]: ", ans, sizeof(ans)) &&
               toupper((unsigned char)ans[0]) == 'Y') {
        opts.dry_run = 1;
    }
    cmd_apply_linux(&opts);
}

static void interactive_rollback(void) {
    char ans[32];
    int uninstall = 0;
    int dry_run = !is_running_as_admin();
    if (!prompt_line("Disable Linux VBIOS override and restore normal boot entry? [y/N]: ", ans, sizeof(ans)) ||
        toupper((unsigned char)ans[0]) != 'Y') {
        puts("Aborted.");
        return;
    }
    if (prompt_line("Also remove all nvbios files/modules completely (--uninstall)? [y/N]: ", ans, sizeof(ans)) &&
        toupper((unsigned char)ans[0]) == 'Y') {
        uninstall = 1;
    }
    if (dry_run) {
        puts("Running as standard user -> showing --dry-run preview (re-run with sudo to rollback).");
    }
    cmd_rollback_linux(0, uninstall, dry_run);
}

int main(int argc, char **argv) {
    if (argc >= 2) return dispatch_command(argc, argv);
    puts("Linux mode: diagnose, offline build, and in-memory apply/rollback via nvbios.");
    for (;;) {
        char choice = menu_choice();
        if (choice == 'Q') return 0;
        if (choice == '1') cmd_diagnose(0);
        if (choice == '2' || choice == '6') interactive_apply(choice == '6');
        if (choice == '3') interactive_rollback();
        if (choice == '4' || choice == '5') cmd_toggle_guard(choice == '4');
    }
}
