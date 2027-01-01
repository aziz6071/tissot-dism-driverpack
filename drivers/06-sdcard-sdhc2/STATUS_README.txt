STATUS: MEMAKAI DRIVER INBOX WINDOWS (sdbus.sys / sdstor.sys)
Hardware : SDHC2 (0x07864900/0x500, core 0x07864000/0x800, hc_irq SPI 125 -> GSIV 157, pwr_irq SPI 221 -> GSIV 253, CD GPIO133, L11 2.95V)
Catatan  : Tidak perlu .inf/.sys tambahan. Aktifkan SDC2 (_STA = 0x0F, QCOM24BF / PNP0D40)
           di DSDT HANYA setelah UEFI menyalakan regulator PM8953 L11 (2.95V) & clock GCC_SDCC2.
