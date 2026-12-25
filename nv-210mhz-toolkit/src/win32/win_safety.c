#include "win_safety.h"

const wchar_t *TASK_ROLLBACK_TIMER = L"Nv210RollbackTimer";
const wchar_t *TASK_ROLLBACK_BOOT  = L"Nv210BootRollback";
const wchar_t *TASK_THERMAL_GUARD  = L"Nv210ThermalGuard";

static const wchar_t *LEGACY_ROLLBACK_TIMER = L"DellNv210RollbackTimer";
static const wchar_t *LEGACY_ROLLBACK_BOOT  = L"DellNv210BootRollback";
static const wchar_t *LEGACY_THERMAL_GUARD  = L"DellNv210ThermalGuard";

void delete_scheduled_task_quiet(const wchar_t *task_name) {
    wchar_t cmd[256];
    DWORD code = 0;
    char buf[512];
    _snwprintf(cmd, 256, L"schtasks.exe /Delete /TN \"%s\" /F", task_name);
    run_cmd_capture_w(cmd, &code, buf, sizeof(buf));
}

static int xml_escape_w(const wchar_t *src, wchar_t *dst, size_t dst_cch) {
    size_t pos = 0;
    if (!dst || dst_cch == 0) return 0;
    if (!src) { dst[0] = L'\0'; return 1; }
    for (const wchar_t *p = src; *p; ++p) {
        const wchar_t *rep = NULL;
        wchar_t ch = *p;
        if (ch == L'&') rep = L"&amp;";
        else if (ch == L'<') rep = L"&lt;";
        else if (ch == L'>') rep = L"&gt;";
        else if (ch == L'"') rep = L"&quot;";
        else if (ch == L'\'') rep = L"&apos;";
        if (rep) {
            size_t rlen = wcslen(rep);
            if (pos + rlen >= dst_cch) return 0;
            memcpy(dst + pos, rep, rlen * sizeof(wchar_t));
            pos += rlen;
        } else {
            if (pos + 1 >= dst_cch) return 0;
            dst[pos++] = ch;
        }
    }
    dst[pos] = L'\0';
    return 1;
}

static int register_scheduled_task_xml_ex(
    const wchar_t *task_name,
    const wchar_t *exe_path,
    const wchar_t *args,
    const SYSTEMTIME *once_st,
    const wchar_t *boot_delay_iso,
    char *err_out,
    size_t err_out_sz
) {
    if (err_out && err_out_sz) err_out[0] = '\0';

    wchar_t esc_exe[MAX_PATH * 2];
    wchar_t esc_args[512];
    if (!xml_escape_w(exe_path, esc_exe, sizeof(esc_exe) / sizeof(esc_exe[0])) ||
        !xml_escape_w(args, esc_args, sizeof(esc_args) / sizeof(esc_args[0]))) {
        if (err_out && err_out_sz) snprintf(err_out, err_out_sz, "XML path escape overflow");
        return 0;
    }

    wchar_t trigger_xml[256];
    int tn = -1;
    if (once_st) {
        tn = _snwprintf(trigger_xml, 256,
            L"<TimeTrigger><StartBoundary>%04u-%02u-%02uT%02u:%02u:%02u</StartBoundary><Enabled>true</Enabled></TimeTrigger>",
            once_st->wYear, once_st->wMonth, once_st->wDay,
            once_st->wHour, once_st->wMinute, once_st->wSecond);
    } else if (boot_delay_iso && boot_delay_iso[0]) {
        tn = _snwprintf(trigger_xml, 256,
            L"<BootTrigger><Delay>%s</Delay><Enabled>true</Enabled></BootTrigger>",
            boot_delay_iso);
    } else {
        tn = _snwprintf(trigger_xml, 256, L"<BootTrigger><Enabled>true</Enabled></BootTrigger>");
    }
    if (tn < 0 || tn >= 256) {
        if (err_out && err_out_sz) snprintf(err_out, err_out_sz, "trigger XML overflow");
        return 0;
    }

    /* Task Scheduler 1.2 UTF-16LE XML with ISO-8601 boundary & S-1-5-18 LocalSystem SID
     * avoids schtasks /SD locale short-date mismatch and localized SYSTEM account names. */
    wchar_t xml_buf[4096];
    xml_buf[0] = (wchar_t)0xFEFFu;
    int xn = _snwprintf(xml_buf + 1, 4095,
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"  <Triggers>\r\n"
        L"    %s\r\n"
        L"  </Triggers>\r\n"
        L"  <Principals>\r\n"
        L"    <Principal id=\"Author\">\r\n"
        L"      <UserId>S-1-5-18</UserId>\r\n"
        L"      <RunLevel>HighestAvailable</RunLevel>\r\n"
        L"    </Principal>\r\n"
        L"  </Principals>\r\n"
        L"  <Settings>\r\n"
        L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
        L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
        L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
        L"    <AllowHardTerminate>true</AllowHardTerminate>\r\n"
        L"    <StartWhenAvailable>true</StartWhenAvailable>\r\n"
        L"    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>\r\n"
        L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
        L"    <Enabled>true</Enabled>\r\n"
        L"    <Hidden>false</Hidden>\r\n"
        L"    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>\r\n"
        L"  </Settings>\r\n"
        L"  <Actions Context=\"Author\">\r\n"
        L"    <Exec>\r\n"
        L"      <Command>%s</Command>\r\n"
        L"      <Arguments>%s</Arguments>\r\n"
        L"    </Exec>\r\n"
        L"  </Actions>\r\n"
        L"</Task>\r\n",
        trigger_xml, esc_exe, esc_args);
    if (xn < 0 || xn >= 4095) {
        if (err_out && err_out_sz) snprintf(err_out, err_out_sz, "task XML overflow");
        return 0;
    }

    wchar_t tmp_dir[MAX_PATH], xml_path[MAX_PATH];
    DWORD tlen = GetTempPathW(MAX_PATH, tmp_dir);
    if (tlen == 0 || tlen >= MAX_PATH) {
        if (err_out && err_out_sz) snprintf(err_out, err_out_sz, "GetTempPathW failed (%lu)", GetLastError());
        return 0;
    }
    int pn = _snwprintf(xml_path, MAX_PATH, L"%snv210-task-%lu-%lu.xml",
                        tmp_dir, (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
    if (pn < 0 || pn >= MAX_PATH) {
        if (err_out && err_out_sz) snprintf(err_out, err_out_sz, "temp XML path overflow");
        return 0;
    }

    if (!write_file_bytes_w(xml_path, xml_buf, ((size_t)xn + 1u) * sizeof(wchar_t))) {
        if (err_out && err_out_sz) snprintf(err_out, err_out_sz, "failed to write temp task XML");
        return 0;
    }

    wchar_t cmd[1024];
    char out[1024] = {0};
    DWORD code = 1;
    int cn = _snwprintf(cmd, 1024, L"schtasks.exe /Create /TN \"%s\" /XML \"%s\" /F", task_name, xml_path);
    int ran = (cn > 0 && cn < 1024) ? run_cmd_capture_w(cmd, &code, out, sizeof(out)) : 0;
    DeleteFileW(xml_path);

    if (!ran || code != 0) {
        for (size_t i = 0; out[i]; ++i) {
            if (out[i] == '\r' || out[i] == '\n') out[i] = ' ';
        }
        size_t olen = strlen(out);
        while (olen > 0 && out[olen - 1] == ' ') out[--olen] = '\0';
        if (err_out && err_out_sz) {
            snprintf(err_out, err_out_sz, "schtasks exit=%lu%s%s",
                     (unsigned long)code, olen ? ": " : "", olen ? out : "");
        }
        return 0;
    }
    return 1;
}

int create_rollback_tasks(const wchar_t *exe_path, char *err_out, size_t err_out_sz) {
    clear_rollback_tasks();
    if (!register_scheduled_task_xml_ex(TASK_ROLLBACK_BOOT, exe_path, L"rollback --auto", NULL, NULL, err_out, err_out_sz)) {
        return 0;
    }

    SYSTEMTIME st;
    FILETIME ft;
    ULARGE_INTEGER uli;
    GetLocalTime(&st);
    SystemTimeToFileTime(&st, &ft);
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    uli.QuadPart += 120ULL * 10000000ULL;
    ft.dwLowDateTime = uli.LowPart;
    ft.dwHighDateTime = uli.HighPart;
    FileTimeToSystemTime(&ft, &st);

    if (!register_scheduled_task_xml_ex(TASK_ROLLBACK_TIMER, exe_path, L"rollback --auto", &st, NULL, err_out, err_out_sz)) {
        delete_scheduled_task_quiet(TASK_ROLLBACK_BOOT);
        return 0;
    }
    return 1;
}

static void get_pending_confirm_flag_path(const wchar_t *exe_path, wchar_t *out, size_t cap) {
    wchar_t base[MAX_PATH] = {0};
    if (exe_path && exe_path[0]) {
        wcsncpy(base, exe_path, MAX_PATH - 1);
    } else {
        GetModuleFileNameW(NULL, base, MAX_PATH);
    }
    wchar_t *slash = wcsrchr(base, L'\\');
    if (slash) *slash = L'\0';
    _snwprintf(out, cap, L"%s\\backups\\reboot-confirm.pending", base);
}

void mark_confirm_pending(const wchar_t *exe_path) {
    wchar_t flag_path[MAX_PATH];
    get_pending_confirm_flag_path(exe_path, flag_path, MAX_PATH);
    const char marker[] = "pending-confirm\r\n";
    write_file_bytes_w(flag_path, marker, sizeof(marker) - 1);
}

int create_reboot_rollback_task(const wchar_t *exe_path, char *err_out, size_t err_out_sz) {
    clear_rollback_tasks();
    if (!register_scheduled_task_xml_ex(TASK_ROLLBACK_BOOT, exe_path, L"rollback --auto", NULL, L"PT3M", err_out, err_out_sz)) {
        return 0;
    }
    mark_confirm_pending(exe_path);
    return 1;
}

void clear_rollback_tasks(void) {
    delete_scheduled_task_quiet(TASK_ROLLBACK_TIMER);
    delete_scheduled_task_quiet(TASK_ROLLBACK_BOOT);
    delete_scheduled_task_quiet(LEGACY_ROLLBACK_TIMER);
    delete_scheduled_task_quiet(LEGACY_ROLLBACK_BOOT);
    wchar_t flag_path[MAX_PATH];
    get_pending_confirm_flag_path(NULL, flag_path, MAX_PATH);
    DeleteFileW(flag_path);
}

int enable_thermal_guard_task(const wchar_t *exe_path, char *err_out, size_t err_out_sz) {
    delete_scheduled_task_quiet(LEGACY_THERMAL_GUARD);
    return register_scheduled_task_xml_ex(TASK_THERMAL_GUARD, exe_path, L"guard-loop", NULL, NULL, err_out, err_out_sz);
}

void disable_thermal_guard_task(void) {
    delete_scheduled_task_quiet(TASK_THERMAL_GUARD);
    delete_scheduled_task_quiet(LEGACY_THERMAL_GUARD);
}

int write_emergency_undo_cmd(const wchar_t *bak_dir, const wchar_t *full_reg_subkey) {
    wchar_t cmd_path[MAX_PATH];
    int n = _snwprintf(cmd_path, MAX_PATH, L"%s\\EMERGENCY-UNDO.cmd", bak_dir);
    if (n <= 0 || n >= MAX_PATH) return 0;

    char reg_utf8[512] = {0};
    if (WideCharToMultiByte(CP_UTF8, 0, full_reg_subkey, -1, reg_utf8, sizeof(reg_utf8), NULL, NULL) <= 0) {
        return 0;
    }

    char body[2048];
    int len = snprintf(body, sizeof(body),
        "@echo off\r\n"
        "echo Removing NVIDIA VBIOS registry override and rollback tasks...\r\n"
        "reg delete \"HKLM\\%s\" /v vbios /f\r\n"
        "schtasks /Delete /TN \"Nv210RollbackTimer\" /F 2>nul\r\n"
        "schtasks /Delete /TN \"Nv210BootRollback\" /F 2>nul\r\n"
        "schtasks /Delete /TN \"Nv210ThermalGuard\" /F 2>nul\r\n"
        "schtasks /Delete /TN \"DellNv210RollbackTimer\" /F 2>nul\r\n"
        "schtasks /Delete /TN \"DellNv210BootRollback\" /F 2>nul\r\n"
        "schtasks /Delete /TN \"DellNv210ThermalGuard\" /F 2>nul\r\n"
        "echo Done. Reboot Windows now to load your stock hardware VBIOS.\r\n"
        "pause\r\n",
        reg_utf8);
    if (len <= 0 || (size_t)len >= sizeof(body)) return 0;
    return write_file_bytes_w(cmd_path, body, (size_t)len);
}

int check_v2_health_ok(
    uint32_t power_mw,
    uint64_t event_reasons,
    uint32_t gfx_mhz,
    uint32_t tgp_max_mw,
    uint32_t *out_ceiling_mw
) {
    uint32_t ceiling_mw = (tgp_max_mw > 0) ? (uint32_t)(((uint64_t)tgp_max_mw * 3u) / 2u) : 220000u;
    if (ceiling_mw < 60000u) ceiling_mw = 60000u;
    if (out_ceiling_mw) *out_ceiling_mw = ceiling_mw;
    if (power_mw > ceiling_mw || ((event_reasons & 0x4ULL) != 0 && gfx_mhz <= 350u)) {
        return 0;
    }
    return 1;
}
