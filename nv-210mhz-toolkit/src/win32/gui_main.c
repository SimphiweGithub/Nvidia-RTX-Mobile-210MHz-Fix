#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GUI_VERSION      L"v3.2.2"
#define APP_TITLE        L"NVIDIA Mobile 210 MHz Fix"

#define WM_APP_LOG_LINE  (WM_APP + 10)
#define WM_APP_TASK_DONE (WM_APP + 11)

/* Exact grid layout constants (identical margins & edges across all 3 tabs) */
#define WIN_W            660
#define WIN_H            480
#define HDR_H            48
#define MARGIN_X         24
#define MARGIN_BOTTOM    24
#define CARD_L           MARGIN_X
#define CARD_R           (WIN_W - MARGIN_X)          /* 636 */
#define CARD_TOP         (HDR_H + 20)                /* 68  */
#define CARD_BOT         (WIN_H - MARGIN_BOTTOM)     /* 456 */
#define PAD_IN           20
#define INNER_L          (CARD_L + PAD_IN)           /* 44  */
#define INNER_R          (CARD_R - PAD_IN)           /* 616 */
#define INNER_W          (INNER_R - INNER_L)         /* 572 */
#define SEC_HDR_H        36
#define CARD_GAP         16
#define TOOL_ROW_H       60
#define TOOL_BTN_H       32
#define TOOL_BTN_W       96

/* Window chrome controls (frameless modern header) */
#define ID_WIN_MIN       110
#define ID_WIN_CLOSE     111
#define ID_WIN_DEMO      112

/* Tab IDs */
#define ID_TAB_FIX       101
#define ID_TAB_TOOLS     102
#define ID_TAB_LOG       103

/* Tab 1: Fix */
#define ID_BTN_PRIMARY   201
#define ID_BTN_REFRESH   202

/* Tab 2: Tools */
#define ID_BTN_GUARD_TOG 301
#define ID_BTN_AB_CURVE  303
#define ID_BTN_REAPPLY   304
#define ID_BTN_ROLLBACK  305
#define ID_BTN_DUMP_ROM  306

/* Tab 3: Log */
#define ID_EDIT_LOG      401
#define ID_BTN_COPY_REP  402
#define ID_BTN_RUN_DIAG  403

/* Demo menu IDs (only added with --demo) */
#define IDM_DEMO_BROKEN  501
#define IDM_DEMO_RESTART 502
#define IDM_DEMO_CONFIRM 503
#define IDM_DEMO_FIXED   504

/* Cohesive neutral Windows light palette + ONE single accent color */
#define COL_BG           RGB(243, 244, 246)
#define COL_SURFACE      RGB(255, 255, 255)
#define COL_SUBTLE       RGB(248, 249, 251)
#define COL_BORDER       RGB(218, 222, 228)
#define COL_DIVIDER      RGB(234, 237, 241)
#define COL_TEXT         RGB(24,  26,  30)
#define COL_MUTED        RGB(96,  103, 112)

#define COL_ACCENT       RGB(27,  138, 76)
#define COL_ACCENT_HOV   RGB(22,  117, 64)
#define COL_ACCENT_PRS   RGB(18,  98,  53)

#define COL_DOT_ERR      RGB(198, 40,  40)
#define COL_DOT_WARN     RGB(180, 112, 18)
#define COL_DOT_OK       RGB(27,  138, 76)
#define COL_DOT_IDLE     RGB(140, 147, 158)

typedef enum {
    TAB_FIX = 0,
    TAB_TOOLS = 1,
    TAB_LOG = 2
} active_tab_t;

typedef enum {
    WIZ_CHECKING = 0,
    WIZ_BROKEN,
    WIZ_RESTART,
    WIZ_CONFIRM,
    WIZ_FIXED,
    WIZ_HEALTHY,
    WIZ_NO_GPU
} wiz_state_t;

typedef struct {
    wchar_t gpu_name[128];
    wchar_t drv_str[48];
    wchar_t pwr_str[48];
    wchar_t clk_str[48];
    int driver_major;
    int sw_pwr_cap;
    int fix_active;
    int has_gpu;
    int boot_task_armed;
    int reg_vbios_present;
} gpu_state_t;

typedef struct {
    HWND hwnd;
    wchar_t exe_path[MAX_PATH];
    wchar_t args[512];
    int task_kind;
} worker_job_t;

static HWND g_hwnd = NULL;
static HWND g_log_edit = NULL;
static HFONT g_f_title = NULL;
static HFONT g_f_tab = NULL;
static HFONT g_f_sec = NULL;
static HFONT g_f_lbl = NULL;
static HFONT g_f_val = NULL;
static HFONT g_f_body = NULL;
static HFONT g_f_btn = NULL;
static HFONT g_f_mono = NULL;
static HBRUSH g_br_log = NULL;

static active_tab_t g_tab = TAB_FIX;
static wiz_state_t g_state = WIZ_CHECKING;
static gpu_state_t g_gpu;
static int g_is_admin = 0;
static int g_busy = 0;
static int g_demo_mode = 0;
static int g_hover_id = 0;
static int g_guard_enabled = 0;
static wchar_t g_action_title[96] = L"Scanning hardware...";
static wchar_t g_action_desc[256] = L"Reading live power telemetry and checking VBIOS compatibility.";

/* ---------------- Helpers ---------------- */

static int check_is_admin(void) {
    BOOL is_admin = FALSE;
    PSID grp = NULL;
    SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&nt_auth, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                 DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &grp)) {
        CheckTokenMembership(NULL, grp, &is_admin);
        FreeSid(grp);
    }
    return is_admin ? 1 : 0;
}

static int check_sched_task_exists(const wchar_t *task_name) {
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    wchar_t cmd[256];
    _snwprintf(cmd, 256, L"schtasks.exe /Query /TN \"%s\"", task_name);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return 0;
    WaitForSingleObject(pi.hProcess, 3000);
    DWORD ec = 1;
    GetExitCodeProcess(pi.hProcess, &ec);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (ec == 0) ? 1 : 0;
}

static void get_sibling_exe(const wchar_t *name, wchar_t *out, size_t cap) {
    wchar_t self[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, self, MAX_PATH);
    wchar_t *slash = wcsrchr(self, L'\\');
    if (slash) *(slash + 1) = L'\0';
    _snwprintf(out, cap, L"%s%s", self, name);
}

static void set_clipboard_utf8(HWND hwnd, const char *utf8) {
    if (!utf8) return;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (wlen <= 0) return;
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, (size_t)wlen * sizeof(wchar_t));
    if (!hmem) return;
    wchar_t *dst = (wchar_t *)GlobalLock(hmem);
    if (dst) {
        MultiByteToWideChar(CP_UTF8, 0, utf8, -1, dst, wlen);
        GlobalUnlock(hmem);
        if (OpenClipboard(hwnd)) {
            EmptyClipboard();
            SetClipboardData(CF_UNICODETEXT, hmem);
            CloseClipboard();
            return;
        }
    }
    GlobalFree(hmem);
}

static void log_clear(void) {
    if (g_log_edit) SetWindowTextW(g_log_edit, L"");
}

static void log_append_w(const wchar_t *text) {
    if (!g_log_edit || !text || !*text) return;
    int len = GetWindowTextLengthW(g_log_edit);
    SendMessageW(g_log_edit, EM_SETSEL, (WPARAM)len, (LPARAM)len);
    SendMessageW(g_log_edit, EM_REPLACESEL, FALSE, (LPARAM)text);
}

static void log_append_utf8(const char *utf8) {
    if (!utf8 || !*utf8) return;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (wlen <= 0) return;
    wchar_t *wbuf = (wchar_t *)malloc((size_t)wlen * sizeof(wchar_t));
    if (!wbuf) return;
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wbuf, wlen);
    log_append_w(wbuf);
    free(wbuf);
}

static void trim_line(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ')) s[--n] = '\0';
}

static void first_token_w(const char *src, wchar_t *dst, size_t cap) {
    char tmp[96];
    snprintf(tmp, sizeof(tmp), "%s", src);
    char *cut = strstr(tmp, " (");
    if (cut) *cut = '\0';
    cut = strstr(tmp, " /");
    if (cut) *cut = '\0';
    MultiByteToWideChar(CP_UTF8, 0, tmp, -1, dst, (int)cap);
    dst[cap - 1] = L'\0';
}

static void compute_wizard_state(void) {
    if (!g_gpu.has_gpu) g_state = WIZ_NO_GPU;
    else if (g_gpu.fix_active > 0 && g_gpu.boot_task_armed) g_state = WIZ_CONFIRM;
    else if (g_gpu.fix_active == 0 && (g_gpu.boot_task_armed || g_gpu.reg_vbios_present)) g_state = WIZ_RESTART;
    else if (g_gpu.fix_active > 0) g_state = WIZ_FIXED;
    else if (g_gpu.sw_pwr_cap) g_state = WIZ_BROKEN;
    else g_state = WIZ_HEALTHY;
}

static void parse_diagnose_output(const char *full_text) {
    memset(&g_gpu, 0, sizeof(g_gpu));
    wcscpy(g_gpu.gpu_name, L"Not detected");
    wcscpy(g_gpu.drv_str, L"--");
    wcscpy(g_gpu.pwr_str, L"--");
    wcscpy(g_gpu.clk_str, L"--");

    if (!full_text) { compute_wizard_state(); return; }
    const char *p = full_text;
    char line[512];
    while (*p) {
        size_t i = 0;
        while (*p && *p != '\n' && i + 1 < sizeof(line)) line[i++] = *p++;
        if (*p == '\n') ++p;
        line[i] = '\0';
        trim_line(line);

        const char *colon = strchr(line, ':');
        if (!colon) continue;
        const char *val = colon + 1;
        while (*val == ' ') ++val;

        if (strncmp(line, "GPU Name", 8) == 0) {
            g_gpu.has_gpu = 1;
            MultiByteToWideChar(CP_UTF8, 0, val, -1, g_gpu.gpu_name, 128);
            g_gpu.gpu_name[127] = L'\0';
        } else if (strncmp(line, "Driver Version", 14) == 0) {
            g_gpu.driver_major = atoi(val);
            first_token_w(val, g_gpu.drv_str, 48);
        } else if (strncmp(line, "Core / Memory Clock", 19) == 0) {
            first_token_w(val, g_gpu.clk_str, 48);
        } else if (strncmp(line, "Reported Power", 14) == 0) {
            first_token_w(val, g_gpu.pwr_str, 48);
        } else if (strncmp(line, "SW Power Cap Flag", 17) == 0) {
            if (strstr(val, "ACTIVE") != NULL) g_gpu.sw_pwr_cap = 1;
        } else if (strncmp(line, "Registry 'vbios'", 16) == 0) {
            if (strstr(val, "Present") != NULL || strstr(val, "bytes") != NULL)
                g_gpu.reg_vbios_present = 1;
        } else if (strncmp(line, "Fix Status", 10) == 0) {
            if (strstr(val, "V2 LIVE") != NULL) g_gpu.fix_active = 2;
            else if (strstr(val, "V1 STATIC") != NULL) g_gpu.fix_active = 1;
            else g_gpu.fix_active = 0;
        }
    }
    wchar_t pending_flag[MAX_PATH];
    get_sibling_exe(L"backups\\reboot-confirm.pending", pending_flag, MAX_PATH);
    g_gpu.boot_task_armed = (GetFileAttributesW(pending_flag) != INVALID_FILE_ATTRIBUTES) ||
                            check_sched_task_exists(L"Nv210BootRollback");
    g_guard_enabled       = check_sched_task_exists(L"Nv210ThermalGuard");
    compute_wizard_state();
}

static void apply_demo_state(wiz_state_t st) {
    memset(&g_gpu, 0, sizeof(g_gpu));
    g_gpu.has_gpu = 1;
    g_gpu.driver_major = 621;
    wcscpy(g_gpu.gpu_name, L"NVIDIA GeForce RTX 3060 Laptop GPU");
    wcscpy(g_gpu.drv_str, L"621.47");

    if (st == WIZ_BROKEN) {
        wcscpy(g_gpu.pwr_str, L"752.7 W");
        wcscpy(g_gpu.clk_str, L"210 MHz");
        g_gpu.sw_pwr_cap = 1;
        log_clear();
        log_append_w(
            L"GPU Name            : NVIDIA GeForce RTX 3060 Laptop GPU\r\n"
            L"Driver Version      : 621.47 (>= 616.x - Reboot-Apply mode)\r\n"
            L"Core / Memory Clock : 210 MHz / 405 MHz\r\n"
            L"Reported Power      : 752.67 W\r\n"
            L"SW Power Cap Flag   : ACTIVE (reasons=0x4)\r\n"
            L"Dry-Run Preflight   : PASS (v2.1 Full Live Telemetry READY)\r\n"
            L"Fix Status          : UNPATCHED STOCK VBIOS\r\n");
    } else if (st == WIZ_RESTART) {
        wcscpy(g_gpu.pwr_str, L"752.7 W");
        wcscpy(g_gpu.clk_str, L"210 MHz");
        g_gpu.sw_pwr_cap = 1;
        g_gpu.boot_task_armed = 1;
        g_gpu.reg_vbios_present = 1;
        log_clear();
        log_append_w(
            L"[OK] Stock VBIOS backed up.\r\n"
            L"[OK] Patched VBIOS written to driver registry (no SPI flash).\r\n"
            L"[OK] 3-minute post-boot auto-rollback armed.\r\n"
            L"Waiting for full Windows Restart...\r\n");
    } else if (st == WIZ_CONFIRM) {
        wcscpy(g_gpu.pwr_str, L"20.7 W");
        wcscpy(g_gpu.clk_str, L"1,702 MHz");
        g_gpu.fix_active = 2;
        g_gpu.boot_task_armed = 1;
        log_clear();
        log_append_w(
            L"GPU Name            : NVIDIA GeForce RTX 3060 Laptop GPU\r\n"
            L"Core / Memory Clock : 1,702 MHz / 7,001 MHz\r\n"
            L"Reported Power      : 20.73 W\r\n"
            L"SW Power Cap Flag   : Not Active\r\n"
            L"Fix Status          : V2 LIVE NVVDD TGP FIX ACTIVE (unconfirmed)\r\n");
    } else {
        wcscpy(g_gpu.pwr_str, L"20.7 W");
        wcscpy(g_gpu.clk_str, L"1,702 MHz");
        g_gpu.fix_active = 2;
        log_clear();
        log_append_w(
            L"SUCCESS: Live VBIOS override confirmed.\r\n"
            L"Auto-rollback scheduled tasks disarmed.\r\n"
            L"Reported Power      : 20.73 W  |  Clock: 1,702 MHz\r\n");
    }
    g_state = st;
}

/* ---------------- Tab & Control Visibility ---------------- */

static void sync_ui(void) {
    int show_fix   = (g_tab == TAB_FIX);
    int show_tools = (g_tab == TAB_TOOLS);
    int show_log   = (g_tab == TAB_LOG);

    HWND h_pri = GetDlgItem(g_hwnd, ID_BTN_PRIMARY);
    HWND h_ref = GetDlgItem(g_hwnd, ID_BTN_REFRESH);
    if (h_pri) {
        ShowWindow(h_pri, show_fix ? SW_SHOW : SW_HIDE);
        EnableWindow(h_pri, !g_busy);
        if (g_busy) {
            SetWindowTextW(h_pri, L"Working...");
            wcscpy(g_action_title, L"Running operation...");
            wcscpy(g_action_desc, L"Please wait while nv-210mhz-fix.exe finishes. Live output is shown in the Log tab.");
        } else {
            switch (g_state) {
            case WIZ_BROKEN:
                SetWindowTextW(h_pri, g_is_admin || g_demo_mode ? L"Fix GPU" : L"Fix GPU (Admin)");
                wcscpy(g_action_title, L"Apply reversible registry VBIOS override");
                wcscpy(g_action_desc, g_gpu.driver_major >= 616
                    ? L"Rewires board power to your healthy on-die silicon sensors without flashing the GPU chip. "
                      L"On NVIDIA 616.x+ drivers, this stages the fix and arms a 3-minute post-restart auto-undo timer."
                    : L"Rewires board power to your healthy on-die silicon sensors without flashing the GPU chip. "
                      L"Includes a 60-second dead-man timer and an emergency undo script if anything goes wrong.");
                break;
            case WIZ_RESTART:
                SetWindowTextW(h_pri, g_demo_mode ? L"Continue (Demo Restart)" : L"Restart Laptop");
                wcscpy(g_action_title, L"Step 2 of 2: Restart Windows to load the fix");
                wcscpy(g_action_desc,
                    L"Save open work and perform a full Windows Restart (do not use Shut Down with Fast Startup). "
                    L"After logging back in, open this app within 3 minutes and click Confirm Fix.");
                break;
            case WIZ_CONFIRM:
                SetWindowTextW(h_pri, L"Confirm Fix");
                wcscpy(g_action_title, L"Verify readings and lock in your fix");
                wcscpy(g_action_desc,
                    L"Your GPU is reporting live power and normal boost clocks. Click Confirm Fix now to disarm "
                    L"the dead-man auto-undo timer so the fix stays active permanently across reboots.");
                break;
            case WIZ_FIXED:
                SetWindowTextW(h_pri, L"Undo Fix");
                wcscpy(g_action_title, L"Fix is active and confirmed");
                wcscpy(g_action_desc,
                    L"Your GPU is running with live silicon telemetry and native TGP protection. "
                    L"Visit the Tools tab to enable the 87 C thermal guard or build a cooler Afterburner curve.");
                break;
            case WIZ_HEALTHY:
                SetWindowTextW(h_pri, L"Check Again");
                wcscpy(g_action_title, L"No 210 MHz power bug detected");
                wcscpy(g_action_desc,
                    L"Your GPU does not show an active software power cap right now. Plug in AC power and "
                    L"click Check Again if you were on battery or eco mode.");
                break;
            default:
                SetWindowTextW(h_pri, L"Check Again");
                wcscpy(g_action_title, L"No supported NVIDIA laptop GPU detected");
                wcscpy(g_action_desc,
                    L"Make sure your NVIDIA graphics driver is installed and the discrete GPU is awake "
                    L"(not disabled by laptop eco / Optimus power-saving mode).");
                break;
            }
        }
    }
    if (h_ref) {
        ShowWindow(h_ref, show_fix ? SW_SHOW : SW_HIDE);
        EnableWindow(h_ref, !g_busy);
    }

    int tool_ids[] = {
        ID_BTN_GUARD_TOG, ID_BTN_AB_CURVE,
        ID_BTN_REAPPLY, ID_BTN_ROLLBACK, ID_BTN_DUMP_ROM
    };
    for (size_t i = 0; i < sizeof(tool_ids) / sizeof(tool_ids[0]); ++i) {
        HWND h = GetDlgItem(g_hwnd, tool_ids[i]);
        if (h) {
            ShowWindow(h, show_tools ? SW_SHOW : SW_HIDE);
            EnableWindow(h, !g_busy);
        }
    }
    HWND h_gt = GetDlgItem(g_hwnd, ID_BTN_GUARD_TOG);
    if (h_gt) SetWindowTextW(h_gt, g_guard_enabled ? L"Disable" : L"Enable");

    if (g_log_edit) ShowWindow(g_log_edit, show_log ? SW_SHOW : SW_HIDE);
    HWND h_cp = GetDlgItem(g_hwnd, ID_BTN_COPY_REP);
    HWND h_dg = GetDlgItem(g_hwnd, ID_BTN_RUN_DIAG);
    if (h_cp) { ShowWindow(h_cp, show_log ? SW_SHOW : SW_HIDE); EnableWindow(h_cp, !g_busy); }
    if (h_dg) { ShowWindow(h_dg, show_log ? SW_SHOW : SW_HIDE); EnableWindow(h_dg, !g_busy); }

    InvalidateRect(g_hwnd, NULL, FALSE);
}

/* ---------------- Worker Thread ---------------- */

static DWORD WINAPI worker_thread_proc(LPVOID param) {
    worker_job_t *job = (worker_job_t *)param;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE hRead = NULL, hWrite = NULL;
    char *accum = NULL;
    size_t acc_len = 0, acc_cap = 0;
    DWORD exit_code = 1;

    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
        PostMessageW(job->hwnd, WM_APP_TASK_DONE, (WPARAM)job->task_kind, (LPARAM)1);
        free(job);
        return 1;
    }
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = hWrite;
    si.hStdError  = hWrite;
    si.wShowWindow = SW_HIDE;

    wchar_t cmd[1024];
    _snwprintf(cmd, 1024, L"\"%s\" %s", job->exe_path, job->args);

    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(hWrite);

    if (!ok) {
        CloseHandle(hRead);
        char *msg = _strdup("Error: nv-210mhz-fix.exe not found in the same folder.\r\n");
        PostMessageW(job->hwnd, WM_APP_LOG_LINE, 0, (LPARAM)msg);
        PostMessageW(job->hwnd, WM_APP_TASK_DONE, (WPARAM)job->task_kind, (LPARAM)2);
        free(job);
        return 2;
    }

    char buf[1024];
    DWORD nread = 0;
    while (ReadFile(hRead, buf, sizeof(buf) - 1, &nread, NULL) && nread > 0) {
        buf[nread] = '\0';
        if (acc_len + nread + 1 > acc_cap) {
            size_t ncap = acc_cap ? acc_cap * 2 : 8192;
            while (ncap < acc_len + nread + 1) ncap *= 2;
            char *na = (char *)realloc(accum, ncap);
            if (na) { accum = na; acc_cap = ncap; }
        }
        if (accum && acc_len + nread + 1 <= acc_cap) {
            memcpy(accum + acc_len, buf, nread);
            acc_len += nread;
            accum[acc_len] = '\0';
        }
        char *chunk = (char *)malloc(nread * 2 + 2);
        if (chunk) {
            size_t j = 0;
            for (DWORD i = 0; i < nread; ++i) {
                if (buf[i] == '\n' && (i == 0 || buf[i - 1] != '\r')) chunk[j++] = '\r';
                chunk[j++] = buf[i];
            }
            chunk[j] = '\0';
            PostMessageW(job->hwnd, WM_APP_LOG_LINE, 0, (LPARAM)chunk);
        }
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(hRead);

    if (job->task_kind == 1 && accum) parse_diagnose_output(accum);
    else if (job->task_kind == 2 && accum) set_clipboard_utf8(job->hwnd, accum);
    free(accum);

    PostMessageW(job->hwnd, WM_APP_TASK_DONE, (WPARAM)job->task_kind, (LPARAM)exit_code);
    free(job);
    return exit_code;
}

static void run_cli_task(const wchar_t *args, int task_kind) {
    if (g_busy) return;
    g_busy = 1;
    log_clear();
    worker_job_t *job = (worker_job_t *)calloc(1, sizeof(worker_job_t));
    if (!job) { g_busy = 0; sync_ui(); return; }
    job->hwnd = g_hwnd;
    get_sibling_exe(L"nv-210mhz-fix.exe", job->exe_path, MAX_PATH);
    _snwprintf(job->args, 512, L"%s", args);
    job->task_kind = task_kind;

    sync_ui();
    HANDLE ht = CreateThread(NULL, 0, worker_thread_proc, job, 0, NULL);
    if (ht) CloseHandle(ht);
    else { free(job); g_busy = 0; sync_ui(); }
}

static int ensure_admin_or_relaunch(void) {
    if (g_is_admin || g_demo_mode) return 1;
    wchar_t self[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, self, MAX_PATH);
    HINSTANCE res = ShellExecuteW(g_hwnd, L"runas", self, NULL, NULL, SW_SHOWNORMAL);
    if ((intptr_t)res > 32) PostQuitMessage(0);
    return 0;
}

/* ---------------- Painting ---------------- */

static void draw_box(HDC hdc, RECT r, int rad, COLORREF fill, COLORREF border) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ op = SelectObject(hdc, pen);
    if (rad > 0) RoundRect(hdc, r.left, r.top, r.right, r.bottom, rad, rad);
    else Rectangle(hdc, r.left, r.top, r.right, r.bottom);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

static void draw_hline(HDC hdc, int x1, int x2, int y, COLORREF col) {
    HPEN p = CreatePen(PS_SOLID, 1, col);
    HGDIOBJ op = SelectObject(hdc, p);
    MoveToEx(hdc, x1, y, NULL);
    LineTo(hdc, x2, y);
    SelectObject(hdc, op);
    DeleteObject(p);
}

static void draw_section_card(HDC hdc, int top, int bot, const wchar_t *header) {
    RECT r = { CARD_L, top, CARD_R, bot };
    draw_box(hdc, r, 8, COL_SURFACE, COL_BORDER);

    SetBkMode(hdc, TRANSPARENT);
    SelectObject(hdc, g_f_sec);
    SetTextColor(hdc, COL_MUTED);
    RECT rh = { INNER_L, top, INNER_R, top + SEC_HDR_H };
    DrawTextW(hdc, header, -1, &rh, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_hline(hdc, INNER_L, INNER_R, top + SEC_HDR_H, COL_DIVIDER);
}

static void draw_kv_row(HDC hdc, int y, int row_h, const wchar_t *k, const wchar_t *v,
                        int with_dot, COLORREF dot_col) {
    SetBkMode(hdc, TRANSPARENT);
    SelectObject(hdc, g_f_lbl);
    SetTextColor(hdc, COL_MUTED);
    RECT rk = { INNER_L, y, INNER_L + 104, y + row_h };
    DrawTextW(hdc, k, -1, &rk, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    int vx = INNER_L + 108;
    if (with_dot) {
        int cy = y + row_h / 2;
        HBRUSH br = CreateSolidBrush(dot_col);
        HPEN pn = CreatePen(PS_SOLID, 1, dot_col);
        HGDIOBJ ob = SelectObject(hdc, br);
        HGDIOBJ op = SelectObject(hdc, pn);
        Ellipse(hdc, vx, cy - 4, vx + 8, cy + 4);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(br);
        DeleteObject(pn);
        vx += 15;
    }

    SelectObject(hdc, g_f_val);
    SetTextColor(hdc, COL_TEXT);
    RECT rv = { vx, y, INNER_R, y + row_h };
    DrawTextW(hdc, v, -1, &rv, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void draw_tool_row_text(HDC hdc, int row_top, int right_limit,
                               const wchar_t *title, const wchar_t *desc) {
    /* Centered vertically inside TOOL_ROW_H (60px): title 11..30, desc 31..49 */
    SetBkMode(hdc, TRANSPARENT);
    SelectObject(hdc, g_f_val);
    SetTextColor(hdc, COL_TEXT);
    RECT rt = { INNER_L, row_top + 11, right_limit, row_top + 30 };
    DrawTextW(hdc, title, -1, &rt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    SelectObject(hdc, g_f_body);
    SetTextColor(hdc, COL_MUTED);
    RECT rd = { INNER_L, row_top + 31, right_limit, row_top + 49 };
    DrawTextW(hdc, desc, -1, &rd, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void paint_window(HDC hdc, RECT rc) {
    HBRUSH bg = CreateSolidBrush(COL_BG);
    FillRect(hdc, &rc, bg);
    DeleteObject(bg);

    /* Top header bar aligned to CARD_L .. CARD_R */
    RECT hdr = { 0, 0, rc.right, HDR_H };
    HBRUSH wbr = CreateSolidBrush(COL_SURFACE);
    FillRect(hdc, &hdr, wbr);
    DeleteObject(wbr);
    draw_hline(hdc, 0, rc.right, HDR_H, COL_BORDER);

    SetBkMode(hdc, TRANSPARENT);
    SelectObject(hdc, g_f_title);
    SetTextColor(hdc, COL_TEXT);
    RECT r_title = { CARD_L, 0, 290, HDR_H };
    DrawTextW(hdc, APP_TITLE, -1, &r_title, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    if (g_tab == TAB_FIX) {
        /* Card 1: Hardware Status (68..252 -> 36px hdr + 12px pad + 4*32px rows + 12px pad) */
        const int c1_bot = 252;
        draw_section_card(hdc, CARD_TOP, c1_bot, L"HARDWARE STATUS");

        const wchar_t *st_text = L"Checking...";
        COLORREF dot = COL_DOT_IDLE;
        if (!g_busy) {
            switch (g_state) {
            case WIZ_BROKEN:  st_text = L"210 MHz power bug detected"; dot = COL_DOT_ERR; break;
            case WIZ_RESTART: st_text = L"Staged - restart laptop to apply"; dot = COL_DOT_WARN; break;
            case WIZ_CONFIRM: st_text = L"Active - click Confirm Fix to lock in"; dot = COL_DOT_WARN; break;
            case WIZ_FIXED:   st_text = L"Fix active and confirmed"; dot = COL_DOT_OK; break;
            case WIZ_HEALTHY: st_text = L"Healthy (no power cap)"; dot = COL_DOT_OK; break;
            default:          st_text = L"No supported GPU found"; dot = COL_DOT_IDLE; break;
            }
        }

        wchar_t telem[96];
        _snwprintf(telem, 96, L"%s   |   %s", g_gpu.pwr_str, g_gpu.clk_str);

        int y0 = CARD_TOP + SEC_HDR_H + 10;
        draw_kv_row(hdc, y0 + 0  * 32, 32, L"GPU",       g_gpu.gpu_name, 0, 0);
        draw_kv_row(hdc, y0 + 1  * 32, 32, L"Driver",    g_gpu.drv_str,  0, 0);
        draw_kv_row(hdc, y0 + 2  * 32, 32, L"Telemetry", telem,          0, 0);
        draw_kv_row(hdc, y0 + 3  * 32, 32, L"Status",    st_text,        1, dot);

        /* Card 2: Recommended Action (268..456) */
        const int c2_top = c1_bot + CARD_GAP;
        draw_section_card(hdc, c2_top, CARD_BOT, L"RECOMMENDED ACTION");

        SelectObject(hdc, g_f_val);
        SetTextColor(hdc, COL_TEXT);
        RECT rat = { INNER_L, c2_top + SEC_HDR_H + 14, INNER_R, c2_top + SEC_HDR_H + 36 };
        DrawTextW(hdc, g_action_title, -1, &rat, DT_LEFT | DT_SINGLELINE);

        SelectObject(hdc, g_f_body);
        SetTextColor(hdc, COL_MUTED);
        RECT rad = { INNER_L, c2_top + SEC_HDR_H + 40, INNER_R, CARD_BOT - 64 };
        DrawTextW(hdc, g_action_desc, -1, &rad, DT_LEFT | DT_WORDBREAK);

    } else if (g_tab == TAB_TOOLS) {
        /* Card 1: Protection & Tuning (2 exact 60px rows: 68..224) */
        const int g1_r0  = CARD_TOP + SEC_HDR_H;              /* 104 */
        const int g1_r1  = g1_r0 + TOOL_ROW_H;                /* 164 */
        const int g1_bot = g1_r1 + TOOL_ROW_H;                /* 224 */
        draw_section_card(hdc, CARD_TOP, g1_bot, L"PROTECTION & TUNING");

        draw_tool_row_text(hdc, g1_r0, INNER_R - (TOOL_BTN_W + 16),
            g_guard_enabled ? L"87 C Thermal Guard (Enabled)" : L"87 C Thermal Guard (Disabled)",
            L"Background safety task that reverts the fix if GPU ever exceeds 87 C.");
        draw_hline(hdc, INNER_L, INNER_R, g1_r1, COL_DIVIDER);

        draw_tool_row_text(hdc, g1_r1, INNER_R - (TOOL_BTN_W + 16),
            L"Undervolt Curve Builder (ab-clean-curve)",
            L"Builds a clean 800 mV or 850 mV MSI Afterburner curve for lower temps.");

        /* Card 2: Maintenance & Recovery (3 exact 60px rows: 240..456) */
        const int g2_top = g1_bot + CARD_GAP;                 /* 240 */
        const int g2_r0  = g2_top + SEC_HDR_H;                /* 276 */
        const int g2_r1  = g2_r0 + TOOL_ROW_H;                /* 336 */
        const int g2_r2  = g2_r1 + TOOL_ROW_H;                /* 396 */
        draw_section_card(hdc, g2_top, CARD_BOT, L"MAINTENANCE & RECOVERY");

        draw_tool_row_text(hdc, g2_r0, INNER_R - (TOOL_BTN_W + 16),
            L"Re-Apply After Driver Update",
            L"Restores your verified fix quickly if an NVIDIA driver update cleared it.");
        draw_hline(hdc, INNER_L, INNER_R, g2_r1, COL_DIVIDER);

        draw_tool_row_text(hdc, g2_r1, INNER_R - (TOOL_BTN_W + 16),
            L"Restore Stock VBIOS",
            L"Deletes the registry override and reverts your GPU completely to stock.");
        draw_hline(hdc, INNER_L, INNER_R, g2_r2, COL_DIVIDER);

        draw_tool_row_text(hdc, g2_r2, INNER_R - (TOOL_BTN_W + 16),
            L"Dump Stock VBIOS (Read-Only)",
            L"Saves your original VBIOS .rom file for backup or GitHub support.");

    } else {
        /* Tab 3: Log (68..456, aligned bottom footer row) */
        draw_section_card(hdc, CARD_TOP, CARD_BOT, L"DIAGNOSTIC OUTPUT");

        SetBkMode(hdc, TRANSPARENT);
        SelectObject(hdc, g_f_body);
        SetTextColor(hdc, COL_MUTED);
        RECT rl = { INNER_L, CARD_BOT - 50, INNER_R - 262, CARD_BOT - 16 };
        DrawTextW(hdc, L"Share this output when reporting a new laptop or opening an issue.",
                  -1, &rl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    /* Crisp 1px outer frame for frameless window */
    HPEN fpen = CreatePen(PS_SOLID, 1, COL_BORDER);
    HGDIOBJ ofp = SelectObject(hdc, fpen);
    HGDIOBJ ofb = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, 0, 0, rc.right, rc.bottom);
    SelectObject(hdc, ofb);
    SelectObject(hdc, ofp);
    DeleteObject(fpen);
}

static void draw_owner_button(const DRAWITEMSTRUCT *dis) {
    HDC hdc = dis->hDC;
    RECT r = dis->rcItem;
    int id = (int)dis->CtlID;
    BOOL disabled = (dis->itemState & ODS_DISABLED) != 0;
    BOOL pressed  = (dis->itemState & ODS_SELECTED) != 0;
    BOOL hovered  = (id == g_hover_id) && !disabled;

    /* Frameless window minimize / close / demo controls */
    if (id == ID_WIN_MIN || id == ID_WIN_CLOSE || id == ID_WIN_DEMO) {
        COLORREF bg = (id == ID_WIN_CLOSE && hovered) ? RGB(232, 17, 35)
                    : (hovered ? COL_SUBTLE : COL_SURFACE);
        COLORREF fg = (id == ID_WIN_CLOSE && hovered) ? RGB(255, 255, 255) : COL_MUTED;
        HBRUSH br = CreateSolidBrush(bg);
        FillRect(hdc, &r, br);
        DeleteObject(br);

        if (id == ID_WIN_DEMO) {
            wchar_t lbl[32] = {0};
            GetWindowTextW(dis->hwndItem, lbl, 32);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, COL_MUTED);
            SelectObject(hdc, g_f_sec);
            DrawTextW(hdc, lbl, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            int cx = (r.left + r.right) / 2;
            int cy = (r.top + r.bottom) / 2;
            HPEN pn = CreatePen(PS_SOLID, 1, fg);
            HGDIOBJ op = SelectObject(hdc, pn);
            if (id == ID_WIN_MIN) {
                MoveToEx(hdc, cx - 5, cy, NULL);
                LineTo(hdc, cx + 6, cy);
            } else {
                MoveToEx(hdc, cx - 4, cy - 4, NULL);
                LineTo(hdc, cx + 5, cy + 5);
                MoveToEx(hdc, cx + 4, cy - 4, NULL);
                LineTo(hdc, cx - 5, cy + 5);
            }
            SelectObject(hdc, op);
            DeleteObject(pn);
        }
        return;
    }

    if (id == ID_TAB_FIX || id == ID_TAB_TOOLS || id == ID_TAB_LOG) {
        int active = (id == ID_TAB_FIX && g_tab == TAB_FIX) ||
                     (id == ID_TAB_TOOLS && g_tab == TAB_TOOLS) ||
                     (id == ID_TAB_LOG && g_tab == TAB_LOG);
        HBRUSH br = CreateSolidBrush(hovered && !active ? COL_SUBTLE : COL_SURFACE);
        FillRect(hdc, &r, br);
        DeleteObject(br);

        if (active) {
            RECT ul = { r.left + 12, r.bottom - 3, r.right - 12, r.bottom };
            HBRUSH ab = CreateSolidBrush(COL_ACCENT);
            FillRect(hdc, &ul, ab);
            DeleteObject(ab);
        }

        wchar_t lbl[32] = {0};
        GetWindowTextW(dis->hwndItem, lbl, 32);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, active ? COL_TEXT : COL_MUTED);
        SelectObject(hdc, g_f_tab);
        DrawTextW(hdc, lbl, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }

    int is_accent = (id == ID_BTN_PRIMARY) && !disabled &&
                    (g_state == WIZ_BROKEN || g_state == WIZ_RESTART || g_state == WIZ_CONFIRM);

    COLORREF fill   = is_accent ? (pressed ? COL_ACCENT_PRS : (hovered ? COL_ACCENT_HOV : COL_ACCENT))
                                : (disabled ? COL_BG : (pressed ? COL_DIVIDER : (hovered ? COL_SUBTLE : COL_SURFACE)));
    COLORREF border = is_accent ? fill : COL_BORDER;
    COLORREF txt    = is_accent ? RGB(255, 255, 255) : (disabled ? COL_MUTED : COL_TEXT);

    HBRUSH pbr = CreateSolidBrush(COL_SURFACE);
    FillRect(hdc, &r, pbr);
    DeleteObject(pbr);

    draw_box(hdc, r, 6, fill, border);

    wchar_t lbl[64] = {0};
    GetWindowTextW(dis->hwndItem, lbl, 64);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, txt);
    SelectObject(hdc, g_f_btn);
    DrawTextW(hdc, lbl, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static LRESULT CALLBACK btn_hover_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                       UINT_PTR uid, DWORD_PTR ref) {
    (void)uid; (void)ref;
    if (msg == WM_MOUSEMOVE) {
        int id = GetDlgCtrlID(hwnd);
        if (g_hover_id != id) {
            g_hover_id = id;
            InvalidateRect(hwnd, NULL, FALSE);
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
        }
    } else if (msg == WM_MOUSELEAVE) {
        if (g_hover_id == GetDlgCtrlID(hwnd)) {
            g_hover_id = 0;
            InvalidateRect(hwnd, NULL, FALSE);
        }
    } else if (msg == WM_SETCURSOR) {
        if (IsWindowEnabled(hwnd)) {
            SetCursor(LoadCursorW(NULL, IDC_HAND));
            return TRUE;
        }
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static HWND make_btn(HWND parent, int id, const wchar_t *text, int x, int y, int w, int h) {
    HWND hb = CreateWindowExW(0, L"BUTTON", text,
        WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
        x, y, w, h, parent, (HMENU)(intptr_t)id, GetModuleHandleW(NULL), NULL);
    SetWindowSubclass(hb, btn_hover_proc, 1, 0);
    return hb;
}

/* ---------------- Actions ---------------- */

static void handle_primary_click(void) {
    if (g_demo_mode) {
        if (g_state == WIZ_BROKEN) apply_demo_state(WIZ_RESTART);
        else if (g_state == WIZ_RESTART) apply_demo_state(WIZ_CONFIRM);
        else if (g_state == WIZ_CONFIRM) apply_demo_state(WIZ_FIXED);
        else if (g_state == WIZ_FIXED) apply_demo_state(WIZ_BROKEN);
        sync_ui();
        return;
    }

    if (g_state == WIZ_BROKEN) {
        if (!ensure_admin_or_relaunch()) return;
        if (g_gpu.driver_major >= 616) run_cli_task(L"apply --reboot-apply", 3);
        else run_cli_task(L"apply --no-prompt", 3);
    } else if (g_state == WIZ_RESTART) {
        if (MessageBoxW(g_hwnd,
            L"Restart your laptop now? Save open work first.\n\n"
            L"When Windows comes back, open this app within 3 minutes and click Confirm Fix.",
            APP_TITLE, MB_YESNO) == IDYES) {
            ShellExecuteW(g_hwnd, L"open", L"shutdown.exe", L"/r /t 0", NULL, SW_HIDE);
        }
    } else if (g_state == WIZ_CONFIRM) {
        if (!ensure_admin_or_relaunch()) return;
        run_cli_task(L"confirm", 4);
    } else if (g_state == WIZ_FIXED) {
        if (!ensure_admin_or_relaunch()) return;
        if (MessageBoxW(g_hwnd, L"Remove the fix and restore stock VBIOS?", APP_TITLE, MB_YESNO) == IDYES) {
            run_cli_task(L"rollback", 5);
        }
    } else {
        run_cli_task(L"diagnose", 1);
    }
}

/* ---------------- Window Procedure ---------------- */

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        g_br_log = CreateSolidBrush(COL_SUBTLE);

        g_f_title = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_f_tab   = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_f_sec   = CreateFontW(-11, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_f_lbl   = CreateFontW(-13, 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_f_val   = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_f_body  = CreateFontW(-12, 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_f_btn   = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_f_mono  = CreateFontW(-12, 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");

        /* Frameless window controls (top-right inside header) + tabs cleanly to their left */
        const int ctl_w = 42;
        make_btn(hwnd, ID_WIN_CLOSE, L"", WIN_W - ctl_w - 1,     1, ctl_w, HDR_H - 2);
        make_btn(hwnd, ID_WIN_MIN,   L"", WIN_W - ctl_w * 2 - 1, 1, ctl_w, HDR_H - 2);

        const int tab_w = 68;
        const int tab_right = WIN_W - ctl_w * 2 - 14;
        make_btn(hwnd, ID_TAB_FIX,   L"Fix",   tab_right - tab_w * 3, 1, tab_w, HDR_H - 2);
        make_btn(hwnd, ID_TAB_TOOLS, L"Tools", tab_right - tab_w * 2, 1, tab_w, HDR_H - 2);
        make_btn(hwnd, ID_TAB_LOG,   L"Log",   tab_right - tab_w * 1, 1, tab_w, HDR_H - 2);
        if (g_demo_mode) {
            make_btn(hwnd, ID_WIN_DEMO, L"Preview", tab_right - tab_w * 3 - 70, 1, 64, HDR_H - 2);
        }

        /* Tab 1 (Fix): Buttons aligned exactly INNER_L .. INNER_R, 18px from CARD_BOT */
        const int ref_w = 120;
        const int pri_w = INNER_W - ref_w - 10;
        const int fix_by = CARD_BOT - 18 - 38;
        make_btn(hwnd, ID_BTN_PRIMARY, L"Checking...", INNER_L,            fix_by, pri_w, 38);
        make_btn(hwnd, ID_BTN_REFRESH, L"Refresh",     INNER_R - ref_w,    fix_by, ref_w, 38);

        /* Tab 2 (Tools): Every button vertically centered in its 60px row, right-aligned to INNER_R */
        const int by_off = (TOOL_ROW_H - TOOL_BTN_H) / 2;     /* 14 */
        const int g1_r0  = CARD_TOP + SEC_HDR_H;              /* 104 */
        const int g1_r1  = g1_r0 + TOOL_ROW_H;                /* 164 */
        const int g2_top = g1_r1 + TOOL_ROW_H + CARD_GAP;     /* 240 */
        const int g2_r0  = g2_top + SEC_HDR_H;                /* 276 */
        const int g2_r1  = g2_r0 + TOOL_ROW_H;                /* 336 */
        const int g2_r2  = g2_r1 + TOOL_ROW_H;                /* 396 */

        make_btn(hwnd, ID_BTN_GUARD_TOG, L"Enable",   INNER_R - TOOL_BTN_W, g1_r0 + by_off, TOOL_BTN_W, TOOL_BTN_H);
        make_btn(hwnd, ID_BTN_AB_CURVE,  L"Launch",   INNER_R - TOOL_BTN_W, g1_r1 + by_off, TOOL_BTN_W, TOOL_BTN_H);

        make_btn(hwnd, ID_BTN_REAPPLY,   L"Re-Apply", INNER_R - TOOL_BTN_W, g2_r0 + by_off, TOOL_BTN_W, TOOL_BTN_H);
        make_btn(hwnd, ID_BTN_ROLLBACK,  L"Restore",  INNER_R - TOOL_BTN_W, g2_r1 + by_off, TOOL_BTN_W, TOOL_BTN_H);
        make_btn(hwnd, ID_BTN_DUMP_ROM,  L"Dump",     INNER_R - TOOL_BTN_W, g2_r2 + by_off, TOOL_BTN_W, TOOL_BTN_H);

        /* Tab 3 (Log): Edit box & buttons aligned exactly INNER_L .. INNER_R */
        const int log_top = CARD_TOP + SEC_HDR_H + 14;        /* 118 */
        const int log_btn_y = CARD_BOT - 16 - 34;             /* 406 */
        const int log_h = log_btn_y - 12 - log_top;           /* 276 */
        g_log_edit = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
            INNER_L, log_top, INNER_W, log_h, hwnd, (HMENU)ID_EDIT_LOG, GetModuleHandleW(NULL), NULL);
        SendMessageW(g_log_edit, WM_SETFONT, (WPARAM)g_f_mono, TRUE);

        make_btn(hwnd, ID_BTN_RUN_DIAG, L"Re-Run Diagnose", INNER_R - 126 - 8 - 116, log_btn_y, 126, 34);
        make_btn(hwnd, ID_BTN_COPY_REP, L"Copy Report",     INNER_R - 116,           log_btn_y, 116, 34);

        if (g_demo_mode) {
            apply_demo_state(WIZ_BROKEN);
            sync_ui();
        } else {
            sync_ui();
            run_cli_task(L"diagnose", 1);
        }
        return 0;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HGDIOBJ ob = SelectObject(mem, bmp);
        paint_window(mem, rc);
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, ob);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_NCCALCSIZE:
        if (wp) return 0;
        return DefWindowProcW(hwnd, msg, wp, lp);

    case WM_NCPAINT:
        return 0;

    case WM_NCACTIVATE:
        return TRUE;

    case WM_NCHITTEST: {
        POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
        ScreenToClient(hwnd, &pt);
        if (pt.y >= 0 && pt.y < HDR_H) return HTCAPTION;
        return HTCLIENT;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_DRAWITEM:
        draw_owner_button((const DRAWITEMSTRUCT *)lp);
        return TRUE;

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        if ((HWND)lp == g_log_edit) {
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, COL_TEXT);
            SetBkColor(hdc, COL_SUBTLE);
            return (LRESULT)g_br_log;
        }
        break;

    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == ID_WIN_CLOSE)      { PostMessageW(hwnd, WM_CLOSE, 0, 0); }
        else if (id == ID_WIN_MIN)   { SendMessageW(hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0); }
        else if (id == ID_WIN_DEMO)  {
            HMENU mprev = CreatePopupMenu();
            AppendMenuW(mprev, MF_STRING, IDM_DEMO_BROKEN,  L"1. Bug Detected (210 MHz / 752 W)");
            AppendMenuW(mprev, MF_STRING, IDM_DEMO_RESTART, L"2. Restart Required");
            AppendMenuW(mprev, MF_STRING, IDM_DEMO_CONFIRM, L"3. Confirm Fix (Post-Restart)");
            AppendMenuW(mprev, MF_STRING, IDM_DEMO_FIXED,   L"4. Fixed & Active");
            RECT br;
            GetWindowRect(GetDlgItem(hwnd, ID_WIN_DEMO), &br);
            TrackPopupMenu(mprev, TPM_LEFTALIGN | TPM_TOPALIGN, br.left, br.bottom, 0, hwnd, NULL);
            DestroyMenu(mprev);
        }
        else if (id == ID_TAB_FIX)   { g_tab = TAB_FIX;   sync_ui(); }
        else if (id == ID_TAB_TOOLS) { g_tab = TAB_TOOLS; sync_ui(); }
        else if (id == ID_TAB_LOG)   { g_tab = TAB_LOG;   sync_ui(); }
        else if (id == ID_BTN_PRIMARY) { handle_primary_click(); }
        else if (id == ID_BTN_REFRESH || id == ID_BTN_RUN_DIAG) {
            if (g_demo_mode) { apply_demo_state(g_state); sync_ui(); }
            else run_cli_task(L"diagnose", 1);
        } else if (id == ID_BTN_GUARD_TOG) {
            if (g_demo_mode) {
                g_guard_enabled = !g_guard_enabled;
                sync_ui();
            } else if (ensure_admin_or_relaunch()) {
                run_cli_task(g_guard_enabled ? L"disable-guard" : L"enable-guard", 3);
            }
        } else if (id == ID_BTN_AB_CURVE) {
            wchar_t ab[MAX_PATH];
            get_sibling_exe(L"ab-clean-curve.exe", ab, MAX_PATH);
            if (GetFileAttributesW(ab) == INVALID_FILE_ATTRIBUTES)
                MessageBoxW(hwnd, L"ab-clean-curve.exe not found in the same folder.", APP_TITLE, MB_OK);
            else
                ShellExecuteW(hwnd, L"open", ab, NULL, NULL, SW_SHOWNORMAL);
        } else if (id == ID_BTN_REAPPLY) {
            if (g_demo_mode) MessageBoxW(hwnd, L"[Demo] Re-applies saved fix after a driver update.", APP_TITLE, MB_OK);
            else if (ensure_admin_or_relaunch()) {
                run_cli_task(g_gpu.driver_major >= 616 ? L"reapply --reboot-apply" : L"reapply --no-prompt", 3);
            }
        } else if (id == ID_BTN_ROLLBACK) {
            if (g_demo_mode) { apply_demo_state(WIZ_BROKEN); g_tab = TAB_FIX; sync_ui(); }
            else if (ensure_admin_or_relaunch()) {
                if (MessageBoxW(hwnd, L"Remove the fix and restore stock VBIOS?", APP_TITLE, MB_YESNO) == IDYES)
                    run_cli_task(L"rollback", 5);
            }
        } else if (id == ID_BTN_DUMP_ROM) {
            if (g_demo_mode) MessageBoxW(hwnd, L"[Demo] Saves read-only stock VBIOS dump.", APP_TITLE, MB_OK);
            else { g_tab = TAB_LOG; run_cli_task(L"diagnose --dump-vbios", 6); }
        } else if (id == ID_BTN_COPY_REP) {
            if (g_demo_mode) {
                set_clipboard_utf8(hwnd, "NVIDIA GeForce RTX 3060 Laptop GPU | Driver 621.47 | 752.7 W -> 20.7 W");
                MessageBoxW(hwnd, L"Diagnostic report copied to clipboard.", APP_TITLE, MB_OK);
            } else {
                run_cli_task(L"diagnose --report", 2);
            }
        } else if (id == IDM_DEMO_BROKEN)  { apply_demo_state(WIZ_BROKEN);  g_tab = TAB_FIX; sync_ui(); }
        else if (id == IDM_DEMO_RESTART)   { apply_demo_state(WIZ_RESTART); g_tab = TAB_FIX; sync_ui(); }
        else if (id == IDM_DEMO_CONFIRM)   { apply_demo_state(WIZ_CONFIRM); g_tab = TAB_FIX; sync_ui(); }
        else if (id == IDM_DEMO_FIXED)     { apply_demo_state(WIZ_FIXED);   g_tab = TAB_FIX; sync_ui(); }
        return 0;
    }

    case WM_APP_LOG_LINE: {
        char *chunk = (char *)lp;
        if (chunk) { log_append_utf8(chunk); free(chunk); }
        return 0;
    }

    case WM_APP_TASK_DONE: {
        int kind = (int)wp;
        DWORD ec = (DWORD)lp;
        g_busy = 0;
        if (kind == 2 && ec == 0) {
            MessageBoxW(hwnd, L"Diagnostic report copied to clipboard.", APP_TITLE, MB_OK);
        } else if ((kind == 3 || kind == 4 || kind == 5 || kind == 6) && ec != 0) {
            /* Keep error output visible instead of overwriting with diagnose */
            g_tab = TAB_LOG;
            sync_ui();
            return 0;
        } else if (kind == 3 || kind == 4 || kind == 5) {
            run_cli_task(L"diagnose", 1);
            return 0;
        }
        sync_ui();
        return 0;
    }

    case WM_DESTROY:
        DeleteObject(g_f_title);
        DeleteObject(g_f_tab);
        DeleteObject(g_f_sec);
        DeleteObject(g_f_lbl);
        DeleteObject(g_f_val);
        DeleteObject(g_f_body);
        DeleteObject(g_f_btn);
        DeleteObject(g_f_mono);
        DeleteObject(g_br_log);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR lpCmd, int nShow) {
    (void)hPrev;
    if (lpCmd && wcsstr(lpCmd, L"--demo") != NULL) g_demo_mode = 1;
    g_is_admin = check_is_admin();

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"Nv210MhzCleanGui";
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    int w = WIN_W;
    int h = WIN_H;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, APP_TITLE, style,
                                sx, sy, w, h, NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;
    SetWindowPos(hwnd, NULL, sx, sy, w, h, SWP_FRAMECHANGED | SWP_NOZORDER);

    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}
