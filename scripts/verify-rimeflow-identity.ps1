#Requires -Version 5.1
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)][string]$OutputDirectory,
  [string]$Makensis,
  [switch]$RequireArm64
)

$ErrorActionPreference = 'Stop'
$latin1 = [Text.Encoding]::GetEncoding(28591)
$flowClsid = $latin1.GetString(([Guid]'ea3dee4a-b8fb-4116-81f6-ff8267649ac3').ToByteArray())
$flowProfile = $latin1.GetString(([Guid]'4fc5ce65-46dd-4d89-8504-a04e69f06191').ToByteArray())
$weaselClsid = $latin1.GetString(([Guid]'a3f4cded-b1e9-41ee-9ca6-7b4d0de6cb0a').ToByteArray())
$flowPipe = $latin1.GetString([Text.Encoding]::Unicode.GetBytes('RimeFlowNamedPipe'))
$weaselPipe = $latin1.GetString([Text.Encoding]::Unicode.GetBytes('WeaselNamedPipe'))

function Read-Payload([string]$Name) {
  $file = Join-Path $OutputDirectory $Name
  $latin1.GetString([IO.File]::ReadAllBytes($file))
}

function Require-Bytes([string]$Payload, [string]$Expected, [string]$Forbidden, [string]$File) {
  if ($Payload.IndexOf($Expected, [StringComparison]::Ordinal) -lt 0 -or
      $Payload.IndexOf($Forbidden, [StringComparison]::Ordinal) -ge 0) {
    throw "RimeFlow identity validation failed for $File. Rebuild the payload with RIMEFLOW_BUILD=1."
  }
}

$tsf = @('weasel.dll', 'weaselx64.dll')
$wrapper = 'weaselARM64X.dll'
if ($RequireArm64) {
  foreach ($name in @('weaselARM.dll', 'weaselARM64.dll', $wrapper)) {
    if (-not (Test-Path -LiteralPath (Join-Path $OutputDirectory $name) -PathType Leaf)) {
      throw "Missing Windows ARM payload: $name"
    }
  }
}
foreach ($name in @('weaselARM.dll', 'weaselARM64.dll')) {
  if (Test-Path -LiteralPath (Join-Path $OutputDirectory $name)) {
    $tsf += $name
  }
}
foreach ($name in $tsf + @('WeaselSetup.exe')) {
  $payload = Read-Payload $name
  Require-Bytes $payload $flowClsid $weaselClsid $name
  Require-Bytes $payload $flowProfile $weaselClsid $name
}
foreach ($name in $tsf + @('WeaselServer.exe', 'Win32\WeaselServer.exe')) {
  Require-Bytes (Read-Payload $name) $flowPipe $weaselPipe $name
}

if (Test-Path -LiteralPath (Join-Path $OutputDirectory $wrapper)) {
  $payload = Read-Payload $wrapper
  Require-Bytes $payload 'rimeflowARM64.dll' 'weaselARM64.dll' $wrapper
  Require-Bytes $payload 'rimeflowx64.dll' 'weaselx64.dll' $wrapper
}

$settingsUiDir = Join-Path $OutputDirectory 'data\settings-ui\v1'
foreach ($name in @('index.html', 'manifest.json')) {
  if (-not (Test-Path -LiteralPath (Join-Path $settingsUiDir $name) -PathType Leaf)) {
    throw "Missing shared settings UI payload: data\settings-ui\v1\$name"
  }
}
$manifestPath = Join-Path $settingsUiDir 'manifest.json'
$manifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
if ($manifest.schemaVersion -ne 1 -or $manifest.artifact -ne 'index.html') {
  throw 'Shared settings UI manifest is invalid.'
}
$indexPath = Join-Path $settingsUiDir 'index.html'
$indexBytes = [IO.File]::ReadAllBytes($indexPath)
$sha = [Security.Cryptography.SHA256]::Create()
$indexHash = ([BitConverter]::ToString($sha.ComputeHash($indexBytes)) -replace '-', '').ToLowerInvariant()
if ($indexBytes.Length -ne $manifest.bytes -or $indexHash -ne $manifest.sha256.ToLowerInvariant()) {
  throw 'Shared settings UI artifact does not match its manifest.'
}
$lockPath = Join-Path $PSScriptRoot '..\RimeFlowSettingsUI.lock.json'
if (Test-Path -LiteralPath $lockPath -PathType Leaf) {
  $lock = Get-Content -LiteralPath $lockPath -Raw -Encoding UTF8 | ConvertFrom-Json
  if ($lock.version -ne $manifest.version -or $lock.sha256 -ne $manifest.sha256 -or
      $lock.bytes -ne $manifest.bytes) {
    throw 'Shared settings UI manifest does not match RimeFlowSettingsUI.lock.json.'
  }
}
foreach ($loader in @('WebView2Loader.dll', 'Win32\WebView2Loader.dll')) {
  if (-not (Test-Path -LiteralPath (Join-Path $OutputDirectory $loader) -PathType Leaf)) {
    throw "Missing WebView2 loader payload: $loader"
  }
}
Write-Host 'Verified RimeFlow TSF, setup and IPC identities in the Windows payload.'

if ($Makensis) {
  $source = Join-Path $PSScriptRoot '..\output\install.nsi'
  $commands = & $Makensis /SAFEPPO /DRIMEFLOW_BUILD=1 /DWEASEL_VERSION=0.18.0 `
    /DWEASEL_BUILD=0 /DPRODUCT_VERSION=0.18.0.0 $source
  if ($LASTEXITCODE -ne 0) {
    throw 'Unable to preprocess the RimeFlow installer.'
  }
  $registryCommands = @($commands -match '^\s*(?:ReadReg\w+|WriteReg\w+|DeleteReg\w+|InstallDirRegKey)\s')
  if ($registryCommands -match '\\(?:Rime|Uninstall)\\Weasel(?:\\|")|"WeaselServer"' -or
      $commands -match '^\s*(?:Exec(?:Wait)?|CreateShortCut)\s.*\\WeaselServer\.exe\b' -or
      $commands -match '\\weasel-backup\\') {
    throw 'The RimeFlow installer references the upstream Weasel registry, server or backup.'
  }
  if (-not ($registryCommands -match '^WriteRegStr HKLM .*\\Run" "RimeFlowServer"') -or
      -not ($registryCommands -match '^DeleteRegValue HKLM .*\\Run" "RimeFlowServer"')) {
    throw 'The RimeFlow installer and uninstaller must use the same product-specific auto-start entry.'
  }
  Write-Host 'Verified the expanded RimeFlow installer and uninstaller use product-specific targets.'
}
