#include "tissot_touch.h"

NTSTATUS FtsReadRegisters(
    _In_ PDEVICE_CONTEXT DevCtx,
    _In_ UCHAR RegAddr,
    _Out_writes_bytes_(Length) PUCHAR Buffer,
    _In_ ULONG Length
)
{
    NTSTATUS status;
    WDF_MEMORY_DESCRIPTOR outMemDesc;
    WDF_MEMORY_DESCRIPTOR inMemDesc;
    SPB_TRANSFER_LIST_AND_ENTRIES(2) transferList;

    if (!DevCtx->HasI2cConnection || DevCtx->I2cTarget == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }

    WdfWaitLockAcquire(DevCtx->I2cLock, NULL);

    SPB_TRANSFER_LIST_INIT(&(transferList.List), 2);
    transferList.List.Transfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
        SpbTransferDirectionToDevice,
        0,
        &RegAddr,
        sizeof(RegAddr)
    );
    transferList.List.Transfers[1] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
        SpbTransferDirectionFromDevice,
        0,
        Buffer,
        Length
    );

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&outMemDesc, &transferList, sizeof(transferList));
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&inMemDesc, Buffer, Length);

    status = WdfIoTargetSendIoctlSynchronously(
        DevCtx->I2cTarget,
        NULL,
        IOCTL_SPB_EXECUTE_SEQUENCE,
        &outMemDesc,
        NULL,
        NULL,
        NULL
    );

    WdfWaitLockRelease(DevCtx->I2cLock);
    return status;
}

NTSTATUS FtsReadTouchPoints(
    _In_ PDEVICE_CONTEXT DevCtx,
    _Out_writes_(FTS_MAX_TOUCH_POINTS) PFTS_TOUCH_POINT Points,
    _Out_ PUCHAR TouchCount
)
{
    NTSTATUS status;
    UCHAR raw[1 + (FTS_MAX_TOUCH_POINTS * FTS_TOUCH_ENTRY_SIZE)] = { 0 };
    UCHAR count;
    ULONG i;

    *TouchCount = 0;
    RtlZeroMemory(Points, sizeof(FTS_TOUCH_POINT) * FTS_MAX_TOUCH_POINTS);

    status = FtsReadRegisters(DevCtx, FTS_REG_TD_STATUS, raw, sizeof(raw));
    if (!NT_SUCCESS(status)) {
        return status;
    }

    count = raw[0] & 0x0F;
    if (count > FTS_MAX_TOUCH_POINTS) {
        count = FTS_MAX_TOUCH_POINTS;
    }

    for (i = 0; i < count; i++) {
        PUCHAR entry = &raw[1 + (i * FTS_TOUCH_ENTRY_SIZE)];
        UCHAR eventFlag = (entry[0] >> 6) & 0x03;
        UCHAR touchId = (entry[2] >> 4) & 0x0F;
        USHORT x = ((USHORT)(entry[0] & 0x0F) << 8) | entry[1];
        USHORT y = ((USHORT)(entry[2] & 0x0F) << 8) | entry[3];

        if (eventFlag == 0 || eventFlag == 2) {
            Points[i].Valid = TRUE;
            Points[i].Id = touchId;
            Points[i].X = x;
            Points[i].Y = y;
        }
    }

    *TouchCount = count;
    return STATUS_SUCCESS;
}
