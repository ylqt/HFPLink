# HFPLink

HFPLink 是基于 **CH32L103K8U6** 的 USB 烧录器。把目标镜像复制到 `YSYX-HFPLNK` 虚拟 U 盘，即可写入 U1 的外部 SPI NOR。串口、JTAG 和烧录器自身升级共用同一根 USB 线。

实测硬件：K8U6（QFN-32）+ W25Q128（16 MiB）。本仓库发布版为 **App CRC32 `61727635`**，包含 EP5 NOR 诊断、差分写入、扇区即时回读与连续投递的缓存回收改进。

当前源码仅支持 CH32L103K8U6。诊断版 App 和 UPD 与发布版一致；精简后的 Boot 尚未实板验证，首装或恢复请使用下表的发布版整片 HEX。

## 先选对烧录对象

| 想做什么 | 使用什么 | 实际写入位置 |
| --- | --- | --- |
| 给目标板 U1 烧程序 | 把**自己的原始镜像**复制到 `YSYX-HFPLNK` 根目录 | U1 外部 NOR，从 `0x000000` 开始 |
| 更新已装 Boot 的烧录器 | [USB 升级工具](release/usb_upgrade.py) + [HFPLink_K8U6.upd](release/HFPLink_K8U6.upd) | CH32 内部 App，保留 Boot |
| 首次安装或恢复损坏的 Boot | WCH ISP / WCH-Link + [整片 HEX](release/HFPLink_K8U6_factory.hex) | CH32 内部 64 KiB，含 Boot、App 和清单 |

> **不要把本仓库的 HEX 或 UPD 拖入虚拟 U 盘。** 投递盘不解析文件格式，会把文件字节原样写到 U1。已有重要数据时先备份。

## 日常使用

1. 连接 USB，确认卷标为 `YSYX-HFPLNK`，设备名为 `YSYX-HFPLINK`。需要串口时打开 `YSYX-UART`，默认 115200 baud。
2. 每轮只放一份非空普通文件。Windows 拖入根目录，Linux 用 `cp` 并 `sync`。空盘单文件最大 **16,252,416 字节**。
3. 等待本轮 `STATE.TXT` 更新为 `write successful !!!` 再投下一份。若显示 `write fail !!!`，按 `reason:` 排查，重新投递**完整**镜像。失败保护期间 U1 保持复位。

相同镜像连续投递时，旧成功文字和相同 CRC 都不能证明本轮已提交。自动化判据、流式刷新和复位操作见[烧录器功能介绍](release/烧录器功能介绍.md)。

## 文档与工程

- [发布目录](release/)：可直接分发的固件、Python 工具、三份说明和 [SHA-256 清单](release/SHA256SUMS.txt)。
- [首次安装、USB 升级与 Recovery](release/USB升级说明.md) · [维护与故障排查](release/SKILL.md)
- [MounRiver Studio Ⅲ 工程](firmware/CH32L103K8U6/) · [构建与回归](docs/build.md) · [验证记录与限制](docs/validation.md)
- [第三方许可与来源](docs/third-party.md)

实测版本在 Windows 原生 USB 和 WSL2 Ubuntu 24.04 独占 USB/IP 下分别完成 **50/50** 次 336 字节镜像投递。该结果不代表任意大小镜像都能免重挂载。

本工程仅支持 **CH32L103K8U6（QFN-32）**，引脚定义见 [pinmap.h](firmware/CH32L103K8U6/User/pinmap.h)。
