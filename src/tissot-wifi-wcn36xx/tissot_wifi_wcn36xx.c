/*
 * tissot_wifi_wcn36xx.c - Stage 1 KMDF Probe Driver for Xiaomi Mi A1 (MSM8953 / WCN3680B)
 *
 * Binds to ACPI\QCOM0220, maps WCNSS-WLAN (0x0A000000) & Pronto (0x0A21B000) MMIO
 * from _CRS, reads basic status registers, and logs them to the service Registry key.
 */

#include <ntddk.h>
#include <wdf.h>

#define TISSOT_WIFI_TAG      'iFiW'
#define WCNSS_WLAN_SIZE      0x00280000U
#define PRONTO_BASE_SIZE     0x00003000U

typedef struct _TISSOT_WIFI_CTX {
    PHYSICAL_ADDRESS  WcnssPa;
    SIZE_T            WcnssLen;
    PUCHAR            WcnssVa;

    PHYSICAL_ADDRESS  ProntoPa;
    SIZE_T            ProntoLen;
    PUCHAR            ProntoVa;

    ULONG             IrqCount;
} TISSOT_WIFI_CTX, *PTISSOT_WIFI_CTX;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(TISSOT_WIFI_CTX, TissotWifiGetCtx)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD TissotWifiEvtDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE TissotWifiEvtPrepareHardware;
EVT_WDF_DEVICE_RELEASE_HARDWARE TissotWifiEvtReleaseHardware;

static VOID
TissotWifiLogDword(_In_ WDFDEVICE Device, _In_ PCWSTR ValueName, _In_ ULONG Value)
{
    WDFKEY hKey = NULL;
    UNICODE_STRING name;
    NTSTATUS st;

    st = WdfDeviceOpenRegistryKey(
        Device,
        PLUGPLAY_REGKEY_DRIVER,
        KEY_SET_VALUE,
        WDF_NO_OBJECT_ATTRIBUTES,
        &hKey
    );
    if (!NT_SUCCESS(st)) {
        return;
    }

    RtlInitUnicodeString(&name, ValueName);
    (VOID)WdfRegistryAssignULong(hKey, &name, Value);
    WdfRegistryClose(hKey);
}

static NTSTATUS
TissotWifiEvtPrepareHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesRaw,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PTISSOT_WIFI_CTX ctx = TissotWifiGetCtx(Device);
    ULONG count = WdfCmResourceListGetCount(ResourcesTranslated);
    ULONG i;
    ULONG memIdx = 0;

    UNREFERENCED_PARAMETER(ResourcesRaw);

    ctx->WcnssVa  = NULL;
    ctx->ProntoVa = NULL;
    ctx->IrqCount = 0;

    for (i = 0; i < count; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR desc =
            WdfCmResourceListGetDescriptor(ResourcesTranslated, i);
        if (desc == NULL) continue;

        if (desc->Type == CmResourceTypeMemory) {
            if (memIdx == 0) {
                ctx->WcnssPa  = desc->u.Memory.Start;
                ctx->WcnssLen = desc->u.Memory.Length;
                ctx->WcnssVa  = (PUCHAR)MmMapIoSpaceEx(
                    ctx->WcnssPa, ctx->WcnssLen, PAGE_READWRITE | PAGE_NOCACHE
                );
            } else if (memIdx == 1) {
                ctx->ProntoPa  = desc->u.Memory.Start;
                ctx->ProntoLen = desc->u.Memory.Length;
                ctx->ProntoVa  = (PUCHAR)MmMapIoSpaceEx(
                    ctx->ProntoPa, ctx->ProntoLen, PAGE_READWRITE | PAGE_NOCACHE
                );
            }
            memIdx++;
        } else if (desc->Type == CmResourceTypeInterrupt) {
            ctx->IrqCount++;
        }
    }

    TissotWifiLogDword(Device, L"Stage", 1U);
    TissotWifiLogDword(Device, L"MemResources", memIdx);
    TissotWifiLogDword(Device, L"IrqCount", ctx->IrqCount);
    TissotWifiLogDword(Device, L"WcnssMapped", (ctx->WcnssVa != NULL) ? 1U : 0U);
    TissotWifiLogDword(Device, L"ProntoMapped", (ctx->ProntoVa != NULL) ? 1U : 0U);
    TissotWifiLogDword(Device, L"WcnssBaseLow", ctx->WcnssPa.LowPart);
    TissotWifiLogDword(Device, L"ProntoBaseLow", ctx->ProntoPa.LowPart);

    if (ctx->ProntoVa != NULL && ctx->ProntoLen >= 0x10U) {
        ULONG val0 = READ_REGISTER_ULONG((PULONG)(ctx->ProntoVa + 0x00U));
        TissotWifiLogDword(Device, L"ProntoReg00", val0);
    }

    return STATUS_SUCCESS;
}

static NTSTATUS
TissotWifiEvtReleaseHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PTISSOT_WIFI_CTX ctx = TissotWifiGetCtx(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    if (ctx->WcnssVa != NULL) {
        MmUnmapIoSpace(ctx->WcnssVa, ctx->WcnssLen);
        ctx->WcnssVa = NULL;
    }
    if (ctx->ProntoVa != NULL) {
        MmUnmapIoSpace(ctx->ProntoVa, ctx->ProntoLen);
        ctx->ProntoVa = NULL;
    }

    return STATUS_SUCCESS;
}

static NTSTATUS
TissotWifiEvtDeviceAdd(
    _In_ WDFDRIVER Driver,
    _Inout_ PWDFDEVICE_INIT DeviceInit
)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES attrs;
    WDFDEVICE device;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Driver);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = TissotWifiEvtPrepareHardware;
    pnp.EvtDeviceReleaseHardware = TissotWifiEvtReleaseHardware;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnp);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, TISSOT_WIFI_CTX);
    status = WdfDeviceCreate(&DeviceInit, &attrs, &device);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    return STATUS_SUCCESS;
}

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath
)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, TissotWifiEvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
