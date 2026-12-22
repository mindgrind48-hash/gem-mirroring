$ErrorActionPreference = 'Stop'

function Get-BigEndianBytes {
    param([uint32]$Value, [int]$Width)
    $result = New-Object byte[] $Width
    for ($i = 0; $i -lt $Width; $i++) {
        $shift = 8 * ($Width - $i - 1)
        $result[$i] = [byte](($Value -shr $shift) -band 0xFF)
    }
    return ,$result
}

function New-HelloFrame {
    param([string]$PhoneName)
    $name = [System.Text.Encoding]::UTF8.GetBytes($PhoneName)
    $payload = [System.Collections.Generic.List[byte]]::new()
    $payload.Add([byte]0) # sender role
    $payload.AddRange((Get-BigEndianBytes 1 2)) # protocol min
    $payload.AddRange((Get-BigEndianBytes 1 2)) # protocol max
    $payload.Add([byte]3) # H.264 + HEVC
    $payload.AddRange((Get-BigEndianBytes 1320 2))
    $payload.AddRange((Get-BigEndianBytes 2868 2))
    $payload.Add([byte]60)
    $payload.Add([byte]$name.Length)
    $payload.AddRange($name)

    $frame = [System.Collections.Generic.List[byte]]::new()
    $frame.AddRange([byte[]]@(0x53, 0x53, 1, 0x01))
    $frame.AddRange((Get-BigEndianBytes ([uint32]$payload.Count) 4))
    $frame.AddRange((Get-BigEndianBytes 0 4)) # sequence
    $frame.AddRange((Get-BigEndianBytes 0 4)) # flags
    $frame.AddRange($payload)
    return ,$frame.ToArray()
}

function Read-Exact {
    param([System.Net.Sockets.NetworkStream]$Stream, [int]$Count)
    $buffer = New-Object byte[] $Count
    $offset = 0
    while ($offset -lt $Count) {
        $read = $Stream.Read($buffer, $offset, $Count - $offset)
        if ($read -le 0) { throw 'Receiver closed the connection before a complete protocol frame arrived.' }
        $offset += $read
    }
    return ,$buffer
}

function Read-ProtocolFrame {
    param([System.Net.Sockets.NetworkStream]$Stream)
    $header = Read-Exact $Stream 16
    $length = ([uint32]$header[4] -shl 24) -bor
              ([uint32]$header[5] -shl 16) -bor
              ([uint32]$header[6] -shl 8) -bor
              ([uint32]$header[7])
    if ($length -gt 1048576) { throw "Unexpected reply length: $length" }
    $payload = if ($length -gt 0) { Read-Exact $Stream ([int]$length) } else { [byte[]]@() }
    return @{ Type = [int]$header[3]; Payload = $payload }
}

function Connect-And-Hello {
    param([string]$Name)
    $client = [System.Net.Sockets.TcpClient]::new()
    $client.ReceiveTimeout = 10000
    $client.SendTimeout = 10000
    $client.Connect('127.0.0.1', 5005)
    $stream = $client.GetStream()
    $hello = New-HelloFrame $Name
    $stream.Write($hello, 0, $hello.Length)
    $reply = Read-ProtocolFrame $stream
    return @{ Client = $client; Reply = $reply }
}

$exe = (Resolve-Path 'dist/ScreenShareReceiver/ScreenShareReceiver.exe').Path
$working = Split-Path $exe
$hub = Start-Process -FilePath $exe -WorkingDirectory $working -PassThru
$clients = [System.Collections.Generic.List[System.Net.Sockets.TcpClient]]::new()

try {
    $deadline = (Get-Date).AddSeconds(30)
    Write-Host 'Connecting first synthetic phone...'
    $first = $null
    while ((Get-Date) -lt $deadline -and $null -eq $first) {
        try { $first = Connect-And-Hello 'CI iPhone One' }
        catch {
            Start-Sleep -Milliseconds 500
        }
    }
    if ($null -eq $first) { throw 'Receiver did not accept the first synthetic phone connection.' }
    $clients.Add($first.Client)
    Write-Host "First phone received reply type $($first.Reply.Type)."
    if ($first.Reply.Type -ne 0x02) { throw "First phone expected HELLO_ACK (2), got $($first.Reply.Type)." }

    Write-Host 'Connecting second synthetic phone...'
    $second = Connect-And-Hello 'CI iPhone Two'
    $clients.Add($second.Client)
    Write-Host "Second phone received reply type $($second.Reply.Type)."
    if ($second.Reply.Type -ne 0x02) { throw "Second phone expected HELLO_ACK (2), got $($second.Reply.Type)." }

    $processDeadline = (Get-Date).AddSeconds(10)
    $processCount = 0
    while ((Get-Date) -lt $processDeadline) {
        $processCount = @(Get-Process -Name 'ScreenShareReceiver' -ErrorAction SilentlyContinue).Count
        if ($processCount -ge 3) { break }
        Start-Sleep -Milliseconds 250
    }
    if ($processCount -lt 3) { throw "Expected hub + two isolated session windows; found $processCount processes." }

    Write-Host 'Connecting third synthetic phone to verify the two-session limit...'
    $third = Connect-And-Hello 'CI iPhone Three'
    $clients.Add($third.Client)
    Write-Host "Third phone received reply type $($third.Reply.Type)."
    if ($third.Reply.Type -ne 0x7F) { throw "Third phone should be rejected with BYE (127) at the two-session cap; got $($third.Reply.Type)." }

    Write-Host 'PASS: two phones received independent HELLO_ACK replies and separate receiver processes; third phone was rejected cleanly.'
}
finally {
    foreach ($client in $clients) {
        try { $client.Close() } catch {}
    }
    Get-Process -Name 'ScreenShareReceiver' -ErrorAction SilentlyContinue |
        Stop-Process -Force -ErrorAction SilentlyContinue
}
