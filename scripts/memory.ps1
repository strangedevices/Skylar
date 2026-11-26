# Skylar's memory, from the PC, over the USB serial port.
#
#   pwsh scripts/memory.ps1 push       send secrets/profile.md to the robot as its profile (replaces the old one)
#   pwsh scripts/memory.ps1 profile    show the profile the robot holds
#   pwsh scripts/memory.ps1 list       conversations it remembers, newest first
#   pwsh scripts/memory.ps1 facts      notes and places it was asked to remember
#   pwsh scripts/memory.ps1 context    exactly what the agent is told when a conversation starts
#   pwsh scripts/memory.ps1 show <stamp>        one conversation: summary and what was said
#   pwsh scripts/memory.ps1 raw "<command>"     any other M: command (del:<stamp>, delfact:<n>, days:+, purge, purge:yes ...)
#
# The profile is the stable part of the memory: who Skylar lives with, their
# work and interests, the places that matter. It is typed here, never
# transcribed, so names are always right. Lines starting with # are notes to
# yourself and are not sent. Start from agent/profile.example.md.
#
# The profile is personal: keep it in secrets/ (ignored by git), never in agent/.
param(
  [Parameter(Position = 0)][ValidateSet('push', 'profile', 'list', 'facts', 'context', 'show', 'raw')][string]$Command = 'list',
  [Parameter(Position = 1)][string]$Argument = '',
  [string]$File = '',
  [string]$Port = 'COM4'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $File) { $File = Join-Path $root 'secrets/profile.md' }

$sp = New-Object System.IO.Ports.SerialPort $Port, 115200
$sp.DtrEnable = $false; $sp.RtsEnable = $false          # either line resets the robot
$sp.Encoding = [Text.Encoding]::UTF8; $sp.NewLine = "`n"; $sp.ReadTimeout = 500

# Send one M: command and return what the robot prints between its markers.
function Ask([string]$cmd, [double]$seconds = 6) {
  $null = $sp.ReadExisting()
  $sp.Write("M:$cmd`n")
  $text = ''; $deadline = (Get-Date).AddSeconds($seconds)
  while ((Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 80
    $text += $sp.ReadExisting()
    if ($text -match '(?s)--- memory ---\r?\n(.*?)--- end ---') { return $Matches[1].TrimEnd() }
  }
  throw "No answer from the robot on $Port. Is it plugged in, and is another program holding the port?"
}

# Long lines are folded: the robot's serial buffer is small, and it joins the lines again.
function Folded([string]$line, [int]$width = 160) {
  $out = @(); $cur = ''
  foreach ($w in ($line -split '\s+')) {
    if ($cur.Length + $w.Length + 1 -gt $width -and $cur) { $out += $cur; $cur = $w } else { $cur = ($cur ? "$cur $w" : $w) }
  }
  if ($cur) { $out += $cur }
  $out
}

try {
  $sp.Open(); Start-Sleep -Milliseconds 400
  switch ($Command) {
    'push' {
      if (-not (Test-Path $File)) { throw "No $File. Copy agent/profile.example.md there and fill it in." }
      $lines = @(Get-Content $File -Encoding utf8 | ForEach-Object { $_.Trim() } | Where-Object { $_ -and -not $_.StartsWith('#') } | ForEach-Object { Folded $_ })
      if (-not $lines.Count) { throw "$File has nothing to send (only notes and blank lines)." }
      $r = Ask 'pbegin'
      if ($r -notmatch 'ready') { throw "The robot could not start a new profile: $r" }
      foreach ($l in $lines) { $sp.Write("M:+$l`n"); Start-Sleep -Milliseconds 120 }
      Write-Host (Ask 'pend')
      $back = @((Ask 'profile') -split '\r?\n' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
      if (($back -join "`n") -eq ($lines -join "`n")) { Write-Host "Checked: the robot holds the same $($lines.Count) lines." }
      else { Write-Host "WARNING: what the robot holds differs from the file ($($back.Count) lines back, $($lines.Count) sent). Run push again." }
    }
    'show' { if (-not $Argument) { throw 'Which conversation? Give its stamp from "list".' }; Write-Host (Ask "show:$Argument" 10) }
    'raw'  { Write-Host (Ask $Argument 10) }
    default { Write-Host (Ask $Command 10) }
  }
} finally { if ($sp.IsOpen) { $sp.Close() }; $sp.Dispose() }
