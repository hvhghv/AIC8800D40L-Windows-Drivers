#requires -Version 5.1
# Scan each live AIC WLAN by GUID. No connection or profile changes.
param([switch]$RequireTwo)
$ErrorActionPreference = 'Stop'
if (-not ('Aic8800.WlanScanTest' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Threading.Tasks;

namespace Aic8800 {
    public static class WlanScanTest {
        const uint Acm = 8, ScanComplete = 7, ScanFailed = 8;
        [StructLayout(LayoutKind.Sequential)]
        struct Notification {
            public uint Source, Code;
            public Guid Interface;
            public uint Size;
            public IntPtr Data;
        }
        delegate void Callback(ref Notification n, IntPtr context);
        [DllImport("wlanapi.dll")]
        static extern uint WlanOpenHandle(uint version, IntPtr reserved, out uint actual, out IntPtr client);
        [DllImport("wlanapi.dll")]
        static extern uint WlanCloseHandle(IntPtr client, IntPtr reserved);
        [DllImport("wlanapi.dll")]
        static extern uint WlanRegisterNotification(IntPtr client, uint sources, bool deduplicate,
            Callback callback, IntPtr context, IntPtr reserved, IntPtr previous);
        [DllImport("wlanapi.dll")]
        static extern uint WlanScan(IntPtr client, ref Guid id, IntPtr ssid, IntPtr ie, IntPtr reserved);
        [DllImport("wlanapi.dll")]
        static extern uint WlanGetAvailableNetworkList(IntPtr client, ref Guid id, uint flags,
            IntPtr reserved, out IntPtr list);
        [DllImport("wlanapi.dll")]
        static extern void WlanFreeMemory(IntPtr memory);

        static void Check(uint status, string operation) {
            if (status == 0) return;
            string hint = status == 5 ? " Check Windows location permissions for desktop apps." : "";
            throw new InvalidOperationException(operation + " failed (" + status + ") " +
                new Win32Exception((int)status).Message + hint);
        }

        public static int Count(Guid id) {
            if (id == Guid.Empty) throw new ArgumentException("Missing target WLAN interface GUID");
            var done = new TaskCompletionSource<string>();
            Guid target = id;
            Callback onEvent = delegate(ref Notification n, IntPtr unused) {
                if (n.Source != Acm || n.Interface != target) return;
                if (n.Code == ScanComplete) done.TrySetResult(null);
                if (n.Code == ScanFailed) {
                    string reason = n.Size >= 4 && n.Data != IntPtr.Zero
                        ? " (WLAN reason 0x" + Marshal.ReadInt32(n.Data).ToString("X8") + ")" : "";
                    done.TrySetResult("Windows reported a failed scan" + reason);
                }
            };
            IntPtr client, zero = IntPtr.Zero;
            uint version;
            Check(WlanOpenHandle(2, zero, out version, out client), "WlanOpenHandle");
            try {
                Check(WlanRegisterNotification(client, Acm, false, onEvent, zero, zero, zero),
                    "WlanRegisterNotification");
                Check(WlanScan(client, ref id, zero, zero, zero), "WlanScan");
                if (!done.Task.Wait(12000))
                    throw new TimeoutException("No scan completion event on the target WLAN within 12 seconds");
                if (done.Task.Result != null) throw new InvalidOperationException(done.Task.Result);
                IntPtr list;
                Check(WlanGetAvailableNetworkList(client, ref id, 0, zero, out list),
                    "WlanGetAvailableNetworkList");
                if (list == zero) throw new InvalidOperationException("Windows returned no network list");
                // Read only dwNumberOfItems. Never marshal network records.
                try { return Marshal.ReadInt32(list); }
                finally { WlanFreeMemory(list); }
            } finally {
                WlanRegisterNotification(client, 0, false, null, zero, zero, zero);
                WlanCloseHandle(client, zero);
                GC.KeepAlive(onEvent);
            }
        }
    }
}
'@
}

$wifi = @(Get-PnpDevice -Class Net -PresentOnly | Where-Object {
    $_.InstanceId -match '^USB\\VID_(A69C|368B)&PID_8D81&MI_02\\' -or
    (!$RequireTwo -and $_.InstanceId -eq 'USB\VID_A69C&PID_8D83\20220103')
})
if (!$wifi.Count -or ($RequireTwo -and $wifi.Count -ne 2)) {
    throw "Unexpected number of live AIC WLAN devices ($($wifi.Count))."
}
if (!($wifi.InstanceId -match '^USB\\VID_A69C&PID_8D8')) {
    throw 'Only a commercial 368B adapter was found. Check the A69C board first.'
}
$physical = @(Get-NetAdapter -Physical)
$targets = @(foreach ($child in $wifi) {
    $dev = $child.InstanceId
    if ($child.Status -ne 'OK') { throw "WLAN not ready for $dev ($($child.Problem))" }
    $parent = $dev
    if ($dev -match '^USB\\VID_(A69C|368B)&PID_8D81&MI_02\\') {
        $vid = $Matches[1]
        $parent = (Get-PnpDeviceProperty -InstanceId $dev -KeyName DEVPKEY_Device_Parent).Data
        if ($parent -notlike "USB\VID_$vid&PID_8D81\*") { throw "Unexpected parent $parent" }
    }
    $path = (Get-PnpDeviceProperty -InstanceId $parent -KeyName DEVPKEY_Device_LocationPaths).Data | Select-Object -First 1
    if (!$path) { throw "Missing USB location for $parent" }
    $nic = @($physical | Where-Object PnPDeviceID -eq $dev)
    if ($nic.Count -ne 1 -or $nic[0].Status -notin 'Up','Disconnected') { throw "Adapter not ready for $dev" }
    $id = [guid]$nic[0].InterfaceGuid
    if ($id -eq [guid]::Empty) { throw "Missing interface GUID for $dev" }
    [pscustomobject]@{Name=$nic[0].Name;Port=$path;Guid=$id;Driver=$nic[0].DriverVersion;Networks=$null}
})
# Verify identity before requesting any scans.
if (@($targets.Guid | Sort-Object -Unique).Count -ne $wifi.Count -or
    @($targets.Port | Sort-Object -Unique).Count -ne $wifi.Count) {
    throw 'The USB paths and WLAN interface GUIDs must be distinct.'
}
foreach ($target in ($targets | Sort-Object Name)) {
    $target.Networks = [Aic8800.WlanScanTest]::Count($target.Guid)
    $target
}
