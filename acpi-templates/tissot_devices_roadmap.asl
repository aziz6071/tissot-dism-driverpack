// tissot_devices_roadmap.asl
// Referensi ACPI DSDT untuk Xiaomi Mi A1 (tissot / MSM8953)
// SEMUA alamat & IRQ diambil langsung dari docs/tissot.decompiled.dts & msm8953.dtsi.
// Aturan GICv2 ACPI: GSIV = GIC_SPI + 32.
//
// PENTING:
// - HANYA aktifkan (_STA = 0x0F) perangkat yang SUDAH memiliki driver Windows ARM64
//   MSM8953 kompatibel (atau driver inbox Windows).
// - JANGAN pernah menambahkan _HID "FTTS8719" (hang sebelum logo Windows).
// - JANGAN pernah menambahkan node PEP0 untuk qcpep850.sys (BSOD).
// - JANGAN pernah memakai QCOM001F/QCOM0217 untuk driver MSM8998/SDM845.

DefinitionBlock ("tissot_roadmap.aml", "DSDT", 0x02, "QCOMM ", "MSM8953 ", 1)
{
    Scope (_SB)
    {
        // ============================================================
        // 1. WAJIB AKTIF: CPU0..CPU7 (cocok dengan MADT UID 0..7)
        // ============================================================
        Device (CPU0) { Name (_HID, "ACPI0007") Name (_UID, 0) }
        Device (CPU1) { Name (_HID, "ACPI0007") Name (_UID, 1) }
        Device (CPU2) { Name (_HID, "ACPI0007") Name (_UID, 2) }
        Device (CPU3) { Name (_HID, "ACPI0007") Name (_UID, 3) }
        Device (CPU4) { Name (_HID, "ACPI0007") Name (_UID, 4) }
        Device (CPU5) { Name (_HID, "ACPI0007") Name (_UID, 5) }
        Device (CPU6) { Name (_HID, "ACPI0007") Name (_UID, 6) }
        Device (CPU7) { Name (_HID, "ACPI0007") Name (_UID, 7) }

        // ============================================================
        // 2. AKTIF (inbox sdbus.sys): eMMC internal SDHC1
        //    DT: sdhci@7824900, hc_irq SPI 123 -> GSIV 155 (0x9B)
        // ============================================================
        Device (SDC1)
        {
            Name (_HID, "QCOM24BF")
            Name (_CID, "PNP0D40")
            Name (_UID, 0)
            Name (_CCA, 0)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x07824900, 0x00000500, )
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, , , ) { 155 }
            })
            Device (EMMC)
            {
                Method (_ADR, 0, NotSerialized) { Return (0x08) }
                Method (_RMV, 0, NotSerialized) { Return (Zero) }
            }
        }

        // ============================================================
        // 3. AKTIF (inbox usbxhci.sys): USB OTG DWC3
        //    DT: dwc3@7000000, irq SPI 140 -> GSIV 172 (0xAC)
        // ============================================================
        Device (USB0)
        {
            Name (_HID, "PNP0D10")
            Name (_CID, "PNP0D10")
            Name (_UID, 0)
            Name (_CCA, 0)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x07000000, 0x00010000, )
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, , , ) { 172 }
            })
        }

        // ============================================================
        // 4. MicroSD (SDHC2) - inbox sdbus.sys setelah L11 2.95V & clock aktif di UEFI
        //    DT: sdhci@7864900, core 0x07864000/0x800
        //        hc_irq SPI 125 -> GSIV 157, pwr_irq SPI 221 -> GSIV 253
        //        CD GPIO 133, VDD = PM8953 L11 (2.95V)
        // ============================================================
        Device (SDC2)
        {
            Name (_HID, "QCOM24BF")
            Name (_CID, "PNP0D40")
            Name (_UID, 1)
            Name (_CCA, 0)
            // Ubah ke 0x0F HANYA setelah UEFI menyalakan L11 2.95V + GCC_SDCC2 clocks
            Method (_STA, 0, NotSerialized) { Return (0x00) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x07864900, 0x00000500, )
                Memory32Fixed (ReadWrite, 0x07864000, 0x00000800, )
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, , , ) { 157 }
            })
        }

        // ============================================================
        // 5. Touchscreen FT5435 (cocok dengan drivers\01-touch-ft5435\tissot_touch.inf)
        //    DT: /soc/i2c@78b7000/focaltech@38
        //        SCL GPIO 10, SDA GPIO 11, RST GPIO 64, INT GPIO 65 (active-low)
        //    CATATAN: Driver tissot_touch.sys mengakses TLMM langsung (bit-bang I2C),
        //    jadi JANGAN beri _CID "PNP0C50" agar hidi2c.sys tidak berebut device.
        // ============================================================
        Device (TSC0)
        {
            Name (_HID, "FTSC5435")
            Name (_UID, 0)
            // Ubah ke 0x0F saat ingin memuat tissot_touch.sys (Stage 1 diag)
            Method (_STA, 0, NotSerialized) { Return (0x00) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x01000000, 0x00300000, ) // TLMM
            })
        }

        // ============================================================
        // 6. BLSP1 I2C3 (khusus jika suatu saat menulis driver QUP v1 MSM8953)
        //    DT: i2c@78b7000, reg 0x600, qup_irq SPI 97 -> GSIV 129 (0x81)
        // ============================================================
        Device (I2C3)
        {
            Name (_HID, "TISS0103")
            Name (_UID, 3)
            Method (_STA, 0, NotSerialized) { Return (0x00) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x078B7000, 0x00000600, )
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, , , ) { 129 }
            })
        }

        // ============================================================
        // 7. Battery & Charger (PM8953 + PMI8940/PMI8950 via SPMI Arbiter v2)
        //    DT: spmi@200f000, periph_irq SPI 190 -> GSIV 222
        //    SMBCHG = SID 2 (0x1000..0x1600), Fuel Gauge = SID 2
        //    Butuh driver WDM/KMDF custom (qcbatt*850 TIDAK kompatibel!)
        // ============================================================
        Device (SPMI)
        {
            Name (_HID, "TISS0200")
            Name (_UID, 0)
            Method (_STA, 0, NotSerialized) { Return (0x00) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0200F000, 0x00001000, ) // core
                Memory32Fixed (ReadWrite, 0x02400000, 0x00800000, ) // chnls
                Memory32Fixed (ReadWrite, 0x02C00000, 0x00800000, ) // obsrvr
                Memory32Fixed (ReadWrite, 0x03800000, 0x00200000, ) // intr
                Memory32Fixed (ReadWrite, 0x0200A000, 0x00002100, ) // cnfg
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, , , ) { 222 }
            })
        }

        Device (BAT0)
        {
            Name (_HID, "PNP0C0A")
            Name (_UID, 0)
            Method (_STA, 0, NotSerialized) { Return (0x00) }
        }

        // ============================================================
        // 8. Wi-Fi (Pronto / WCN3680B) & Bluetooth (Riva via SMD)
        //    DT: pronto@a21b000 (irq SPI 149 -> GSIV 181, pas-id=6, smem-id=422)
        //        wcnss-wlan@0a000000 (tx SPI 145 -> GSIV 177, rx SPI 146 -> GSIV 178)
        //        Reserved FW mem: 0x8E800000 size 0x00700000
        //    qcwlan850 (WCN3990) & qcbtfmuart* (UART) TIDAK kompatibel!
        // ============================================================
        Device (WCN0)
        {
            Name (_HID, "TISS0300")
            Name (_UID, 0)
            Method (_STA, 0, NotSerialized) { Return (0x00) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0A000000, 0x00280000, )
                Memory32Fixed (ReadWrite, 0x0A21B000, 0x00003000, )
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, , , ) { 177, 178, 181 }
            })
        }

        // ============================================================
        // 9. Cellular Modem & SIM (Hexagon Q6v55 MSS)
        //    DT: mss@4080000 (irq SPI 24 -> GSIV 56), rmb 0x04020000/0x40
        // ============================================================
        Device (MDM0)
        {
            Name (_HID, "TISS0400")
            Name (_UID, 0)
            Method (_STA, 0, NotSerialized) { Return (0x00) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x04080000, 0x00000100, )
                Memory32Fixed (ReadWrite, 0x04020000, 0x00000040, )
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive, , , ) { 56 }
            })
        }

        // ============================================================
        // 10. Speaker & Microphone (msm8952-audio-codec)
        //     DT: sound (0x0C051000, 0x0C055000, 0x0C052000)
        // ============================================================
        Device (AUD0)
        {
            Name (_HID, "TISS0500")
            Name (_UID, 0)
            Method (_STA, 0, NotSerialized) { Return (0x00) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0C051000, 0x00001000, )
                Memory32Fixed (ReadWrite, 0x0C052000, 0x00001000, )
                Memory32Fixed (ReadWrite, 0x0C055000, 0x00001000, )
            })
        }

        // ============================================================
        // 11. GPU Adreno 506 (chipid 0x5000600) & Display MDP
        //     DT: kgsl-3d0@1c00000/0x40000 (irq SPI 33 -> GSIV 65)
        //         mdss_mdp@1a00000/0x90000 (irq SPI 72 -> GSIV 104)
        //     qcdx8998 (Adreno 540) & qcdx850 (Adreno 630) TIDAK kompatibel!
        // ============================================================
        Device (GPU0)
        {
            Name (_HID, "TISS0600")
            Name (_UID, 0)
            Method (_STA, 0, NotSerialized) { Return (0x00) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x01C00000, 0x00040000, )
                Memory32Fixed (ReadWrite, 0x01C40000, 0x00010000, ) // SMMU
                Memory32Fixed (ReadWrite, 0x01A00000, 0x00090000, ) // MDP
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, , , ) { 65, 104 }
            })
        }

        // ============================================================
        // 12. Camera (CCI + CSIPHY0/1/2 + ISPIF)
        //     DT: cci@1b0c000/0x4000 (irq SPI 50 -> GSIV 82)
        //         csiphy 0x01B34000 / 0x01B35000 / 0x01B36000
        //         ispif  0x01B31000/0x500
        // ============================================================
        Device (CAM0)
        {
            Name (_HID, "TISS0700")
            Name (_UID, 0)
            Method (_STA, 0, NotSerialized) { Return (0x00) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x01B0C000, 0x00004000, )
                Memory32Fixed (ReadWrite, 0x01B31000, 0x00000500, )
                Memory32Fixed (ReadWrite, 0x01B34000, 0x00001000, )
                Memory32Fixed (ReadWrite, 0x01B35000, 0x00001000, )
                Memory32Fixed (ReadWrite, 0x01B36000, 0x00001000, )
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, , , ) { 82 }
            })
        }
    }
}
