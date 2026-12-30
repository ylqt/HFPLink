# MRS3 恢复 Boot：8 KiB @ 0x0000，编程别名 0x08000000。
## App 可由 MRS3 或 build.ps1 构建。
param([string]$OutDir)
$ErrorActionPreference='Stop'
$proj = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if(-not $OutDir){ $OutDir = Join-Path $proj 'obj' }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

# ---- 工具链 ----
$gcc = $env:WCH_GCC
if(-not $gcc){ $gcc = (Get-Command riscv-wch-elf-gcc.exe -ErrorAction Stop).Source }
$gcc = (Resolve-Path -LiteralPath $gcc).Path
$binDir = Split-Path -Parent $gcc

$flags = @(
  '-march=rv32imac','-mabi=ilp32','-msmall-data-limit=0','-Os','-g',
  '-fno-asynchronous-unwind-tables','-fno-unwind-tables',
  '-ffunction-sections','-fdata-sections','-fno-common','-std=gnu99','-Wall',
  '-DCH32L103','-DMCU_L103C8T6','-DENABLE_BOOTLOADER=1','-DBOOTLOADER',
  '-I',(Join-Path $proj 'Debug'),'-I',(Join-Path $proj 'Core'),'-I',(Join-Path $proj 'User'),
  '-I',(Join-Path $proj 'Peripheral\inc'),'-I',(Join-Path $proj 'Tusb')
)

# Boot 只需要：板级/CRC、Boot 主循环、USB 描述符、内部 Flash 写入、USBFS DCD、外设与启动文件
$srcs = @(
  'User\board.c','User\crc32.c','User\boot_main.c','User\usb_descriptors.c','User\update.c','User\usbfs_l103.c',
  'User\system_ch32l103.c',
  'Peripheral\src\ch32l103_rcc.c','Peripheral\src\ch32l103_gpio.c','Peripheral\src\ch32l103_usart.c',
  'Peripheral\src\ch32l103_spi.c','Peripheral\src\ch32l103_misc.c','Peripheral\src\ch32l103_flash.c',
  'Tusb\common\tusb_fifo.c','Startup\startup_ch32l103.S'
) | ForEach-Object { Join-Path $proj $_ }

$objs=@();$i=0
foreach($s in $srcs){
  if(-not (Test-Path $s)){ throw "缺源文件: $s" }
  $i++
  $o = Join-Path $OutDir ('boot_{0:d2}_{1}.o' -f $i,[IO.Path]::GetFileNameWithoutExtension($s))
  & $gcc @flags -c $s -o $o
  if($LASTEXITCODE -ne 0){ throw "编译失败: $s" }
  $objs += $o
}

$elf = Join-Path $OutDir 'boot.elf'
& $gcc @flags -nostartfiles --specs=nano.specs --specs=nosys.specs @objs `
  '-Wl,--gc-sections' '-Wl,--print-memory-usage' '-T' (Join-Path $proj 'Ld\boot.ld') '-o' $elf
if($LASTEXITCODE -ne 0){ throw 'Boot 链接失败' }
& (Join-Path $binDir 'riscv-wch-elf-objcopy.exe') -O binary $elf (Join-Path $OutDir 'boot.bin')
if($LASTEXITCODE -ne 0){ throw 'Boot BIN 转换失败' }
& (Join-Path $binDir 'riscv-wch-elf-objcopy.exe') -O ihex   $elf (Join-Path $OutDir 'boot.hex')
if($LASTEXITCODE -ne 0){ throw 'Boot HEX 转换失败' }
& (Join-Path $binDir 'riscv-wch-elf-size.exe') -A $elf | Select-String -Pattern '^\.(init|vector|text|data|bss|stack|mailbox)'
"boot.bin = " + (Get-Item (Join-Path $OutDir 'boot.bin')).Length + " B (上限 8192)"
