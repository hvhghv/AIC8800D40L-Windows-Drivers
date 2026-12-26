# Read-only check of the deployed service and the target Wi-Fi child.
param(
    [switch]$RequireUsbTrigger,
    [datetime]$Since
)
$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot '..\dist\AIC8800Loader.exe'
$dir = Join-Path $env:ProgramFiles 'AIC8800Loader'
$installed = Join-Path $dir 'AIC8800Loader.exe'
if ((Get-FileHash -LiteralPath $exe).Hash -ne (Get-FileHash -LiteralPath $installed).Hash) { throw 'Installed and packaged executables differ' }
$status = & $exe --status
$status
if ($LASTEXITCODE -ne 0 -or !($status -match 'USB trigger: A69C:8D80')) { throw 'Check the service trigger or prerequisites' }
$service = Get-CimInstance Win32_Service -Filter "Name='AIC8800Loader'"
if ($service.StartMode -ne 'Manual' -or $service.State -ne 'Stopped' -or $service.ExitCode -ne 0) {throw 'Service has not finished cleanly'}
if (!($status -match '8D81 MI_02 WLAN ready:')) {throw 'Target WLAN not available'}
$id='USB\VID_A69C&PID_8D81\20220103'
$node=Get-PnpDevice -InstanceId $id -PresentOnly
if ($node.Status -ne 'OK') {throw 'USB composite device not ready'}
$paths = @((Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_LocationPaths -ErrorAction SilentlyContinue).Data | Where-Object { $_ })
[pscustomobject]@{
    CompositeDevice = $id
    LocationPaths = $paths -join ', '
    ParentHub = (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_Parent).Data
    Address = (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_Address).Data
} | Format-List
$wifi=@(Get-PnpDevice -Class Net -PresentOnly | Where-Object {
    $_.InstanceId -like 'USB\VID_A69C&PID_8D81&MI_02\*' -and
    (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_Parent).Data -eq $id
})
if ($wifi.Count -ne 1 -or $wifi[0].Status -ne 'OK') {throw 'Missing or unhealthy MI_02 interface'}
$net=Get-NetAdapter -Physical | Where-Object PnPDeviceID -eq $wifi[0].InstanceId
if (!$net -or $net.Status -notin 'Up','Disconnected') {throw 'Target network adapter unavailable'}
$net | Select-Object Name, InterfaceDescription, Status, DriverVersion, PnPDeviceID | Format-List
if ($RequireUsbTrigger -or $PSBoundParameters.ContainsKey('Since')) {
    $log = @(Get-Content -LiteralPath (Join-Path $dir 'AIC8800Loader.log') -Tail 120 -Encoding UTF8)
    $starts = @($log | Select-String '^(.+?) USB trigger \| Started$')
    if (!$starts.Count) {throw 'No SCM USB arrival recorded'}
    $start = $starts[-1]
    if ($PSBoundParameters.ContainsKey('Since')) {
        # The service logs local time with millisecond precision.
        $stamp = $start.Matches[0].Groups[1].Value
        $at = [datetime]::ParseExact($stamp, 'yyyy-MM-dd HH:mm:ss.fff', [cultureinfo]::InvariantCulture)
        if ($Since.Kind -eq [DateTimeKind]::Utc) { $Since = $Since.ToLocalTime() }
        if ($at -lt $Since) {throw "Last USB trigger ($stamp) predates -Since"}
    }
    $lines = $log[($start.LineNumber-1)..($log.Count-1)]
    $detected = @($lines | Select-String ' USB trigger \| 8D80 detected \| (.+)$')
    if (!$detected.Count) {throw 'No 8D80 detection recorded for the last USB trigger'}
    $last = $detected[-1]
    $bootPath = $last.Matches[0].Groups[1].Value
    if ($bootPath -eq 'unknown' -or !$paths.Count) {
        Write-Warning 'USB location unavailable. Cannot compare the bootloader and WLAN ports.'
    } elseif ($paths -notcontains $bootPath) {
        throw "Last 8D80 location ($bootPath) does not match the current 8D81 device"
    }
    # If the service handled multiple arrivals, only accept the last upload.
    $lines = $lines[($last.LineNumber-1)..($lines.Count-1)]
    if (!($lines -match 'USB trigger \| C7 verified, gtxaspec U02 IPC: 376 blocks transferred and RAM checked') -or
        !($lines -match 'USB trigger \| Loaded \| 8D81 MI_02 WLAN:') -or
        !($lines -match 'USB trigger \| Stopped$')) {throw 'Last USB trigger was not a confirmed gtxaspec U02 IPC upload'}
    $start.Line
    $lines | Where-Object {$_ -match 'USB trigger'}
}
'PASS'

