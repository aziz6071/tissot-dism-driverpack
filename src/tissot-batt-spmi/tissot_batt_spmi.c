/*++
 * tissot_batt_spmi.c - Stage 3.1
 * Windows ARM64 Battery Class Miniport (battc.lib) untuk Xiaomi Mi A1 (tissot / MSM8953 / PMI8940 SID 2)
 * - Auto-enable charging via SPMI Channels (0x02400000) saat USBIN terdeteksi
 * - Baca status Charging/Discharging dari SMBCHG_USB_INT_RT_STS (0x1310)
 * - Baca persentase baterai asli (SOC) dari FG PMI8950 SID 2 reg 0x4009 (ported dari TissotBootApp.c)
 * - Simpan diagnostik ke Registry (SmbChgBefore, SmbChgAfter, FgRtPacked, LastSocPct)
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

#define PMI_SID                2U
#define SMBCHG_CHGR_STS_REG    0x100EU
#define SMBCHG_CMD_CHG_REG     0x1242U /* BIT0=OTG_EN, BIT1=CHG_DIS (active-low) */
#define SMBCHG_USB_INT_RT_STS  0x1310U /* BIT2=USBIN_SRC_DET */
#define SMBCHG_CMD_IL_REG      0x1340U /* BIT4=USBIN_SUSPEND */
#define FG_SOC_MONOTONIC_REG   0x4009U /* Raw 0x00..0xFF -> 0..100% */
#define FG_SOC_INT_RT_STS      0x4010U
#define FG_BATT_INT_RT_STS     0x4110U

#define TISSOT_BATT_TAG        1U
#define DESIGN_CAPACITY_MWH    11400U  /* ~3080mAh * 3.7V */
#define DESIGN_VOLTAGE_MV      3800U

typedef struct _TISSOT_BATT_EXT {
    PVOID ClassHandle;
    PDEVICE_OBJECT LowerDevice;
    PUCHAR CoreVa;
    PUCHAR ChnlsVa;
    PUCHAR ObsrvrVa;
    USHORT PpidMap[SPMI_MAX_APID];
    BOOLEAN Scanned;
    ULONG BatteryTag;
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

static NTSTATUS
SpmiWriteByte(_Inout_ PTISSOT_BATT_EXT Ctx, _In_ UCHAR Sid, _In_ USHORT Addr, _In_ UCHAR Val)
{
    ULONG apid, cmd, t;
    PUCHAR chBase;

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

    for (t = 0; t < 2000; t++) {
        ULONG st = READ_REGISTER_ULONG((PULONG)(chBase + SPMI_STATUS_OFF));
        if ((st & SPMI_STATUS_DONE) != 0) {
            if ((st & SPMI_STATUS_ERR_MASK) != 0) {
                return STATUS_IO_DEVICE_ERROR;
            }
            return STATUS_SUCCESS;
        }
        KeStallExecutionProcessor(2);
    }
    return STATUS_IO_TIMEOUT;
}

static BOOLEAN
TissotReadSocPercent(_Inout_ PTISSOT_BATT_EXT Ctx, _Out_ PULONG OutSocPct)
{
    static const USHORT SocRegs[] = {
        0x4009U, 0x4109U, 0x4209U, 0x4309U, 0x4409U,
        0x400AU, 0x410AU, 0x440AU,
        0x400BU, 0x410BU, 0x440BU
    };
    UCHAR raw = 0;
    ULONG i;

    if (OutSocPct == NULL) {
        return FALSE;
    }

    /* Prioritas utama: PMI8950 SID 2 reg 0x4009 (raw 0x00..0xFF -> 0..100%) */
    if (NT_SUCCESS(SpmiReadByte(Ctx, PMI_SID, FG_SOC_MONOTONIC_REG, &raw)) && raw > 0U) {
        ULONG pct = ((ULONG)raw * 100U) / 255U;
        if (pct > 100U) pct = 100U;
        *OutSocPct = pct;
        return TRUE;
    }

    /* Fallback: cek daftar register SOC langsung (nilai 1..100) */
    for (i = 0; i < (sizeof(SocRegs) / sizeof(SocRegs[0])); i++) {
        raw = 0;
        if (NT_SUCCESS(SpmiReadByte(Ctx, PMI_SID, SocRegs[i], &raw)) && raw > 0U && raw <= 100U) {
            *OutSocPct = (ULONG)raw;
            return TRUE;
        }
    }

    return FALSE;
}

static VOID
WriteDiagDword(_In_ PUNICODE_STRING RegPath, _In_ PCWSTR Name, _In_ ULONG Value)
{
    OBJECT_ATTRIBUTES oa;
    HANDLE hKey = NULL;
    UNICODE_STRING valName;

    if (RegPath == NULL) {
        return;
    }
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
    UCHAR chgr = 0xFF, cmdChg = 0xFF, usbRt = 0xFF, cmdIl = 0xFF;
    UCHAR fgSoc = 0xFF, fgBatt = 0xFF;
    ULONG socPct = 0xFF;

    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CHGR_STS_REG, &chgr);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CMD_CHG_REG, &cmdChg);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_USB_INT_RT_STS, &usbRt);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CMD_IL_REG, &cmdIl);

    if (RegPath != NULL) {
        ULONG before = ((ULONG)chgr << 24) | ((ULONG)cmdChg << 16) | ((ULONG)usbRt << 8) | cmdIl;
        WriteDiagDword(RegPath, L"SmbChgBefore", before);
    }

    if ((usbRt & (1U << 2)) != 0) {
        UCHAR newIl  = (UCHAR)(cmdIl  & ~(1U << 4));
        UCHAR newChg = (UCHAR)(cmdChg & ~((1U << 0) | (1U << 1)));
        (VOID)SpmiWriteByte(Ctx, PMI_SID, SMBCHG_CMD_IL_REG, newIl);
        (VOID)SpmiWriteByte(Ctx, PMI_SID, SMBCHG_CMD_CHG_REG, newChg);
    }

    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CHGR_STS_REG, &chgr);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CMD_CHG_REG, &cmdChg);
    (VOID)SpmiReadByte(Ctx, PMI_SID, SMBCHG_CMD_IL_REG, &cmdIl);
    (VOID)SpmiReadByte(Ctx, PMI_SID, FG_SOC_INT_RT_STS, &fgSoc);
    (VOID)SpmiReadByte(Ctx, PMI_SID, FG_BATT_INT_RT_STS, &fgBatt);
    (VOID)TissotReadSocPercent(Ctx, &socPct);

    if (RegPath != NULL) {
        ULONG after = ((ULONG)chgr << 24) | ((ULONG)cmdChg << 16) | ((ULONG)usbRt << 8) | cmdIl;
        WriteDiagDword(RegPath, L"SmbChgAfter", after);
        WriteDiagDword(RegPath, L"FgRtPacked", ((ULONG)fgSoc << 8) | fgBatt);
        WriteDiagDword(RegPath, L"LastSocPct", socPct);
    }
}

/* --- Battery Class Miniport Callbacks --- */

static NTSTATUS
TissotQueryTag(_In_ PVOID Context, _Out_ PULONG BatteryTag)
{
    PTISSOT_BATT_EXT ctx = (PTISSOT_BATT_EXT)Context;
    if (ctx == NULL || BatteryTag == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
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

    if (BatteryTag != ctx->BatteryTag || ReturnedLength == NULL) {
        return STATUS_NO_SUCH_DEVICE;
    }

    switch (Level) {
    case BatteryInformation:
        if (BufferLength < sizeof(BATTERY_INFORMATION)) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        {
            PBATTERY_INFORMATION info = (PBATTERY_INFORMATION)Buffer;
            RtlZeroMemory(info, sizeof(*info));
            info->Capabilities = BATTERY_SYSTEM_BATTERY;
            info->Technology = 1;
            info->Chemistry[0] = 'L';
            info->Chemistry[1] = 'I';
            info->Chemistry[2] = 'O';
            info->Chemistry[3] = 'N';
            info->DesignedCapacity = DESIGN_CAPACITY_MWH;
            info->FullChargedCapacity = DESIGN_CAPACITY_MWH;
            info->DefaultAlert1 = 340;
            info->DefaultAlert2 = 1140;
            info->CriticalBias = 0;
            info->CycleCount = 0;
            *ReturnedLength = sizeof(*info);
        }
        return STATUS_SUCCESS;

    case BatteryGranularityInformation:
        if (BufferLength < sizeof(BATTERY_REPORTING_SCALE)) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        {
            PBATTERY_REPORTING_SCALE scale = (PBATTERY_REPORTING_SCALE)Buffer;
            scale->Granularity = 1;
            scale->Capacity = DESIGN_CAPACITY_MWH;
            *ReturnedLength = sizeof(*scale);
        }
        return STATUS_SUCCESS;

    case BatteryEstimatedTime:
        if (BufferLength < sizeof(ULONG)) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        *(PULONG)Buffer = BATTERY_UNKNOWN_TIME;
        *ReturnedLength = sizeof(ULONG);
        return STATUS_SUCCESS;

    case BatteryDeviceName:
        if (BufferLength < sizeof(L"BM36")) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        RtlCopyMemory(Buffer, L"BM36", sizeof(L"BM36"));
        *ReturnedLength = sizeof(L"BM36");
        return STATUS_SUCCESS;

    case BatteryManufactureName:
        if (BufferLength < sizeof(L"Xiaomi")) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        RtlCopyMemory(Buffer, L"Xiaomi", sizeof(L"Xiaomi"));
        *ReturnedLength = sizeof(L"Xiaomi");
        return STATUS_SUCCESS;

    case BatterySerialNumber:
        if (BufferLength < sizeof(L"0001")) {
            return STATUS_BUFFER_TOO_SMALL;
        }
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
    UCHAR usbRt = 0;
    BOOLEAN usbPresent = FALSE;
    ULONG socPct = 0;

    if (BatteryTag != ctx->BatteryTag || BatteryStatus == NULL) {
        return STATUS_NO_SUCH_DEVICE;
    }

    if (NT_SUCCESS(SpmiReadByte(ctx, PMI_SID, SMBCHG_USB_INT_RT_STS, &usbRt))) {
        usbPresent = ((usbRt & (1U << 2)) != 0);
    }

    BatteryStatus->PowerState = usbPresent
        ? (BATTERY_POWER_ON_LINE | BATTERY_CHARGING)
        : BATTERY_DISCHARGING;

    if (TissotReadSocPercent(ctx, &socPct)) {
        BatteryStatus->Capacity = (DESIGN_CAPACITY_MWH * socPct) / 100U;
    } else {
        BatteryStatus->Capacity = BATTERY_UNKNOWN_CAPACITY;
    }

    BatteryStatus->Voltage = DESIGN_VOLTAGE_MV;
    BatteryStatus->Rate = usbPresent ? 1000 : BATTERY_UNKNOWN_RATE;

    return STATUS_SUCCESS;
}

static NTSTATUS
TissotSetStatusNotify(
    _In_ PVOID Context,
    _In_ ULONG BatteryTag,
    _In_ PBATTERY_NOTIFY BatteryNotify
)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(BatteryTag);
    UNREFERENCED_PARAMETER(BatteryNotify);
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS
TissotDisableStatusNotify(_In_ PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS
TissotSetInformation(
    _In_ PVOID Context,
    _In_ ULONG BatteryTag,
    _In_ BATTERY_SET_INFORMATION_LEVEL Level,
    _In_opt_ PVOID Buffer
)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(BatteryTag);
    UNREFERENCED_PARAMETER(Level);
    UNREFERENCED_PARAMETER(Buffer);
    return STATUS_NOT_SUPPORTED;
}

/* --- WDM / PnP / Power Dispatch --- */

static VOID
BattUnmapSpmi(_Inout_ PTISSOT_BATT_EXT Ctx)
{
    if (Ctx->ObsrvrVa != NULL) {
        MmUnmapIoSpace(Ctx->ObsrvrVa, SPMI_OBSRVR_SIZE);
        Ctx->ObsrvrVa = NULL;
    }
    if (Ctx->ChnlsVa != NULL) {
        MmUnmapIoSpace(Ctx->ChnlsVa, SPMI_CHNLS_SIZE);
        Ctx->ChnlsVa = NULL;
    }
    if (Ctx->CoreVa != NULL) {
        MmUnmapIoSpace(Ctx->CoreVa, SPMI_CORE_SIZE);
        Ctx->CoreVa = NULL;
    }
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
TissotAddDevice(_In_ PDRIVER_OBJECT DriverObject, _In_ PDEVICE_OBJECT PhysicalDeviceObject)
{
    PDEVICE_OBJECT fdo = NULL;
    PTISSOT_BATT_EXT ctx;
    BATTERY_MINIPORT_INFO bmi;
    NTSTATUS status;

    status = IoCreateDevice(
        DriverObject,
        sizeof(TISSOT_BATT_EXT),
        NULL,
        FILE_DEVICE_BATTERY,
        FILE_DEVICE_SECURE_OPEN,
        FALSE,
        &fdo
    );
    if (!NT_SUCCESS(status)) {
        return status;
    }

    ctx = (PTISSOT_BATT_EXT)fdo->DeviceExtension;
    RtlCopyMemory(ctx, &g_Ctx, sizeof(TISSOT_BATT_EXT));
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
    DriverObject->DriverExtension->AddDevice = TissotAddDevice;
    DriverObject->DriverUnload = BattUnload;

    return STATUS_SUCCESS;
}
