/*
 * nv-210mhz-gui (Linux native GTK3 frontend)
 * Zero build-time GTK dev headers required: dynamically loads libgtk-3.so.0 at runtime.
 * Matches the Windows GUI's clean 3-tab (Fix / Tools / Log) layout & cohesive palette.
 */
#define _POSIX_C_SOURCE 200809L

#include <dlfcn.h>
#include <libgen.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define GUI_VERSION "v3.2.1"
#define APP_TITLE   "NVIDIA Mobile 210 MHz Fix"

/* Minimal opaque GTK3/GLib/GObject ABI types */
typedef void *gpointer;
typedef int gboolean;
typedef unsigned int guint;
typedef unsigned long gulong;
typedef const char gchar;
typedef struct _GtkWidget GtkWidget;
typedef struct _GtkContainer GtkContainer;
typedef struct _GtkBox GtkBox;
typedef struct _GtkWindow GtkWindow;
typedef struct _GtkLabel GtkLabel;
typedef struct _GtkButton GtkButton;
typedef struct _GtkStack GtkStack;
typedef struct _GtkTextView GtkTextView;
typedef struct _GtkTextBuffer GtkTextBuffer;
typedef struct _GtkCssProvider GtkCssProvider;
typedef struct _GtkStyleContext GtkStyleContext;
typedef struct _GtkClipboard GtkClipboard;
typedef struct _GtkFileChooser GtkFileChooser;
typedef struct _GdkScreen GdkScreen;
typedef struct _GdkDisplay GdkDisplay;

typedef void (*GCallback)(void);
typedef gboolean (*GSourceFunc)(gpointer data);

/* GTK3 function table loaded via dlopen */
typedef struct {
    void (*gtk_init)(int *argc, char ***argv);
    void (*gtk_main)(void);
    void (*gtk_main_quit)(void);
    GtkWidget *(*gtk_window_new)(int type);
    void (*gtk_window_set_title)(GtkWindow *w, const char *title);
    void (*gtk_window_set_default_size)(GtkWindow *w, int width, int height);
    void (*gtk_window_set_resizable)(GtkWindow *w, gboolean resizable);
    void (*gtk_window_set_position)(GtkWindow *w, int pos);
    GtkWidget *(*gtk_box_new)(int orientation, int spacing);
    void (*gtk_box_pack_start)(GtkBox *box, GtkWidget *child, gboolean expand, gboolean fill, guint pad);
    void (*gtk_box_pack_end)(GtkBox *box, GtkWidget *child, gboolean expand, gboolean fill, guint pad);
    void (*gtk_container_add)(GtkContainer *c, GtkWidget *w);
    void (*gtk_container_set_border_width)(GtkContainer *c, guint w);
    GtkWidget *(*gtk_label_new)(const char *str);
    void (*gtk_label_set_text)(GtkLabel *l, const char *str);
    void (*gtk_label_set_xalign)(GtkLabel *l, float xalign);
    void (*gtk_label_set_line_wrap)(GtkLabel *l, gboolean wrap);
    void (*gtk_label_set_max_width_chars)(GtkLabel *l, int n);
    void (*gtk_label_set_ellipsize)(GtkLabel *l, int mode);
    GtkWidget *(*gtk_button_new_with_label)(const char *label);
    void (*gtk_button_set_label)(GtkButton *b, const char *label);
    GtkWidget *(*gtk_separator_new)(int orientation);
    GtkWidget *(*gtk_stack_new)(void);
    void (*gtk_stack_add_named)(GtkStack *s, GtkWidget *child, const char *name);
    void (*gtk_stack_set_visible_child_name)(GtkStack *s, const char *name);
    GtkWidget *(*gtk_scrolled_window_new)(gpointer hadj, gpointer vadj);
    void (*gtk_scrolled_window_set_policy)(gpointer sw, int hp, int vp);
    GtkWidget *(*gtk_text_view_new)(void);
    void (*gtk_text_view_set_editable)(GtkTextView *tv, gboolean ed);
    void (*gtk_text_view_set_cursor_visible)(GtkTextView *tv, gboolean vis);
    void (*gtk_text_view_set_monospace)(GtkTextView *tv, gboolean mono);
    GtkTextBuffer *(*gtk_text_view_get_buffer)(GtkTextView *tv);
    void (*gtk_text_buffer_set_text)(GtkTextBuffer *buf, const char *text, int len);
    void (*gtk_widget_show_all)(GtkWidget *w);
    void (*gtk_widget_set_sensitive)(GtkWidget *w, gboolean sens);
    void (*gtk_widget_set_size_request)(GtkWidget *w, int w_px, int h_px);
    void (*gtk_widget_set_hexpand)(GtkWidget *w, gboolean exp);
    void (*gtk_widget_set_vexpand)(GtkWidget *w, gboolean exp);
    void (*gtk_widget_set_valign)(GtkWidget *w, int align);
    void (*gtk_widget_set_halign)(GtkWidget *w, int align);
    void (*gtk_widget_set_margin_top)(GtkWidget *w, int m);
    void (*gtk_widget_set_margin_bottom)(GtkWidget *w, int m);
    void (*gtk_widget_set_margin_start)(GtkWidget *w, int m);
    void (*gtk_widget_set_margin_end)(GtkWidget *w, int m);
    void (*gtk_widget_destroy)(GtkWidget *w);
    GtkStyleContext *(*gtk_widget_get_style_context)(GtkWidget *w);
    void (*gtk_style_context_add_class)(GtkStyleContext *ctx, const char *cls);
    void (*gtk_style_context_remove_class)(GtkStyleContext *ctx, const char *cls);
    GtkCssProvider *(*gtk_css_provider_new)(void);
    gboolean (*gtk_css_provider_load_from_data)(GtkCssProvider *p, const char *data, long len, gpointer *err);
    GdkScreen *(*gdk_screen_get_default)(void);
    void (*gtk_style_context_add_provider_for_screen)(GdkScreen *s, gpointer p, guint prio);
    GtkClipboard *(*gtk_clipboard_get_default)(GdkDisplay *d);
    GdkDisplay *(*gdk_display_get_default)(void);
    void (*gtk_clipboard_set_text)(GtkClipboard *cb, const char *text, int len);
    GtkWidget *(*gtk_file_chooser_dialog_new)(const char *title, GtkWindow *parent, int action,
                                              const char *btn1, int r1, const char *btn2, int r2, ...);
    int (*gtk_dialog_run)(gpointer dlg);
    char *(*gtk_file_chooser_get_filename)(GtkFileChooser *fc);
    void (*gtk_file_chooser_set_current_name)(GtkFileChooser *fc, const char *name);
    gulong (*g_signal_connect_data)(gpointer inst, const char *sig, GCallback cb,
                                    gpointer data, gpointer destroy, int flags);
    guint (*g_idle_add)(GSourceFunc fn, gpointer data);
    void (*g_free)(gpointer mem);
} gtk_api_t;

static gtk_api_t G;

#define LOAD_SYM(h, name) do { \
    *(void **)(&G.name) = dlsym(h, #name); \
    if (!G.name) { fprintf(stderr, "Missing GTK3 symbol: %s\n", #name); return 0; } \
} while (0)

static int load_gtk3(void) {
    void *h = dlopen("libgtk-3.so.0", RTLD_LAZY | RTLD_GLOBAL);
    if (!h) {
        fprintf(stderr, "Error: libgtk-3.so.0 not found (%s)\n", dlerror());
        return 0;
    }
    LOAD_SYM(h, gtk_init);
    LOAD_SYM(h, gtk_main);
    LOAD_SYM(h, gtk_main_quit);
    LOAD_SYM(h, gtk_window_new);
    LOAD_SYM(h, gtk_window_set_title);
    LOAD_SYM(h, gtk_window_set_default_size);
    LOAD_SYM(h, gtk_window_set_resizable);
    LOAD_SYM(h, gtk_window_set_position);
    LOAD_SYM(h, gtk_box_new);
    LOAD_SYM(h, gtk_box_pack_start);
    LOAD_SYM(h, gtk_box_pack_end);
    LOAD_SYM(h, gtk_container_add);
    LOAD_SYM(h, gtk_container_set_border_width);
    LOAD_SYM(h, gtk_label_new);
    LOAD_SYM(h, gtk_label_set_text);
    LOAD_SYM(h, gtk_label_set_xalign);
    LOAD_SYM(h, gtk_label_set_line_wrap);
    LOAD_SYM(h, gtk_label_set_max_width_chars);
    LOAD_SYM(h, gtk_label_set_ellipsize);
    LOAD_SYM(h, gtk_button_new_with_label);
    LOAD_SYM(h, gtk_button_set_label);
    LOAD_SYM(h, gtk_separator_new);
    LOAD_SYM(h, gtk_stack_new);
    LOAD_SYM(h, gtk_stack_add_named);
    LOAD_SYM(h, gtk_stack_set_visible_child_name);
    LOAD_SYM(h, gtk_scrolled_window_new);
    LOAD_SYM(h, gtk_scrolled_window_set_policy);
    LOAD_SYM(h, gtk_text_view_new);
    LOAD_SYM(h, gtk_text_view_set_editable);
    LOAD_SYM(h, gtk_text_view_set_cursor_visible);
    LOAD_SYM(h, gtk_text_view_set_monospace);
    LOAD_SYM(h, gtk_text_view_get_buffer);
    LOAD_SYM(h, gtk_text_buffer_set_text);
    LOAD_SYM(h, gtk_widget_show_all);
    LOAD_SYM(h, gtk_widget_set_sensitive);
    LOAD_SYM(h, gtk_widget_set_size_request);
    LOAD_SYM(h, gtk_widget_set_hexpand);
    LOAD_SYM(h, gtk_widget_set_vexpand);
    LOAD_SYM(h, gtk_widget_set_valign);
    LOAD_SYM(h, gtk_widget_set_halign);
    LOAD_SYM(h, gtk_widget_set_margin_top);
    LOAD_SYM(h, gtk_widget_set_margin_bottom);
    LOAD_SYM(h, gtk_widget_set_margin_start);
    LOAD_SYM(h, gtk_widget_set_margin_end);
    LOAD_SYM(h, gtk_widget_destroy);
    LOAD_SYM(h, gtk_widget_get_style_context);
    LOAD_SYM(h, gtk_style_context_add_class);
    LOAD_SYM(h, gtk_style_context_remove_class);
    LOAD_SYM(h, gtk_css_provider_new);
    LOAD_SYM(h, gtk_css_provider_load_from_data);
    LOAD_SYM(h, gdk_screen_get_default);
    LOAD_SYM(h, gtk_style_context_add_provider_for_screen);
    LOAD_SYM(h, gtk_clipboard_get_default);
    LOAD_SYM(h, gdk_display_get_default);
    LOAD_SYM(h, gtk_clipboard_set_text);
    LOAD_SYM(h, gtk_file_chooser_dialog_new);
    LOAD_SYM(h, gtk_dialog_run);
    LOAD_SYM(h, gtk_file_chooser_get_filename);
    LOAD_SYM(h, gtk_file_chooser_set_current_name);
    LOAD_SYM(h, g_signal_connect_data);
    LOAD_SYM(h, g_idle_add);
    LOAD_SYM(h, g_free);
    return 1;
}

static const char *APP_CSS =
    "window { background-color: #F3F4F6; color: #181A1E; font-family: Sans; font-size: 13px; }\n"
    ".header-bar { background-color: #FFFFFF; border-bottom: 1px solid #DADEE4; padding: 0 24px; min-height: 48px; }\n"
    ".brand-title { font-size: 15px; font-weight: 600; color: #181A1E; }\n"
    ".tab-btn { background: transparent; border: none; border-bottom: 3px solid transparent; border-radius: 0; "
    "           color: #606770; font-weight: 600; padding: 12px 16px; box-shadow: none; }\n"
    ".tab-btn:hover { background-color: #F8F9FB; color: #181A1E; }\n"
    ".tab-btn.active { color: #181A1E; border-bottom: 3px solid #1B8A4C; }\n"
    ".card { background-color: #FFFFFF; border: 1px solid #DADEE4; border-radius: 8px; padding: 0; }\n"
    ".sec-hdr { font-size: 11px; font-weight: 700; color: #606770; letter-spacing: 0.5px; padding: 11px 20px; }\n"
    ".divider { background-color: #EAEDF1; min-height: 1px; margin: 0 20px; }\n"
    ".kv-key { color: #606770; font-size: 13px; }\n"
    ".kv-val { color: #181A1E; font-size: 13px; font-weight: 600; }\n"
    ".dot-err { color: #C62828; font-weight: 700; }\n"
    ".dot-ok  { color: #1B8A4C; font-weight: 700; }\n"
    ".dot-idle { color: #8C939E; font-weight: 700; }\n"
    ".act-title { font-size: 13px; font-weight: 600; color: #181A1E; }\n"
    ".act-desc { font-size: 12px; color: #606770; }\n"
    ".btn-primary { background-color: #1B8A4C; background-image: none; color: #FFFFFF; border: 1px solid #1B8A4C; "
    "               border-radius: 6px; font-weight: 600; padding: 8px 16px; box-shadow: none; }\n"
    ".btn-primary:hover { background-color: #167540; border-color: #167540; }\n"
    ".btn-neutral { background-color: #FFFFFF; background-image: none; color: #181A1E; border: 1px solid #DADEE4; "
    "               border-radius: 6px; font-weight: 600; padding: 6px 14px; box-shadow: none; }\n"
    ".btn-neutral:hover { background-color: #F8F9FB; }\n"
    ".log-view { background-color: #F8F9FB; color: #181A1E; font-size: 12px; padding: 8px; }\n"
    "scrolledwindow.log-frame { border: 1px solid #DADEE4; border-radius: 6px; }\n";

/* ---------------- App State ---------------- */

typedef enum { ST_CHECKING = 0, ST_BROKEN, ST_FIXED, ST_HEALTHY, ST_NO_GPU } app_state_t;

typedef struct {
    GtkWidget *win;
    GtkWidget *stack;
    GtkWidget *tab_fix, *tab_tools, *tab_log;
    GtkWidget *lbl_gpu, *lbl_drv, *lbl_telem, *lbl_dot, *lbl_status;
    GtkWidget *lbl_act_title, *lbl_act_desc;
    GtkWidget *btn_primary, *btn_refresh;
    GtkWidget *btn_build, *btn_check, *btn_rollback, *btn_copy_tools;
    GtkWidget *btn_diag_log, *btn_copy_log;
    GtkTextBuffer *log_buf;
    int demo_mode;
    int demo_idx;
    int busy;
    app_state_t state;
    char cli_path[512];
    char last_output[32768];
} ui_t;

static ui_t UI;

typedef struct {
    char cmd[1024];
    int kind; /* 1=diagnose, 2=copy_report, 3=other */
} bg_job_t;

typedef struct {
    int kind;
    int rc;
    char *out;
} bg_result_t;

static void find_cli_binary(void) {
    char self[512] = {0};
    ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (n > 0) {
        self[n] = '\0';
        char *dir = dirname(self);
        snprintf(UI.cli_path, sizeof(UI.cli_path), "%.480s/nv-210mhz-fix", dir);
        if (access(UI.cli_path, X_OK) == 0) return;
    }
    snprintf(UI.cli_path, sizeof(UI.cli_path), "nv-210mhz-fix");
}

static void set_active_tab(const char *name) {
    G.gtk_stack_set_visible_child_name((GtkStack *)UI.stack, name);
    GtkWidget *tabs[3] = { UI.tab_fix, UI.tab_tools, UI.tab_log };
    const char *names[3] = { "fix", "tools", "log" };
    for (int i = 0; i < 3; ++i) {
        GtkStyleContext *ctx = G.gtk_widget_get_style_context(tabs[i]);
        if (strcmp(name, names[i]) == 0) G.gtk_style_context_add_class(ctx, "active");
        else G.gtk_style_context_remove_class(ctx, "active");
    }
}

static void update_status_ui(const char *gpu, const char *drv, const char *telem,
                             app_state_t st) {
    UI.state = st;
    G.gtk_label_set_text((GtkLabel *)UI.lbl_gpu, gpu);
    G.gtk_label_set_text((GtkLabel *)UI.lbl_drv, drv);
    G.gtk_label_set_text((GtkLabel *)UI.lbl_telem, telem);

    GtkStyleContext *dctx = G.gtk_widget_get_style_context(UI.lbl_dot);
    G.gtk_style_context_remove_class(dctx, "dot-err");
    G.gtk_style_context_remove_class(dctx, "dot-ok");
    G.gtk_style_context_remove_class(dctx, "dot-idle");

    GtkStyleContext *pctx = G.gtk_widget_get_style_context(UI.btn_primary);
    G.gtk_style_context_remove_class(pctx, "btn-primary");
    G.gtk_style_context_remove_class(pctx, "btn-neutral");

    if (st == ST_BROKEN) {
        G.gtk_style_context_add_class(dctx, "dot-err");
        G.gtk_label_set_text((GtkLabel *)UI.lbl_status, "210 MHz power bug detected");
        G.gtk_label_set_text((GtkLabel *)UI.lbl_act_title, "Apply reversible in-memory VBIOS fix (via nvbios)");
        G.gtk_label_set_text((GtkLabel *)UI.lbl_act_desc,
            "Select your stock VBIOS dump (.rom/.bin). Automatically detects nvidia-open driver "
            "source and Secure Boot MOK keys, builds a verified <= 512 KiB image, and installs via pkexec.");
        G.gtk_button_set_label((GtkButton *)UI.btn_primary, "Apply Fix...");
        G.gtk_style_context_add_class(pctx, "btn-primary");
    } else if (st == ST_FIXED) {
        G.gtk_style_context_add_class(dctx, "dot-ok");
        G.gtk_label_set_text((GtkLabel *)UI.lbl_status, "Live silicon telemetry active");
        G.gtk_label_set_text((GtkLabel *)UI.lbl_act_title, "GPU is unlocked and running normally");
        G.gtk_label_set_text((GtkLabel *)UI.lbl_act_desc,
            "Your in-memory nvbios override is active with live wattage and native TGP limits. "
            "Use the Tools tab to verify readiness or rollback cleanly.");
        G.gtk_button_set_label((GtkButton *)UI.btn_primary, "Check Readiness");
        G.gtk_style_context_add_class(pctx, "btn-neutral");
    } else if (st == ST_HEALTHY) {
        G.gtk_style_context_add_class(dctx, "dot-ok");
        G.gtk_label_set_text((GtkLabel *)UI.lbl_status, "Healthy (no power cap)");
        G.gtk_label_set_text((GtkLabel *)UI.lbl_act_title, "No 210 MHz power bug detected");
        G.gtk_label_set_text((GtkLabel *)UI.lbl_act_desc,
            "No software power cap is active on your GPU right now. You can still build an offline "
            "patched VBIOS from the Tools tab if needed.");
        G.gtk_button_set_label((GtkButton *)UI.btn_primary, "Check Again");
        G.gtk_style_context_add_class(pctx, "btn-neutral");
    } else {
        G.gtk_style_context_add_class(dctx, "dot-idle");
        G.gtk_label_set_text((GtkLabel *)UI.lbl_status, "No supported NVIDIA GPU detected");
        G.gtk_label_set_text((GtkLabel *)UI.lbl_act_title, "NVIDIA NVML device not available");
        G.gtk_label_set_text((GtkLabel *)UI.lbl_act_desc,
            "Ensure the NVIDIA Linux driver is loaded and dGPU is awake, or use Tools -> Build "
            "Patched VBIOS (Offline) on a saved .rom/.bin dump.");
        G.gtk_button_set_label((GtkButton *)UI.btn_primary, "Check Again");
        G.gtk_style_context_add_class(pctx, "btn-neutral");
    }
}

static void apply_demo(int idx) {
    UI.demo_idx = idx;
    if (idx == 0) {
        update_status_ui("NVIDIA GeForce RTX 3060 Laptop GPU", "620.73.04 (nvidia-open)",
                         "752.7 W   |   210 MHz", ST_BROKEN);
        const char *txt =
            "System              : Lenovo Legion 5 Pro 16ACH6H (Fedora Linux)\n"
            "GPU Name            : NVIDIA GeForce RTX 3060 Laptop GPU (10DE:2560)\n"
            "Driver Version      : 620.73.04 (nvidia-open)\n"
            "Core / Memory Clock : 210 MHz / 405 MHz\n"
            "Reported Power      : 752.67 W\n"
            "SW Power Cap Flag   : ACTIVE (reasons=0x4)\n"
            "Status              : UNPATCHED STOCK VBIOS\n";
        snprintf(UI.last_output, sizeof(UI.last_output), "%s", txt);
        G.gtk_text_buffer_set_text(UI.log_buf, txt, -1);
    } else {
        update_status_ui("NVIDIA GeForce RTX 3060 Laptop GPU", "620.73.04 (nvidia-open)",
                         "10.6 W   |   1,837 MHz", ST_FIXED);
        const char *txt =
            "System              : Lenovo Legion 5 Pro 16ACH6H (Fedora Linux)\n"
            "GPU Name            : NVIDIA GeForce RTX 3060 Laptop GPU (10DE:2560)\n"
            "Driver Version      : 620.73.04 (nvidia-open, Secure Boot ON, SELinux Enforcing)\n"
            "Core / Memory Clock : 1,837 MHz / 7,001 MHz\n"
            "Reported Power      : 10.6 W idle / 130.0 W TGP\n"
            "SW Power Cap Flag   : Not Active (0 Xid)\n"
            "Status              : LIVE IN-MEMORY VBIOS OVERRIDE ACTIVE\n";
        snprintf(UI.last_output, sizeof(UI.last_output), "%s", txt);
        G.gtk_text_buffer_set_text(UI.log_buf, txt, -1);
    }
}

static void parse_linux_diagnose(const char *txt) {
    char gpu[128] = "Not detected", drv[64] = "--", pwr[48] = "--", clk[48] = "--";
    int has_gpu = 0, sw_cap = 0, fixed = 0;

    const char *p = txt;
    char line[512];
    while (*p) {
        size_t i = 0;
        while (*p && *p != '\n' && i + 1 < sizeof(line)) line[i++] = *p++;
        if (*p == '\n') ++p;
        line[i] = '\0';
        char *colon = strchr(line, ':');
        if (!colon) continue;
        char *val = colon + 1;
        while (*val == ' ') ++val;

        if (strncmp(line, "GPU Name", 8) == 0) { has_gpu = 1; snprintf(gpu, sizeof(gpu), "%s", val); }
        else if (strncmp(line, "Driver Version", 14) == 0) { snprintf(drv, sizeof(drv), "%s", val); }
        else if (strncmp(line, "Reported Power", 14) == 0) {
            snprintf(pwr, sizeof(pwr), "%s", val);
            char *c = strstr(pwr, " ("); if (c) *c = '\0';
        } else if (strncmp(line, "Core / Memory Clock", 19) == 0) {
            snprintf(clk, sizeof(clk), "%s", val);
            char *c = strstr(clk, " /"); if (c) *c = '\0';
        } else if (strncmp(line, "SW Power Cap", 12) == 0) {
            if (strstr(val, "ACTIVE") != NULL) sw_cap = 1;
        } else if ((strncmp(line, "In-Memory Override", 18) == 0 && strstr(val, "ACTIVE") != NULL) ||
                   strstr(line, "V2 LIVE") != NULL || strstr(line, "OVERRIDE ACTIVE") != NULL) {
            fixed = 1;
        }
    }

    char telem[128];
    snprintf(telem, sizeof(telem), "%s   |   %s", pwr, clk);
    app_state_t st = !has_gpu ? ST_NO_GPU : (fixed ? ST_FIXED : (sw_cap ? ST_BROKEN : ST_HEALTHY));
    update_status_ui(gpu, drv, telem, st);
}

static void set_busy(int busy) {
    UI.busy = busy;
    GtkWidget *btns[] = {
        UI.btn_primary, UI.btn_refresh, UI.btn_build, UI.btn_check,
        UI.btn_rollback, UI.btn_copy_tools, UI.btn_diag_log, UI.btn_copy_log
    };
    for (size_t i = 0; i < sizeof(btns) / sizeof(btns[0]); ++i) {
        if (btns[i]) G.gtk_widget_set_sensitive(btns[i], !busy);
    }
}

static gboolean on_bg_done(gpointer data) {
    bg_result_t *res = (bg_result_t *)data;
    set_busy(0);
    if (res->out) {
        snprintf(UI.last_output, sizeof(UI.last_output), "%s", res->out);
        G.gtk_text_buffer_set_text(UI.log_buf, res->out, -1);
        if (res->kind == 1) parse_linux_diagnose(res->out);
        else if (res->kind == 2) {
            GtkClipboard *cb = G.gtk_clipboard_get_default(G.gdk_display_get_default());
            if (cb) G.gtk_clipboard_set_text(cb, res->out, -1);
        }
        free(res->out);
    }
    free(res);
    return 0; /* G_SOURCE_REMOVE */
}

static void *bg_thread(void *arg) {
    bg_job_t *job = (bg_job_t *)arg;
    size_t cap = 8192, len = 0;
    char *buf = (char *)malloc(cap);
    int rc = 1;
    if (buf) {
        FILE *fp = popen(job->cmd, "r");
        if (fp) {
            size_t n;
            while ((n = fread(buf + len, 1, cap - len - 1, fp)) > 0) {
                len += n;
                if (cap - len < 1024) {
                    cap *= 2;
                    char *nb = (char *)realloc(buf, cap);
                    if (!nb) break;
                    buf = nb;
                }
            }
            buf[len] = '\0';
            rc = pclose(fp);
        } else {
            snprintf(buf, cap, "Failed to run: %.900s\n", job->cmd);
        }
    }
    bg_result_t *res = (bg_result_t *)calloc(1, sizeof(bg_result_t));
    if (!res) {
        free(buf);
        free(job);
        return NULL;
    }
    res->kind = job->kind;
    res->rc = rc;
    res->out = buf;
    free(job);
    G.g_idle_add(on_bg_done, res);
    return NULL;
}

static void run_cli(const char *args, int kind) {
    if (UI.busy) return;
    bg_job_t *job = (bg_job_t *)calloc(1, sizeof(bg_job_t));
    if (!job) return;
    set_busy(1);
    snprintf(job->cmd, sizeof(job->cmd), "\"%.500s\" %.480s 2>&1", UI.cli_path, args);
    job->kind = kind;
    pthread_t th;
    if (pthread_create(&th, NULL, bg_thread, job) == 0) pthread_detach(th);
    else { free(job); set_busy(0); }
}

/* ---------------- Callbacks ---------------- */

static void cb_tab_fix(void)   { set_active_tab("fix"); }
static void cb_tab_tools(void) { set_active_tab("tools"); }
static void cb_tab_log(void)   { set_active_tab("log"); }
static void cb_quit(void)      { G.gtk_main_quit(); }

static void cb_demo_toggle(void) {
    apply_demo(UI.demo_idx == 0 ? 1 : 0);
}

static void cb_refresh(void) {
    if (UI.demo_mode) apply_demo(UI.demo_idx);
    else run_cli("diagnose", 1);
}

static void cb_build_offline(void) {
    if (UI.demo_mode) {
        apply_demo(1);
        set_active_tab("fix");
        return;
    }
    GtkWidget *dlg = G.gtk_file_chooser_dialog_new(
        "Select Stock VBIOS Dump (.rom / .bin)", (GtkWindow *)UI.win, 0 /* OPEN */,
        "Cancel", -6, "Select", -3, NULL);
    int r = G.gtk_dialog_run(dlg);
    char *in_path = (r == -3) ? G.gtk_file_chooser_get_filename((GtkFileChooser *)dlg) : NULL;
    G.gtk_widget_destroy(dlg);
    if (!in_path) return;

    GtkWidget *sdlg = G.gtk_file_chooser_dialog_new(
        "Save Patched VBIOS Image", (GtkWindow *)UI.win, 1 /* SAVE */,
        "Cancel", -6, "Save", -3, NULL);
    G.gtk_file_chooser_set_current_name((GtkFileChooser *)sdlg, "patched-vbios-512k.bin");
    int sr = G.gtk_dialog_run(sdlg);
    char *out_path = (sr == -3) ? G.gtk_file_chooser_get_filename((GtkFileChooser *)sdlg) : NULL;
    G.gtk_widget_destroy(sdlg);

    if (out_path) {
        char args[900];
        snprintf(args, sizeof(args), "build-offline \"%.380s\" \"%.380s\"", in_path, out_path);
        set_active_tab("log");
        run_cli(args, 3);
        G.g_free(out_path);
    }
    G.g_free(in_path);
}

static void run_cli_elevated(const char *args, int kind) {
    if (UI.busy) return;
    bg_job_t *job = (bg_job_t *)calloc(1, sizeof(bg_job_t));
    if (!job) return;
    set_busy(1);
    if (geteuid() == 0) {
        snprintf(job->cmd, sizeof(job->cmd), "\"%.500s\" %.480s 2>&1", UI.cli_path, args);
    } else {
        snprintf(job->cmd, sizeof(job->cmd), "pkexec \"%.480s\" %.460s 2>&1", UI.cli_path, args);
    }
    job->kind = kind;
    pthread_t th;
    if (pthread_create(&th, NULL, bg_thread, job) == 0) pthread_detach(th);
    else { free(job); set_busy(0); }
}

static void cb_apply_linux(void) {
    if (UI.demo_mode) {
        apply_demo(1);
        set_active_tab("fix");
        return;
    }
    GtkWidget *dlg = G.gtk_file_chooser_dialog_new(
        "Select Stock VBIOS Dump (.rom / .bin)", (GtkWindow *)UI.win, 0 /* OPEN */,
        "Cancel", -6, "Apply Fix", -3, NULL);
    int r = G.gtk_dialog_run(dlg);
    char *in_path = (r == -3) ? G.gtk_file_chooser_get_filename((GtkFileChooser *)dlg) : NULL;
    G.gtk_widget_destroy(dlg);
    if (!in_path) return;

    char args[900];
    snprintf(args, sizeof(args), "apply --vbios \"%.420s\"", in_path);
    set_active_tab("log");
    run_cli_elevated(args, 3);
    G.g_free(in_path);
}

static void cb_primary(void) {
    if (UI.demo_mode) { apply_demo(UI.demo_idx == 0 ? 1 : 0); return; }
    if (UI.state == ST_BROKEN) cb_apply_linux();
    else if (UI.state == ST_FIXED) { set_active_tab("log"); run_cli("check-reapply", 3); }
    else run_cli("diagnose", 1);
}

static void cb_check_reapply(void) {
    if (UI.demo_mode) { set_active_tab("log"); return; }
    set_active_tab("log");
    run_cli("check-reapply", 3);
}

static void cb_rollback(void) {
    if (UI.demo_mode) { apply_demo(0); set_active_tab("fix"); return; }
    set_active_tab("log");
    run_cli_elevated("rollback", 3);
}

static void cb_copy_report(void) {
    if (UI.demo_mode) {
        GtkClipboard *cb = G.gtk_clipboard_get_default(G.gdk_display_get_default());
        if (cb) G.gtk_clipboard_set_text(cb, UI.last_output, -1);
        return;
    }
    run_cli("diagnose --report", 2);
}

/* ---------------- Widget Builders ---------------- */

static GtkWidget *make_card(const char *sec_title, GtkWidget **out_body) {
    GtkWidget *card = G.gtk_box_new(1 /* VERTICAL */, 0);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(card), "card");

    GtkWidget *hdr = G.gtk_label_new(sec_title);
    G.gtk_label_set_xalign((GtkLabel *)hdr, 0.0f);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(hdr), "sec-hdr");
    G.gtk_box_pack_start((GtkBox *)card, hdr, 0, 0, 0);

    GtkWidget *div = G.gtk_separator_new(0);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(div), "divider");
    G.gtk_box_pack_start((GtkBox *)card, div, 0, 0, 0);

    GtkWidget *body = G.gtk_box_new(1 /* VERTICAL */, 0);
    G.gtk_widget_set_margin_start(body, 20);
    G.gtk_widget_set_margin_end(body, 20);
    G.gtk_widget_set_margin_top(body, 12);
    G.gtk_widget_set_margin_bottom(body, 14);
    G.gtk_box_pack_start((GtkBox *)card, body, 1, 1, 0);
    if (out_body) *out_body = body;
    return card;
}

static GtkWidget *add_kv_row(GtkWidget *parent, const char *key, const char *val, int with_dot, GtkWidget **out_dot) {
    GtkWidget *row = G.gtk_box_new(0 /* HORIZONTAL */, 8);
    G.gtk_widget_set_margin_top(row, 4);
    G.gtk_widget_set_margin_bottom(row, 4);

    GtkWidget *k = G.gtk_label_new(key);
    G.gtk_label_set_xalign((GtkLabel *)k, 0.0f);
    G.gtk_widget_set_size_request(k, 100, -1);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(k), "kv-key");
    G.gtk_box_pack_start((GtkBox *)row, k, 0, 0, 0);

    if (with_dot) {
        GtkWidget *dot = G.gtk_label_new("●");
        G.gtk_style_context_add_class(G.gtk_widget_get_style_context(dot), "dot-idle");
        G.gtk_box_pack_start((GtkBox *)row, dot, 0, 0, 0);
        if (out_dot) *out_dot = dot;
    }

    GtkWidget *v = G.gtk_label_new(val);
    G.gtk_label_set_xalign((GtkLabel *)v, 0.0f);
    G.gtk_label_set_ellipsize((GtkLabel *)v, 3 /* END */);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(v), "kv-val");
    G.gtk_box_pack_start((GtkBox *)row, v, 1, 1, 0);

    G.gtk_box_pack_start((GtkBox *)parent, row, 0, 0, 0);
    return v;
}

static GtkWidget *add_tool_row(GtkWidget *parent, const char *title, const char *desc,
                               const char *btn_lbl, GCallback cb, int add_sep) {
    GtkWidget *row = G.gtk_box_new(0 /* HORIZONTAL */, 16);
    G.gtk_widget_set_margin_top(row, 8);
    G.gtk_widget_set_margin_bottom(row, 8);

    GtkWidget *col = G.gtk_box_new(1 /* VERTICAL */, 2);
    GtkWidget *t = G.gtk_label_new(title);
    G.gtk_label_set_xalign((GtkLabel *)t, 0.0f);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(t), "act-title");
    GtkWidget *d = G.gtk_label_new(desc);
    G.gtk_label_set_xalign((GtkLabel *)d, 0.0f);
    G.gtk_label_set_ellipsize((GtkLabel *)d, 3);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(d), "act-desc");
    G.gtk_box_pack_start((GtkBox *)col, t, 0, 0, 0);
    G.gtk_box_pack_start((GtkBox *)col, d, 0, 0, 0);
    G.gtk_box_pack_start((GtkBox *)row, col, 1, 1, 0);

    GtkWidget *btn = G.gtk_button_new_with_label(btn_lbl);
    G.gtk_widget_set_size_request(btn, 96, 32);
    G.gtk_widget_set_valign(btn, 3 /* CENTER */);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(btn), "btn-neutral");
    G.g_signal_connect_data(btn, "clicked", cb, NULL, NULL, 0);
    G.gtk_box_pack_end((GtkBox *)row, btn, 0, 0, 0);

    G.gtk_box_pack_start((GtkBox *)parent, row, 0, 0, 0);
    if (add_sep) {
        GtkWidget *sep = G.gtk_separator_new(0);
        G.gtk_style_context_add_class(G.gtk_widget_get_style_context(sep), "divider");
        G.gtk_box_pack_start((GtkBox *)parent, sep, 0, 0, 0);
    }
    return btn;
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--demo") == 0) UI.demo_mode = 1;
    }
    find_cli_binary();
    if (!load_gtk3()) return 1;

    G.gtk_init(&argc, &argv);

    GtkCssProvider *css = G.gtk_css_provider_new();
    G.gtk_css_provider_load_from_data(css, APP_CSS, -1, NULL);
    G.gtk_style_context_add_provider_for_screen(G.gdk_screen_get_default(), css, 600);

    UI.win = G.gtk_window_new(0 /* TOPLEVEL */);
    G.gtk_window_set_title((GtkWindow *)UI.win, APP_TITLE);
    G.gtk_window_set_default_size((GtkWindow *)UI.win, 660, 480);
    G.gtk_window_set_resizable((GtkWindow *)UI.win, 0);
    G.gtk_window_set_position((GtkWindow *)UI.win, 1 /* CENTER */);
    G.g_signal_connect_data(UI.win, "destroy", (GCallback)cb_quit, NULL, NULL, 0);

    GtkWidget *root = G.gtk_box_new(1 /* VERTICAL */, 0);
    G.gtk_container_add((GtkContainer *)UI.win, root);

    /* Top header bar with brand title + 3 right-aligned tabs */
    GtkWidget *hdr = G.gtk_box_new(0 /* HORIZONTAL */, 0);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(hdr), "header-bar");

    GtkWidget *brand = G.gtk_label_new(APP_TITLE);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(brand), "brand-title");
    G.gtk_box_pack_start((GtkBox *)hdr, brand, 0, 0, 0);

    UI.tab_log   = G.gtk_button_new_with_label("Log");
    UI.tab_tools = G.gtk_button_new_with_label("Tools");
    UI.tab_fix   = G.gtk_button_new_with_label("Fix");
    GtkWidget *tabs[3] = { UI.tab_log, UI.tab_tools, UI.tab_fix };
    GCallback tcbs[3]  = { (GCallback)cb_tab_log, (GCallback)cb_tab_tools, (GCallback)cb_tab_fix };
    for (int i = 0; i < 3; ++i) {
        G.gtk_widget_set_size_request(tabs[i], 72, 48);
        G.gtk_style_context_add_class(G.gtk_widget_get_style_context(tabs[i]), "tab-btn");
        G.g_signal_connect_data(tabs[i], "clicked", tcbs[i], NULL, NULL, 0);
        G.gtk_box_pack_end((GtkBox *)hdr, tabs[i], 0, 0, 0);
    }
    if (UI.demo_mode) {
        GtkWidget *dbtn = G.gtk_button_new_with_label("Switch Demo");
        G.gtk_style_context_add_class(G.gtk_widget_get_style_context(dbtn), "tab-btn");
        G.g_signal_connect_data(dbtn, "clicked", (GCallback)cb_demo_toggle, NULL, NULL, 0);
        G.gtk_box_pack_end((GtkBox *)hdr, dbtn, 0, 0, 8);
    }
    G.gtk_box_pack_start((GtkBox *)root, hdr, 0, 0, 0);

    /* Main content stack (24px margins all around) */
    UI.stack = G.gtk_stack_new();
    G.gtk_widget_set_margin_start(UI.stack, 24);
    G.gtk_widget_set_margin_end(UI.stack, 24);
    G.gtk_widget_set_margin_top(UI.stack, 20);
    G.gtk_widget_set_margin_bottom(UI.stack, 24);
    G.gtk_box_pack_start((GtkBox *)root, UI.stack, 1, 1, 0);

    /* --- Tab 1: Fix --- */
    GtkWidget *p_fix = G.gtk_box_new(1, 16);
    GtkWidget *b_hw = NULL;
    GtkWidget *c_hw = make_card("HARDWARE STATUS", &b_hw);
    UI.lbl_gpu   = add_kv_row(b_hw, "GPU",       "Scanning...", 0, NULL);
    UI.lbl_drv   = add_kv_row(b_hw, "Driver",    "--",          0, NULL);
    UI.lbl_telem = add_kv_row(b_hw, "Telemetry", "--",          0, NULL);
    UI.lbl_status= add_kv_row(b_hw, "Status",    "Checking...", 1, &UI.lbl_dot);
    G.gtk_box_pack_start((GtkBox *)p_fix, c_hw, 0, 0, 0);

    GtkWidget *b_act = NULL;
    GtkWidget *c_act = make_card("RECOMMENDED ACTION", &b_act);
    UI.lbl_act_title = G.gtk_label_new("Checking GPU...");
    G.gtk_label_set_xalign((GtkLabel *)UI.lbl_act_title, 0.0f);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(UI.lbl_act_title), "act-title");
    G.gtk_box_pack_start((GtkBox *)b_act, UI.lbl_act_title, 0, 0, 2);

    UI.lbl_act_desc = G.gtk_label_new("Reading live NVML telemetry...");
    G.gtk_label_set_xalign((GtkLabel *)UI.lbl_act_desc, 0.0f);
    G.gtk_label_set_line_wrap((GtkLabel *)UI.lbl_act_desc, 1);
    G.gtk_label_set_max_width_chars((GtkLabel *)UI.lbl_act_desc, 72);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(UI.lbl_act_desc), "act-desc");
    G.gtk_box_pack_start((GtkBox *)b_act, UI.lbl_act_desc, 1, 1, 4);

    GtkWidget *arow = G.gtk_box_new(0, 10);
    G.gtk_widget_set_margin_top(arow, 10);
    UI.btn_primary = G.gtk_button_new_with_label("Checking...");
    G.gtk_widget_set_size_request(UI.btn_primary, -1, 38);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(UI.btn_primary), "btn-primary");
    G.g_signal_connect_data(UI.btn_primary, "clicked", (GCallback)cb_primary, NULL, NULL, 0);
    G.gtk_box_pack_start((GtkBox *)arow, UI.btn_primary, 1, 1, 0);

    UI.btn_refresh = G.gtk_button_new_with_label("Refresh");
    G.gtk_widget_set_size_request(UI.btn_refresh, 110, 38);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(UI.btn_refresh), "btn-neutral");
    G.g_signal_connect_data(UI.btn_refresh, "clicked", (GCallback)cb_refresh, NULL, NULL, 0);
    G.gtk_box_pack_end((GtkBox *)arow, UI.btn_refresh, 0, 0, 0);

    G.gtk_box_pack_end((GtkBox *)b_act, arow, 0, 0, 0);
    G.gtk_box_pack_start((GtkBox *)p_fix, c_act, 1, 1, 0);
    G.gtk_stack_add_named((GtkStack *)UI.stack, p_fix, "fix");

    /* --- Tab 2: Tools --- */
    GtkWidget *p_tools = G.gtk_box_new(1, 16);
    GtkWidget *b_t1 = NULL;
    GtkWidget *c_t1 = make_card("VBIOS & LOADER TOOLS", &b_t1);
    UI.btn_build = add_tool_row(b_t1,
        "Build Patched VBIOS (Offline)",
        "Patches a stock .rom/.bin dump into a <= 512 KiB image for nvbios.",
        "Build...", (GCallback)cb_build_offline, 1);
    UI.btn_check = add_tool_row(b_t1,
        "Check nvbios & Override Readiness",
        "Verifies nvidia-linux-vbios-vix-loader status and live override state.",
        "Check", (GCallback)cb_check_reapply, 0);
    G.gtk_box_pack_start((GtkBox *)p_tools, c_t1, 0, 0, 0);

    GtkWidget *b_t2 = NULL;
    GtkWidget *c_t2 = make_card("RECOVERY & REPORTING", &b_t2);
    UI.btn_rollback = add_tool_row(b_t2,
        "Rollback In-Memory Override",
        "Checks or removes the nvbios override and restores stock hardware VBIOS.",
        "Rollback", (GCallback)cb_rollback, 1);
    UI.btn_copy_tools = add_tool_row(b_t2,
        "Copy Anonymized GitHub Report",
        "Runs diagnose --report and copies a clean Markdown summary to clipboard.",
        "Copy", (GCallback)cb_copy_report, 0);
    G.gtk_box_pack_start((GtkBox *)p_tools, c_t2, 0, 0, 0);
    G.gtk_stack_add_named((GtkStack *)UI.stack, p_tools, "tools");

    /* --- Tab 3: Log --- */
    GtkWidget *p_log = G.gtk_box_new(1, 0);
    GtkWidget *b_log = NULL;
    GtkWidget *c_log = make_card("DIAGNOSTIC OUTPUT", &b_log);

    GtkWidget *sw = G.gtk_scrolled_window_new(NULL, NULL);
    G.gtk_scrolled_window_set_policy(sw, 1 /* AUTOMATIC */, 1);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(sw), "log-frame");
    GtkWidget *tv = G.gtk_text_view_new();
    G.gtk_text_view_set_editable((GtkTextView *)tv, 0);
    G.gtk_text_view_set_cursor_visible((GtkTextView *)tv, 0);
    G.gtk_text_view_set_monospace((GtkTextView *)tv, 1);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(tv), "log-view");
    UI.log_buf = G.gtk_text_view_get_buffer((GtkTextView *)tv);
    G.gtk_container_add((GtkContainer *)sw, tv);
    G.gtk_box_pack_start((GtkBox *)b_log, sw, 1, 1, 0);

    GtkWidget *lrow = G.gtk_box_new(0, 8);
    G.gtk_widget_set_margin_top(lrow, 12);
    GtkWidget *lhint = G.gtk_label_new("Share this output when reporting a new laptop or opening an issue.");
    G.gtk_label_set_xalign((GtkLabel *)lhint, 0.0f);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(lhint), "act-desc");
    G.gtk_box_pack_start((GtkBox *)lrow, lhint, 1, 1, 0);

    UI.btn_copy_log = G.gtk_button_new_with_label("Copy Report");
    G.gtk_widget_set_size_request(UI.btn_copy_log, 112, 34);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(UI.btn_copy_log), "btn-neutral");
    G.g_signal_connect_data(UI.btn_copy_log, "clicked", (GCallback)cb_copy_report, NULL, NULL, 0);
    G.gtk_box_pack_end((GtkBox *)lrow, UI.btn_copy_log, 0, 0, 0);

    UI.btn_diag_log = G.gtk_button_new_with_label("Re-Run Diagnose");
    G.gtk_widget_set_size_request(UI.btn_diag_log, 126, 34);
    G.gtk_style_context_add_class(G.gtk_widget_get_style_context(UI.btn_diag_log), "btn-neutral");
    G.g_signal_connect_data(UI.btn_diag_log, "clicked", (GCallback)cb_refresh, NULL, NULL, 0);
    G.gtk_box_pack_end((GtkBox *)lrow, UI.btn_diag_log, 0, 0, 0);

    G.gtk_box_pack_end((GtkBox *)b_log, lrow, 0, 0, 0);
    G.gtk_box_pack_start((GtkBox *)p_log, c_log, 1, 1, 0);
    G.gtk_stack_add_named((GtkStack *)UI.stack, p_log, "log");

    G.gtk_widget_show_all(UI.win);
    set_active_tab("fix");

    if (UI.demo_mode) apply_demo(0);
    else run_cli("diagnose", 1);

    G.gtk_main();
    return 0;
}
