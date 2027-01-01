/*++
 * tissot_batt_spmi.c
 * Starter WDM driver Windows ARM64 (WDK) untuk membaca status Charger & Fuel Gauge
 * Xiaomi Mi A1 (tissot / MSM8953 / PMI8940-PMI8950 SID 2) via SPMI PMIC Arbiter v2.
 *
 * Semua konstanta diverifikasi dari docs/tissot.decompiled.dts & Msm8953HwLib.h:
 *   SPMI core   : 0x0200F000 (0x1000)
 *   SPMI chnls  : 0x02400000 (0x800000) -> 256 APID x 0x8000
 *   SPMI obsrvr : 0x02C00000 (0x800000)
 *   OP_EXT_WRITEL = 0, OP_EXT_READL = 1 (fix dari opcode lama 14/15)
 *   PMI8940 SID = 2:
 *     SMBCHG_CHGR_STS     = 0x100E
 *     SMBCHG_CMD_CHG_REG  = 0x1242 (BIT0=OTG_EN, BIT1=CHG_DIS active-low)
 *     SMBCHG_USB_INT_RT   = 0x1310 (BIT2=USBIN_SRC_DET)
 *     SMBCHG_CMD_IL_REG   = 0x1340 (BIT4=USBIN_SUSPEND)
 *     FG_SOC base         = 0x4000
 *     FG_BATT base        = 0x4100
 *     FG_MEMIF base       = 0x4400
 *
 * Catatan: Ini kerangka Tahap 1 (baca register ke registry Diag + siap diperluas
 * ke Battery Class Driver / battc.sys menggunakan BATTERY_MINIPORT_INFO_V1_1).
 * Compile dengan WDK ARM64 (windows-latest GitHub Actions) lalu taruh hasilnya
 * di drivers\02-battery-charger\.
 --*/

#include <ntddk.h>

#define SPMI_CORE_PA           0x0200F000UL
#define SPMI_CORE_SIZE         0x00001000UL
#define SPMI_OBSRVR_PA         0x02C00000UL
#define SPMI_OBSRVR_SIZE       0x00800000UL

#define SPMI_MAX_APID          256U
#define SPMI_REG_CHNL(n)       (0x800U + 4U * (n))
#define SPMI_CMD_OFF           0x00U
#define SPMI_STATUS_OFF        0x08U
#define SPMI_RDATA0_OFF        0x18U
#define SPMI_OP_EXT_READL      1U
#define SPMI_STATUS_DONE       (1U << 0)
#define SPMI_STATUS_ERR_MASK   ((1U << 1) | (1U << 2) | (1U << 3))

#define PMI_SID                2U
#define SMBCHG_CHGR_STS_REG    0x100EU
#define SMBCHG_CMD_CHG_REG     0x1242U
#define SMBCHG_USB_INT_RT_STS  0x1310U
#define SMBCHG_CMD_IL_REG      0x1340U
#define FG_SOC_INT_RT_STS      0x4010U
#define FG_BATT_INT_RT_STS     0x4110U

typedef struct _TISSOT_BATT_CTX {
    PUCHAR CoreVa;
    PUCHAR ObsrvrVa;
    USHORT PpidMap[SPMI_MAX_APID];
    BOOLEAN Scanned;
} TISSOT_BATT_CTX;

static TISSOT_BATT_CTX g_Ctx;

static VOID
SpmiScanApids(VOID)
{
    ULONG i;
    if (g_Ctx.Scanned || g_Ctx.CoreVa == NULL) {
        return;
    }
    for (i = 0; i < SPMI_MAX_APID; i++) {
        ULONG reg = READ_REGISTER_ULONG((PULONG)(g_Ctx.CoreVa + SPMI_REG_CHNL(i)));
        g_Ctx.PpidMap[i] = (USHORT)((reg >> 8) & 0xFFFU);
    }
    g_Ctx.Scanned = TRUE;
}

static NTSTATUS
SpmiReadByte(_In_ UCHAR Sid, _In_ USHORT Addr, _Out_ PUCHAR OutVal)
{
    USHORT targetPpid = (USHORT)(((Sid & 0xFU) << 8) | ((Addr >> 8) & 0xFFU));
    ULONG apid;
    PUCHAR chBase;
    ULONG cmd;
    ULONG t;

    if (OutVal == NULL || g_Ctx.ObsrvrVa == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    SpmiScanApids();
    for (apid = 0; apid < SPMI_MAX_APID; apid++) {
        if (g_Ctx.PpidMap[apid] == targetPpid) {
            break;
        }
    }
    if (apid >= SPMI_MAX_APID) {
        return STATUS_NOT_FOUND;
    }

    chBase = g_Ctx.ObsrvrVa + (0x8000UL * apid);
    cmd = (SPMI_OP_EXT_READL << 27) | (((ULONG)Addr & 0xFFU) << 4);
    WRITE_REGISTER_ULONG((PULONG)(chBase + SPMI_CMD_OFF), cmd);

    for (t = 0; t < 2000; t++) {
        ULONG st = READ_REGISTER_ULONG((PULONG)(chBase + SPMI_STATUS_OFF));
        if ((st & SPMI_STATUS_DONE) != 0) {
            if ((st & SPMI_STATUS_ERR_MASK) != 0) {
                return STATUS_IO_DEVICE_ERROR;
            }
            *OutVal = (UCHAR)(READ_REGISTER_ULONG((PULONG)(chBase + SPMI_RDATA0_OFF)) & 0xFFU);
            return STATUS_SUCCESS;
        }
        KeStallExecutionProcessor(2);
    }
    return STATUS_IO_TIMEOUT;
}

static VOID
WriteDiagDword(_In_ PUNICODE_STRING RegPath, _In_ PCWSTR Name, _In_ ULONG Value)
{
    OBJECT_ATTRIBUTES oa;
    HANDLE hKey = NULL;
    UNICODE_STRING valName;

    InitializeObjectAttributes(&oa, RegPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwCreateKey(&hKey, KEY_WRITE, &oa, 0, NULL, 0, NULL))) {
        RtlInitUnicodeString(&valName, Name);
        ZwSetValueKey(hKey, &valName, 0, REG_DWORD, &Value, sizeof(Value));
        ZwFlushKey(hKey);
        ZwClose(hKey);
    }
}

static VOID
BattUnload(_In_ PDRIVER_OBJECT DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);
    if (g_Ctx.ObsrvrVa != NULL) {
        MmUnmapIoSpace(g_Ctx.ObsrvrVa, SPMI_OBSRVR_SIZE);
        g_Ctx.ObsrvrVa = NULL;
    }
    if (g_Ctx.CoreVa != NULL) {
        MmUnmapIoSpace(g_Ctx.CoreVa, SPMI_CORE_SIZE);
        g_Ctx.CoreVa = NULL;
    }
}

NTSTATUS
DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    PHYSICAL_ADDRESS pa;
    UCHAR chgr = 0xFF, cmdChg = 0xFF, usbRt = 0xFF, cmdIl = 0xFF;
    UCHAR fgSoc = 0xFF, fgBatt = 0xFF;

    RtlZeroMemory(&g_Ctx, sizeof(g_Ctx));
    DriverObject->DriverUnload = BattUnload;

    pa.QuadPart = SPMI_CORE_PA;
    g_Ctx.CoreVa = (PUCHAR)MmMapIoSpace(pa, SPMI_CORE_SIZE, MmNonCached);
    pa.QuadPart = SPMI_OBSRVR_PA;
    g_Ctx.ObsrvrVa = (PUCHAR)MmMapIoSpace(pa, SPMI_OBSRVR_SIZE, MmNonCached);

    if (g_Ctx.CoreVa == NULL || g_Ctx.ObsrvrVa == NULL) {
        BattUnload(DriverObject);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    (VOID)SpmiReadByte(PMI_SID, SMBCHG_CHGR_STS_REG, &chgr);
    (VOID)SpmiReadByte(PMI_SID, SMBCHG_CMD_CHG_REG, &cmdChg);
    (VOID)SpmiReadByte(PMI_SID, SMBCHG_USB_INT_RT_STS, &usbRt);
    (VOID)SpmiReadByte(PMI_SID, SMBCHG_CMD_IL_REG, &cmdIl);
    (VOID)SpmiReadByte(PMI_SID, FG_SOC_INT_RT_STS, &fgSoc);
    (VOID)SpmiReadByte(PMI_SID, FG_BATT_INT_RT_STS, &fgBatt);

    if (RegistryPath != NULL) {
        ULONG packed = ((ULONG)chgr << 24) | ((ULONG)cmdChg << 16) | ((ULONG)usbRt << 8) | cmdIl;
        WriteDiagDword(RegistryPath, L"SmbChgPacked", packed);
        WriteDiagDword(RegistryPath, L"FgRtPacked", ((ULONG)fgSoc << 8) | fgBatt);
    }

    return STATUS_SUCCESS;
}
