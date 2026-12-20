"""Exercise production command handling without discovering or waking real GPUs."""
import hashlib
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile

binary = Path(sys.argv[1]).resolve()
stock = Path("evidence/runs/nvapi-running-vbios-20261109.bin").resolve()
GOLDEN_V2 = "E9D259D4A047649CDE378DAB26723959CCFF398660406159B31BCEABEB7B6D9F"
GOLDEN_V1 = "8BCEBB313011F95CF879751BF11685E58495CE02C2A7D3F946CD60B5C4754153"


def run(*args, code=0, mode=None, keys="", admin=False, nvbios=None, sysroot=None):
    env = dict(os.environ)
    env.pop("DIAG_TEST", None)
    env.pop("DIAG_TEST_ADMIN", None)
    env.pop("DELL_NV_NVBIOS", None)
    env.pop("DELL_NV_SYSROOT", None)
    if mode:
        env["DIAG_TEST"] = mode
    if admin:
        env["DIAG_TEST_ADMIN"] = "1"
    if nvbios is not None:
        env["DELL_NV_NVBIOS"] = str(nvbios)
    if sysroot is not None:
        env["DELL_NV_SYSROOT"] = str(sysroot)
    proc = subprocess.run([binary, *args], input=keys, capture_output=True,
                          text=True, env=env, timeout=5)
    assert proc.returncode == code, (args, proc)
    return proc.stdout + proc.stderr


def make_fake_nvbios(dirpath: Path, log_file: Path, fail_on: str = "", name: str = "fake-nvbios", state_dir: Path | None = None) -> Path:
    script = dirpath / name
    base = state_dir or dirpath
    enabled_flag = str(base / f".{name}.enabled")
    disabled_flag = str(base / f".{name}.disabled")
    script.write_text(
        "#!/bin/sh\n"
        f'printf "%s\\n" "$*" >> "{log_file}"\n'
        f'if [ -n "{fail_on}" ] && [ "$2" = "{fail_on}" ]; then\n'
        '  echo "MOCK_FAIL:$2" >&2\n'
        "  exit 7\n"
        "fi\n"
        # Enforce real vix-loader preconditions:
        # 1) prepare refuses an already-existing --output directory and writes profile.json inside it.
        'if [ "$1" = "system" ] && [ "$2" = "prepare" ]; then\n'
        '  out=""\n'
        '  prev=""\n'
        '  for arg in "$@"; do\n'
        '    if [ "$prev" = "--output" ]; then out="$arg"; break; fi\n'
        '    prev="$arg"\n'
        '  done\n'
        '  if [ -n "$out" ] && [ -e "$out" ]; then\n'
        '    echo "output path already exists: $out" >&2\n'
        '    exit 1\n'
        '  fi\n'
        '  if [ -n "$out" ]; then\n'
        '    mkdir -p "$out"\n'
        '    printf "{}\\n" > "$out/profile.json"\n'
        '  fi\n'
        'fi\n'
        # 2) enroll requires --profile to point to an existing regular file (bootstrap.py:69-86, 1175).
        'if [ "$1" = "system" ] && [ "$2" = "enroll" ]; then\n'
        '  prof=""\n'
        '  prev=""\n'
        '  for arg in "$@"; do\n'
        '    if [ "$prev" = "--profile" ]; then prof="$arg"; break; fi\n'
        '    prev="$arg"\n'
        '  done\n'
        '  if [ -z "$prof" ] || [ ! -f "$prof" ]; then\n'
        '    echo "enrollment input is not a regular file: $prof" >&2\n'
        '    exit 1\n'
        '  fi\n'
        'fi\n'
        # 3) install and enroll refuse while triggers are active (bootstrap.py:448-449, 561-562).
        f'if [ "$1" = "system" ] && ([ "$2" = "install" ] || [ "$2" = "enroll" ]) && [ -f "{enabled_flag}" ]; then\n'
        '  echo "active triggers must be disabled first" >&2\n'
        '  exit 1\n'
        'fi\n'
        # 4) reconcile after disable (retained fleet.json / normal default) requires --select-default (engine.py:531-546).
        f'if [ "$1" = "system" ] && [ "$2" = "reconcile" ] && [ -f "{disabled_flag}" ]; then\n'
        '  sel=0\n'
        '  for arg in "$@"; do\n'
        '    if [ "$arg" = "--select-default" ]; then sel=1; fi\n'
        '  done\n'
        '  if [ "$sel" -eq 0 ]; then\n'
        '    echo "foreign or unrelated GRUB default preserved; explicit selection required" >&2\n'
        '    exit 1\n'
        '  fi\n'
        f'  rm -f "{disabled_flag}"\n'
        'fi\n'
        f'if [ "$1" = "system" ] && [ "$2" = "enable" ]; then touch "{enabled_flag}"; rm -f "{disabled_flag}"; fi\n'
        f'if [ "$1" = "system" ] && [ "$2" = "disable" ]; then rm -f "{enabled_flag}"; touch "{disabled_flag}"; fi\n'
        f'if [ "$1" = "system" ] && [ "$2" = "uninstall" ]; then rm -f "{enabled_flag}" "{disabled_flag}"; fi\n'
        'echo "MOCK_OK:$*"\n'
        "exit 0\n"
    )
    script.chmod(script.stat().st_mode | stat.S_IXUSR)
    return script


# Help & basic argument validation
for arg in ["--help", "-h", "Help"]:
    out = run(arg)
    assert "build-offline" in out and "--vbios" in out and "rollback" in out

for args in [("remove",), ("build-offline",),
             ("apply", "--nvvdd-weight", "251"), ("apply", "--msvdd-weight", "49"),
             ("apply", "--unknown-flag"), ("rollback", "--unknown-flag")]:
    run(*args, code=1)

# Windows-only thermal guard commands remain explicitly unsupported
for args in [("enable-guard",), ("disable-guard",), ("guard-loop",)]:
    assert "unsupported" in run(*args, code=1).lower()

# Diagnose & report modes
assert "752.67 W" in run("DIAGNOSE", mode="cap")
report = run("diagnose", "--report", mode="cap")
assert report == run("report", mode="cap") and "### Diagnostic Report" in report
assert "752.67 W" in report and "ACTIVE" in report and "0000:01" not in report
assert "implausible" in report.lower()
assert "disagree" in run("report", mode="ac-mismatch")
assert "disagree" not in report
assert "hardware power brake" in run("diagnose", mode="brake")
assert "implausible" not in run("diagnose", mode="idle").lower()
assert "No NVIDIA" in run("diagnose", mode="missing", code=1)

# Override active reporting (and zero BDF leakage in --report)
ov_diag = run("diagnose", mode="override")
assert "ACTIVE (nvidia-linux-vbios-vix-loader, 484864 bytes)" in ov_diag
ov_rep = run("diagnose", "--report", mode="override")
assert "Active in memory" in ov_rep and "484864 bytes" in ov_rep and "0000:01" not in ov_rep

for args in [("report",), ("diagnose",)]:
    missing = run(*args, mode="missing-values")
    assert "unavailable" in missing and "429496" not in missing and "ACTIVE" not in missing

# Offline builder + apply/rollback tests in isolated temp dir
with tempfile.TemporaryDirectory() as tmp:
    tmp_p = Path(tmp)
    out = tmp_p / "firmware.bin"
    info = run("build-offline", stock, out, code=0)
    assert "34C6676B" in info and "GSP/vix-loader check: PASS" in info and out.exists()
    assert out.stat().st_size == 516608
    assert hashlib.sha256(out.read_bytes()).hexdigest().upper() == GOLDEN_V2

    # Re-patching an already patched image fails and preserves existing output.
    out2 = tmp_p / "firmware2.bin"
    out2.write_bytes(b"keep-me")
    run("build-offline", out, out2, code=1)
    assert out2.read_bytes() == b"keep-me"

    # Static-6W mode matches upstream v1 golden hash.
    out_v1 = tmp_p / "firmware-v1.bin"
    info_v1 = run("build-offline", "--static-6w", stock, out_v1, code=0)
    assert "Static-6W" in info_v1 and out_v1.stat().st_size == 516608
    assert hashlib.sha256(out_v1.read_bytes()).hexdigest().upper() == GOLDEN_V1

    # Custom weights succeed and produce distinct valid output.
    out_custom = tmp_p / "firmware-custom.bin"
    run("build-offline", "--msvdd-weight", "100", "--nvvdd-weight", "140", stock, out_custom, code=0)
    assert out_custom.stat().st_size == 516608
    assert out_custom.read_bytes() != out.read_bytes()

    # Refuse in-place overwrite, symlink input/output, special files, and FIFO.
    copy_in = tmp_p / "stock-copy.bin"
    copy_in.write_bytes(stock.read_bytes())
    run("build-offline", copy_in, copy_in, code=1)
    assert copy_in.read_bytes() == stock.read_bytes()
    out2.write_bytes(b"original")
    run("build-offline", out2, out, code=1)
    link = tmp_p / "link"
    link.symlink_to(stock)
    assert "34C6676B" not in run("build-offline", link, out2, code=1)
    assert out2.read_bytes() == b"original"
    out_link = tmp_p / "out-link"
    out_link.symlink_to(out2)
    run("build-offline", stock, out_link, code=1)
    assert out2.read_bytes() == b"original"
    for path in ("/dev/null", "/sys/kernel/uevent_seqnum", "/proc/self/status"):
        assert "regular VBIOS" in run("build-offline", path, out2, code=1)
    fifo = tmp_p / "pipe"
    os.mkfifo(fifo)
    run("build-offline", fifo, out2, code=1)
    assert out2.read_bytes() == b"original"

    # Prepare mock driver-source, MOK files, work-dir, and fake nvbios
    drv_src = tmp_p / "open-gpu-kernel-modules"
    drv_src.mkdir()
    mok_key = tmp_p / "mok.priv"
    mok_cert = tmp_p / "mok.der"
    mok_key.write_bytes(b"dummy-key")
    mok_cert.write_bytes(b"dummy-cert")
    log_file = tmp_p / "nvbios.log"
    fake_nvbios = make_fake_nvbios(tmp_p, log_file)

    # Apply validation failures (missing args, missing nvbios, bad kernel, unpaired signing key)
    assert "--vbios" in run("apply", code=1, mode="dell-2520", nvbios=fake_nvbios)
    assert "not found" in run(
        "apply", "--vbios", stock, "--driver-source", drv_src, "--dry-run",
        code=1, mode="dell-2520", nvbios=tmp_p / "missing-nvbios"
    )
    assert "Invalid --kernel" in run(
        "apply", "--vbios", stock, "--driver-source", drv_src, "--kernel", "-bad", "--dry-run",
        code=1, mode="dell-2520", nvbios=fake_nvbios
    )
    assert "together" in run(
        "apply", "--vbios", stock, "--driver-source", drv_src, "--signing-key", mok_key, "--dry-run",
        code=1, mode="dell-2520", nvbios=fake_nvbios
    )

    # Safety gates: non-root, AC offline, PCI VID:DID mismatch; universal gate accepts non-Dell & legacy flags
    assert "Root privileges" in run(
        "apply", "--vbios", stock, "--driver-source", drv_src,
        code=1, mode="dell-2520", nvbios=fake_nvbios
    )
    assert "AC power" in run(
        "apply", "--vbios", stock, "--driver-source", drv_src, "--dry-run",
        code=1, mode="ac-offline", nvbios=fake_nvbios
    )
    assert "[DRY-RUN] 1. prepare:" in run(
        "apply", "--vbios", stock, "--driver-source", drv_src, "--dry-run",
        code=0, mode="nondell-2520", nvbios=fake_nvbios
    )
    assert "does not match live GPU" in run(
        "apply", "--vbios", stock, "--driver-source", drv_src, "--allow-turing", "--allow-experimental-ada", "--dry-run",
        code=1, mode="turing", nvbios=fake_nvbios
    )
    # PCI DID mismatch: mock GPU is 10de:2560 while stock fixture is 10de:2520
    assert "does not match live GPU" in run(
        "apply", "--vbios", stock, "--driver-source", drv_src, "--allow-non-dell", "--dry-run",
        code=1, mode="cap", nvbios=fake_nvbios
    )

    # Apply --dry-run succeeds without root and touches ZERO files in work_dir
    dry_work = tmp_p / "dry-work"
    dry_out = run(
        "apply", "--vbios", stock, "--driver-source", drv_src,
        "--allow-non-dell", "--signing-key", mok_key, "--signing-cert", mok_cert,
        "--kernel", "7.3.7-300.fc45.x86_64", "--work-dir", dry_work,
        "--enable-hooks", "--dry-run",
        code=0, mode="nondell-2520", nvbios=fake_nvbios
    )
    assert GOLDEN_V2 in dry_out and "[DRY-RUN] 1. prepare:" in dry_out
    assert "[DRY-RUN] 5. enable:" in dry_out and "harden-hooks" not in dry_out
    assert not dry_work.exists()
    assert not log_file.exists()

    # Live apply (mocked root + isolated sysroot) stages exact files, calls all 5 nvbios steps,
    # and warns READ-ONLY if a legacy DNF hook lacks --defer (even when a comment mentions --defer),
    # without modifying vix-loader-owned files or creating systemd drop-ins.
    sysroot = tmp_p / "sysroot"
    dnf5_hook = sysroot / "etc/dnf/libdnf5-plugins/actions.d/nvidia-vbios.actions"
    dnf5_hook.parent.mkdir(parents=True)
    legacy_hook_bytes = (
        "# Comment mentioning --defer must not hide a legacy command line\n"
        "post_transaction:::enabled=host-only raise_error=1:/usr/libexec/nvidia-vbios lifecycle post-transaction\n"
    ).encode()
    dnf5_hook.write_bytes(legacy_hook_bytes)

    live_work = tmp_p / "live-work"
    live_out = run(
        "apply", "--vbios", stock, "--driver-source", drv_src,
        "--allow-non-dell", "--signing-key", mok_key, "--signing-cert", mok_cert,
        "--kernel", "7.3.7-300.fc45.x86_64", "--work-dir", live_work, "--enable-hooks",
        code=0, mode="nondell-2520", admin=True, nvbios=fake_nvbios, sysroot=sysroot
    )
    assert "SUCCESS:" in live_out
    assert "WARNING: Detected legacy vix-loader hook without '--defer'" in live_out
    assert (live_work / "stock-vbios-backup.bin").read_bytes() == stock.read_bytes()
    assert hashlib.sha256((live_work / "patched-relocated-vbios.bin").read_bytes()).hexdigest().upper() == GOLDEN_V2
    calls = log_file.read_text().splitlines()
    assert len(calls) == 5, calls
    assert calls[0].startswith("system prepare --device 0000:01:00.0 ")
    assert "--signing-key" in calls[0] and "--signing-certificate" in calls[0]
    assert calls[1] == "system install"
    assert calls[2] == f"system enroll --profile {live_work / 'profile' / 'profile.json'}"
    assert calls[3] == "system reconcile --kernel 7.3.7-300.fc45.x86_64"
    assert calls[4] == "system enable --kernel 7.3.7-300.fc45.x86_64"

    # Verify vix-loader-owned hook file is untouched (preserves owned.json) and no drop-in was written.
    assert dnf5_hook.read_bytes() == legacy_hook_bytes
    dropin = sysroot / "etc/systemd/system/nvidia-vbios-reconcile.service.d/50-module-index-umask.conf"
    assert not dropin.exists()

    # Re-running apply against an existing work_dir or active triggers fails just like real vix-loader.
    rerun_same = run(
        "apply", "--vbios", stock, "--driver-source", drv_src,
        "--allow-non-dell", "--signing-key", mok_key, "--signing-cert", mok_cert,
        "--kernel", "7.3.7-300.fc45.x86_64", "--work-dir", live_work, "--enable-hooks",
        code=1, mode="nondell-2520", admin=True, nvbios=fake_nvbios, sysroot=sysroot
    )
    assert "already exists" in rerun_same
    rerun_active = run(
        "apply", "--vbios", stock, "--driver-source", drv_src,
        "--allow-non-dell", "--signing-key", mok_key, "--signing-cert", mok_cert,
        "--kernel", "7.3.7-300.fc45.x86_64", "--work-dir", tmp_p / "live-work-2", "--enable-hooks",
        code=1, mode="nondell-2520", admin=True, nvbios=fake_nvbios, sysroot=sysroot
    )
    assert "active triggers must be disabled first" in rerun_active

    # Plain rollback (system disable) leaves fleet/normal default so apply's reconcile without
    # --select-default fails just like real vix-loader; rollback --uninstall allows a clean reinstall.
    run("rollback", code=0, admin=True, nvbios=fake_nvbios, sysroot=sysroot)
    after_disable = run(
        "apply", "--vbios", stock, "--driver-source", drv_src,
        "--allow-non-dell", "--signing-key", mok_key, "--signing-cert", mok_cert,
        "--kernel", "7.3.7-300.fc45.x86_64", "--work-dir", tmp_p / "live-work-3", "--enable-hooks",
        code=1, mode="nondell-2520", admin=True, nvbios=fake_nvbios, sysroot=sysroot
    )
    assert "explicit selection required" in after_disable

    run("rollback", "--uninstall", code=0, admin=True, nvbios=fake_nvbios, sysroot=sysroot)
    dnf5_hook.write_text(
        "# Upgraded vix-loader hook\n"
        "post_transaction:::enabled=host-only raise_error=1:/usr/libexec/nvidia-vbios lifecycle post-transaction --defer\n"
    )
    fresh_out = run(
        "apply", "--vbios", stock, "--driver-source", drv_src,
        "--allow-non-dell", "--signing-key", mok_key, "--signing-cert", mok_cert,
        "--kernel", "7.3.7-300.fc45.x86_64", "--work-dir", tmp_p / "live-work-4", "--enable-hooks",
        code=0, mode="nondell-2520", admin=True, nvbios=fake_nvbios, sysroot=sysroot
    )
    assert "SUCCESS:" in fresh_out and "legacy vix-loader hook" not in fresh_out

    # Failure propagation: if enroll fails, reconcile is never executed
    fail_log = tmp_p / "fail.log"
    fail_nvbios = make_fake_nvbios(tmp_p, fail_log, fail_on="enroll", name="fail-nvbios")
    fail_work = tmp_p / "fail-work"
    fail_out = run(
        "apply", "--vbios", stock, "--driver-source", drv_src,
        "--kernel", "7.3.7-300.fc45.x86_64", "--work-dir", fail_work,
        code=1, mode="dell-2520", admin=True, nvbios=fail_nvbios
    )
    assert "enroll failed" in fail_out
    fail_calls = fail_log.read_text().splitlines()
    assert len(fail_calls) == 3 and all("reconcile" not in c for c in fail_calls)

    # Rollback tests: non-root error, dry-run preview, live disable, live uninstall
    assert "Root privileges" in run("rollback", code=1, nvbios=fake_nvbios)
    rb_dry = run("rollback", "--dry-run", code=0, nvbios=fake_nvbios)
    assert "[DRY-RUN]" in rb_dry and "system disable --dry-run" in rb_dry
    log_file.write_text("")
    rb_live = run("rollback", code=0, admin=True, nvbios=fake_nvbios)
    assert "Rollback complete" in rb_live
    assert log_file.read_text().splitlines() == ["system disable"]
    log_file.write_text("")
    rb_un = run("rollback", "--uninstall", code=0, admin=True, nvbios=fake_nvbios, sysroot=sysroot)
    assert "Rollback complete" in rb_un
    assert log_file.read_text().splitlines() == ["system uninstall"]

    # check-reapply invokes nvbios system status when root
    log_file.write_text("")
    cr = run("check-reapply", code=0, mode="override", admin=True, nvbios=fake_nvbios)
    assert "ACTIVE" in cr and "MOCK_OK:system status" in cr
    assert log_file.read_text().splitlines() == ["system status"]

    # Interactive menu: 1 (diagnose), 2 (dry-run apply wizard), 3 (dry-run rollback), 4/5 (unsupported), Q
    menu_keys = (
        f"1\n"
        f"2\n{stock}\n{drv_src}\n\nn\n"
        f"3\ny\nn\n"
        f"4\n5\n"
        f"Q\n"
    )
    menu = run(keys=menu_keys, mode="nondell-2520", nvbios=fake_nvbios)
    assert all(f"{key}. " in menu for key in "123456Q")
    assert "[DRY-RUN] 1. prepare:" in menu
    assert "system disable --dry-run" in menu
    assert menu.lower().count("unsupported") >= 2
    assert "Q. Quit" in run()

print("PASS: command dispatch, menu, report, override status, offline build, apply/rollback and safety")
