# Xiaomi Mi A1 (`tissot` / MSM8953) — Paket Driver Windows 10/11 ARM64 (DISM)

Panduan ini berisi:
1. Status nyata & ketersediaan driver untuk setiap perangkat di `tissot` (MSM8953 / Snapdragon 625).
2. Alasan teknis kenapa driver di `Referensi\WOA-Drivers-main` (MSM8998 / SDM845) **tidak bisa dipakai langsung**.
3. Cara agar Windows **mendeteksi perangkat** melalui ACPI DSDT dengan aman (tanpa memicu BSOD / hang).
4. Cara menginstal paket driver menggunakan **DISM** (offline partisi, offline WIM, atau online PnPUtil).

---

## 1. Status Nyata Setiap Hardware di Project Ini

| Hardware | Chip / Alamat DT (`tissot.decompiled.dts` / `msm8953.dtsi`) | Driver Windows ARM64 di Repo | Status & Jalan Realistis |
|---|---|---|---|
| **eMMC internal (`SDC1`)** | `0x07824900/0x500`, SPI `123` → GSIV `155` | Inbox `sdbus.sys` / `sdstor.sys` | **Didukung** via `QCOM24BF` + `PNP0D40`. |
| **USB OTG Host (`USB0`)** | `dwc3@0x07000000`, SPI `140` → GSIV `172` | Inbox `usbxhci.sys` / `usbhub3.sys` / `usbstor.sys` / `usbaudio.sys` | **Didukung** via `PNP0D10`. |
| **MicroSD / SD Card (`SDC2`)** | `0x07864900/0x500`, `core 0x07864000/0x800`, SPI `125` → GSIV `157`, `pwr_irq` SPI `221` → GSIV `253`, CD `GPIO133`, `L11` 2.95V | Inbox `sdbus.sys` | **Siap secara ACPI** (`QCOM24BF` + `PNP0D40`), tetapi aktifkan `_STA = 0x0F` **setelah** UEFI menyalakan regulator `PM8953 L11` (2.95V) & clock `GCC_SDCC2`. |
| **Touchscreen (`FT5435`)** | I2C3 `0x078B7000`, addr **`0x38`**, SCL `GPIO10`, SDA `GPIO11`, RST `GPIO64`, INT `GPIO65` | `drivers\01-touch-ft5435\tissot_touch.{inf,sys,cat}` (ARM64, test-signed `tissot_test.cer`) | **Terbundle (Stage 1 diagnostic WDM)** dari commit `c9a7cae`. Membaca/probe FT5435 via bit-bang I2C & menulis hasil ke registry `HKLM\SYSTEM\CurrentControlSet\Services\tissottouch\Diag`. **Belum Stage 2 HID multitouch (VHF)**. |
| **Battery & Charger** | SPMI `0x0200F000`, GSIV `222`; PMI8940/PMI8950 `SID 2` (`SMBCHG` + `FG`) | **BELUM ADA** | Qualcomm tidak merilis driver MSM8953. Perlu driver custom Battery Miniclass (SPMI Arbiter v2) + node `PNP0C0A`. |
| **Wi-Fi** | Pronto/WCN3680B `0x0A000000`, `pronto@0x0A21B000` (PAS 6, SMEM 422), GSIV `177`/`178`/`181` | **BELUM ADA** | `qcwlan850` di `WOA-Drivers-main` adalah **WCN3990 (PCIe/SNOC)** — tidak kompatibel. Solusi sementara: **USB Wi-Fi dongle** lewat OTG. |
| **Bluetooth** | Riva via **SMD** (`smdtty-apps-riva-bt-cmd`/`acl`) | **BELUM ADA** | `qcbtfmuart850`/`8998` adalah UART HCI — tidak kompatibel. Solusi sementara: **USB BT dongle** lewat OTG. |
| **SIM Card / Modem** | `qcom,mss@0x04080000`, `rmb 0x04020000`, GSIV `56`, `modem.img` | **BELUM ADA** | Butuh PIL loader + SMEM/SMD/QMI + driver WWAN khusus MSM8953. |
| **Speaker & Microphone** | `msm8952-audio-codec` (`0x0C051000`/`0x0C052000`/`0x0C055000`) | **BELUM ADA** | `qcaud*850` hanya untuk SDM845/WCD934x. Solusi sementara: **USB Audio / DAC headset** (`usbaudio.sys` inbox). |
| **GPU / VGA Adreno 506** | `kgsl-3d0@0x01C00000`, `chipid 0x5000600`, GSIV `65`; MDP `0x01A00000`, GSIV `104` | **BELUM ADA** | `qcdx8998` = Adreno **540**, `qcdx850` = Adreno **630** — microcode/SMMU berbeda. Saat ini memakai inbox `BasicDisplay.sys` + `BasicRender.sys`. |
| **Camera** | CCI `0x01B0C000` (GSIV `82`), `CSIPHY0/1/2` (`0x01B34000`–`0x01B36000`), `ISPIF` `0x01B31000` | **BELUM ADA** | `qccam*850` hanya untuk SDM845 Spectra 280. |

---

## 2. Masalah Penting di DSDT Saat Ini (`out/boot.img` build `Jan 1 11:10`)

Saat audit file `src/edk2-msm/Silicon/Qualcomm/msm8953/AcpiTables/DSDT/`:
- **`dsdt_common.asl`**: `Include("pep_lpi.asl")` ter-comment sehingga **`CPU0..CPU7` (`ACPI0007`) hilang** dari `out/boot.img`. Aktifkan kembali agar cocok dengan `MADT` dan tidak mengganggu boot Windows.
- **`io_buses.asl`**:
  - `TPD0` memakai alamat I2C **`0x004B`** padahal FT5435 di DTS adalah **`0x0038`**.
  - `TPD0` menyertakan `_CID "PNP0C50"` sehingga Windows `hidi2c.sys` akan berebut memuatnya (padahal `tissot_touch.sys` adalah bit-bang I2C langsung ke TLMM tanpa HID-over-I2C).
  - `I2C1` (`QCOM001F`) adalah ID driver **MSM8998** (`qci2c8998`), dan `GPIO` (`QCOM0217`) adalah ID driver **SDM845** (`qcgpio850`).
- Template ACPI bersih berbasis DTS tersedia di `acpi-templates\tissot_devices_roadmap.asl`.

---

## 3. Daftar Driver yang Diblokir Otomatis (`Install-Drivers-DISM.ps1`)

Skrip menolak otomatis driver berikut karena terbukti hang/BSOD atau salah arsitektur SoC:
- `qcpep*` → BSOD `SYSTEM_THREAD_EXCEPTION_NOT_HANDLED`
- `FocalTechTouch*` (`FTTS8719`) → hang sebelum logo Windows
- `qci2c850` / `qci2c8998` / `qcgpio850` / `qcgpio8998` → GENI / beda register BLSP MSM8953
- `qcdx850` / `qcdx8998` → Adreno 630/540 (bukan Adreno 506)
- `qcwlan850` → WCN3990 (bukan WCN3680B/Pronto)
- `qcbtfmuart*` → UART BT (bukan Riva SMD)
- `qcaud*850` / `qccam*850` / `qcbatt*850` / `qcfgbcl850` / `qcspmi*` / `qcpmic*` → khusus SDM845/MSM8998

---

## 4. Cara Install dengan DISM

### A. Cara Cepat (Menu Interaktif)
Klik kanan **`Install-Drivers-DISM.cmd`** → **Run as administrator**, lalu pilih mode:
- **Mode 1**: Offline ke partisi Windows (mis. `W:\`) + aktifkan `testsigning` & `bootlog` di ESP (`S:\`)
- **Mode 2**: Online di Windows ARM64 yang sudah berjalan (+ import `certs\tissot_test.cer`)
- **Mode 3**: Offline ke file `boot.wim` / `install.wim`
- **Mode 4**: Dry-Run (simulasi tanpa mengubah sistem)

### B. Perintah DISM Manual (Command Prompt Administrator)

**1. Inject ke partisi Windows offline (`W:\`):**
```cmd
dism /Image:W:\ /Add-Driver /Driver:drivers\01-touch-ft5435\tissot_touch.inf /ForceUnsigned
dism /Image:W:\ /Get-Drivers
```

**2. Inject ke `boot.wim` (WinPE):**
```cmd
mkdir C:\wim-mount
dism /Mount-Wim /WimFile:D:\sources\boot.wim /Index:2 /MountDir:C:\wim-mount
dism /Image:C:\wim-mount /Add-Driver /Driver:drivers\01-touch-ft5435\tissot_touch.inf /ForceUnsigned
dism /Unmount-Wim /MountDir:C:\wim-mount /Commit
```

**3. Aktifkan Test Signing & Boot Log di partisi ESP (`S:\`):**
```cmd
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} nointegritychecks on
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} bootlog Yes
```

**4. Import sertifikat (jika menjalankan di Windows online):**
```cmd
certutil -addstore -f Root certs\tissot_test.cer
certutil -addstore -f TrustedPublisher certs\tissot_test.cer
pnputil /add-driver drivers\01-touch-ft5435\tissot_touch.inf /install
```

**5. Cek hasil deteksi perangkat & probe touchscreen:**
Jalankan `Check-Devices.cmd` di dalam Windows (hasil tersimpan di `tissot-device-report.txt`).
