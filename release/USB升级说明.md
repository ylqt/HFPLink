# HFPLink 首次安装、USB 升级与恢复

本页操作 **CH32L103K8U6 内部 Flash**。如果要写目标板 U1，请改看[烧录器功能介绍](烧录器功能介绍.md)。不要将 `.upd` 或整片 HEX 拖入投递盘。

## 1. 选择文件

| 场景 | 文件 | 内容 |
| --- | --- | --- |
| 空片、没有可用 Boot、需要更换 Boot | [HFPLink_K8U6_factory.hex](HFPLink_K8U6_factory.hex) | Intel HEX，零基址，解码后 65,536 B，包含 Boot、App 和提交页 |
| 已有兼容 Boot，日常升级或 Recovery 补刷 | [HFPLink_K8U6.upd](HFPLink_K8U6.upd) | 30,076 B，16 B 清单 + 30,060 B App，CRC32 `61727635` |

两个文件的 App 相同。下载后对照 [SHA256SUMS.txt](SHA256SUMS.txt)，在 `release` 目录运行 `sha256sum -c SHA256SUMS.txt`，或在 PowerShell 用 `Get-FileHash -Algorithm SHA256 .\HFPLink_K8U6*` 核对固件。校验值用于检查文件完整性，不替代来源认证。

## 2. 首次安装 / 整片恢复

1. 确认硬件为 K8U6、连接与供电正确。使用支持该芯片的 WCH ISP 或 WCH-Link，按实际板卡接线进入下载模式。
2. 选择 `HFPLink_K8U6_factory.hex`，对 CH32 内部 Flash 编程并校验。该操作覆盖原 Boot 和 App。HEX 地址从 `0x0000` 开始，`0x08000000` 仅为编程别名，不要再给 HEX 叠加偏移。
3. 退出下载模式，松开 PA1，重新接入 USB。正常 App 应枚举为 `CAFE:2030`。仅看到 `CAFE:2031` 时，按下节重装 App。

## 3. 通过 USB 更新 App

已有兼容 Boot 时，无需改 BOOT0。先结束复制、同步盘面并关闭占用串口、JTAG、诊断接口的程序。建议一次只连接一块板。以下命令均在本目录执行；Linux 可将 `python` 换成 `python3`。

```powershell
python -m pip install pyusb libusb-package
python .\usb_upgrade.py status
```

Windows 需要 libusb 可访问对应的 WinUSB 厂商接口：App 接口 4，Recovery 接口 0，Bulk `05/85`。不要替换复合设备父驱动、MSC、CDC 或 JTAG 驱动。Linux 请确认 USB 设备访问权限。后端未找到时，可通过 `--libusb` 指定匹配 Python 位数的 libusb-1.0 动态库。

确认序列号和设备状态后执行：

```powershell
python .\usb_upgrade.py update .\HFPLink_K8U6.upd --serial '替换为实际序列号'
```

仅连接一块匹配设备时可省略 `--serial`。工具从 App 请求进入 Recovery，按相同序列号重新连接；也可直接从 Recovery 开始。请等待以下两类结果，过程中不要拔线：

1. `COMMIT acknowledged`，设备核验 App CRC32 `61727635`、长度和清单。
2. `application re-enumerated and INFO confirmed after RESET`，确认同一块板已返回 App。

只看到 USB 断开、收到 COMMIT 或看到盘符，都不足以单独判定成功。`status` 中的 `target_CRC32` 是 **U1 镜像 CRC**，不是烧录器 App 版本号。

## 4. 异常恢复

| 现象 | 建议 |
| --- | --- |
| App 还能通信 | `python usb_upgrade.py recovery` 只进入恢复模式；`python usb_upgrade.py reboot` 请求返回有效 App，不写新镜像 |
| App 无法启动或更新中断 | 断开 USB，按住 PA1 接入 USB，出现 `CAFE:2031` 后松开，重新执行完整 `update` |
| 只有 `CAFE:2032` | 单区固件无 EP5，使用整片 HEX 安装 |
| 设备未找到或多板冲突 | 检查线缆、USB/IP 归属、驱动和权限，断开其他板或用 `--serial` 限定目标 |
| Recovery 无法枚举、Boot 缺失或不兼容 | 使用整片 HEX 恢复；UPD 不含 Boot |

K8U6 实测板没有独立 CH32 RESET 键。运行中按 PA1 或发送 EP5 `3A` 仅复位 U1。升级不应清除外部 NOR 的 `PEND` 保护；若仍有失败提示，请重新投递完整的 U1 镜像。
