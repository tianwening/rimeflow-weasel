# SPDX-FileCopyrightText: 2026 RimeFlow contributors
# SPDX-License-Identifier: GPL-3.0-only

[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)]
  [string]$Source,

  [Parameter(Mandatory = $true)]
  [string]$Destination,

  [string]$LicenseDestination
)

$ErrorActionPreference = "Stop"

function Copy-FileTree {
  param(
    [Parameter(Mandatory = $true)]
    [string]$From,

    [Parameter(Mandatory = $true)]
    [string]$To
  )

  [System.IO.Directory]::CreateDirectory($To) | Out-Null
  foreach ($file in Get-ChildItem -LiteralPath $From -Recurse -File -Force) {
    $relative = $file.FullName.Substring($From.Length).TrimStart('\', '/')
    $target = Join-Path $To $relative
    $parent = Split-Path -Parent $target
    if ($parent) {
      [System.IO.Directory]::CreateDirectory($parent) | Out-Null
    }
    [System.IO.File]::Copy($file.FullName, $target, $true)
  }
}

$sourceRoot = (Resolve-Path -LiteralPath $Source).Path
if (-not (Test-Path -LiteralPath (Join-Path $sourceRoot "rime_ice.schema.yaml") -PathType Leaf)) {
  throw "RIMEFLOW_RIME_ICE_DIR does not contain rime_ice.schema.yaml: $sourceRoot"
}

[System.IO.Directory]::CreateDirectory($Destination) | Out-Null
foreach ($entry in Get-ChildItem -LiteralPath $sourceRoot -Force) {
  if ($entry.Name -in @(".rimeflow", "LICENSE", "squirrel.yaml", "weasel.yaml")) {
    continue
  }
  $target = Join-Path $Destination $entry.Name
  if ($entry.PSIsContainer) {
    Copy-FileTree -From $entry.FullName -To $target
  } else {
    [System.IO.File]::Copy($entry.FullName, $target, $true)
  }
}

$metadata = Join-Path $sourceRoot ".rimeflow"
if ($LicenseDestination -and (Test-Path -LiteralPath $metadata -PathType Container)) {
  Copy-FileTree -From $metadata -To $LicenseDestination
}

$catalog = Join-Path $metadata "dictionaries.json"
if (-not (Test-Path -LiteralPath $catalog -PathType Leaf)) {
  throw "prepared rime-ice metadata is missing dictionaries.json: $catalog"
}
$catalogDirectory = Join-Path $Destination "rimeflow"
[System.IO.Directory]::CreateDirectory($catalogDirectory) | Out-Null
[System.IO.File]::Copy(
  $catalog,
  (Join-Path $catalogDirectory "dictionaries.json"),
  $true
)
