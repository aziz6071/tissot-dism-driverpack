@echo off
setlocal EnableExtensions
title Tissot (MSM8953) DISM Driver Pack Installer

echo ================================================================
echo   Xiaomi Mi A1 (tissot / MSM8953) - DISM Driver Pack Installer
echo ================================================================
echo.
echo Pilih mode instalasi:
echo   [1] Offline ke partisi Windows (contoh: W:\) + testsigning di ESP (contoh: S:\)
echo   [2] Online di Windows ARM64 yang sedang berjalan (+ import cert)
echo   [3] Offline ke file WIM (boot.wim / install.wim)
echo   [4] Dry-Run (cek daftar INF tanpa mengubah apa pun)
echo   [0] Batal
echo.
set /p MODE="Pilihan [1/2/3/4/0]: "

if "%MODE%"=="1" (
    set /p WINDRV="Huruf partisi Windows (mis. W:\): "
    set /p ESPDRV="Huruf partisi ESP untuk testsigning (kosongkan jika skip, mis. S:\): "
    if "%ESPDRV%"=="" (
        powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Install-Drivers-DISM.ps1" -OfflinePath "%WINDRV%"
    ) else (
        powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Install-Drivers-DISM.ps1" -OfflinePath "%WINDRV%" -BootPartition "%ESPDRV%" -EnableTestSigning -EnableBootLog
    )
) else if "%MODE%"=="2" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Install-Drivers-DISM.ps1" -Online -InstallCert
) else if "%MODE%"=="3" (
    set /p WIM="Path lengkap file WIM (mis. D:\sources\boot.wim): "
    set /p IDX="Index WIM (default 1, WinPE setup biasanya 2): "
    if "%IDX%"=="" set IDX=1
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Install-Drivers-DISM.ps1" -WimFile "%WIM%" -WimIndex %IDX%
) else if "%MODE%"=="4" (
    set /p WINDRV="Huruf partisi Windows untuk simulasi (mis. C:\): "
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Install-Drivers-DISM.ps1" -OfflinePath "%WINDRV%" -DryRun
) else (
    echo Dibatalkan.
    exit /b 0
)

echo.
pause
