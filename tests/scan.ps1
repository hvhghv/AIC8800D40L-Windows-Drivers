#requires -Version 5.1
# Ask Windows for one scan on the board. No connection or profile changes.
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
    $_.InstanceId -eq 'USB\VID_A69C&PID_8D83\20220103' -or (
        $_.InstanceId -like 'USB\VID_A69C&PID_8D81&MI_02\*' -and
        (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_Parent).Data -eq 'USB\VID_A69C&PID_8D81\20220103'
    )
})
if ($wifi.Count -ne 1) { throw "Expected exactly one live AIC WLAN device (8D83 or 8D81 MI_02). Found $($wifi.Count)." }
if ($wifi[0].Status -ne 'OK') { throw "Target WLAN device not ready ($($wifi[0].Problem))." }
$adapter = @(Get-NetAdapter -Physical | Where-Object PnPDeviceID -eq $wifi[0].InstanceId)
if ($adapter.Count -ne 1 -or $adapter[0].Status -notin 'Up','Disconnected') {
    throw 'Target WLAN adapter is missing, ambiguous or disabled.'
}
$count = [Aic8800.WlanScanTest]::Count([guid]$adapter[0].InterfaceGuid)
"$($adapter[0].Name) scan completed. Available networks: $count"
