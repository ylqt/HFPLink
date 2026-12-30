---
name: hfplink-k8u6-maintenance
description: HFPLink K8U6 烧录器维护、升级验收、连续投递排查与共享 NOR 保护。
---

# HFPLink 维护速查

先确认操作对象：U1 外部镜像用 [MSC](烧录器功能介绍.md)，CH32 内部 App 和整片恢复用 [USB 升级说明](USB升级说明.md)。本包 App `61727635` 启用 EP5 诊断。不要混用其他硬件的固件、脚号或旧版测试结论。

## 安全检查顺序

1. 核对 [SHA-256](SHA256SUMS.txt)、板型、USB 归属和实际序列号。暂停并发复制、JTAG 和升级。多板时命令均附加 `--serial`。
2. 先查状态，再决定是否需要独占 NOR。以下前三条不执行擦写测试，最后一条仅在空闲时独占双读前 16 KiB：

   ```bash
   python usb_upgrade.py status
   python spi_diag.py info
   python spi_diag.py progress
   python spi_diag.py scan --offset 0 --length 16384
   ```

3. 记录 JEDEC（实测 W25Q128 为 `EF4018`）、容量、`target_state`、CRC、掉字节计数和错误原因。扫描时 U1 可能被置于复位。`scan --all` 会独占全片，双读相同仅说明两次读数一致，不是内容正确或已备份的证明。
4. `test` 会真实擦除、编程并尝试恢复，临时备份仅在 RAM，掉电可能永久丢失数据。没有明确授权和可恢复的外部备份时不要执行。恢复失败应保持供电、停止其他操作，仅对报告地址使用 `retry-restore`。不要用它处理一般 MSC 失败。

## App EP5 速查

接口 4，Bulk OUT `05`、IN `85`。操作码均为十六进制，地址为小端 `u32`。

| 命令 | 作用 |
| --- | --- |
| `20` | 目标状态、U1 CRC32、栈余量、UART 丢字节 |
| `30`、`31 01`、`32 + addr`、`33` | NOR 信息、只读 OPEN、按扇区双读、CLOSE |
| `31 02 TEST`、`35 + addr`、`34 + addr` | **写测试** OPEN、图样擦写与恢复、重试恢复 |
| `36`、`37` | 查询、清零 USB 统计；排查前先保留原读数 |
| `38` | PA0、按键、busy、状态、启动保护标记 |
| `39` | 状态、校验阶段、进度和总量 |
| `3A` | 仅 U1 复位，忙或保护时拒绝 |

## 常见问题

- **连续同名写入**：每轮记录新的 `VERIFY → OK`、CRC、PA0 高及 busy 清零。旧 `STATE.TXT` 和相同 CRC 会造成假阳性。需区分主机缓存、换簇、流式重排、介质变化和真正的 USB 复位。
- **写后收到 `06/28/00`**：先看是否进入流式路径。主机需要重新读 LBA 0；安全卸载、重挂载后重投。不要取消介质变化保护。
- **PA0 持续为低**：查 PA1、NOR 占用、校验状态及失败标记。待完整镜像提交成功后由固件归还总线并释放。禁止强制拉高 PA0 或擦掉 `PEND`。
- **引脚与接口**：PA0 为 U1 低有效复位，PA1 是 U1 按键兼冷启动 Recovery 入口。PB1 高选 CH32、低选 U1。App 的 CMSIS-DAP 只走 JTAG，不能用它复位 CH32。
