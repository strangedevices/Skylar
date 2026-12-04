# Skylar's "eyes": a second, text-only ElevenLabs agent on an image-capable model.
# The robot sends it one photo at a time and keeps the description it writes.
# The voice agent (scripts/agent.ps1) is not touched by this script.
#
#   pwsh scripts/eyes.ps1 create    make the agent on your account (once); its id goes into secrets/elevenlabs.env
#   pwsh scripts/eyes.ps1 status    show what differs between agent/eyes/ and the live agent
#   pwsh scripts/eyes.ps1 deploy    push agent/eyes/ to the live agent
#   pwsh scripts/eyes.ps1 models    list the models on the account that accept images
#   pwsh scripts/eyes.ps1 send      give the robot on the serial port the agent's id (kept in its flash)
#
# Files (safe to commit): agent/eyes/prompt.md, agent/eyes/agent.json (name, language, model, temperature).
param(
  [Parameter(Position = 0)][ValidateSet('create', 'status', 'deploy', 'models', 'send')][string]$Command = 'status',
  [string]$Port = 'COM4'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$dir = Join-Path $root 'agent/eyes'
$api = 'https://api.elevenlabs.io/v1/convai'
$envFile = Join-Path $root 'secrets/elevenlabs.env'
if (Test-Path $envFile) {
  foreach ($line in Get-Content $envFile) { if ($line -match '^\s*([A-Z_]+)\s*=\s*(.+?)\s*$') { Set-Item "env:$($Matches[1])" $Matches[2].Trim('"') } }
}
if (-not $env:ELEVENLABS_API_KEY) { throw 'Set ELEVENLABS_API_KEY in secrets/elevenlabs.env.' }
$headers = @{ 'xi-api-key' = $env:ELEVENLABS_API_KEY }
function Api($method, $path, $body) {
  $p = @{ Method = $method; Uri = "$api$path"; Headers = $headers }
  if ($null -ne $body) { $p.Body = ($body | ConvertTo-Json -Depth 20); $p.ContentType = 'application/json; charset=utf-8' }
  Invoke-RestMethod @p
}

if ($Command -eq 'models') {
  $r = Api GET '/llm/list' $null
  ($r.llms | Where-Object { $_.supports_image_input -and -not $_.deprecation_info.is_deprecated } | ForEach-Object { $_.llm }) -join "`n"
  return
}

$local = Get-Content (Join-Path $dir 'agent.json') -Raw | ConvertFrom-Json
$prompt = (Get-Content (Join-Path $dir 'prompt.md') -Raw -Encoding utf8).TrimEnd()
$body = [ordered]@{
  name = $local.name
  conversation_config = [ordered]@{
    agent = [ordered]@{ first_message = ''; language = $local.language; prompt = [ordered]@{ prompt = $prompt; llm = $local.llm.llm; temperature = $local.llm.temperature } }
    conversation = [ordered]@{ text_only = $true; max_duration_seconds = 120; client_events = @('agent_response') }
  }
}

if ($Command -eq 'create') {
  if ($env:ELEVENLABS_EYES_AGENT_ID) { throw 'An eyes agent id is already in secrets/elevenlabs.env. Use deploy to change it.' }
  $made = Api POST '/agents/create' $body
  if (-not $made.agent_id) { throw 'The agent was not created.' }
  Add-Content $envFile "ELEVENLABS_EYES_AGENT_ID=$($made.agent_id)"
  Write-Host "Created '$($local.name)' on $($local.llm.llm). Its id is saved in secrets/elevenlabs.env (not in git)."
  return
}

if (-not $env:ELEVENLABS_EYES_AGENT_ID) { throw 'No eyes agent yet. Run: pwsh scripts/eyes.ps1 create' }
$id = $env:ELEVENLABS_EYES_AGENT_ID

if ($Command -eq 'send') {
  $sp = New-Object System.IO.Ports.SerialPort $Port, 115200
  $sp.DtrEnable = $false; $sp.RtsEnable = $false
  try { $sp.Open(); Start-Sleep -Milliseconds 300; $null = $sp.ReadExisting(); $sp.Write("E:id:$id`n"); Start-Sleep -Milliseconds 1500
        $out = $sp.ReadExisting(); Write-Host (($out -split "`r?`n" | Where-Object { $_ -match 'eyes' }) -join "`n") }
  finally { if ($sp.IsOpen) { $sp.Close() }; $sp.Dispose() }
  return
}

$live = Api GET "/agents/$id" $null
$cc = $live.conversation_config
$diff = @()
if ($live.name -ne $local.name) { $diff += "name: live '$($live.name)', local '$($local.name)'" }
if ($cc.agent.prompt.llm -ne $local.llm.llm) { $diff += "model: live $($cc.agent.prompt.llm), local $($local.llm.llm)" }
if ([double]$cc.agent.prompt.temperature -ne [double]$local.llm.temperature) { $diff += "temperature: live $($cc.agent.prompt.temperature), local $($local.llm.temperature)" }
if (([string]$cc.agent.prompt.prompt).TrimEnd() -ne $prompt) { $diff += "prompt: $(([string]$cc.agent.prompt.prompt).TrimEnd().Length) characters live, $($prompt.Length) local" }
if (-not $cc.conversation.text_only) { $diff += 'text_only is off on the live agent' }
if (-not $diff) { Write-Host "The eyes agent matches agent/eyes/ (model $($local.llm.llm))."; return }
$diff | ForEach-Object { Write-Host "  $_" }
if ($Command -eq 'status') { return }
Api PATCH "/agents/$id" $body | Out-Null
Write-Host 'Updated the eyes agent.'