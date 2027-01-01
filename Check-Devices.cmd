@echo off
setlocal
set "OUT=%~dp0tissot-device-report.txt"
echo === TISSOT WINDOWS ARM64 DEVICE REPORT === > "%OUT%"
date /t >> "%OUT%"
time /t >> "%OUT%"

echo. >> "%OUT%"
echo === [1] Devices with Problems === >> "%OUT%"
pnputil /enum-devices /problem >> "%OUT%" 2>&1

echo. >> "%OUT%"
echo === [2] Connected ACPI / USB / SD / Display / Audio / Net Devices === >> "%OUT%"
pnputil /enum-devices /connected >> "%OUT%" 2>&1

echo. >> "%OUT%"
echo === [3] Installed 3rd-party Drivers === >> "%OUT%"
pnputil /enum-drivers >> "%OUT%" 2>&1

echo. >> "%OUT%"
echo === [4] FT5435 Touch Stage-1 Probe Registry === >> "%OUT%"
reg query "HKLM\SYSTEM\CurrentControlSet\Services\tissottouch\Diag" >> "%OUT%" 2>&1

echo. >> "%OUT%"
echo === [5] Enum\ACPI keys === >> "%OUT%"
reg query "HKLM\SYSTEM\CurrentControlSet\Enum\ACPI" >> "%OUT%" 2>&1

echo Laporan disimpan ke: %OUT%
type "%OUT%" | more
pause
