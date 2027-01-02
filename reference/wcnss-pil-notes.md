# WCNSS PIL6 Notes (tissot / MSM8953)

- Target: Xiaomi Mi A1 (tissot), SoC MSM8953, UEFI edk2-msm + WinPE ARM64.
- Subsystem: WCNSS (PAS_ID = 6), firmware files `wcnss.mdt` + `wcnss.b00`..`b12`.
- Target region: `0x8E600000` - `0x8EDFFFFF`.
- SMC IDs tested: PAS_INIT_IMAGE (0x02000201), PAS_MEM_SETUP (0x02000202), PAS_AUTH_AND_RESET (0x02000205).
- Local trees in `src/edk2-msm`: `Platform/Xiaomi/msm8953/`, `Silicon/Qualcomm/msm8953/`, `Platform/RenegadePkg/Library/PlatformBootManagerLib/PlatformBm.c`.

- Verified dump strings: `wcnss.b00` reports `Release 5.01.0 (Build 2003)`; `wcnss.b06` contains WLANBAL/SMDL/DALSYS/CxM symbols.
- Confirmed segment `[01]` (`wcnss.b01`) is `PT_NULL` (`type=0x0`, `paddr=0x8ec57000`), while `PT_LOAD` spans `0x8e600000`..`0x8ec56128`.

- DTSI vs ASL audit: MMIO (0x0A000000/0x280000, 0x0A21B000/0x3000) and GSIVs (145->177, 146->178, 149->181) match.
- Note memory/IRQ drift: DTSI extract lists reserved region 0x8e700000..0x8ee00000 (size 0x700000) vs MDT PT_LOAD 0x8e600000..0x8ec56128; ASL WCN0 uses single Level/ActiveHigh descriptor for all three IRQs.

- Runtime probe (tissotwifi): DriverEntryOk=1, Stage=1, WcnssMapped=1, WcnssBaseLow=0x0a000000, ProntoReg00=0x00000000 (MMIO mapped cleanly; Pronto block unpowered/ungated at probe time).

- Runtime probe Stage 3 (tissotwifi, branch wip/tissot-wifi-probe-stage2 @ c3be8a3): Stage=3, WcnssBaseLow=167772160 (0x0A000000), ProntoBaseLow=169979904 (0x0A21B000), ProntoMapped=1, ProntoReadFault=0 (MMIO split-mapping and SEH guard verified; probe phase closed).

- Memory-map blocker (Tissot.inc): adsp_fw spans 0x8d600000..0x8e7fffff (size 0x01200000), directly overlapping wcnss.mdt PT_LOAD base 0x8e600000..0x8ec56128 while wcnss_fw is carved at 0x8e800000..0x8eefffff (size 0x00700000). Direct PIL/PAS_ID=6 bring-up from Windows ARM64 is blocked without resolving TZ/carveout ownership.

- TWRP DT audit (qcom,pronto@a21b000): compatible=qcom,pil-tz-generic, qcom,pas-id=6, reg=0x0a21b000 (0x3000), memory-region=0x155 (wcnss_fw_region@0 0x8e800000..0x8eefffff), clocks=xo/scm_core_clk/scm_iface_clk/scm_bus_clk/scm_core_clk_src (0x04c4b400), proxy-reg=vdd_pronto_pll (0x14b).
