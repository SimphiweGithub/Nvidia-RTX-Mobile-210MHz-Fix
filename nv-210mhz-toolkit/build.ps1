$ErrorActionPreference = 'Stop'

$kitRoot = $PSScriptRoot
$srcDir  = Join-Path $kitRoot 'src'
$binDir  = Join-Path $kitRoot 'bin'
if (-not (Test-Path -LiteralPath $binDir)) { New-Item -ItemType Directory -Path $binDir | Out-Null }

$zig = Get-Command zig -ErrorAction Stop
Write-Host "Using Zig: $($zig.Source)"

$cflags = @('-target', 'x86_64-windows-gnu', '-std=c11', '-O2', '-s', '-Wall', '-Wextra', '-Werror')

$targets = @(
    @{
        Name = 'nv-210mhz-fix.exe'
        Srcs = @(
            'core\sha256.c',
            'core\vbios_parse.c',
            'core\ada_reloc.c',
            'core\vbios_patch.c',
            'win32\win_gpu.c',
            'win32\win_safety.c',
            'win32\main.c'
        )
        Libs = @('-lsetupapi', '-ladvapi32', '-lshell32')
    },
    @{
        Name = 'ab-clean-curve.exe'
        Srcs = @('core\sha256.c', 'ab_clean_curve.c')
        Libs = @('-ladvapi32', '-lshell32', '-lm')
    },
    @{
        Name = 'nv-210mhz-gui.exe'
        Srcs = @('win32\gui_main.c')
        ExtraFlags = @('-municode', '-Wl,--subsystem,windows')
        Libs = @('-luser32', '-lgdi32', '-lshell32', '-lcomctl32', '-ladvapi32')
    }
)

foreach ($t in $targets) {
    $inFiles = @($t.Srcs | ForEach-Object { Join-Path $srcDir $_ })
    $outFile = Join-Path $binDir $t.Name
    $extra   = if ($t.ContainsKey('ExtraFlags')) { $t.ExtraFlags } else { @() }
    Write-Host "Compiling $($t.Name)..."
    & zig cc @cflags @extra @inFiles -o $outFile @($t.Libs)
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed for $($t.Name)" }
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $outFile).Hash
    $len  = (Get-Item -LiteralPath $outFile).Length
    Write-Host "  OK -> $outFile ($len bytes, SHA-256: $hash)"
}

Write-Host "`n=== Running GPU Verification Suite (Offline + Read-Only Live) ==="

# Test 1: Exact byte-for-byte VBIOS equivalence against proven Dell G15 5510 v2 Live NVVDD TGP + v1 Static-6W
$stockRom = Join-Path $kitRoot '..\evidence\runs\nvapi-running-vbios-20261109.bin'
$expectedV2Hash = 'E9D259D4A047649CDE378DAB26723959CCFF398660406159B31BCEABEB7B6D9F'
$expectedV1Hash = '8BCEBB313011F95CF879751BF11685E58495CE02C2A7D3F946CD60B5C4754153'
if (Test-Path -LiteralPath $stockRom) {
    $tmpOut = Join-Path $env:TEMP 'test-nv-210mhz-reloc.bin'
    if (Test-Path -LiteralPath $tmpOut) { Remove-Item -LiteralPath $tmpOut -Force }
    & (Join-Path $binDir 'nv-210mhz-fix.exe') build-offline $stockRom $tmpOut
    if ($LASTEXITCODE -ne 0) { throw 'build-offline (v2) failed' }
    $actualHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $tmpOut).Hash
    $actualLen  = (Get-Item -LiteralPath $tmpOut).Length
    Remove-Item -LiteralPath $tmpOut -Force
    if ($actualHash -ne $expectedV2Hash -or $actualLen -ne 516608) {
        throw "VBIOS v2 mismatch! got $actualLen bytes $actualHash, expected 516608 bytes $expectedV2Hash"
    }
    Write-Host "[PASS] Test 1a: build-offline (v2 Live NVVDD TGP) matches byte-for-byte (516,608 B, $actualHash)"

    & (Join-Path $binDir 'nv-210mhz-fix.exe') build-offline --static-6w $stockRom $tmpOut
    if ($LASTEXITCODE -ne 0) { throw 'build-offline (--static-6w) failed' }
    $v1Hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $tmpOut).Hash
    $v1Len  = (Get-Item -LiteralPath $tmpOut).Length
    Remove-Item -LiteralPath $tmpOut -Force
    if ($v1Hash -ne $expectedV1Hash -or $v1Len -ne 516608) {
        throw "VBIOS v1 fallback mismatch! got $v1Len bytes $v1Hash, expected 516608 bytes $expectedV1Hash"
    }
    Write-Host "[PASS] Test 1b: build-offline (--static-6w fallback) matches byte-for-byte (516,608 B, $v1Hash)"
} else {
    Write-Host "[SKIP] Test 1: Local reference ROM not found on this machine."
}

# Test 2: Live read-only GPU diagnosis
& (Join-Path $binDir 'nv-210mhz-fix.exe') diagnose
if ($LASTEXITCODE -ne 0) { throw 'diagnose failed' }
Write-Host "[PASS] Test 2: nv-210mhz-fix diagnose completed (read-only)"

# Test 3: Live read-only Afterburner inspect + offline temp build
& (Join-Path $binDir 'ab-clean-curve.exe') inspect
if ($LASTEXITCODE -ne 0) { throw 'ab-clean-curve inspect failed' }

$liveCfg = 'C:\Program Files (x86)\MSI Afterburner\Profiles\VEN_10DE&DEV_2520&SUBSYS_0A641028&REV_A1&BUS_1&DEV_0&FN_0.cfg'
if (Test-Path -LiteralPath $liveCfg) {
    $tmpAbDir = Join-Path $env:TEMP 'test-ab-profiles'
    if (Test-Path -LiteralPath $tmpAbDir) { Remove-Item -LiteralPath $tmpAbDir -Recurse -Force }
    New-Item -ItemType Directory -Path $tmpAbDir | Out-Null
    Copy-Item -LiteralPath $liveCfg -Destination (Join-Path $tmpAbDir 'VEN_10DE&DEV_2520&SUBSYS_0A641028&REV_A1&BUS_1&DEV_0&FN_0.cfg')
    & (Join-Path $binDir 'ab-clean-curve.exe') build --profiles-dir $tmpAbDir --slot 5 --mv 850 --mhz 1850 --mem-mhz 300
    if ($LASTEXITCODE -ne 0) { throw 'offline ab-clean-curve build failed' }
    if (-not (Test-Path -LiteralPath (Join-Path $tmpAbDir 'Profile5.cfg'))) { throw 'Profile5.cfg marker missing' }
    Remove-Item -LiteralPath $tmpAbDir -Recurse -Force
    $testBak = Join-Path $binDir 'backups'
    if (Test-Path -LiteralPath $testBak) { Remove-Item -LiteralPath $testBak -Recurse -Force }
    Write-Host "[PASS] Test 3: ab-clean-curve live inspect & offline build passed"
}
