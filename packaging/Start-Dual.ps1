#requires -Version 5.1
# Manual dual-card entry point. No driver or service installation.
param([switch]$Quiet)
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
$ErrorActionPreference = 'Stop'
trap { [Console]::Error.WriteLine("双卡检查停止。$($_.Exception.Message)"); exit 1 }
$exe = Join-Path $PSScriptRoot 'AIC8800Loader.exe'
function Get-State {
    $lines = @(& $exe --status)
    if ($LASTEXITCODE -ne 0) {throw 'Loader prerequisites or firmware verification failed.'}
    $lines | ForEach-Object {Write-Host $_}
    [pscustomobject]@{
        PeerMissing = [bool]($lines -match '^Registered peer: missing')
        Registered = [bool]($lines -match '^Mode: dual')
        Waiting = @($lines -like '8D80 bootloader present*').Count
        Ready = @($lines -like '8D81 MI_02 WLAN ready:*').Count
    }
}
function Get-Cards {
    Get-NetAdapter -Physical | Where-Object {
        $_.PnPDeviceID -match '^USB\\VID_(A69C|368B)&PID_8D81&MI_02\\' -and $_.Status -in 'Up','Disconnected'
    }
}
$state = Get-State
if ($state.Waiting) {
    $cards = @(Get-Cards)
    if ($state.Ready -ne 1 -or $cards.Count -ne 1) {
        throw '请先让成品卡正常启动并注册 WLAN，然后接入自制板。'
    }
    $boot = @(Get-PnpDevice -PresentOnly | Where-Object InstanceId -like 'USB\VID_A69C&PID_8D80\*')
    if ($boot.Count -ne 1 -or $boot[0].InstanceId -ne 'USB\VID_A69C&PID_8D80\20220103') {
        throw '未找到唯一、符合要求的 8D80。'
    }
    $service = Get-Service -Name AIC8800Loader -ErrorAction SilentlyContinue
    if ($service -and $service.Status -ne 'Stopped') {throw '自动加载服务正在运行，请等它完成。'}
    $operation = '--load'
    if (!$state.Registered) {
        $ver = (Get-PnpDeviceProperty -InstanceId $boot[0].InstanceId -KeyName DEVPKEY_Device_DriverVersion).Data
        if ($ver -ne '12.60.30.200') {throw "未登记的手动双卡加载要求 .200，检测到 $ver。"}
        $mac = $cards[0].PermanentAddress -replace '[-:]',''
        if ($mac -notmatch '^[0-9A-F]{12}$') {throw '无法读取成品卡的永久 MAC 地址。'}
        $cards | Format-Table Name, InterfaceDescription, Status -AutoSize
        if ($Quiet -or (Read-Host '确认上方就绪的是成品卡，等待加载的是自制板？输入 YES 仅加载本次') -cne 'YES') {
            throw '未确认设备身份，已跳过。自动模式请先用 Install-Dual.bat 登记成品卡。'
        }
        $operation = "--load-dual=$mac"
    }
    & $exe $operation
    if ($LASTEXITCODE -notin 0,2) {throw "加载失败，退出码 $LASTEXITCODE。"}
    $state = Get-State
}
if ($state.PeerMissing -or $state.Waiting -or $state.Ready -ne 2) {throw '尚未确认两个 WLAN 都已就绪。'}
$cards = @(Get-Cards)
$ports = foreach ($card in $cards) {
    $parent = (Get-PnpDeviceProperty -InstanceId $card.PnPDeviceID -KeyName DEVPKEY_Device_Parent).Data
    $port = (Get-PnpDeviceProperty -InstanceId $parent -KeyName DEVPKEY_Device_LocationPaths).Data | Select-Object -First 1
    if (!$port) {throw '缺少 USB 端口路径。'}
    $port
}
if (!($cards.PnPDeviceID -match '^USB\\VID_A69C&PID_8D81&MI_02\\') -or
    $cards.Count -ne 2 -or @($cards.InterfaceGuid | Sort-Object -Unique).Count -ne 2 -or
    @($ports | Sort-Object -Unique).Count -ne 2 -or
    @($cards.PermanentAddress | Where-Object {$_} | Sort-Object -Unique).Count -ne 2 -or
    @($cards.MacAddress | Where-Object {$_} | Sort-Object -Unique).Count -ne 2) {
    throw '无法确认两条独立 USB 路径、接口 GUID 及 MAC 地址。'
}
$cards | Sort-Object Name | Format-Table Name, InterfaceDescription, DriverVersion, Status -AutoSize
Write-Host 'PASS  两块网卡均已注册到 WLAN。未连接网络或更改网络配置。'
