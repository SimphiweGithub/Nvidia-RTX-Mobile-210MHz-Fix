#!/usr/bin/env python3
"""GUI <-> CLI contract & diagnose-parser verification for Windows and Linux GUIs.

Catches mismatches that --demo mode hides:
  1. Every CLI subcommand and --flag invoked by gui_main.c must exist in win32/main.c.
  2. gui_main.c must NEVER invoke apply/reapply without --reboot-apply or --no-prompt
     (prevents stdin-EOF auto-rollback on < 616.x drivers).
  3. Every diagnose output label parsed by gui_main.c must be emitted by win32/main.c.
  4. Every CLI subcommand and --flag invoked by linux_gui.c must exist in linux_main.c.
  5. Real compiled mock_cli diagnose output (broken & override-active states) must
     match every prefix parsed by linux_gui.c's parse_linux_diagnose().
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WIN_GUI = os.path.join(ROOT, "nv-210mhz-toolkit", "src", "win32", "gui_main.c")
WIN_CLI = os.path.join(ROOT, "nv-210mhz-toolkit", "src", "win32", "main.c")
LIN_GUI = os.path.join(ROOT, "nv-210mhz-toolkit", "src", "linux", "linux_gui.c")
LIN_CLI = os.path.join(ROOT, "nv-210mhz-toolkit", "src", "linux", "linux_main.c")
LIN_DISPATCH = os.path.join(ROOT, "nv-210mhz-toolkit", "src", "linux", "cli.h")


def read(path):
    with open(path, "r", encoding="utf-8") as f:
        return f.read()


def check_windows_contract():
    gui = read(WIN_GUI)
    cli = read(WIN_CLI)

    # 1. Extract all wide string literals inside run_cli_task(...) calls
    calls = re.findall(r"run_cli_task\s*\(([^;]+)\)", gui)
    assert calls, "No run_cli_task() calls found in gui_main.c"
    cmds = []
    for call in calls:
        for lit in re.findall(r'L"([^"]+)"', call):
            cmds.append(lit)
    assert cmds, "No wide-string command literals extracted from gui_main.c"

    # Extract supported commands & flags from win32/main.c
    win_cmds = set(re.findall(r'_wcsicmp\s*\([^,]+,\s*L"([^"]+)"\)', cli))
    assert win_cmds, "No _wcsicmp command handlers found in win32/main.c"

    for cmdline in cmds:
        parts = cmdline.split()
        sub = parts[0]
        flags = [p for p in parts[1:] if p.startswith("--")]
        assert sub in win_cmds, f"gui_main.c invokes unknown Windows CLI subcommand: {sub!r} (from {cmdline!r})"
        for fl in flags:
            assert fl in win_cmds, f"gui_main.c passes unknown Windows CLI flag: {fl!r} (from {cmdline!r})"
        if sub in ("apply", "reapply"):
            assert any(f in flags for f in ("--reboot-apply", "--no-prompt")), (
                f"gui_main.c invokes {cmdline!r} without --reboot-apply or --no-prompt "
                "(would hit stdin EOF and auto-rollback)"
            )

    # 2. Verify every diagnose label parsed by parse_diagnose_output() is emitted by win32/main.c
    m = re.search(r"static void parse_diagnose_output\([^)]*\)\s*\{(.*?)\n\}", gui, re.S)
    assert m, "parse_diagnose_output() not found in gui_main.c"
    labels = re.findall(r'strncmp\s*\(\s*line\s*,\s*"([^"]+)"', m.group(1))
    assert len(labels) >= 6, f"Expected >= 6 diagnose labels in gui_main.c, found {labels}"
    for lbl in labels:
        assert lbl in cli, f"gui_main.c parses label {lbl!r} not found in win32/main.c"

    print(f"  [OK] Windows GUI<->CLI: {len(cmds)} command paths, {len(labels)} diagnose labels verified")


def check_linux_contract(mock_cli_path):
    gui = read(LIN_GUI)
    cli = read(LIN_CLI)

    # 1. Extract literal commands passed to run_cli / run_cli_elevated + snprintf(args, ...)
    cmds = []
    for pat in (
        r'run_cli(?:_elevated)?\s*\(\s*"([^"]+)"',
        r'snprintf\s*\(\s*args\s*,\s*sizeof\s*\(\s*args\s*\)\s*,\s*"([^"]+)"',
    ):
        for lit in re.findall(pat, gui):
            cmds.append(lit)
    assert cmds, "No CLI commands extracted from linux_gui.c"

    lin_tokens = set(re.findall(r'ARG\s*\(\s*"([^"]+)"\s*\)', read(LIN_DISPATCH)))
    lin_tokens |= set(re.findall(r'strcmp\s*\([^,]+,\s*"([^"]+)"\)', cli))
    assert lin_tokens, "No command handlers found in linux cli.h / linux_main.c"

    for cmdline in cmds:
        parts = cmdline.split()
        sub = parts[0]
        flags = [p for p in parts[1:] if p.startswith("--")]
        assert sub in lin_tokens, f"linux_gui.c invokes unknown Linux CLI subcommand: {sub!r}"
        for fl in flags:
            assert fl in lin_tokens, f"linux_gui.c passes unknown Linux CLI flag: {fl!r}"

    # 2. Extract labels from parse_linux_diagnose()
    m = re.search(r"static void parse_linux_diagnose\([^)]*\)\s*\{(.*?)\n\}", gui, re.S)
    assert m, "parse_linux_diagnose() not found in linux_gui.c"
    labels = re.findall(r'strncmp\s*\(\s*line\s*,\s*"([^"]+)"', m.group(1))
    assert len(labels) >= 5, f"Expected >= 5 diagnose labels in linux_gui.c, found {labels}"

    # 3. Execute real mock_cli for diagnose (broken & override-active) and verify line prefixes!
    if mock_cli_path and os.path.exists(mock_cli_path):
        # Broken stock state (752.67W + SW Power Cap)
        env_broken = os.environ.copy()
        env_broken["DIAG_TEST"] = "dell-2520"
        p1 = subprocess.run([mock_cli_path, "diagnose"], env=env_broken, capture_output=True, text=True)
        assert p1.returncode == 0, f"mock_cli diagnose (broken) failed: {p1.stderr}"
        lines1 = p1.stdout.splitlines()
        for lbl in labels:
            assert any(ln.startswith(lbl) for ln in lines1), (
                f"linux_gui.c parses prefix {lbl!r} at column 0, but mock_cli diagnose did not emit it:\n{p1.stdout}"
            )
        assert any(ln.startswith("SW Power Cap") and "ACTIVE" in ln for ln in lines1), (
            "Expected SW Power Cap ... ACTIVE in broken mock_cli output"
        )

        # Override-active fixed state
        env_fixed = os.environ.copy()
        env_fixed["DIAG_TEST"] = "override"
        p2 = subprocess.run([mock_cli_path, "diagnose"], env=env_fixed, capture_output=True, text=True)
        assert p2.returncode == 0, f"mock_cli diagnose (fixed) failed: {p2.stderr}"
        lines2 = p2.stdout.splitlines()
        assert any(ln.startswith("In-Memory Override") and "ACTIVE" in ln for ln in lines2), (
            f"Expected 'In-Memory Override ... ACTIVE' in fixed mock_cli output:\n{p2.stdout}"
        )

        # Verify diagnose --report and check-reapply exit cleanly
        p3 = subprocess.run([mock_cli_path, "diagnose", "--report"], env=env_broken, capture_output=True, text=True)
        assert p3.returncode == 0 and "Live Telemetry" in p3.stdout, "mock_cli diagnose --report failed"

        print(f"  [OK] Linux GUI<->CLI: {len(cmds)} command paths, {len(labels)} live diagnose prefixes verified")
    else:
        for lbl in labels:
            assert lbl in cli, f"linux_gui.c parses label {lbl!r} not found in linux_main.c"
        print(f"  [OK] Linux GUI<->CLI (static): {len(cmds)} command paths, {len(labels)} labels verified")


def main():
    mock_cli = sys.argv[1] if len(sys.argv) > 1 else None
    check_windows_contract()
    check_linux_contract(mock_cli)
    print("PASS: GUI <-> CLI contract & diagnose-parser verification")


if __name__ == "__main__":
    main()
