# 第三方文件与校验

本地工程用于 TROLINK TL88004LHUA 自制 USB 板。保留原始文件和厂商目录签名。驱动支持的其他产品不属于本机测试范围。

| 项目 | 来源与版本 |
|---|---|
| Wi-Fi 固件和配套补丁 | [gtxaspec/aic8800-wifi](https://github.com/gtxaspec/aic8800-wifi) 的 [USB/driver_fw/fw/aic8800D80](https://github.com/gtxaspec/aic8800-wifi/tree/3d00b5396bd1a177dfb94e0cd34aee876aa235fd/USB/driver_fw/fw/aic8800D80)，U02 IPC 主固件 g1ee3f1e，蓝牙补丁 60e9303 |
| USB 加载驱动 | AIC `aicloadfw.inf` 12.60.30.200，配套 SYS 和 CAT，取自 [FENVI 官方驱动包](https://download.fenvi.com/support/USB/AX900BT54%28AIC8800%29.zip) 的 `app/win10_x64` 目录 |
| 网卡驱动 | AIC `aicusbwifi.inf` 14.46.40.644，配套 SYS 和 CAT，来源为本机 Driver Store |
| UsbDk | Red Hat, Inc. 签名的 `UsbDk_1.0.22_x64.msi`，本机原始离线安装包。[上游项目](https://github.com/daynix/UsbDk) |

FENVI 原 ZIP 的 SHA-256 为 `A4794D03BCBB90FE2B7540D70150624FBA8F5CD8AC2990691AD4ADA5AEB88359`。仅提取加载驱动三件套。随包 `aicloadfw.sys` 的 SHA-256 为 `73F7ED1A6E6249C41A253B443DBF3D011862B88C83C2A6078F3DA2CD6C204BC1`。INF 和 SYS 均通过原厂 CAT 的 Windows 内核签名验证。

固件和加载流程的参考源码固定在提交 [`3d00b5396bd1a177dfb94e0cd34aee876aa235fd`](https://github.com/gtxaspec/aic8800-wifi/commit/3d00b5396bd1a177dfb94e0cd34aee876aa235fd)。[上游加载器](https://github.com/gtxaspec/aic8800-wifi/tree/3d00b5396bd1a177dfb94e0cd34aee876aa235fd/USB/driver_fw/drivers/aic8800/aic_load_fw) 中的 `aic_compat_8800d80.h`、`aic_compat_8800d80.c`、`aicbluetooth.c` 和 `aicbluetooth_cmds.c` 分别提供型号判断、启动顺序、补丁和 USB 命令格式的依据。

完整工程的 `firmware` 目录包含以下五个原始文件。构建和加载器将它们按表中顺序拼接成 384668 字节的资源，SHA-256 为 `11b93e8ee52604195dd8308b40fa08098e01f90287cfaac36bca0af9d0e8a3dd`。

| 文件 | 字节数 |
|---|---:|
| `fw_patch_table_8800d80_u02.bin` | 1176 |
| `fw_adid_8800d80_u02.bin` | 1708 |
| `fw_patch_8800d80_u02.bin` | 28240 |
| `fw_patch_8800d80_u02_ext0.bin` | 11052 |
| `fmacfw_8800d80_u02_ipc.bin` | 342492 |

构建脚本按文件校验 SHA-256。安装包根目录的 `SHA256SUMS.txt` 用于文件完整性检查。自编译的加载器与安装脚本没有厂商或微软代码签名。

项目的 [LICENSE](LICENSE) 适用于本项目的原创代码。第三方固件、驱动及安装包的权利归原权利人所有。未确认对外再分发授权，公开发布或随产品交付前需核对相应许可、源代码提供义务及签名要求。
