#include <ntddk.h>

static VOID
TissotWifiLogDword(_In_ PUNICODE_STRING RegPath, _In_ PCWSTR ValueName, _In_ ULONG Value)
{
    OBJECT_ATTRIBUTES oa;
    HANDLE hKey = NULL;
    UNICODE_STRING name;

    InitializeObjectAttributes(&oa, RegPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&hKey, KEY_SET_VALUE, &oa))) {
        return;
    }

    RtlInitUnicodeString(&name, ValueName);
    ZwSetValueKey(hKey, &name, 0, REG_DWORD, &Value, sizeof(ULONG));
    ZwClose(hKey);
}

static VOID
TissotWifiUnload(_In_ PDRIVER_OBJECT DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);
}

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath
)
{
    PHYSICAL_ADDRESS wcnssPa;
    PUCHAR wcnssVa = NULL;
    SIZE_T wcnssLen = 0x280000;

    DriverObject->DriverUnload = TissotWifiUnload;

    TissotWifiLogDword(RegistryPath, L"Stage", 1U);
    TissotWifiLogDword(RegistryPath, L"DriverEntryOk", 1U);

    wcnssPa.QuadPart = 0x0A000000ULL;
    wcnssVa = (PUCHAR)MmMapIoSpace(wcnssPa, wcnssLen, MmNonCached);
    TissotWifiLogDword(RegistryPath, L"WcnssMapped", (wcnssVa != NULL) ? 1U : 0U);
    TissotWifiLogDword(RegistryPath, L"WcnssBaseLow", wcnssPa.LowPart);

    if (wcnssVa != NULL) {
        TissotWifiLogDword(RegistryPath, L"ProntoReg00", READ_REGISTER_ULONG((PULONG)(wcnssVa + 0x21B000U)));
        MmUnmapIoSpace(wcnssVa, wcnssLen);
    }

    return STATUS_SUCCESS;
}
