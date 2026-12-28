# AIC8800Loader · Windows x64

为自制 TL88004LHUA（AIC8800D40L-H）网卡自动加载 [gtxaspec/aic8800-wifi](https://github.com/gtxaspec/aic8800-wifi) 的 **USB U02 IPC 原版固件**。Windows 端使用原厂 USB 加载驱动和网卡驱动。固件上传到 RAM，断电后由服务重新加载，不写 Flash 或 eFuse。

本项目针对 AIC8800D40L 的 `0xC7` 修订版。AIC8800D40、AIC8800D80、AIC8800D80L 和其他 Windows 电脑的兼容性仍需实测。

## 安装和使用

完整解压 `AIC8800Loader-x64.zip`，进入唯一的 `dist` 文件夹，保留 `drivers` 子目录。以下操作均在解压目录执行，支持 Windows x64。安装服务时需要管理员权限。

### 同时使用成品卡和自制板

1. **先拔下自制板，只插成品卡。** 双击 `diagnose.bat`，确认成品卡已切换为 `A69C:8D81` 或 `368B:8D81`，且出现 `8D81 MI_02 WLAN ready`。无需连接热点。若仍停在 `8D80`，先按下节处理。
2. 双击 **`Install-Dual.bat`**，确认此时只有成品卡在线后按 Y。安装程序更新服务，并将这块卡的永久 MAC 地址登记在本机服务的 `Parameters\CommercialMac` 中。地址不会上传。单独在线的自制板也可能满足登记条件，请勿把它登记为成品卡。
3. 保持成品卡在线。让自制板完全断电约 10 秒，再接任意 USB 2.0 高速数据口。两块卡都可换口。服务等原厂驱动至少 6 秒，再检查设备和固件。上传后最多等待 90 秒确认 WLAN。
4. 双击 `diagnose.bat`，应看到 `Mode: dual`、`Registered peer: online`、两条不同端口的 WLAN 就绪记录，且没有残留的 `8D80`。核对当次日志的 `8D80 detected` 与 `Loaded` 路径相同。双击 `Start-Dual.cmd` 可检查两卡的端口、GUID 及 MAC 是否各自独立。

**双卡模式只在已登记的成品卡就绪时补载自制板。** 若成品卡未连接或未就绪，服务不会把滞留的成品卡当成自制板。在两卡同时冷启动或反序插入时，服务会在约 20 秒内重新检查；仍有多块 `8D80`、地址不符、端口未知或启动实例不符时放弃本次上传。成品卡稍后才就绪时，可等服务退出后重插自制板。换成另一块成品卡需重新登记。两块卡永久地址相同或驱动不提供永久地址时无法可靠验收双卡。

### 成品卡一直显示 AIC Load Fw Driver

- 全新电脑还没有 AIC 驱动时，先在本目录的终端运行 `.\install.bat -DriversOnly`。它只把缺少的 AIC 驱动加入驱动库，不装服务或 UsbDk。让成品卡断电重插，等到 WLAN 正常再登记。尚未安装 UsbDk 时，诊断中的 UsbDk 自检可能提示失败。
- 若成品卡单独插入后一直停在 `8D80`，且**该设备实际绑定的是 12.60.30.214**，请等加载服务停止后双击 **`Repair-Boot-200.cmd`**。向导核对随包驱动、设备实例和端口，确认后打开设备管理器。按向导在指定卡上使用「从磁盘安装」，选择 `drivers\boot\aicloadfw.inf`。向导不会自动更换、删除驱动或关闭服务。按 Windows 提示重启，再单独验证成品卡。
- 成品卡本来能正常工作时保留原驱动。不同 AIC 包可能共用 `aicloadfw.sys` 和 `aicusbwifi.sys`。安装程序保留系统已有的文件，不强降级、不批量更新设备。Windows 可能优先选择驱动库内较新的包，需以实际绑定版本为准。若切到 `8D81` 后 WLAN 失败，请核对 `MI_02` 的问题码及驱动。随包 Wi-Fi 驱动 `14.46.40.644` 列出两种 VID，实际兼容性仍取决于具体网卡。
- 补丁作者报告其成品卡由 `.214` 换回 `.200` 后恢复，并验证过先插成品卡的手动双卡流程。本版增加了服务登记和保护逻辑，尚未在该电脑验证自动加载、反序插入或双卡冷启动。

### 单卡与临时手动使用

- **只有自制板**时双击 `install.bat`。已安装的 UsbDk 将保留，缺少时使用随包 MSI。自制板断电约 10 秒后接任意高速 USB 口。普通更新保留已有双卡登记；要切回单卡，请在保存所需日志后先运行 `uninstall.bat`，再运行 `install.bat`。
- 已有驱动和 UsbDk、暂不安装服务时，可先插成品卡，等 WLAN 就绪，再插自制板，双击 `Start-Dual.cmd`。没有登记时须核对在线成品卡并输入 YES，且待加载卡必须绑定 `.200`。此时仅执行一次 RAM 加载。`--quiet` 不会代替人工确认。已登记且服务空闲时，此工具也可补载。**仅查看状态请使用 `diagnose.bat`。**
- 本项目只验收 Wi-Fi。此前自制板的蓝牙测试只检测到低功耗蓝牙，Windows 通用蓝牙驱动未能启动。

### Windows 提示“服务启动后停止”

**无需在「服务」中手动启动或改成自动启动。** 加载器收到 USB 插入事件后运行一次就退出。加载成功、网卡已经就绪、未找到匹配设备时都可能出现这条提示。单凭提示或退出码 0 无法确认上传结果。

在目标电脑插入自制板后，双击 `diagnose.bat` 查看当前状态、UsbDk、WlanSvc 和最近一次运行日志。诊断只读取状态，不改动驱动或设备。先看当前网卡状态，再对照本次插入时间查看日志。

| 诊断信息 | 含义与处理 |
|---|---|
| `8D81 MI_02 WLAN ready` | WLAN 接口已注册。此时服务显示已停止是正常的，可以从 Windows 的 Wi-Fi 列表查看热点。 |
| `Loaded` 或 `Already ready` | 前者表示本次成功上传。旧版的后者只表明至少有一块 WLAN 已就绪。 |
| `Skipped` | 本次未上传。检查目标设备是否在场、序号是否匹配，若仍是 `8D83` 请彻底断电重插。 |
| `8D80 bootloader present` | 仍在加载模式。若持续停留，请检查服务是否已安装、`USB trigger` 是否为 `A69C:8D80`、UsbDk 是否运行及日志中的错误。 |
| `8D81 present, MI_02 WLAN not ready` | 最多等待 90 秒后复查。若仍未就绪，检查 `MI_02` 的设备问题码和 WLAN AutoConfig（`WlanSvc`）状态。 |
| `Stopped with error` | 查看同次运行中的 `Error` 行。若有 `Suppressed`，请等待 60 秒后再试。 |

**固件选择**　按上游的 [芯片版本判断](https://github.com/gtxaspec/aic8800-wifi/blob/3d00b5396bd1a177dfb94e0cd34aee876aa235fd/USB/driver_fw/drivers/aic8800/aic_load_fw/aic_compat_8800d80.h#L15-L48)，本板属于 H 分支。该提交没有 H 版 IPC 文件。实测 H 版主固件可枚举出四端点的 Wi-Fi 接口，但系统未能注册 WLAN，扫描报错 1168。本工程采用同一提交中三端点的原版 U02 IPC 主固件。上游未明确标注它适用于本板，本机已验证能注册 WLAN 并扫描到热点。

**功能边界**　固件的 USB 描述符为 `A69C:8D81` 复合设备，Wi-Fi 子接口为 `MI_02`。保留原始蓝牙接口 `MI_00`，它不参与 Wi-Fi 验收。旧固件也可能显示 `8D81`，核实本次加载应查看日志中的 `gtxaspec U02 IPC` 和随后的 `Loaded` 记录。尚未比较实网吞吐或长期稳定性。

**旧版单卡实测**　2026-12-26，Windows 11 x64，网卡驱动 14.46.40.644。自制板从集线器 3 号口断电换至 4 号口后，服务自动传输 376 块数据并抽查 RAM。从 USB 触发到注册 `WLAN 3` 用时约 4.1 秒，扫描可见附近网络。未测试连接热点或访问互联网。完整工程在 `tests/hotplug.txt` 中保留了本次记录。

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
- 若自动加载失败，先看日志。服务空闲且仍处于 `8D80` 时，可运行 `.\AIC8800Loader.exe --load` 手动补载。失败后 60 秒内会抑制同一 USB 位置的自动重试，换到其他位置可立即重试。若 Windows 未提供位置路径，本次不会上传。不要同时运行其他上传工具。
- 双击 `uninstall.bat` 移除服务、安装副本和日志。共享的 AIC 驱动与 UsbDk 会保留，板上正在运行的固件在断电后失效。

## 源码工程

两个 ZIP 都只包含部署文件。`AIC8800Loader-x64.zip` 的顶层目录为 `dist`，兼容旧文件名的 `AIC8800Loader-offline-x64.zip` 保留顶层目录 `AIC8800Loader-x64`。安装和运行可离线完成。下列源码目录和编译命令仅适用于项目仓库。

| 目录 | 内容 |
|---|---|
| `firmware` | 未修改的 `fmacfw_8800d80_u02_ipc.bin`、U02 ADID、主补丁、ext0、补丁表 |
| `drivers` | 加载驱动 12.60.30.200、网卡驱动 14.46.40.644、UsbDk 1.0.22 x64 MSI |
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

验收脚本检查本次触发时间、固件传输、WLAN 注册和服务退出状态，并对照启动和运行时的 USB 路径。缺少路径时验收失败。双卡自动加载验收请使用 `.\tests\verify.ps1 -RequireTwo -RequireUsbTrigger -Since $since` 和 `.\tests\scan.ps1 -RequireTwo`。扫描脚本逐个向匹配的接口请求扫描并显示可用网络数量，不连接热点。

### 加载流程

服务匹配 `USB\VID_A69C&PID_8D80` 到达事件。只在同一位置连续观察到唯一的合格启动设备至少 6 秒后才考虑接管。双卡模式还要核对成品卡的永久地址。UsbDk 重定向前复核设备与端口，重定向后再读芯片。参考 [USB 驱动的加载顺序](https://github.com/gtxaspec/aic8800-wifi/blob/3d00b5396bd1a177dfb94e0cd34aee876aa235fd/USB/driver_fw/drivers/aic8800/aic_load_fw/aic_compat_8800d80.c#L399-L435)，加载 U02 配套文件、应用补丁表、抽查 RAM 并启动 U02 IPC 主固件。随后只接受原端口的 `A69C:8D81` 父设备、其 `MI_02` 子设备和 WLAN GUID。双卡模式还会复核成品卡在线且永久地址不同。构建脚本和 EXE 均验证固件 SHA-256。未替换设备描述符，未改动签名驱动文件。

第三方来源和分发说明见 [NOTICE.md](NOTICE.md)。

