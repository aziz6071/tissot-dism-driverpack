STATUS: BELUM ADA DRIVER MSM8953
Hardware : Pronto / WCN3680B (wcnss@0x0A000000, pronto@0x0A21B000, PAS 6, SMEM 422, GSIV 177/178/181)
Kebutuhan: PIL firmware loader + SMEM/SMD transport + NDIS miniport driver untuk WCN36xx.
Catatan  : Jangan pakai qcwlan850 (WCN3990 PCIe/SNOC). Alternatif praktis: USB Wi-Fi dongle via OTG.



cd ~/Downloads/ProjectTissot/tissot-uefi/windows/tissot-dism-driverpack

# Sign file driver (.sys)
osslsigncode sign \
  -pkcs12 certs/tissot_test.pfx \
  -pass tissot123 \
  -n "Tissot WCN3680B Wi-Fi Probe Driver" \
  -h sha256 \
  -in drivers/03-wifi-wcn36xx/tissot_wifi_wcn36xx.sys \
  -out drivers/03-wifi-wcn36xx/tissot_wifi_wcn36xx_signed.sys
mv drivers/03-wifi-wcn36xx/tissot_wifi_wcn36xx_signed.sys drivers/03-wifi-wcn36xx/tissot_wifi_wcn36xx.sys

# Sign file catalog (.cat) jika ada
if [ -f drivers/03-wifi-wcn36xx/tissot_wifi_wcn36xx.cat ]; then
  osslsigncode sign \
    -pkcs12 certs/tissot_test.pfx \
    -pass tissot123 \
    -n "Tissot WCN3680B Wi-Fi Probe Catalog" \
    -h sha256 \
    -in drivers/03-wifi-wcn36xx/tissot_wifi_wcn36xx.cat \
    -out drivers/03-wifi-wcn36xx/tissot_wifi_wcn36xx_signed.cat
  mv drivers/03-wifi-wcn36xx/tissot_wifi_wcn36xx_signed.cat drivers/03-wifi-wcn36xx/tissot_wifi_wcn36xx.cat
fi
