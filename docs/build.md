# 构建与回归

所有命令从仓库根目录运行，除非特别注明。源码、TinyUSB 子集、宿主测试模型和 SDK 头文件已纳入仓库，无需上级目录或其他项目。构建和回归不会连接设备。

## 在 Windows 复现发布版

安装 MounRiver Studio Ⅲ（MRS3）自带的 **WCH RISC-V Embedded GCC 12.2.0**、PowerShell 7 和 Python 3。将 WCH 工具链的 `bin` 加入 `PATH`，或将 `WCH_GCC` 设置为 `riscv-wch-elf-gcc.exe` 的完整路径。确保同目录有 `objcopy` 和 `size`。

```powershell
$fw = '.\firmware\CH32L103C8T'
# 仅当工具链不在 PATH 中时设置，按实际安装路径修改：
# $env:WCH_GCC = 'D:\MRS3\RISC-V Embedded GCC12\bin\riscv-wch-elf-gcc.exe'
& "$fw\tools\build.ps1" -Diagnostic
python -B "$fw\tools\verify_release.py" --build "$fw\obj\diagnostic"
```

`-Diagnostic` 对 App 启用 `ENABLE_EP5_NOR_DIAG=1`，与 `release/` 一致。去掉该参数可单独构建不含 NOR 工程诊断的默认 App，输出至 `obj/default/`，仍保留 Boot 和 USB 升级。可用 `-OutDir` 指定独立构建目录。输出不会覆盖 `release/`。

| 产物 | 用途 |
| --- | --- |
| `factory.hex` | 整片零基址 HEX，对应 `release/HFPLink_K8U6_factory.hex`（诊断版） |
| `ch32_app.upd` | EP5 App 更新包，对应 `release/HFPLink_K8U6.upd`（诊断版） |
| `factory.bin`、`app.bin`、`boot.bin`、ELF、对象文件 | 本地分析和打包中间件，不作为投递盘文件或独立交付件 |

只校验已下载的发布包时，运行 `python -B firmware/CH32L103C8T/tools/verify_release.py` 即可。脚本检查 SHA-256、工具副本、Intel HEX 地址连续性与行校验、清单、向量、CRC 和 App 字节；`--build` 额外逐字节比较重建的整片数据、HEX 和 UPD。若不一致，先检查编译器版本、宏、链接顺序及换行，不要覆盖已验固件。

## 使用 MRS3 查看与构建

导入 [CH32L103C8T](../firmware/CH32L103C8T/) 现有工程，保留 `.project`、`.cproject` 和原工程名。IDE 配置构建的是默认 **App**，不是整片固件。不要用整片擦除方式直接下载 App HEX。若用 IDE 输出打包，在工程目录运行 `./tools/build-boot.ps1`，再运行 `python -B tools/make_factory.py`；该路径读取 `obj/CH32L103C8T.hex`。复现实测固件以仓库的 `build.ps1 -Diagnostic` 为准。

- App 取 45 个编译单元；`rv32imac`、`ilp32`、`-msmall-data-limit=0`、`-Os`，按函数与数据分段，链接时 `--gc-sections`。宏包含 `CH32L103`、`MCU_L103C8T6`、`ENABLE_BOOTLOADER=1`，汇编使用 `APP_MIN_STARTUP=1`。
- [构建脚本](../firmware/CH32L103C8T/tools/build.ps1) 固定链接顺序，先 `User`，TinyUSB 中 `tusb.c` 先于子模块，启动文件最后。`Debug/` 是源码；`tools/`、`tests/` 不应加入 IDE 编译源集。`User/usbfs_l103.c` 引入 USBFS `.c.inc`，勿重复编译。
- 模板 C8T6（LQFP-48）与实测 K8U6（QFN-32）不是同一封装。`MCU_L103C8T6` 在 `User/project_config.h` 中归一到 `MCU_L103`。请看 [pinmap.h](../firmware/CH32L103C8T/User/pinmap.h) 的逻辑 GPIO，不要照搬模板封装脚号。工程未启用 USB PD Sink。

## 存储布局

CH32 内部 Flash 为 64 KiB，RAM 为 20 KiB。地址按零基址代码窗口表示，`0x08000000` 只是编程别名。

| 区域 | 地址 | 说明 |
| --- | --- | --- |
| Boot | `0x0000–0x1FFF` | 最多 8 KiB，[boot.ld](../firmware/CH32L103C8T/Ld/boot.ld) |
| App | `0x2000–0xFEFF` | 最多 57,088 B，[app.ld](../firmware/CH32L103C8T/Ld/app.ld) 必须保留 `KEEP(*(.vector))` |
| 提交页 | `0xFF00–0xFFFF` | 末 16 B 自 `0xFFF0` 起，小端四个 `u32`：`0x3148434E`、长度、CRC32、`0x2000` |

UPD 由这 16 B 清单加 App 构成。Boot 校验清单、向量和 CRC 后才进入 App。外部 NOR 上的 U1 保护记录是另一套机制，不属于 CH32 提交页。

## 宿主回归

Linux / WSL2 需要 Bash、GNU `cc`、标准命令行工具和 Python 3。中间文件写到临时目录，测试退出时清理。无需 USB 直通或真实 NOR。

```bash
bash firmware/CH32L103C8T/tests/run_all.sh
(cd release && sha256sum -c SHA256SUMS.txt)
```

[一键脚本](../firmware/CH32L103C8T/tests/run_all.sh) 顺序运行投递、目标复位、升级协议、JTAG 和 SPI 诊断回归。也可以独立运行 `bash firmware/CH32L103C8T/tests/run_drop_tests.sh /tmp` 等子套件。实板与模型覆盖范围见[验证记录](validation.md)。
