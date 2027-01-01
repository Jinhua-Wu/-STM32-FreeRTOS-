# Return UTC estimated at receipt, independent of the PC wall clock.
function Get-NetworkUtc {
    $udp = [Net.Sockets.UdpClient]::new()
    try {
        $udp.Connect('time.cloudflare.com',123)
        $udp.Client.ReceiveTimeout = 1200
        $packet = [byte[]]::new(48)
        $packet[0] = 0x23
        ([guid]::NewGuid()).ToByteArray()[0..7].CopyTo($packet,40)
        $timer = [Diagnostics.Stopwatch]::StartNew()
        [void]$udp.Send($packet,48)
        $endpoint = [Net.IPEndPoint]::new([Net.IPAddress]::Any,0)
        $reply = $udp.Receive([ref]$endpoint)
        if ($reply.Length -lt 48 -or ($reply[0] -band 7) -ne 4 -or ($reply[0] -shr 6) -eq 3 -or
            $reply[1] -notin (1..15) -or $timer.ElapsedMilliseconds -gt 1200 -or
            [BitConverter]::ToString($reply,24,8) -ne [BitConverter]::ToString($packet,40,8)) {
            throw 'Invalid NTP response'
        }
        $seconds = 0.0
        $fraction = 0.0
        foreach ($i in 0..3) {
            $seconds = 256*$seconds + $reply[40+$i]
            $fraction = 256*$fraction + $reply[44+$i]
        }
        if ($seconds -eq 0 -and $fraction -eq 0) { throw 'Missing NTP time' }
        if ($seconds -lt 3155673600) { $seconds += 4294967296.0 }
        $epoch = [datetime]::new(1900,1,1,0,0,0,[DateTimeKind]::Utc)
        return $epoch.AddSeconds($seconds + $fraction/4294967296.0 + $timer.Elapsed.TotalSeconds/2)
    } catch {
        # Some networks block UDP/123. Use a fresh HTTPS response (whole seconds).
        $url = 'https://www.microsoft.com/?clock='+[guid]::NewGuid()
        $timer = [Diagnostics.Stopwatch]::StartNew()
        $r = Invoke-WebRequest $url -Method Head -UseBasicParsing -TimeoutSec 4 -Headers @{'Cache-Control'='no-cache'}
        if ([int]$r.Headers['Age'] -gt 0 -or $timer.ElapsedMilliseconds -gt 3500) { throw 'Stale HTTPS time' }
        $date = [datetimeoffset]::ParseExact([string]$r.Headers['Date'],'r',[Globalization.CultureInfo]::InvariantCulture)
        return $date.UtcDateTime.AddSeconds(0.5 + $timer.Elapsed.TotalSeconds/2)
    } finally { $udp.Dispose() }
}
