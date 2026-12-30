# 第三方代码与使用范围

- [TinyUSB](../firmware/CH32L103K8U6/Tusb/)：设备栈子集，版本宏为 0.21.0，仅保留 K8U6 的 WCH USBFS 移植、裸机支持及 CDC、MSC、Vendor 设备类。保留 [MIT 许可](../firmware/CH32L103K8U6/Tusb/LICENSE) 及文件中的 SPDX 和版权声明。USBFS 驱动通过 `User/usbfs_l103.c` 引入。
- WCH：使用 MounRiver Studio Ⅲ 的 CH32L103 工程模板、启动代码、内核支持、调试及外设库，封装相关配置仅保留 K8U6。相关文件保留原始版权和使用条件。例如 [core_riscv.c](../firmware/CH32L103K8U6/Core/core_riscv.c) 的声明限定用于 WCH 微控制器。具体以各文件原始声明及对应 SDK 条款为准。
- 编译器、IDE、Python、PyUSB 和 libusb 等由使用者另行安装，仓库不分发这些工具及驱动安装包。

第三方组件的许可不自动适用于整个 HFPLink 工程。本仓库未为自有代码和发布固件另行授予通用开源许可。
