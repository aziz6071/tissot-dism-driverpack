STATUS: BELUM ADA DRIVER MSM8953
Hardware : PM8953 + PMI8940/PMI8950 (SPMI 0x0200F000, GSIV 222, SID 2 SMBCHG & Fuel Gauge)
Kebutuhan: Driver WDM/KMDF Battery Miniclass custom + ACPI PNP0C0A (TISS0200).
Catatan  : Jangan pakai qcbattmngr850 / qcbattminiclass850 / qcfgbcl850 (SDM845/PM845).


# Sign file driver (.sys)
osslsigncode sign \
  -pkcs12 certs/tissot_test.pfx \
  -pass tissot123 \
  -n "Tissot Battery SPMI Driver" \
  -h sha256 \
  -in drivers/02-battery-charger/tissot_batt_spmi.sys \
  -out drivers/02-battery-charger/tissot_batt_spmi_signed.sys
mv drivers/02-battery-charger/tissot_batt_spmi_signed.sys drivers/02-battery-charger/tissot_batt_spmi.sys

# Sign file catalog (.cat) jika ada
if [ -f drivers/02-battery-charger/tissot_batt_spmi.cat ]; then
  osslsigncode sign \
    -pkcs12 certs/tissot_test.pfx \
    -pass tissot123 \
    -n "Tissot Battery SPMI Catalog" \
    -h sha256 \
    -in drivers/02-battery-charger/tissot_batt_spmi.cat \
    -out drivers/02-battery-charger/tissot_batt_spmi_signed.cat
  mv drivers/02-battery-charger/tissot_batt_spmi_signed.cat drivers/02-battery-charger/tissot_batt_spmi.cat
fi
