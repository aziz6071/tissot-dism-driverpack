# WCNSS PIL6 Notes (tissot / MSM8953)

- Target: Xiaomi Mi A1 (tissot), SoC MSM8953, UEFI edk2-msm + WinPE ARM64.
- Subsystem: WCNSS (PAS_ID = 6), firmware files `wcnss.mdt` + `wcnss.b00`..`b12`.
- Target region: `0x8E600000` - `0x8EDFFFFF`.
- SMC IDs tested: PAS_INIT_IMAGE (0x02000201), PAS_MEM_SETUP (0x02000202), PAS_AUTH_AND_RESET (0x02000205).
- Local trees in `src/edk2-msm`: `Platform/Xiaomi/msm8953/`, `Silicon/Qualcomm/msm8953/`, `Platform/RenegadePkg/Library/PlatformBootManagerLib/PlatformBm.c`.
