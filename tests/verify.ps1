# Read-only check of the deployed service and each 8D81 Wi-Fi child.
param(
    [switch]$RequireUsbTrigger,
    [datetime]$Since,
    [switch]$RequireTwo
)
$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot '..\dist\AIC8800Loader.exe'
$dir = Join-Path $env:ProgramFiles 'AIC8800Loader'
$installed = Join-Path $dir 'AIC8800Loader.exe'
if ((Get-FileHash -LiteralPath $exe).Hash -ne (Get-FileHash -LiteralPath $installed).Hash) { throw 'Installed and packaged executables differ' }
$status = @(& $exe --status)
$status
if ($LASTEXITCODE -ne 0 -or !($status -match 'USB trigger: A69C:8D80')) { throw 'Check the service trigger or prerequisites' }
$service = Get-CimInstance Win32_Service -Filter "Name='AIC8800Loader'"
if ($service.StartMode -ne 'Manual' -or $service.State -ne 'Stopped' -or $service.ExitCode -ne 0) {throw 'Service has not finished cleanly'}
$devices = @(Get-PnpDevice -PresentOnly | Where-Object InstanceId -match '^USB\\VID_(A69C|368B)&PID_8D8[01]')
if ($status -match '^8D80 bootloader present' -or $devices.InstanceId -match '^USB\\VID_A69C&PID_8D80\\') {
    throw 'An 8D80 adapter is still waiting for firmware'
}
$nodes = @($devices | Where-Object InstanceId -match '&PID_8D81\\')
if (!($nodes.InstanceId -match '^USB\\VID_A69C&PID_8D81\\')) {throw 'No A69C composite device'}
if ($RequireTwo -and !($status -match '^Registered peer: online')) {throw 'Registered commercial card not confirmed'}
if ($RequireTwo -and $nodes.Count -ne 2) {throw "Expected two 8D81 devices, found $($nodes.Count)"}
$children = @($devices | Where-Object InstanceId -match '&PID_8D81&MI_02\\')
$physical = @(Get-NetAdapter -Physical)
$ports = @{}
foreach ($node in $nodes) {
    $id = $node.InstanceId
    if ($node.Status -ne 'OK') {throw "USB composite device not ready at $id"}
    $path = (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_LocationPaths).Data | Select-Object -First 1
    if (!$path -or $ports.ContainsKey($path)) {throw "Missing or ambiguous USB path for $id"}
    $wifi = @($children | Where-Object {
        (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_Parent).Data -eq $id
    })
    if ($wifi.Count -ne 1 -or $wifi[0].Status -ne 'OK') {throw "Missing or unhealthy MI_02 for $id"}
    $net = @($physical | Where-Object PnPDeviceID -eq $wifi[0].InstanceId)
    if ($net.Count -ne 1 -or $net[0].Status -notin 'Up','Disconnected') {throw "WLAN unavailable for $id"}
    $guid = ([guid]$net[0].InterfaceGuid).ToString('B')
    if ($guid -eq [guid]::Empty.ToString('B') -or $ports.Values.Guid -contains $guid) {throw "Invalid or duplicate GUID at $path"}
    $suffix = [regex]::Escape("$guid | $path")
    if (!($status -match "^8D81 MI_02 WLAN ready: .+$suffix$")) {throw "WLAN not registered at $path"}
    $ports[$path] = [pscustomobject]@{
        CompositeDevice=$id; Port=$path; Interface=$net[0].Name; Guid=$guid; Driver=$net[0].DriverVersion
    }
    $ports[$path] | Format-List
}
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
    if (!$ports.ContainsKey($bootPath) -or $ports[$bootPath].CompositeDevice -notlike 'USB\VID_A69C&PID_8D81\*') {
        throw "Last boot port $bootPath has no matching A69C WLAN"
    }
    $loadedSuffix = [regex]::Escape("$($ports[$bootPath].Guid) | $bootPath")
    # If the service handled multiple arrivals, only accept the last upload.
    $lines = $lines[($last.LineNumber-1)..($lines.Count-1)]
    if (!($lines -match 'USB trigger \| C7 verified, gtxaspec U02 IPC: 376 blocks transferred and RAM checked') -or
        !($lines -match "USB trigger \| Loaded \| 8D81 MI_02 WLAN: .+$loadedSuffix$") -or
        !($lines -match 'USB trigger \| Stopped$')) {throw 'Last USB trigger was not a confirmed gtxaspec U02 IPC upload'}
    $start.Line
    $lines | Where-Object {$_ -match 'USB trigger'}
}
'PASS'

