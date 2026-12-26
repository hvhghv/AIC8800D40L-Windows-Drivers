# AIC8800Loader · Windows x64

为自制 TL88004LHUA（AIC8800D40L-H）网卡自动加载 [gtxaspec/aic8800-wifi](https://github.com/gtxaspec/aic8800-wifi) 的 **USB U02 IPC 原版固件**。Windows 端使用原厂 USB 加载驱动和网卡驱动。固件上传到 RAM，断电后由服务重新加载，不写 Flash 或 eFuse。

本项目针对 AIC8800D40L 的 `0xC7` 修订版。AIC8800D40、AIC8800D80、AIC8800D80L 和其他 Windows 电脑的兼容性仍需实测。

## 注意事项
本板此前的蓝牙测试只检测到低功耗蓝牙，Windows 通用蓝牙驱动未能启动。换用不带 L 后缀的芯片能否解决尚未验证。本次只验收 Wi-Fi。

插入网卡后，通常可在约 10 秒内看到设备从 `AIC Load Fw Driver` 切换到 `AIC8800D80 USB WiFi`。Windows 注册 WLAN 接口可能更慢。服务在上传后最多等 90 秒，接口就绪即退出。

目前只在开发电脑上测试过。移植到其他 Windows 电脑时建议重新执行下方的实板验收。

## 安装和使用

1. 解压完整目录。使用离线安装包时直接打开解压后的文件夹。使用源码包时打开其中的 `dist`。
2. 双击 `install.bat` 并允许管理员提升。已有完整 UsbDk 将保留，缺少时使用包内签名 MSI。安装程序将两套 AIC 驱动添加到驱动库，并安装或更新服务。若提示需要重启，重启后再运行一次。
3. 把自制板接到任意支持 USB 2.0 高速传输的 USB 数据口。电脑直连口和集线器均可，换口无需重新安装或编译。更新服务后，请先让板子断电约 10 秒再插回，清除 RAM 中的旧固件。服务由设备到达事件触发，加载成功后显示已停止属正常现象。
4. 双击 `AIC8800Loader.exe` 或在本目录的终端运行 `.\AIC8800Loader.exe --status`，看到 `8D81 MI_02 WLAN ready` 表示目标网卡已经注册到 Windows WLAN。网卡名称由 Windows 分配。

**固件选择**　按上游的 [芯片版本判断](https://github.com/gtxaspec/aic8800-wifi/blob/3d00b5396bd1a177dfb94e0cd34aee876aa235fd/USB/driver_fw/drivers/aic8800/aic_load_fw/aic_compat_8800d80.h#L15-L48)，本板属于 H 分支。该提交没有 H 版 IPC 文件。实测 H 版主固件可枚举出四端点的 Wi-Fi 接口，但系统未能注册 WLAN，扫描报错 1168。本工程采用同一提交中三端点的原版 U02 IPC 主固件。上游未明确标注它适用于本板，本机已验证能注册 WLAN 并扫描到热点。

**功能边界**　固件的 USB 描述符为 `A69C:8D81` 复合设备，Wi-Fi 子接口为 `MI_02`。保留原始蓝牙接口 `MI_00`，它不参与 Wi-Fi 验收。旧固件也可能显示 `8D81`，核实本次加载应查看日志中的 `gtxaspec U02 IPC` 和随后的 `Loaded` 记录。尚未比较实网吞吐或长期稳定性。

**本机实测**　2026-12-26，Windows 11 x64，网卡驱动 14.46.40.644。自制板从集线器 3 号口断电换至 4 号口后，服务自动传输 376 块数据并抽查 RAM。从 USB 触发到注册 `WLAN 3` 用时约 4.1 秒，扫描可见附近网络。未测试连接热点或访问互联网。完整工程在 `tests/hotplug.txt` 中保留了本次记录。

**设备范围**　服务只接管启动标识为 `A69C:8D80`、序号为 `20220103`、以高速模式连接且完整 USB 描述符相符的设备。写入前还要连续三次读到芯片值 `0x73C78820`。若 UsbDk 同时列出多个 `A69C:8D80`，本次加载会停止。请一次只接一块目标板。若另一块板的所有标识、描述符和芯片读数都一致，软件无法区分两块实物。

## 自检与卸载

以下命令从安装包目录运行。安装和卸载入口接受 `--quiet` 跳过末尾暂停。返回码 3010 表示系统需要重启，程序不会主动重启电脑。

```powershell
.\install.bat -CheckOnly --quiet
.\AIC8800Loader.exe --check-image
.\AIC8800Loader.exe --status
Get-Content -LiteralPath "$env:ProgramFiles\AIC8800Loader\AIC8800Loader.log" -Encoding UTF8 -Tail 12
```

- `-CheckOnly` 只校验离线文件、哈希与第三方签名。自编译的 EXE 未做 Authenticode 签名。请从可信来源取得完整目录。
- `--check-image` 只校验 EXE 内嵌的五份固件数据，无需安装 UsbDk。`--check` 同时检查系统 UsbDk 接口。
- 若自动加载失败，先看日志。服务空闲且仍处于 `8D80` 时，可运行 `.\AIC8800Loader.exe --load` 手动补载。失败后 60 秒内会抑制同一 USB 位置的自动重试，换到其他位置可立即重试。若 Windows 未提供位置路径，则仍需等待 60 秒。不要同时运行其他上传工具。
- 双击 `uninstall.bat` 移除服务、安装副本和日志。共享的 AIC 驱动与 UsbDk 会保留，板上正在运行的固件在断电后失效。

## 源码工程

`AIC8800Loader-offline-x64.zip` 只包含部署文件。安装和运行可离线完成，无需 Python、Linux 驱动源码、Visual Studio 或另一个工作目录。

| 目录 | 内容 |
|---|---|
| `firmware` | 未修改的 `fmacfw_8800d80_u02_ipc.bin`、U02 ADID、主补丁、ext0、补丁表 |
| `drivers` | 加载驱动 12.60.30.214、网卡驱动 14.46.40.644、UsbDk 1.0.22 x64 MSI |
| `src` | C++17 服务、固件上传、设备验证、安装与卸载 |
| `packaging` | 离线安装脚本源文件 |
| `tests` | USB 设备选择与重试测试、模拟 ROM 协议测试、实板验收脚本及测试记录 |
| `build` | 构建时生成的临时文件，源码包不需要此目录 |
| `dist` | 可直接安装的程序和驱动，含 `SHA256SUMS.txt` |

固件唯一下载来源为 [gtxaspec/aic8800-wifi 的 USB 固件目录](https://github.com/gtxaspec/aic8800-wifi/tree/3d00b5396bd1a177dfb94e0cd34aee876aa235fd/USB/driver_fw/fw/aic8800D80)。构建脚本固定提交和每个文件的 SHA-256，校验全部五个文件及组合资源后才替换本地文件。普通构建仅下载缺失文件，校验失败会停止。已有完整工程可以离线构建。

重新编译需要 Visual Studio 2019 或更高版本的 MSVC x64 工具、Windows 10/11 SDK 和 Windows PowerShell 5.1。使用静态 C++ 运行库。在工程根目录执行下列命令。

```powershell
# 只检查本地文件
.\build.ps1 -CheckOnly
# 可选，重新下载并校验五份上游固件，不编译
.\build.ps1 -FetchFirmware -CheckOnly
# 编译、测试、生成安装包
.\build.ps1
```

构建自动检查输入文件，运行设备选择测试、模拟 ROM 测试、固件资源校验和离线包校验，重新生成两个 ZIP。构建不安装服务或驱动。安装后运行 `.\tests\verify.ps1` 可以查看当前网卡和 USB 路径。要验证换口自动加载，在同一个 PowerShell 窗口执行以下操作。

```powershell
$since = Get-Date
# 让自制板断电约 10 秒，接入其他 USB 数据口，等服务完成后再运行下一行
.\tests\verify.ps1 -RequireUsbTrigger -Since $since
.\tests\scan.ps1
```

验收脚本检查本次触发时间、固件传输、WLAN 注册和服务退出状态，并对照启动和运行时的 USB 路径。若路径不可用，脚本会发出警告。`scan.ps1` 只在目标网卡上请求扫描并显示可用网络数量，不连接热点。

### 加载流程

服务匹配 `USB\VID_A69C&PID_8D80` 到达事件。等待约 2.3 秒后记录当前 USB 位置，检查设备唯一性、设备标识与芯片读数。参考 [USB 驱动的加载顺序](https://github.com/gtxaspec/aic8800-wifi/blob/3d00b5396bd1a177dfb94e0cd34aee876aa235fd/USB/driver_fw/drivers/aic8800/aic_load_fw/aic_compat_8800d80.c#L399-L435)，加载 U02 配套文件、应用补丁表、抽查 RAM 并启动 U02 IPC 主固件。随后分别检查 `8D81` 父设备、其 `MI_02` 子设备和 WLAN GUID。构建脚本和 EXE 均验证固件 SHA-256。未替换设备描述符，未改动签名驱动文件。

第三方来源和分发说明见 [NOTICE.md](NOTICE.md)。

