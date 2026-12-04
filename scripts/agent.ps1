# Skylar's ElevenLabs agent as files in this repo.
#
#   pwsh scripts/agent.ps1 pull      fetch the live agent into agent/ (run once, or to pick up dashboard edits)
#   pwsh scripts/agent.ps1 status    show what differs between agent/ and the live agent
#   pwsh scripts/agent.ps1 deploy    show the differences, then push agent/ to the live agent (asks first; -Yes skips the question)
#
# Files (all safe to commit: no keys, no ids, no account details):
#   agent/prompt.md           the system prompt
#   agent/agent.json          name, first message, language, model, voice, turn-taking
#   agent/skylar_action.json  the client tool Skylar's firmware answers: body, screen, sound
#   agent/skylar_memory.json  the client tool for Skylar's memory card
#   agent/skylar_eyes.json    the client tool that has a photo described (the describing is done by a second agent: scripts/eyes.ps1)
#
# The list of actions in skylar_action is taken from the firmware (kActs in
# firmware/skylar/src/main.cpp) on every deploy, so the two cannot drift.
#
# Key and agent id come from secrets/elevenlabs.env (ignored by git) or the
# environment: ELEVENLABS_API_KEY, ELEVENLABS_AGENT_ID. See agent/elevenlabs.env.example.
# Each pull also keeps the complete live configuration in secrets/agent/ as a backup.
param(
  [Parameter(Position = 0)][ValidateSet('pull', 'status', 'deploy')][string]$Command = 'status',
  [switch]$Yes,
  [string]$Message = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$dir = Join-Path $root 'agent'
$backupDir = Join-Path $root 'secrets/agent'
$api = 'https://api.elevenlabs.io/v1/convai'
$toolName = 'skylar_action'
$toolNames = @('skylar_action', 'skylar_memory', 'skylar_eyes')

# ---- key and agent id ------------------------------------------------------
$envFile = Join-Path $root 'secrets/elevenlabs.env'
if (Test-Path $envFile) {
  foreach ($line in Get-Content $envFile) {
    if ($line -match '^\s*([A-Z_]+)\s*=\s*(.+?)\s*$') { Set-Item "env:$($Matches[1])" $Matches[2].Trim('"') }
  }
}
if (-not $env:ELEVENLABS_API_KEY -or -not $env:ELEVENLABS_AGENT_ID) {
  throw "Set ELEVENLABS_API_KEY and ELEVENLABS_AGENT_ID in secrets/elevenlabs.env (see agent/elevenlabs.env.example)."
}
$headers = @{ 'xi-api-key' = $env:ELEVENLABS_API_KEY }
$agentId = $env:ELEVENLABS_AGENT_ID

function Api($method, $path, $body) {
  $p = @{ Method = $method; Uri = "$api$path"; Headers = $headers }
  if ($null -ne $body) { $p.Body = ($body | ConvertTo-Json -Depth 40); $p.ContentType = 'application/json; charset=utf-8' }
  Invoke-RestMethod @p
}
function ReadJson($path) { Get-Content $path -Raw -Encoding utf8 | ConvertFrom-Json -AsHashtable }
function WriteJson($path, $obj) { [IO.File]::WriteAllText($path, (($obj | ConvertTo-Json -Depth 40) + "`n")) }
function Pick($src, [string[]]$keys) {
  $o = [ordered]@{}
  foreach ($k in $keys) { if ($null -ne $src -and $src.Contains($k)) { $o[$k] = $src[$k] } }
  $o
}

# The part of the agent this repo owns. Everything else is left as the dashboard has it.
function Owned($agent) {
  $cc = $agent.conversation_config
  [ordered]@{
    name          = $agent.name
    first_message = $cc.agent.first_message
    language      = $cc.agent.language
    llm           = Pick $cc.agent.prompt @('llm', 'temperature', 'max_tokens')
    voice         = Pick $cc.tts @('voice_id', 'model_id', 'stability', 'speed', 'similarity_boost', 'agent_output_audio_format')
    input         = Pick $cc.asr @('user_input_audio_format')
    turn          = Pick $cc.turn @('turn_timeout', 'turn_eagerness', 'silence_end_call_timeout')
    conversation  = Pick $cc.conversation @('max_duration_seconds', 'client_events')
  }
}
function PatchBody($o, $prompt) {
  $promptObj = [ordered]@{ prompt = $prompt }
  foreach ($k in $o.llm.Keys) { $promptObj[$k] = $o.llm[$k] }
  [ordered]@{
    name = $o.name
    conversation_config = [ordered]@{
      agent        = [ordered]@{ first_message = $o.first_message; language = $o.language; prompt = $promptObj }
      tts          = $o.voice
      asr          = $o.input
      turn         = $o.turn
      conversation = $o.conversation
    }
  }
}

# Flatten to "path = value" lines so two configurations can be compared.
function Flat($obj, $prefix = '') {
  if ($obj -is [System.Collections.IDictionary]) {
    foreach ($k in ($obj.Keys | Sort-Object)) { Flat $obj[$k] ($prefix ? "$prefix.$k" : "$k") }
  } elseif ($obj -is [System.Collections.IEnumerable] -and $obj -isnot [string]) {
    "$prefix = [" + (($obj | ForEach-Object { "$_" }) -join ', ') + "]"
  } else { "$prefix = $obj" }
}
function ShowDiff($live, $local, $label) {
  $a = @(Flat $live); $b = @(Flat $local)
  $changed = 0
  foreach ($c in (Compare-Object $a $b)) {
    $changed++
    $text = $c.InputObject; if ($text.Length -gt 150) { $text = $text.Substring(0, 150) + '...' }
    Write-Host ("  {0} {1}" -f ($c.SideIndicator -eq '<=' ? 'live :' : 'local:'), $text)
  }
  if ($changed) { Write-Host "$label differs.`n" } else { Write-Host "$label matches the live agent." }
  $changed
}

# Action names from the firmware: every {"name", Listen::CMD_...} in kActs, plus the ones handled separately.
function FirmwareActions {
  $src = Get-Content (Join-Path $root 'firmware/skylar/src/main.cpp') -Raw
  $names = [regex]::Matches($src, '\{"([a-z_]+)",\s*Listen::CMD_[A-Z_]+,\s*(Now|Move|After)\}') | ForEach-Object { $_.Groups[1].Value }
  @($names) + @('get_time', 'check_battery', 'get_body_state', 'get_status', 'open_network', 'end_conversation')
}
function DefaultTool {
  [ordered]@{
    type = 'client'; name = $toolName; expects_response = $true; response_timeout_secs = 10
    description = "Make Skylar's robot body do something: move its head, take or show a photo, change the screen or the volume, tell the time, record, play back, dance, look around, go to sleep or end the conversation. Use it whenever the person asks Skylar to do one of these things."
    parameters = [ordered]@{
      type = 'object'; required = @('action')
      properties = [ordered]@{ action = [ordered]@{ type = 'string'; description = 'What Skylar should do.'; enum = @() } }
    }
  }
}

# ---- live state -------------------------------------------------------------
$agent = Api GET "/agents/$agentId" $null | ConvertTo-Json -Depth 40 | ConvertFrom-Json -AsHashtable
$livePrompt = [string]$agent.conversation_config.agent.prompt.prompt
$toolIds = @($agent.conversation_config.agent.prompt.tool_ids)
$liveTools = @{}; $liveToolIds = @{}
foreach ($id in $toolIds) {
  if (-not $id) { continue }
  $t = Api GET "/tools/$id" $null | ConvertTo-Json -Depth 40 | ConvertFrom-Json -AsHashtable
  if ($toolNames -contains $t.tool_config.name) { $liveTools[$t.tool_config.name] = $t.tool_config; $liveToolIds[$t.tool_config.name] = $id }
}
$liveTool = $liveTools[$toolName]
function ToolFile($name) { Join-Path $dir "$name.json" }

$promptFile = Join-Path $dir 'prompt.md'; $agentFile = Join-Path $dir 'agent.json'; $toolFile = ToolFile $toolName

if ($Command -eq 'pull') {
  New-Item -ItemType Directory -Force $dir, $backupDir | Out-Null
  $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
  WriteJson (Join-Path $backupDir "agent-$stamp.json") $agent
  [IO.File]::WriteAllText($promptFile, $livePrompt.TrimEnd() + "`n")
  WriteJson $agentFile (Owned $agent)
  foreach ($name in $toolNames) { if ($liveTools[$name]) { WriteJson (ToolFile $name) $liveTools[$name] } }
  if (-not (Test-Path $toolFile)) { WriteJson $toolFile (DefaultTool) }
  Write-Host "Pulled '$($agent.name)': prompt $($livePrompt.Length) characters, $($toolIds.Count) tool(s), $toolName $($liveTool ? 'found' : 'not on the agent yet (a default was written)')."
  Write-Host "Full copy kept in secrets/agent/agent-$stamp.json (not in git)."
  return
}

if (-not (Test-Path $agentFile)) { throw "No agent/agent.json yet. Run: pwsh scripts/agent.ps1 pull" }
$local = ReadJson $agentFile
$localPrompt = (Get-Content $promptFile -Raw -Encoding utf8).TrimEnd()
$localTools = [ordered]@{}
foreach ($name in $toolNames) { if (Test-Path (ToolFile $name)) { $localTools[$name] = ReadJson (ToolFile $name) } }
$localTools[$toolName].parameters.properties.action.enum = @(FirmwareActions)
# A tool file written by hand has only the fields that matter; the live one also carries the
# server's defaults. Compare only what the file states.
function Trimmed($live, $local) {
  if ($live -is [System.Collections.IDictionary] -and $local -is [System.Collections.IDictionary]) {
    $o = [ordered]@{}
    foreach ($k in $local.Keys) { if ($live.Contains($k)) { $o[$k] = Trimmed $live[$k] $local[$k] } }
    return $o
  }
  if ($live -is [array]) { return , $live }
  $live
}

$n = 0
$n += ShowDiff (Owned $agent) $local 'agent.json'
if ($livePrompt.TrimEnd() -ne $localPrompt) { $n++; Write-Host "prompt.md differs ($($livePrompt.TrimEnd().Length) characters live, $($localPrompt.Length) local).`n" } else { Write-Host 'prompt.md matches the live agent.' }
foreach ($name in $localTools.Keys) {
  if ($liveTools[$name]) { $n += ShowDiff (Trimmed $liveTools[$name] $localTools[$name]) $localTools[$name] "$name.json" }
  else { $n++; Write-Host "$name is not on the live agent: deploy will create it and attach it.`n" }
}

if ($Command -eq 'status' -or $n -eq 0) { if ($n -eq 0) { Write-Host 'Nothing to deploy.' }; return }

if (-not $Yes) {
  $answer = Read-Host "Deploy these changes to the live agent '$($agent.name)'? (yes/no)"
  if ($answer -ne 'yes') { Write-Host 'Nothing deployed.'; return }
}
New-Item -ItemType Directory -Force $backupDir | Out-Null
WriteJson (Join-Path $backupDir ("agent-before-deploy-{0}.json" -f (Get-Date -Format 'yyyyMMdd-HHmmss'))) $agent

$attach = @($toolIds | Where-Object { $_ })
foreach ($name in $localTools.Keys) {
  if ($liveToolIds[$name]) { Api PATCH "/tools/$($liveToolIds[$name])" @{ tool_config = $localTools[$name] } | Out-Null; Write-Host "Updated tool $name." }
  else {
    $created = Api POST '/tools' @{ tool_config = $localTools[$name] }
    $liveToolIds[$name] = $created.id; Write-Host "Created tool $name."
  }
  if ($attach -notcontains $liveToolIds[$name]) { $attach += $liveToolIds[$name] }
}
$body = PatchBody $local $localPrompt
if ($attach.Count -ne @($toolIds | Where-Object { $_ }).Count) { $body.conversation_config.agent.prompt.tool_ids = $attach }
$body.version_description = $Message ? $Message : "deployed from the Skylar repo $(Get-Date -Format 'yyyy-MM-dd HH:mm')"
Api PATCH "/agents/$agentId" $body | Out-Null
Write-Host 'Updated the agent. Checking...'

$after = Api GET "/agents/$agentId" $null | ConvertTo-Json -Depth 40 | ConvertFrom-Json -AsHashtable
$left = ShowDiff (Owned $after) $local 'agent.json'
if (([string]$after.conversation_config.agent.prompt.prompt).TrimEnd() -ne $localPrompt) { $left++; Write-Host 'prompt.md still differs.' }
WriteJson $toolFile $localTools[$toolName]
if ($left) { Write-Host 'Some settings did not take: see above.' } else { Write-Host 'Live agent now matches agent/.' }
