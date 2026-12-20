#!/bin/sh
set -eu
src=nv-210mhz-toolkit/src/linux
core=nv-210mhz-toolkit/src/core
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
flags="${CFLAGS:--O2 -Wall -Wextra -Werror} -std=c11 -UNDEBUG"
${CC:-cc} $flags -DGPU_TEST -I"$src" -I"$core" tests/test_gpu.c "$src/linux_gpu.c" -ldl ${LDFLAGS:-} -o "$tmp/check"
${CC:-cc} $flags -fPIC -shared tests/mock_nvml.c ${LDFLAGS:-} -o "$tmp/complete.so"
${CC:-cc} $flags -fPIC -shared -DINCOMPLETE tests/mock_nvml.c ${LDFLAGS:-} -o "$tmp/incomplete.so"
cd "$tmp"
pci=sys/bus/pci/devices
dmi=sys/class/dmi/id
ac=sys/class/power_supply/ADP0
n=$pci/0000:01:00.0
pr=proc/driver/nvidia/gpus/0000:01:00.0
mkdir -p "$dmi" "$ac" "$pr" "$pci/0000:06:00.0" "$pci/0000:01:00.1"
echo LENOVO > "$dmi/sys_vendor"
echo Mains > "$ac/type"
echo 1 > "$ac/online"
echo 0x1002 > "$pci/0000:06:00.0/vendor"
echo 0x030000 > "$pci/0000:06:00.0/class"
echo 0x10de > "$pci/0000:01:00.1/vendor"
echo 0x040300 > "$pci/0000:01:00.1/class"
run_case() { MOCK_MODE="$1" ./check; }
run_case empty
mkdir -p "$n/power" sys/module/nvidia
echo 620.73.04 > sys/module/nvidia/version
echo 0x10de > "$n/vendor"
echo 0x030200 > "$n/class"
echo 0x2560 > "$n/device"
echo 0x17aa > "$n/subsystem_vendor"
echo 0x3a80 > "$n/subsystem_device"
echo active > "$n/power/runtime_status"
printf 'Model:\tGeForce RTX 3060 Laptop GPU\nVideo BIOS:\t94.06.13.40.81\n' > "$pr/information"
ln -s ../../drivers/nvidia "$n/driver"
run_case missing
ln -s incomplete.so libmock.so
run_case incomplete
ln -sf complete.so libmock.so
NVML_MPS_DEVICE_ENUMERATION=1 MOCK_MODE=mps ./check
for m in ok incompatible driver-not-loaded permission wrong-subsystem wrong-bdf partial; do run_case "$m"; done
mkdir -p sys/module/nvidia/parameters
echo 'pci=0000:01:00.0;RmLinuxVbiosOverride=2;RmLinuxVbiosOverrideSize=484864' > sys/module/nvidia/parameters/NVreg_RegistryDwordsPerDevice
echo 'RmLinuxVbiosOverrideDisable=0' > sys/module/nvidia/parameters/NVreg_RegistryDwords
run_case override
run_case override-incompatible
echo 'RmLinuxVbiosOverrideDisable=1' > sys/module/nvidia/parameters/NVreg_RegistryDwords
run_case ok
rm -rf sys/module/nvidia/parameters
echo 0 > "$ac/online"
run_case battery
rm "$ac/online"
run_case no-ac
echo 1 > "$ac/online"
mv "$n" "$pci/0000:0X:00.0"
run_case malformed
mv "$pci/0000:0X:00.0" "$n"
echo 0x1234 > "$n/device"
run_case unsupported
echo 0x2560 > "$n/device"
cp -R "$n" "$pci/0000:02:00.0"
run_case ambiguous
mv "$pci/0000:02:00.0" extra
echo suspended > "$n/power/runtime_status"
run_case suspended
rm "$n/power/runtime_status"
run_case unknown
echo active > "$n/power/runtime_status"
rm "$n/driver"
run_case unbound
echo 0x2560bad > "$n/device"
run_case malformed
echo "PCI, DMI, runtime PM and mock NVML tests passed"
