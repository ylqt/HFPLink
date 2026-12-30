#requires -Version 7.0
# Build without flashing. Use -Diagnostic for the K8U6 release App (Boot is rebuilt separately).
param([switch]$Diagnostic, [string]$OutDir)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$variant = if ($Diagnostic) { 'diagnostic' } else { 'default' }
if (!$OutDir) { $OutDir = Join-Path $root "obj\$variant" }
$out = (New-Item -ItemType Directory -Force -Path $OutDir).FullName
$gcc = if ($env:WCH_GCC) { (Resolve-Path -LiteralPath $env:WCH_GCC).Path } else {
    (Get-Command riscv-wch-elf-gcc.exe -ErrorAction Stop).Source
}
$bin = Split-Path -Parent $gcc
& $gcc --version | Select-Object -First 1
if ($LASTEXITCODE) { throw 'WCH GCC 不可用' }

$flags = @('-march=rv32imac','-mabi=ilp32','-msmall-data-limit=0','-Os','-g',
    '-ffunction-sections','-fdata-sections','-fno-common','-fsigned-char','-std=gnu99','-Wall',
    '-DCH32L103','-DMCU_L103K8U6','-DENABLE_BOOTLOADER=1','-DAPP_MIN_STARTUP=1')
if ($Diagnostic) { $flags += '-DENABLE_EP5_NOR_DIAG=1' }
foreach ($dir in 'Debug','Core','User','Peripheral\inc','Tusb','Startup') {
    $flags += '-I' + (Join-Path $root $dir)
}
# Keep a deterministic link order. The USBFS .c.inc is included by usbfs_l103.c.
$objects = @()
foreach ($dir in 'User','Core','Debug','Peripheral','Tusb','Startup') {
    $sources = Get-ChildItem (Join-Path $root $dir) -File -Recurse -Include *.c,*.S |
        Sort-Object @{Expression={ if ($_.Name -eq 'tusb.c') { 0 } else { 1 } }},FullName -Culture en-US
    foreach ($src in $sources) {
        $obj = Join-Path $out ('app_{0:D2}_{1}.o' -f $objects.Count, $src.BaseName)
        & $gcc @flags -c $src.FullName -o $obj
        if ($LASTEXITCODE) { throw "编译失败：$src" }
        $objects += $obj
    }
}
Write-Host "$variant App: $($objects.Count) translation units"
$elf = Join-Path $out 'app.elf'
& $gcc @flags -nostartfiles --specs=nano.specs --specs=nosys.specs @objects `
    '-Wl,--gc-sections' '-Wl,--print-memory-usage' '-T' (Join-Path $root 'Ld\app.ld') -o $elf
if ($LASTEXITCODE) { throw 'App 链接失败' }
$app = Join-Path $out 'app.bin'
& (Join-Path $bin 'riscv-wch-elf-objcopy.exe') -O binary $elf $app
if ($LASTEXITCODE) { throw 'App BIN 转换失败' }
& (Join-Path $bin 'riscv-wch-elf-size.exe') -A $elf | Select-String '^\.(init|vector|text|data|bss|stack|mailbox)'
& (Join-Path $PSScriptRoot 'build-boot.ps1') -OutDir $out
& python -B (Join-Path $PSScriptRoot 'make_factory.py') --out $out --app-bin $app --boot (Join-Path $out 'boot.bin')
if ($LASTEXITCODE) { throw '打包失败' }
