<#
.SYNOPSIS
    Installer driver Windows 10/11 ARM64 berbasis DISM/PnPUtil untuk Xiaomi Mi A1 (tissot / MSM8953).

.DESCRIPTION
    Menginjeksi HANYA driver ARM64 yang aman & terverifikasi ada di folder .\drivers\
    ke image Windows offline (mis. W:\ atau file .wim/.esd) maupun Windows yang sedang berjalan (-Online).
    Menolak otomatis driver berbahaya/tidak kompatibel dari SDM845/MSM8998 (qcpep, FocalTechTouch,
    qci2c850, qcdx850/8998, qcwlan850, qcbtfmuart*, qccam*850, qcbatt*850).

.EXAMPLE
    # Offline ke partisi Windows (mis. W:\) dan aktifkan testsigning di ESP (S:\):
    .\Install-Drivers-DISM.ps1 -OfflinePath W:\ -BootPartition S: -EnableTestSigning

    # Offline ke boot.wim / install.wim:
    .\Install-Drivers-DISM.ps1 -WimFile D:\sources\boot.wim -WimIndex 2

    # Online di dalam Windows ARM64 yang sudah boot:
    .\Install-Drivers-DISM.ps1 -Online -InstallCert

    # Cek saja tanpa mengubah apa pun:
    .\Install-Drivers-DISM.ps1 -OfflinePath W:\ -DryRun
#>
[CmdletBinding(DefaultParameterSetName = "Offline")]
param(
    [Parameter(ParameterSetName = "Offline", Mandatory = $false)]
    [string]$OfflinePath = "",

    [Parameter(ParameterSetName = "Wim", Mandatory = $true)]
    [string]$WimFile,

    [Parameter(ParameterSetName = "Wim")]
    [int]$WimIndex = 1,

    [Parameter(ParameterSetName = "Wim")]
    [string]$MountDir = "",

    [Parameter(ParameterSetName = "Online", Mandatory = $true)]
    [switch]$Online,

    [string]$DriverRoot = "",
    [string]$BootPartition = "",
    [switch]$EnableTestSigning,
    [switch]$EnableBootLog,
    [switch]$InstallCert,
    [switch]$DryRun
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
if ([string]::IsNullOrWhiteSpace($DriverRoot)) {
    $DriverRoot = Join-Path $ScriptDir "drivers"
}
$CertPath = Join-Path $ScriptDir "certs\tissot_test.cer"
$LogFile = Join-Path $ScriptDir ("dism-install-{0}.log" -f (Get-Date -Format "yyyyMMdd-HHmmss"))

# Blocklist: driver yang terbukti BSOD/hang atau berbeda arsitektur SoC dari MSM8953
$BlockedPatterns = @(
    "qcpep",
    "focaltechtouch",
    "qci2c850",
    "qci2c8998",
    "qcgpio850",
    "qcgpio8998",
    "qcuart850",
    "qcuart8998",
    "qcspmi850",
    "qcspmi8998",
    "qcpmic850",
    "qcpmic8998",
    "qcbattmngr850",
    "qcbattminiclass850",
    "qcfgbcl850",
    "qcdx850",
    "qcdx8998",
    "qcwlan850",
    "qcbtfmuart850",
    "qcbtfmuart8998",
    "qcaud",
    "qccam",
    "qcslimbus850",
    "qcpil850",
    "qcpil8998"
)

function Write-Log {
    param([string]$Message, [string]$Level = "INFO")
    $line = "[{0}] [{1}] {2}" -f (Get-Date -Format "HH:mm:ss"), $Level, $Message
    Write-Host $line
    Add-Content -Path $LogFile -Value $line -Encoding UTF8
}

function Assert-Admin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($id)
    if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw "Jalankan skrip ini sebagai Administrator."
    }
}

Write-Log "Tissot (MSM8953) DISM Driver Pack Installer"
Write-Log "DriverRoot : $DriverRoot"
Write-Log "LogFile    : $LogFile"

if (-not (Test-Path $DriverRoot)) {
    throw "Folder driver tidak ditemukan: $DriverRoot"
}

# Scan semua file .inf dan cek blocklist keamanan
$AllInfs = Get-ChildItem -Path $DriverRoot -Recurse -Filter "*.inf" -File -ErrorAction SilentlyContinue
if (-not $AllInfs -or $AllInfs.Count -eq 0) {
    Write-Log "Tidak ada file .inf ditemukan di $DriverRoot." "WARN"
    Write-Log "Letakkan driver ARM64 MSM8953 (.inf/.sys/.cat) di subfolder drivers\ lalu ulangi." "WARN"
    exit 1
}

$SafeInfs = @()
foreach ($inf in $AllInfs) {
    $lowerName = $inf.Name.ToLowerInvariant()
    $blocked = $false
    foreach ($pat in $BlockedPatterns) {
        if ($lowerName -like "*$pat*") {
            Write-Log "DIBLOKIR (tidak kompatibel/berbahaya di MSM8953): $($inf.FullName)" "ERROR"
            $blocked = $true
            break
        }
    }
    if (-not $blocked) {
        # Cek apakah ada target ARM64 di dalam INF
        $content = Get-Content -Path $inf.FullName -Raw -ErrorAction SilentlyContinue
        if ($content -and ($content -match "NTARM64|ntarm64|ARM64")) {
            $SafeInfs += $inf
            Write-Log "SIAP (ARM64): $($inf.FullName)"
        } else {
            Write-Log "DILEWATI (tidak mencantumkan NTARM64): $($inf.FullName)" "WARN"
        }
    }
}

if ($SafeInfs.Count -eq 0) {
    throw "Tidak ada INF ARM64 yang lolos validasi keamanan."
}

if (-not $DryRun) {
    Assert-Admin
}

# Tentukan mode eksekusi
if ($PSCmdlet.ParameterSetName -eq "Online") {
    Write-Log "Mode: ONLINE (Windows yang sedang berjalan)"

    if ($InstallCert -and (Test-Path $CertPath)) {
        Write-Log "Import sertifikat test-signing: $CertPath"
        if (-not $DryRun) {
            & certutil -addstore -f "Root" $CertPath | Tee-Object -FilePath $LogFile -Append
            & certutil -addstore -f "TrustedPublisher" $CertPath | Tee-Object -FilePath $LogFile -Append
        }
    }

    foreach ($inf in $SafeInfs) {
        Write-Log "pnputil /add-driver `"$($inf.FullName)`" /install"
        if (-not $DryRun) {
            & pnputil /add-driver "$($inf.FullName)" /install | Tee-Object -FilePath $LogFile -Append
        }
    }
}
elseif ($PSCmdlet.ParameterSetName -eq "Wim") {
    Write-Log "Mode: WIM ($WimFile index $WimIndex)"
    if (-not (Test-Path $WimFile)) {
        throw "File WIM tidak ditemukan: $WimFile"
    }
    if ([string]::IsNullOrWhiteSpace($MountDir)) {
        $MountDir = Join-Path $env:TEMP "tissot-wim-mount"
    }
    if (-not (Test-Path $MountDir)) {
        New-Item -ItemType Directory -Path $MountDir -Force | Out-Null
    }
    if ($DryRun) {
        Write-Log "[DRY-RUN] dism /Mount-Wim /WimFile:`"$WimFile`" /Index:$WimIndex /MountDir:`"$MountDir`""
        foreach ($inf in $SafeInfs) {
            Write-Log "[DRY-RUN] dism /Image:`"$MountDir`" /Add-Driver /Driver:`"$($inf.FullName)`" /ForceUnsigned"
        }
        Write-Log "[DRY-RUN] dism /Unmount-Wim /MountDir:`"$MountDir`" /Commit"
    } else {
        $mounted = $false
        try {
            & dism /Mount-Wim /WimFile:"$WimFile" /Index:$WimIndex /MountDir:"$MountDir" | Tee-Object -FilePath $LogFile -Append
            if ($LASTEXITCODE -ne 0) { throw "Mount WIM gagal (exit $LASTEXITCODE)." }
            $mounted = $true

            foreach ($inf in $SafeInfs) {
                Write-Log "Inject: $($inf.FullName)"
                & dism /Image:"$MountDir" /Add-Driver /Driver:"$($inf.FullName)" /ForceUnsigned | Tee-Object -FilePath $LogFile -Append
                if ($LASTEXITCODE -ne 0) {
                    Write-Log "DISM gagal untuk $($inf.Name) (exit $LASTEXITCODE)" "WARN"
                }
            }

            & dism /Image:"$MountDir" /Get-Drivers | Tee-Object -FilePath $LogFile -Append
            & dism /Unmount-Wim /MountDir:"$MountDir" /Commit | Tee-Object -FilePath $LogFile -Append
            if ($LASTEXITCODE -ne 0) { throw "Unmount+Commit WIM gagal (exit $LASTEXITCODE)." }
            $mounted = $false
        } finally {
            if ($mounted) {
                Write-Log "Terjadi error, unmount WIM dengan /Discard agar tidak korup..." "WARN"
                & dism /Unmount-Wim /MountDir:"$MountDir" /Discard | Out-Null
            }
        }
    }
}
else {
    if ([string]::IsNullOrWhiteSpace($OfflinePath)) {
        throw "Tentukan -OfflinePath (mis. W:\), -WimFile, atau -Online."
    }
    if (-not (Test-Path (Join-Path $OfflinePath "Windows\System32"))) {
        throw "Path $OfflinePath bukan partisi Windows yang valid (Windows\System32 tidak ditemukan)."
    }
    Write-Log "Mode: OFFLINE ($OfflinePath)"

    foreach ($inf in $SafeInfs) {
        Write-Log "dism /Image:`"$OfflinePath`" /Add-Driver /Driver:`"$($inf.FullName)`" /ForceUnsigned"
        if (-not $DryRun) {
            & dism /Image:"$OfflinePath" /Add-Driver /Driver:"$($inf.FullName)" /ForceUnsigned | Tee-Object -FilePath $LogFile -Append
            if ($LASTEXITCODE -ne 0) {
                Write-Log "DISM gagal untuk $($inf.Name) (exit $LASTEXITCODE)" "WARN"
            }
        }
    }

    if (-not $DryRun) {
        Write-Log "Daftar driver pihak ketiga terpasang:"
        & dism /Image:"$OfflinePath" /Get-Drivers | Tee-Object -FilePath $LogFile -Append
    }

    if ($InstallCert -and (Test-Path $CertPath)) {
        Write-Log "Catatan: Untuk offline Windows, impor $CertPath setelah boot pertama via 'certutil -addstore Root tissot_test.cer' (atau pakai bcdedit testsigning on)." "INFO"
    }
}

# Opsional: set BCD testsigning / nointegritychecks / bootlog
if (($EnableTestSigning -or $EnableBootLog) -and (-not [string]::IsNullOrWhiteSpace($BootPartition))) {
    $BcdStore = Join-Path $BootPartition "EFI\Microsoft\Boot\BCD"
    if (-not (Test-Path $BcdStore)) {
        Write-Log "BCD tidak ditemukan di $BcdStore" "WARN"
    } else {
        if ($EnableTestSigning) {
            Write-Log "Mengaktifkan testsigning & nointegritychecks di $BcdStore"
            if (-not $DryRun) {
                & bcdedit /store "$BcdStore" /set "{default}" testsigning on | Tee-Object -FilePath $LogFile -Append
                & bcdedit /store "$BcdStore" /set "{default}" nointegritychecks on | Tee-Object -FilePath $LogFile -Append
            }
        }
        if ($EnableBootLog) {
            Write-Log "Mengaktifkan bootlog (C:\Windows\ntbtlog.txt) di $BcdStore"
            if (-not $DryRun) {
                & bcdedit /store "$BcdStore" /set "{default}" bootlog Yes | Tee-Object -FilePath $LogFile -Append
            }
        }
    }
} elseif ($EnableTestSigning -or $EnableBootLog) {
    Write-Log "Gunakan -BootPartition S: jika ingin mengubah BCD otomatis." "WARN"
}

Write-Log "Selesai. Total driver diproses: $($SafeInfs.Count)."
