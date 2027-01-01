# Stage 2 FT5435 HID Multitouch (VHF) — Rencana Implementasi & Build

Node ACPI **`TSC0` (`ACPI\FTSC5435`)** sudah diaktifkan di `DSDT.aml` tanpa `_CID "PNP0C50"` agar `hidi2c.sys` tidak bentrok.

Untuk mengubah `tissot_touch.sys` dari Stage 1 (probe diagnostik ke registry) menjadi Stage 2 (sentuhan layar penuh di Windows 10/11 ARM64):
1. Link dengan `vhfkm.lib` (dari Windows WDK ARM64) dan daftarkan perangkat HID virtual melalui `VhfCreate()` / `VhfStart()` memakai descriptor di `ft5435_hid_descriptor.h` (`1080x1920`, maksimal 5 sentuhan).
2. Buat timer/thread polling (atau IRQ GPIO65) ~8–10 ms yang memanggil bit-bang I2C baca register `0x02` (32 byte), isi `FT5435_HID_REPORT`, lalu kirim via `VhfReadReportSubmit()`.
3. Kompilasi di runner Windows (`windows-latest` GitHub Actions) dengan WDK ARM64, sign dengan `tissot_test.cer`, buat `.cat` dengan `inf2cat.exe`, lalu salin ke `drivers\01-touch-ft5435\` dan jalankan `Install-Drivers-DISM.cmd`.
4. Tambahkan `Feature Report` `0x55` (`Contact Count Maximum`) bila Windows Touch Calibration / Precision Touch memintanya.

*(Belum dikompilasi menjadi `.sys` karena lingkungan saat ini adalah Linux tanpa Windows WDK; `drivers\01-touch-ft5435\tissot_touch.sys` yang terbundle saat ini masih Stage 1 diagnostic dari commit `c9a7cae`.)*
