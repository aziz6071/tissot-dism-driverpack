#include "tissot_touch.h"

#ifdef ALLOC_PRAGMA
#pragma alloc_text (INIT, DriverEntry)
#pragma alloc_text (PAGE, TissotEvtDeviceAdd)
#pragma alloc_text (PAGE, TissotEvtDevicePrepareHardware)
#pragma alloc_text (PAGE, TissotEvtDeviceReleaseHardware)
#endif

NTSTATUS DriverEntry(
    _In_ PDRIVER_OBJECT  DriverObject,
    _In_ PUNICODE_STRING RegistryPath
)
{
    WDF_DRIVER_CONFIG config;
    WDF_DRIVER_CONFIG_INIT(&config, TissotEvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
}

NTSTATUS TissotEvtDeviceAdd(
    _In_    WDFDRIVER       Driver,
    _Inout_ PWDFDEVICE_INIT DeviceInit
)
{
    NTSTATUS status;
    WDFDEVICE device;
    PDEVICE_CONTEXT devCtx;
    WDF_OBJECT_ATTRIBUTES attributes;
    WDF_PNPPOWER_EVENT_CALLBACKS pnpCallbacks;

    UNREFERENCED_PARAMETER(Driver);
    PAGED_CODE();

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnpCallbacks);
    pnpCallbacks.EvtDevicePrepareHardware = TissotEvtDevicePrepareHardware;
    pnpCallbacks.EvtDeviceReleaseHardware = TissotEvtDeviceReleaseHardware;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnpCallbacks);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, DEVICE_CONTEXT);
    status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    devCtx = GetDeviceContext(device);
    devCtx->Device = device;
    devCtx->HasI2cConnection = FALSE;

    return WdfWaitLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &devCtx->I2cLock);
}

NTSTATUS TissotEvtDevicePrepareHardware(
    _In_ WDFDEVICE    Device,
    _In_ WDFCMRESLIST ResourcesRaw,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PDEVICE_CONTEXT devCtx = GetDeviceContext(Device);
    ULONG resourceCount;
    ULONG i;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR desc;
    NTSTATUS status;
    DECLARE_UNICODE_STRING_SIZE(spbPath, RESOURCE_HUB_PATH_CHARS);
    WDF_IO_TARGET_OPEN_PARAMS openParams;

    UNREFERENCED_PARAMETER(ResourcesRaw);
    PAGED_CODE();

    resourceCount = WdfCmResourceListGetCount(ResourcesTranslated);
    for (i = 0; i < resourceCount; i++) {
        desc = WdfCmResourceListGetDescriptor(ResourcesTranslated, i);
        if (desc->Type == CmResourceTypeConnection &&
            desc->u.Connection.Class == CM_RESOURCE_CONNECTION_CLASS_SERIAL &&
            desc->u.Connection.Type == CM_RESOURCE_CONNECTION_TYPE_SERIAL_I2C) {

            devCtx->I2cConnectionId.LowPart = desc->u.Connection.IdLowPart;
            devCtx->I2cConnectionId.HighPart = desc->u.Connection.IdHighPart;
            devCtx->HasI2cConnection = TRUE;
        }
    }

    if (!devCtx->HasI2cConnection) {
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    status = WdfIoTargetCreate(Device, WDF_NO_OBJECT_ATTRIBUTES, &devCtx->I2cTarget);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = RESOURCE_HUB_CREATE_PATH_FROM_ID(&spbPath, devCtx->I2cConnectionId.LowPart, devCtx->I2cConnectionId.HighPart);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&openParams, &spbPath, GENERIC_READ | GENERIC_WRITE);
    return WdfIoTargetOpen(devCtx->I2cTarget, &openParams);
}

NTSTATUS TissotEvtDeviceReleaseHardware(
    _In_ WDFDEVICE    Device,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PDEVICE_CONTEXT devCtx = GetDeviceContext(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);
    PAGED_CODE();

    if (devCtx->I2cTarget != NULL) {
        WdfIoTargetClose(devCtx->I2cTarget);
        WdfObjectDelete(devCtx->I2cTarget);
        devCtx->I2cTarget = NULL;
    }

    devCtx->HasI2cConnection = FALSE;
    return STATUS_SUCCESS;
}

BOOLEAN TissotEvtInterruptIsr(
    _In_ WDFINTERRUPT Interrupt,
    _In_ ULONG        MessageID
)
{
    UNREFERENCED_PARAMETER(MessageID);
    WdfInterruptQueueDpcForIsr(Interrupt);
    return TRUE;
}

VOID TissotEvtInterruptDpc(
    _In_ WDFINTERRUPT Interrupt,
    _In_ WDFOBJECT    AssociatedObject
)
{
    PDEVICE_CONTEXT devCtx = GetDeviceContext(AssociatedObject);
    FTS_TOUCH_POINT points[FTS_MAX_TOUCH_POINTS];
    UCHAR count = 0;

    UNREFERENCED_PARAMETER(Interrupt);

    if (NT_SUCCESS(FtsReadTouchPoints(devCtx, points, &count))) {
        UNREFERENCED_PARAMETER(count);
    }
}
