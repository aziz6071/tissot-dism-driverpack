param(
  [Parameter(Mandatory=$true)]
  [string]$MountDir,
  [switch]$IncludeModemStub
)

$ErrorActionPreference = "Stop"
$DriversRoot = Join-Path $PSScriptRoot "drivers"

$Targets = @(
  "04-bluetooth-riva",
  "06-sdcard-sdhc2",
  "07-audio-speaker-mic",
  "08-gpu-adreno506",
  "09-camera-cci"
)

if ($IncludeModemStub) {
  $Targets += "05-modem-sim"
}

foreach ($t in $Targets) {
  $path = Join-Path $DriversRoot $t
  $infFiles = Get-ChildItem -Path $path -Filter "*.inf" -ErrorAction SilentlyContinue
  if (-not $infFiles) {
    Write-Host "[SKIP] Tidak ada .inf di $t"
    continue
  }
  Write-Host "[INFO] Staging $t ..."
  dism /Image:"$MountDir" /Add-Driver /Driver:"$path" /Recurse
}
