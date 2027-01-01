/*++
 * tissot_batt_spmi.c - Stage 3.4
 * Port 1:1 dari TissotBootApp.c & Msm8953HwLib.c (edk2-msm)
 * - Deteksi Charger & OTG penuh (PMI8950 0x100E/0x1242/0x1310)
 * - Pembacaan SOC 4-tahap + cache LastValidSoc/LastValidMv (anti ikon 'X')
 * - Event-driven BatteryClassStatusNotify() via KTIMER/KDPC/PIO_WORKITEM (500ms)
 *   agar status Charging/Discharging langsung berubah saat kabel dicolok/dicabut
 --*/

#include <ntddk.h>
#include <batclass.h>

#define SPMI_CORE_PA           0x0200F000UL
#define SPMI_CORE_SIZE         0x00001000UL
#define SPMI_CHNLS_PA          0x02400000UL
#define SPMI_CHNLS_SIZE        0x00800000UL
#define SPMI_OBSRVR_PA         0x02C00000UL
#define SPMI_OBSRVR_SIZE       0x00800000UL

#define SPMI_MAX_APID          256U
#define SPMI_REG_CHNL(n)       (0x800U + 4U * (n))
#define SPMI_CMD_OFF           0x00U
#define SPMI_STATUS_OFF        0x08U
#define SPMI_WDATA0_OFF        0x10U
#define SPMI_RDATA0_OFF        0x18U
#define SPMI_OP_EXT_WRITEL     0U
#define SPMI_OP_EXT_READL      1U
#define SPMI_STATUS_DONE       (1U << 0)
#define SPMI_STATUS_ERR_MASK   ((1U << 1) | (1U << 2) | (1U << 3))

#define PM8953_SID             0U
#define PMI_SID                2U

/* PM8953 Type-C */
#define TYPEC_DFP_STATUS_REG   0xBF09U
#define TYPEC_VALID_DFP_MASK   0x70U
#define TYPEC_INT_RT_STS_REG   0xBF10U
#define TYPEC_UFP_DETECT_BIT   (1U << 0)
#define TYPEC_DFP_DETECT_BIT   (1U << 1)

/* PMI8950/8940 SMBCHG */
#define SMBCHG_CHGR_STS_REG    0x100EU
#define SMBCHG_CHGR_TYPE_MASK  0x0EU
#define SMBCHG_CMD_CHG_REG     0x1242U
#define SMBCHG_OTG_EN_BIT      (1U << 0)
#define SMBCHG_CHG_DIS_BIT     (1U << 1) /* active-low */
#define SMBCHG_USB_INT_RT_STS  0x1310U
#define SMBCHG_USBIN_UV_BIT    (1U << 0)
#define SMBCHG_USBIN_OV_BIT    (1U << 1)
#define SMBCHG_USBIN_SRC_BIT   (1U << 2)
#define SMBCHG_CMD_IL_REG      0x1340U
#define SMBCHG_USBIN_SUSP_BIT  (1U << 4)

/* FG */
#define FG_SOC_MONOTONIC_REG   0x4009U
#define FG_SOC_INT_RT_STS      0x4010U
#define FG_BATT_INT_RT_STS     0x4110U

#define TISSOT_BATT_TAG        1U
#define DESIGN_CAPACITY_MWH    11400U
#define DESIGN_VOLTAGE_MV      3800U
#define POLL_INTERVAL_MS       500L

typedef struct _TISSOT_BATT_EXT {
    PVOID ClassHandle;
    PDEVICE_OBJECT SelfDevice;
    PDEVICE_OBJECT LowerDevice;
    PUCHAR CoreVa;
    PUCHAR ChnlsVa;
    PUCHAR ObsrvrVa;
    USHORT PpidMap[SPMI_MAX_APID];
    BOOLEAN Scanned;
    ULONG BatteryTag;
    ULONG LastValidSoc;
    ULONG LastValidMv;
    BOOLEAN HaveValidSoc;
    /* Event-driven notify state */
    KTIMER PollTimer;
    KDPC PollDpc;
    PIO_WORKITEM PollWorkItem;
    volatile LONG WorkQueued;
    volatile LONG Stopping;
    BOOLEAN LastCharging;
    ULONG LastNotifiedSoc;
    BOOLEAN HaveLastState;
    KSPIN_LOCK SpmiLock;
} TISSOT_BATT_EXT, *PTISSOT_BATT_EXT;

static TISSOT_BATT_EXT g_Ctx;

static VOID
SpmiScanApids(_Inout_ PTISSOT_BATT_EXT Ctx)
{
    ULONG i;
    if (Ctx->Scanned || Ctx->CoreVa == NULL) {
        return;
    }
    for (i = 0; i < SPMI_MAX_APID; i++) {
        ULONG reg = READ_REGISTER_ULONG((PULONG)(Ctx->CoreVa + SPMI_REG_CHNL(i)));
        Ctx->PpidMap[i] = (USHORT)((reg >> 8) & 0xFFFU);
    }
    Ctx->Scanned = TRUE;
}

static ULONG
SpmiFindApid(_Inout_ PTISSOT_BATT_EXT Ctx, _In_ UCHAR Sid, _In_ USHORT Addr)
{
    USHORT targetPpid = (USHORT)(((Sid & 0xFU) << 8) | ((Addr >> 8) & 0xFFU));
    ULONG apid;
    SpmiScanApids(Ctx);
    for (apid = 0; apid < SPMI_MAX_APID; apid++) {
        if (Ctx->PpidMap[apid] == targetPpid) {
            return apid;
        }
    }
    return SPMI_MAX_APID;
}

static NTSTATUS
SpmiReadByte(_Inout_ PTISSOT_BATT_EXT Ctx, _In_ UCHAR Sid, _In_ USHORT Addr, _Out_ PUCHAR OutVal)
{
    ULONG apid, cmd, t;
    PUCHAR chBase;
    NTSTATUS status = STATUS_IO_TIMEOUT;

    if (OutVal == NULL || Ctx->ObsrvrVa == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    apid = SpmiFindApid(Ctx, Sid, Addr);
    if (apid >= SPMI_MAX_APID) {
            return STATUS_NOT_FOUND;
    }

    chBase = Ctx->ObsrvrVa + (0x8000UL * apid);
    cmd = (SPMI_OP_EXT_READL << 27) | (((ULONG)Addr & 0xFFU) << 4);
    WRITE_REGISTER_ULONG((PULONG)(chBase + SPMI_CMD_OFF), cmd);

    for (t = 0; t < 300; t++) {
        ULONG st = READ_REGISTER_ULONG((PULONG)(chBase + SPMI_STATUS_OFF));
        if ((st & SPMI_STATUS_DONE) != 0) {
            if ((st & SPMI_STATUS_ERR_MASK) != 0) {
                status = STATUS_IO_DEVICE_ERROR;
            } else {
                *OutVal = (UCHAR)(READ_REGISTER_ULONG((PULONG)(chBase + SPMI_RDATA0_OFF)) & 0xFFU);
                status = STATUS_SUCCESS;
            }
            break;
        }
        KeStallExecutionProcessor(2);
    }
    return status;
}

static NTSTATUS
SpmiWriteByte(_Inout_ PTISSOT_BATT_EXT Ctx, _In_ UCHAR Sid, _In_ USHORT Addr, _In_ UCHAR Val)
{
    ULONG apid, cmd, t;
    PUCHAR chBase;
    NTSTATUS status = STATUS_IO_TIMEOUT;

    if (Ctx->ChnlsVa == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    apid = SpmiFindApid(Ctx, Sid, Addr);
    if (apid >= SPMI_MAX_APID) {
            return STATUS_NOT_FOUND;
    }

    chBase = Ctx->ChnlsVa + (0x8000UL * apid);
    WRITE_REGISTER_ULONG((PULONG)(chBase + SPMI_WDATA0_OFF), (ULONG)Val);
    cmd = (SPMI_OP_EXT_WRITEL << 27) | (((ULONG)Addr & 0xFFU) << 4);
    WRITE_REGISTER_ULONG((PULONG)(chBase + SPMI_CMD_OFF), cmd);

    for (t = 0; t < 300; t++) {
        ULONG st = READ_REGISTER_ULONG((PULONG)(chBase + SPMI_STATUS_OFF));
        if ((st & SPMI_STATUS_DONE) != 0) {
            status = ((st & SPMI_STATUS_ERR_MASK) != 0) ? STATUS_IO_DEVICE_ERROR : STATUS_SUCCESS;
            break;
        }
        KeStallExecutionProcessor(2);
    }
    return status;
}

static BOOLEAN
DecodeVmBmsSoc(_In_ UCHAR Raw, _Out_ PULONG OutSoc)
{
    ULONG shifted;
    if (Raw == 0x00U || Raw == 0xFFU || OutSoc == NULL) {
        return FALSE;
    }
    shifted = ((ULONG)(Raw & 0xFEU)) >> 1;
    if (shifted == 0U) {
        return FALSE;
    }
    *OutSoc = shifted - 1U;
    return (*OutSoc <= 100U);
}

static ULONG
EstimateSocFromMv(_In_ ULONG Mv)
{
    const ULONG minMv = 3300U;
    const ULONG maxMv = 4350U;
    if (Mv <= minMv) return 0U;
    if (Mv >= maxMv) return 100U;
    return ((Mv - minMv) * 100U) / (maxMv - minMv);
}

static BOOLEAN
TissotReadBatteryTelemetry(_Inout_ PTISSOT_BATT_EXT Ctx, _Out_ PULONG OutSocPct, _Out_ PULONG OutMv)
{
    static const USHORT BmsBases[] = { 0x4000U, 0x4100U, 0x4200U, 0x4300U, 0x4400U };
    static const USHORT SocRegs[] = {
        0x4009U, 0x4109U, 0x4209U, 0x4309U, 0x4409U,
        0x400AU, 0x410AU, 0x440AU,
        0x400BU, 0x410BU, 0x440BU
    };
    static const USHORT OcvOffs[] = { 0xB1U, 0x6AU };
    UCHAR raw = 0;
    ULONG soc = 0xFFU;
    ULONG mv = DESIGN_VOLTAGE_MV;
    ULONG i, b, o;

    /* 0. PMI8950 SID 2 reg 0x4009 (selaras TissotBootApp.c: 1..100 langsung, >100 skala /255) */
    if (NT_SUCCESS(SpmiReadByte(Ctx, PMI_SID, FG_SOC_MONOTONIC_REG, &raw)) && raw > 0U && raw < 0xFFU) {
        soc = (raw <= 100U) ? (ULONG)raw : (((ULONG)raw * 100U) / 255U);
    }

    /* 1. Cek register SOC langsung PMI8950 (nilai 1..100) */
    if (soc == 0xFFU) {
        for (i = 0; i < (sizeof(SocRegs) / sizeof(SocRegs[0])); i++) {
            raw = 0;
            if (NT_SUCCESS(SpmiReadByte(Ctx, PMI_SID, SocRegs[i], &raw)) && raw > 0U && raw <= 100U) {
                soc = (ULONG)raw;
                break;
            }
        }
    }

    /* 1b. FG_BATT_SOC monotonic raw (0x4000..0x4400 + 0x09) */
    if (soc == 0xFFU) {
        for (b = 0; b < (sizeof(BmsBases) / sizeof(BmsBases[0])); b++) {
            raw = 0;
            if (NT_SUCCESS(SpmiReadByte(Ctx, PMI_SID, (USHORT)(BmsBases[b] + 0x09U), &raw)) && raw > 0U && raw < 0xFFU) {
                ULONG calc = ((ULONG)raw * 100U) / 255U;
                if (calc > 0U && calc <= 100U) {
                    soc = calc;
                    break;
                }
            }
        }
    }

    /* 2. Fallback dekode BMS_SOC_REG (base + 0xB0) */
    if (soc == 0xFFU) {
        for (b = 0; b < (sizeof(BmsBases) / sizeof(BmsBases[0])); b++) {
            raw = 0;
            if (NT_SUCCESS(SpmiReadByte(Ctx, PMI_SID, (USHORT)(BmsBases[b] + 0xB0U), &raw)) &&
                DecodeVmBmsSoc(raw, &soc)) {
                break;
            }
        }
    }

    /* 3. Baca OCV 16-bit (base + 0xB1/0xB2 atau 0x6A/0x6B) */
    for (b = 0; b < (sizeof(BmsBases) / sizeof(BmsBases[0])); b++) {
        for (o = 0; o < (sizeof(OcvOffs) / sizeof(OcvOffs[0])); o++) {
            UCHAR lo = 0, hi = 0;
            if (NT_SUCCESS(SpmiReadByte(Ctx, PMI_SID, (USHORT)(BmsBases[b] + OcvOffs[o]), &lo)) &&
                NT_SUCCESS(SpmiReadByte(Ctx, PMI_SID, (USHORT)(BmsBases[b] + OcvOffs[o] + 1U), &hi))) {
                ULONG raw16 = (((ULONG)hi << 8) | (ULONG)lo);
                if (raw16 >= 3000U && raw16 <= 4500U) {
                    mv = raw16;
                    if (soc == 0xFFU) {
                        soc = EstimateSocFromMv(raw16);
                    }
                    goto done;
                }
            }
        }
    }

done:
    if (soc <= 100U) {
        Ctx->LastValidSoc = soc;
        Ctx->LastValidMv = mv;
        Ctx->HaveValidSoc = TRUE;
        if (OutMv != NULL) *OutMv = mv;
        *OutSocPct = soc;
        return TRUE;
    }
    if (Ctx->HaveValidSoc) {
        if (OutMv != NULL) *OutMv = Ctx->LastValidMv;
        *OutSocPct = Ctx->LastValidSoc;
        return TRUE;
    }
    if (OutMv != NULL) *OutMv = mv;
    return FALSE;
}

static BOOLEAN
TissotIsChargingNow(_Inout_ PTISSOT_BATT_EXT Ctx)
{
    UCHAR chgr = 0xFF, cmdChg = 0xFF, usbRt = 0xFF;
    BOOLEAN otgBoost, chargerPresent, chgActive, hasUvOv;

    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CHGR_STS_REG, &chgr);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CMD_CHG_REG, &cmdChg);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_USB_INT_RT_STS, &usbRt);

    otgBoost = (cmdChg != 0xFFU) && ((cmdChg & SMBCHG_OTG_EN_BIT) != 0U);
    chargerPresent = (!otgBoost && (usbRt != 0xFFU) && ((usbRt & SMBCHG_USBIN_SRC_BIT) != 0U));
    if (!chargerPresent) {
        return FALSE;
    }

    chgActive = (chgr != 0xFFU) && ((chgr & SMBCHG_CHGR_TYPE_MASK) != 0U);
    hasUvOv   = (usbRt != 0xFFU) && ((usbRt & (SMBCHG_USBIN_UV_BIT | SMBCHG_USBIN_OV_BIT)) != 0U);

    return (!hasUvOv && chgActive);
}

static VOID
WriteDiagDword(_In_ PUNICODE_STRING RegPath, _In_ PCWSTR Name, _In_ ULONG Value)
{
    OBJECT_ATTRIBUTES oa;
    HANDLE hKey = NULL;
    UNICODE_STRING valName;

    if (RegPath == NULL) return;
    InitializeObjectAttributes(&oa, RegPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwCreateKey(&hKey, KEY_WRITE, &oa, 0, NULL, 0, NULL))) {
        RtlInitUnicodeString(&valName, Name);
        ZwSetValueKey(hKey, &valName, 0, REG_DWORD, &Value, sizeof(Value));
        ZwFlushKey(hKey);
        ZwClose(hKey);
    }
}

static VOID
TissotSyncCharger(_Inout_ PTISSOT_BATT_EXT Ctx, _In_opt_ PUNICODE_STRING RegPath)
{
    UCHAR chgr = 0xFF, cmdChg = 0xFF, usbRt = 0xFF, cmdIl = 0xFF, typecRt = 0xFF;
    UCHAR fgSoc = 0xFF, fgBatt = 0xFF;
    ULONG socPct = 0xFF, mv = DESIGN_VOLTAGE_MV;

    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CHGR_STS_REG, &chgr);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CMD_CHG_REG, &cmdChg);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_USB_INT_RT_STS, &usbRt);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CMD_IL_REG, &cmdIl);
    (VOID)SpmiReadByte(Ctx, PM8953_SID, TYPEC_INT_RT_STS_REG, &typecRt);

    if (RegPath != NULL) {
        ULONG before = ((ULONG)chgr << 24) | ((ULONG)cmdChg << 16) | ((ULONG)usbRt << 8) | cmdIl;
        WriteDiagDword(RegPath, L"SmbChgBefore", before);
        WriteDiagDword(RegPath, L"TypecRtSts", (ULONG)typecRt);
    }

    if ((usbRt & SMBCHG_USBIN_SRC_BIT) != 0) {
        UCHAR newIl  = (UCHAR)(cmdIl  & ~SMBCHG_USBIN_SUSP_BIT);
        UCHAR newChg = (UCHAR)(cmdChg & ~(SMBCHG_OTG_EN_BIT | SMBCHG_CHG_DIS_BIT));
        (VOID)SpmiWriteByte(Ctx, PMI_SID, SMBCHG_CMD_IL_REG, newIl);
        (VOID)SpmiWriteByte(Ctx, PMI_SID, SMBCHG_CMD_CHG_REG, newChg);
    }

    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CHGR_STS_REG, &chgr);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CMD_CHG_REG, &cmdChg);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CMD_IL_REG, &cmdIl);
    (VOID)SpmiReadByte(Ctx, PMI_SID, FG_SOC_INT_RT_STS, &fgSoc);
    (VOID)SpmiReadByte(Ctx, PMI_SID, FG_BATT_INT_RT_STS, &fgBatt);
    (VOID)TissotReadBatteryTelemetry(Ctx, &socPct, &mv);

    if (RegPath != NULL) {
        ULONG after = ((ULONG)chgr << 24) | ((ULONG)cmdChg << 16) | ((ULONG)usbRt << 8) | cmdIl;
        WriteDiagDword(RegPath, L"SmbChgAfter", after);
        WriteDiagDword(RegPath, L"FgRtPacked", ((ULONG)fgSoc << 8) | fgBatt);
        WriteDiagDword(RegPath, L"LastSocPct", socPct);
        WriteDiagDword(RegPath, L"LastBattMv", mv);
    }
}

/* --- Event-driven 500ms Polling & BatteryClassStatusNotify --- */

static VOID
TissotAutoUpdateUsbRole(_Inout_ PTISSOT_BATT_EXT Ctx)
{
    UCHAR usbRt = 0xFF, cmdChg = 0xFF, cmdIl = 0xFF, typecRt = 0xFF, typecDfp = 0xFF;
    BOOLEAN chargerPresent, otgCablePresent, otgOn, chgDis, usbSusp;

    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_USB_INT_RT_STS, &usbRt);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CMD_CHG_REG, &cmdChg);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CMD_IL_REG, &cmdIl);
    (VOID)SpmiReadByte(Ctx, PM8953_SID, TYPEC_INT_RT_STS_REG, &typecRt);
    (VOID)SpmiReadByte(Ctx, PM8953_SID, TYPEC_DFP_STATUS_REG, &typecDfp);

    if (cmdChg == 0xFFU || usbRt == 0xFFU) {
        return;
    }

    otgOn   = ((cmdChg & SMBCHG_OTG_EN_BIT) != 0U);
    chgDis  = ((cmdChg & SMBCHG_CHG_DIS_BIT) != 0U);
    usbSusp = (cmdIl != 0xFFU) && ((cmdIl & SMBCHG_USBIN_SUSP_BIT) != 0U);

    chargerPresent = (!otgOn && ((usbRt & SMBCHG_USBIN_SRC_BIT) != 0U));
    otgCablePresent =
        !chargerPresent &&
        (typecRt != 0xFFU) &&
        (((typecRt & TYPEC_DFP_DETECT_BIT) != 0U) ||
         ((typecDfp != 0xFFU) && ((typecDfp & TYPEC_VALID_DFP_MASK) != 0U))) &&
        ((typecRt & TYPEC_UFP_DETECT_BIT) == 0U);

    if (chargerPresent) {
        if (otgOn || chgDis) {
            (VOID)SpmiWriteByte(Ctx, PMI_SID, SMBCHG_CMD_CHG_REG,
                                (UCHAR)(cmdChg & ~(SMBCHG_OTG_EN_BIT | SMBCHG_CHG_DIS_BIT)));
        }
        if (usbSusp) {
            (VOID)SpmiWriteByte(Ctx, PMI_SID, SMBCHG_CMD_IL_REG,
                                (UCHAR)(cmdIl & ~SMBCHG_USBIN_SUSP_BIT));
        }
    } else if (otgCablePresent) {
        if (!otgOn) {
            (VOID)SpmiWriteByte(Ctx, PMI_SID, SMBCHG_CMD_CHG_REG,
                                (UCHAR)((cmdChg & ~SMBCHG_CHG_DIS_BIT) | SMBCHG_OTG_EN_BIT));
        }
    } else {
        if (otgOn) {
            (VOID)SpmiWriteByte(Ctx, PMI_SID, SMBCHG_CMD_CHG_REG,
                                (UCHAR)(cmdChg & ~SMBCHG_OTG_EN_BIT));
        }
    }
}

static VOID
TissotPollWorkRoutine(_In_ PDEVICE_OBJECT DeviceObject, _In_opt_ PVOID Context)
{
    PTISSOT_BATT_EXT ctx = (PTISSOT_BATT_EXT)Context;
    BOOLEAN charging;
    ULONG socPct = 0xFFU, mv = DESIGN_VOLTAGE_MV;
    UNREFERENCED_PARAMETER(DeviceObject);

    if (ctx != NULL && InterlockedCompareExchange(&ctx->Stopping, 0, 0) == 0 && ctx->ClassHandle != NULL) {
        TissotAutoUpdateUsbRole(ctx);
        charging = TissotIsChargingNow(ctx);
        (VOID)TissotReadBatteryTelemetry(ctx, &socPct, &mv);

        if (!ctx->HaveLastState || charging != ctx->LastCharging ||
            (socPct > 0U && socPct <= 100U && socPct != ctx->LastNotifiedSoc)) {
            ctx->HaveLastState = TRUE;
            ctx->LastCharging = charging;
            if (socPct <= 100U) {
                ctx->LastNotifiedSoc = socPct;
            }
            (VOID)BatteryClassStatusNotify(ctx->ClassHandle);
        }
    }

    if (ctx != NULL) {
        InterlockedExchange(&ctx->WorkQueued, 0);
    }
}

static VOID
TissotPollDpcRoutine(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID DeferredContext,
    _In_opt_ PVOID SystemArgument1,
    _In_opt_ PVOID SystemArgument2
)
{
    PTISSOT_BATT_EXT ctx = (PTISSOT_BATT_EXT)DeferredContext;
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);

    if (ctx != NULL &&
        InterlockedCompareExchange(&ctx->Stopping, 0, 0) == 0 &&
        ctx->PollWorkItem != NULL &&
        InterlockedCompareExchange(&ctx->WorkQueued, 1, 0) == 0) {
        IoQueueWorkItem(ctx->PollWorkItem, TissotPollWorkRoutine, DelayedWorkQueue, ctx);
    }
}

/* --- Battery Class Miniport Callbacks --- */

static NTSTATUS
TissotQueryTag(_In_ PVOID Context, _Out_ PULONG BatteryTag)
{
    PTISSOT_BATT_EXT ctx = (PTISSOT_BATT_EXT)Context;
    if (ctx == NULL || BatteryTag == NULL) return STATUS_INVALID_PARAMETER;
    *BatteryTag = ctx->BatteryTag;
    return STATUS_SUCCESS;
}

static NTSTATUS
TissotQueryInformation(
    _In_ PVOID Context,
    _In_ ULONG BatteryTag,
    _In_ BATTERY_QUERY_INFORMATION_LEVEL Level,
    _In_ LONG AtRate,
    _Out_writes_bytes_(BufferLength) PVOID Buffer,
    _In_ ULONG BufferLength,
    _Out_ PULONG ReturnedLength
)
{
    PTISSOT_BATT_EXT ctx = (PTISSOT_BATT_EXT)Context;
    UNREFERENCED_PARAMETER(AtRate);

    if (BatteryTag != ctx->BatteryTag || ReturnedLength == NULL) return STATUS_NO_SUCH_DEVICE;

    switch (Level) {
    case BatteryInformation:
        if (BufferLength < sizeof(BATTERY_INFORMATION)) return STATUS_BUFFER_TOO_SMALL;
        {
            PBATTERY_INFORMATION info = (PBATTERY_INFORMATION)Buffer;
            RtlZeroMemory(info, sizeof(*info));
            info->Capabilities = BATTERY_SYSTEM_BATTERY;
            info->Technology = 1;
            info->Chemistry[0] = 'L'; info->Chemistry[1] = 'I';
            info->Chemistry[2] = 'O'; info->Chemistry[3] = 'N';
            info->DesignedCapacity = DESIGN_CAPACITY_MWH;
            info->FullChargedCapacity = DESIGN_CAPACITY_MWH;
            info->DefaultAlert1 = 340;
            info->DefaultAlert2 = 1140;
            *ReturnedLength = sizeof(*info);
        }
        return STATUS_SUCCESS;

    case BatteryGranularityInformation:
        if (BufferLength < sizeof(BATTERY_REPORTING_SCALE)) return STATUS_BUFFER_TOO_SMALL;
        {
            PBATTERY_REPORTING_SCALE scale = (PBATTERY_REPORTING_SCALE)Buffer;
            scale->Granularity = 1;
            scale->Capacity = DESIGN_CAPACITY_MWH;
            *ReturnedLength = sizeof(*scale);
        }
        return STATUS_SUCCESS;

    case BatteryEstimatedTime:
        if (BufferLength < sizeof(ULONG)) return STATUS_BUFFER_TOO_SMALL;
        *(PULONG)Buffer = BATTERY_UNKNOWN_TIME;
        *ReturnedLength = sizeof(ULONG);
        return STATUS_SUCCESS;

    case BatteryDeviceName:
        if (BufferLength < sizeof(L"BM36")) return STATUS_BUFFER_TOO_SMALL;
        RtlCopyMemory(Buffer, L"BM36", sizeof(L"BM36"));
        *ReturnedLength = sizeof(L"BM36");
        return STATUS_SUCCESS;

    case BatteryManufactureName:
        if (BufferLength < sizeof(L"Xiaomi")) return STATUS_BUFFER_TOO_SMALL;
        RtlCopyMemory(Buffer, L"Xiaomi", sizeof(L"Xiaomi"));
        *ReturnedLength = sizeof(L"Xiaomi");
        return STATUS_SUCCESS;

    case BatterySerialNumber:
        if (BufferLength < sizeof(L"0001")) return STATUS_BUFFER_TOO_SMALL;
        RtlCopyMemory(Buffer, L"0001", sizeof(L"0001"));
        *ReturnedLength = sizeof(L"0001");
        return STATUS_SUCCESS;

    default:
        return STATUS_INVALID_DEVICE_REQUEST;
    }
}

static NTSTATUS
TissotQueryStatus(
    _In_ PVOID Context,
    _In_ ULONG BatteryTag,
    _Out_ PBATTERY_STATUS BatteryStatus
)
{
    PTISSOT_BATT_EXT ctx = (PTISSOT_BATT_EXT)Context;
    BOOLEAN charging;
    ULONG socPct;
    ULONG mv;

    if (BatteryStatus == NULL) return STATUS_INVALID_PARAMETER;
    if (BatteryTag != ctx->BatteryTag) return STATUS_NO_SUCH_DEVICE;

    /* Baca langsung dari cache yang di-update oleh PollWorkRoutine (zero SPMI contention) */
    charging = ctx->HaveLastState ? ctx->LastCharging : FALSE;
    socPct   = ctx->HaveValidSoc  ? ctx->LastValidSoc : 50U;
    mv       = ctx->HaveValidSoc  ? ctx->LastValidMv  : DESIGN_VOLTAGE_MV;

    BatteryStatus->PowerState = charging
        ? (BATTERY_POWER_ON_LINE | BATTERY_CHARGING)
        : BATTERY_DISCHARGING;
    BatteryStatus->Capacity = (DESIGN_CAPACITY_MWH * socPct) / 100U;
    BatteryStatus->Voltage  = mv;
    BatteryStatus->Rate     = BATTERY_UNKNOWN_RATE;

    return STATUS_SUCCESS;
}

static NTSTATUS
TissotSetStatusNotify(_In_ PVOID Context, _In_ ULONG BatteryTag, _In_ PBATTERY_NOTIFY BatteryNotify)
{
    UNREFERENCED_PARAMETER(Context); UNREFERENCED_PARAMETER(BatteryTag); UNREFERENCED_PARAMETER(BatteryNotify);
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS
TissotDisableStatusNotify(_In_ PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS
TissotSetInformation(_In_ PVOID Context, _In_ ULONG BatteryTag, _In_ BATTERY_SET_INFORMATION_LEVEL Level, _In_opt_ PVOID Buffer)
{
    UNREFERENCED_PARAMETER(Context); UNREFERENCED_PARAMETER(BatteryTag); UNREFERENCED_PARAMETER(Level); UNREFERENCED_PARAMETER(Buffer);
    return STATUS_NOT_SUPPORTED;
}

static VOID
BattUnmapSpmi(_Inout_ PTISSOT_BATT_EXT Ctx)
{
    if (Ctx->ObsrvrVa != NULL) { MmUnmapIoSpace(Ctx->ObsrvrVa, SPMI_OBSRVR_SIZE); Ctx->ObsrvrVa = NULL; }
    if (Ctx->ChnlsVa != NULL)  { MmUnmapIoSpace(Ctx->ChnlsVa,  SPMI_CHNLS_SIZE);  Ctx->ChnlsVa  = NULL; }
    if (Ctx->CoreVa != NULL)   { MmUnmapIoSpace(Ctx->CoreVa,   SPMI_CORE_SIZE);   Ctx->CoreVa   = NULL; }
}

static VOID
BattUnload(_In_ PDRIVER_OBJECT DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);
    BattUnmapSpmi(&g_Ctx);
}

static NTSTATUS
TissotDeviceControl(_In_ PDEVICE_OBJECT DeviceObject, _In_ PIRP Irp)
{
    PTISSOT_BATT_EXT ctx = (PTISSOT_BATT_EXT)DeviceObject->DeviceExtension;
    NTSTATUS status = BatteryClassIoctl(ctx->ClassHandle, Irp);
    if (status == STATUS_NOT_SUPPORTED) {
        Irp->IoStatus.Status = status;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
    }
    return status;
}

static NTSTATUS
TissotDispatchPass(_In_ PDEVICE_OBJECT DeviceObject, _In_ PIRP Irp)
{
    PTISSOT_BATT_EXT ctx = (PTISSOT_BATT_EXT)DeviceObject->DeviceExtension;
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(ctx->LowerDevice, Irp);
}

static NTSTATUS
TissotDispatchPnp(_In_ PDEVICE_OBJECT DeviceObject, _In_ PIRP Irp)
{
    PTISSOT_BATT_EXT ctx = (PTISSOT_BATT_EXT)DeviceObject->DeviceExtension;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);

    if (stack->MinorFunction == IRP_MN_REMOVE_DEVICE) {
        InterlockedExchange(&ctx->Stopping, 1);
        KeCancelTimer(&ctx->PollTimer);
        KeFlushQueuedDpcs();
        if (ctx->PollWorkItem != NULL) {
            IoFreeWorkItem(ctx->PollWorkItem);
            ctx->PollWorkItem = NULL;
        }
        if (ctx->ClassHandle != NULL) {
            BatteryClassUnload(ctx->ClassHandle);
            ctx->ClassHandle = NULL;
        }
        IoSkipCurrentIrpStackLocation(Irp);
        {
            NTSTATUS status = IoCallDriver(ctx->LowerDevice, Irp);
            IoDetachDevice(ctx->LowerDevice);
            IoDeleteDevice(DeviceObject);
            return status;
        }
    }

    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(ctx->LowerDevice, Irp);
}

static NTSTATUS
TissotAddDevice(_In_ PDRIVER_OBJECT DriverObject, _In_ PDEVICE_OBJECT PhysicalDeviceObject)
{
    PDEVICE_OBJECT fdo = NULL;
    PTISSOT_BATT_EXT ctx;
    BATTERY_MINIPORT_INFO bmi;
    LARGE_INTEGER dueTime;
    NTSTATUS status;

    status = IoCreateDevice(DriverObject, sizeof(TISSOT_BATT_EXT), NULL, FILE_DEVICE_BATTERY, FILE_DEVICE_SECURE_OPEN, FALSE, &fdo);
    if (!NT_SUCCESS(status)) return status;

    ctx = (PTISSOT_BATT_EXT)fdo->DeviceExtension;
    RtlCopyMemory(ctx, &g_Ctx, sizeof(TISSOT_BATT_EXT));
    KeInitializeSpinLock(&ctx->SpmiLock);
    ctx->SelfDevice = fdo;
    ctx->BatteryTag = TISSOT_BATT_TAG;
    ctx->LowerDevice = IoAttachDeviceToDeviceStack(fdo, PhysicalDeviceObject);
    if (ctx->LowerDevice == NULL) {
        IoDeleteDevice(fdo);
        return STATUS_NO_SUCH_DEVICE;
    }

    RtlZeroMemory(&bmi, sizeof(bmi));
    bmi.MajorVersion = BATTERY_CLASS_MAJOR_VERSION;
    bmi.MinorVersion = BATTERY_CLASS_MINOR_VERSION;
    bmi.Context = ctx;
    bmi.QueryTag = TissotQueryTag;
    bmi.QueryInformation = TissotQueryInformation;
    bmi.SetInformation = TissotSetInformation;
    bmi.QueryStatus = TissotQueryStatus;
    bmi.SetStatusNotify = TissotSetStatusNotify;
    bmi.DisableStatusNotify = TissotDisableStatusNotify;
    bmi.Pdo = PhysicalDeviceObject;
    bmi.DeviceName = NULL;

    status = BatteryClassInitializeDevice(&bmi, &ctx->ClassHandle);
    if (!NT_SUCCESS(status)) {
        IoDetachDevice(ctx->LowerDevice);
        IoDeleteDevice(fdo);
        return status;
    }

    /* Jalankan timer polling 500ms untuk event-driven BatteryClassStatusNotify() */
    ctx->PollWorkItem = IoAllocateWorkItem(fdo);
    KeInitializeDpc(&ctx->PollDpc, TissotPollDpcRoutine, ctx);
    KeInitializeTimer(&ctx->PollTimer);
    dueTime.QuadPart = -10000LL * POLL_INTERVAL_MS;
    KeSetTimerEx(&ctx->PollTimer, dueTime, POLL_INTERVAL_MS, &ctx->PollDpc);

    fdo->Flags |= DO_BUFFERED_IO | DO_POWER_PAGABLE;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

NTSTATUS
DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    PHYSICAL_ADDRESS pa;
    ULONG i;

    RtlZeroMemory(&g_Ctx, sizeof(g_Ctx));
    KeInitializeSpinLock(&g_Ctx.SpmiLock);
    g_Ctx.BatteryTag = TISSOT_BATT_TAG;

    pa.QuadPart = SPMI_CORE_PA;
    g_Ctx.CoreVa = (PUCHAR)MmMapIoSpace(pa, SPMI_CORE_SIZE, MmNonCached);
    pa.QuadPart = SPMI_CHNLS_PA;
    g_Ctx.ChnlsVa = (PUCHAR)MmMapIoSpace(pa, SPMI_CHNLS_SIZE, MmNonCached);
    pa.QuadPart = SPMI_OBSRVR_PA;
    g_Ctx.ObsrvrVa = (PUCHAR)MmMapIoSpace(pa, SPMI_OBSRVR_SIZE, MmNonCached);

    if (g_Ctx.CoreVa == NULL || g_Ctx.ChnlsVa == NULL || g_Ctx.ObsrvrVa == NULL) {
        BattUnmapSpmi(&g_Ctx);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    TissotSyncCharger(&g_Ctx, RegistryPath);

    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) {
        DriverObject->MajorFunction[i] = TissotDispatchPass;
    }
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = TissotDeviceControl;
    DriverObject->MajorFunction[IRP_MJ_PNP] = TissotDispatchPnp;
    DriverObject->DriverExtension->AddDevice = TissotAddDevice;
    DriverObject->DriverUnload = BattUnload;

    return STATUS_SUCCESS;
}
