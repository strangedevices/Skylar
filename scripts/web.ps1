# Skylar's control page over the USB cable, with no network.
#
#   pwsh scripts/web.ps1            then open http://localhost:8765/skylar
#   pwsh scripts/web.ps1 -Port COM5 -Listen 8080
#
# The robot serves this same page itself over Wi-Fi (its address and code are
# on the Network page as a QR code). This script is the other way in: it serves
# the page from this repository (firmware/skylar/skylar_web.html, so the page
# can be edited without flashing) and passes each request to the robot on the
# serial port. Photos and transcripts come across; recordings do not play this
# way (megabytes over the console), use the Wi-Fi page for those.
#
# Only this computer can reach it (it listens on localhost). Stop with Ctrl+C.
param([string]$Port = 'COM4', [int]$Listen = 8765)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$page = Join-Path $root 'firmware/skylar/skylar_web.html'

$sp = New-Object System.IO.Ports.SerialPort $Port, 115200
$sp.DtrEnable = $false; $sp.RtsEnable = $false          # either line resets the robot
$sp.Encoding = [Text.Encoding]::UTF8; $sp.ReadTimeout = 500; $sp.ReadBufferSize = 1048576

# Send one line to the robot and return what it prints between two markers.
function Ask([string]$line, [string]$open, [string]$close, [double]$seconds = 12) {
  $null = $sp.ReadExisting()
  # A long line goes in small pieces with a pause between: the robot's serial buffer is 4 KB
  # and it only empties as fast as its main loop comes round.
  $all = $line + "`n"
  for ($at = 0; $at -lt $all.Length; $at += 256) { $sp.Write($all.Substring($at, [Math]::Min(256, $all.Length - $at))); if ($all.Length -gt 256) { Start-Sleep -Milliseconds 30 } }
  $sb = [Text.StringBuilder]::new(); $deadline = (Get-Date).AddSeconds($seconds)
  while ((Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 15
    $null = $sb.Append($sp.ReadExisting())
    $t = $sb.ToString(); $a = $t.IndexOf($open)
    if ($a -ge 0) { $b = $t.IndexOf($close, $a + $open.Length); if ($b -gt $a) { return $t.Substring($a, $b - $a) } }
  }
  $null
}

$http = [System.Net.HttpListener]::new()
$http.Prefixes.Add("http://localhost:$Listen/")
try {
  $sp.Open(); Start-Sleep -Milliseconds 400
  $http.Start()
  Write-Host "Skylar's page: http://localhost:$Listen/skylar   (robot on $Port, Ctrl+C to stop)"
  while ($http.IsListening) {
    $ctx = $http.GetContext(); $req = $ctx.Request; $res = $ctx.Response
    try {
      $path = $req.Url.AbsolutePath
      if ($req.HttpMethod -eq 'GET' -and ($path -eq '/skylar' -or $path -eq '/')) {
        $bytes = [IO.File]::ReadAllBytes($page)
        $res.ContentType = 'text/html; charset=utf-8'
      } elseif ($req.HttpMethod -eq 'POST' -and $path -eq '/api') {
        $body = [IO.StreamReader]::new($req.InputStream, [Text.Encoding]::UTF8).ReadToEnd()
        $fields = ($body -split '&' | Where-Object { $_ -and $_ -notmatch '^id=' }) -join '&'      # the code is for the Wi-Fi page; the cable needs none
        $got = ($fields.Length -gt 12000) ? '--- web ---{"ok":false,"error":"too long to send over the cable"}' : (Ask "W:$fields" "--- web ---" "--- end ---")
        if ($null -eq $got) { $res.StatusCode = 504; $bytes = [Text.Encoding]::UTF8.GetBytes('{"ok":false,"error":"Skylar did not answer on the cable"}') }
        else { $bytes = [Text.Encoding]::UTF8.GetBytes(($got -replace '^--- web ---\s*', '').Trim()) }
        $res.ContentType = 'application/json'
      } elseif ($req.HttpMethod -eq 'GET' -and $path -eq '/file') {
        $p = $req.QueryString['p']
        if ($p -notmatch '^/skylar/(images|recordings)/' -or $p -match '\.\.' -or $p -match '\.wav$') { $res.StatusCode = 404; $bytes = [Text.Encoding]::UTF8.GetBytes('not available over the cable') }
        else {
          $got = Ask "X:$p" "--- b64 " "--- end b64" 20
          if ($null -eq $got) { $res.StatusCode = 404; $bytes = [byte[]]::new(0) }
          else {
            $b64 = ($got -replace '^--- b64 [^\n]*\n', '') -replace '\s', ''
            try { $bytes = [Convert]::FromBase64String($b64) } catch { $res.StatusCode = 502; $bytes = [byte[]]::new(0) }
            $res.ContentType = ($p -match '\.jpg$') ? 'image/jpeg' : 'text/plain; charset=utf-8'
            $res.Headers['Cache-Control'] = 'private, max-age=600'
          }
        }
      } else { $res.StatusCode = 404; $bytes = [Text.Encoding]::UTF8.GetBytes('not found') }
      $res.ContentLength64 = $bytes.Length
      $res.OutputStream.Write($bytes, 0, $bytes.Length)
    } catch { try { $res.StatusCode = 500 } catch {} }
    finally { try { $res.Close() } catch {} }
  }
} finally {
  if ($http.IsListening) { $http.Stop() }
  if ($sp.IsOpen) { $sp.Close() }; $sp.Dispose()
}
