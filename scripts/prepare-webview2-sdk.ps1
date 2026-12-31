#Requires -Version 5.1
[CmdletBinding()]
param(
  [string]$Destination = ""
)

$ErrorActionPreference = 'Stop'
$windowsRoot = Split-Path -Parent $PSScriptRoot
$pinPath = Join-Path $PSScriptRoot 'webview2-sdk.pin.json'
$pin = Get-Content -LiteralPath $pinPath -Raw -Encoding UTF8 | ConvertFrom-Json

if (-not $Destination) {
  $Destination = Join-Path $windowsRoot ('third_party\webview2\' + $pin.version)
}

$files = @{}
foreach ($property in $pin.files.PSObject.Properties) {
  $files[$property.Name] = $property.Value.ToString().ToLowerInvariant()
}

function Get-LocalSha256([string]$Path) {
  return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Test-WebView2Payload([string]$BaseDirectory) {
  foreach ($name in $files.Keys) {
    $path = Join-Path $BaseDirectory ($name -replace '/', '\')
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
      return $false
    }
    if ((Get-LocalSha256 $path) -ne $files[$name]) {
      return $false
    }
  }
  return $true
}

if (Test-WebView2Payload $Destination) {
  Write-Host ("WebView2 SDK {0} already verified at {1}" -f $pin.version, $Destination)
  exit 0
}

$downloadDir = Join-Path $windowsRoot 'build\webview2-sdk'
New-Item -ItemType Directory -Path $downloadDir -Force | Out-Null
$nupkg = Join-Path $downloadDir ($pin.package.ToLowerInvariant() + '.' + $pin.version + '.nupkg')
$expectedPackageHash = $pin.sha256.ToLowerInvariant()

if (-not (Test-Path -LiteralPath $nupkg -PathType Leaf) -or
    (Get-LocalSha256 $nupkg) -ne $expectedPackageHash) {
  [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
  Write-Host ("Downloading {0} {1}..." -f $pin.package, $pin.version)
  $client = New-Object Net.WebClient
  try {
    $client.DownloadFile($pin.url, $nupkg)
  } finally {
    $client.Dispose()
  }
}

$actualPackageHash = Get-LocalSha256 $nupkg
if ($actualPackageHash -ne $expectedPackageHash) {
  throw ("WebView2 SDK package hash mismatch: {0}" -f $actualPackageHash)
}

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [System.IO.Compression.ZipFile]::OpenRead($nupkg)
try {
  foreach ($name in $files.Keys) {
    $entry = $archive.GetEntry(($name -replace '\\', '/'))
    if ($null -eq $entry) {
      throw ("WebView2 SDK archive is missing {0}" -f $name)
    }
    $target = Join-Path $Destination ($name -replace '/', '\')
    New-Item -ItemType Directory -Path (Split-Path -Parent $target) -Force | Out-Null
    [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $target, $true)
    if ((Get-LocalSha256 $target) -ne $files[$name]) {
      throw ("WebView2 SDK file hash mismatch: {0}" -f $name)
    }
  }
} finally {
  $archive.Dispose()
}

if (-not (Test-WebView2Payload $Destination)) {
  throw 'WebView2 SDK verification failed after extraction'
}
Write-Host ("Prepared WebView2 SDK {0} at {1}" -f $pin.version, $Destination)
