#ifndef NV_WIN32_SAFETY_H
#define NV_WIN32_SAFETY_H

#include "common_win32.h"

extern const wchar_t *TASK_ROLLBACK_TIMER;
extern const wchar_t *TASK_ROLLBACK_BOOT;
extern const wchar_t *TASK_THERMAL_GUARD;

void delete_scheduled_task_quiet(const wchar_t *task_name);
int create_rollback_tasks(const wchar_t *exe_path, char *err_out, size_t err_out_sz);
int create_reboot_rollback_task(const wchar_t *exe_path, char *err_out, size_t err_out_sz);
void mark_confirm_pending(const wchar_t *exe_path);
void clear_rollback_tasks(void);

int enable_thermal_guard_task(const wchar_t *exe_path, char *err_out, size_t err_out_sz);
void disable_thermal_guard_task(void);

int write_emergency_undo_cmd(const wchar_t *bak_dir, const wchar_t *full_reg_subkey);
int check_v2_health_ok(
    uint32_t power_mw,
    uint64_t event_reasons,
    uint32_t gfx_mhz,
    uint32_t tgp_max_mw,
    uint32_t *out_ceiling_mw
);

#endif /* NV_WIN32_SAFETY_H */
