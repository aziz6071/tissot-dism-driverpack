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
    PHYSICAL_ADDRESS pa;
    PUCHAR va = NULL;
    ULONG val = 0xFFFFFFFFU;
    ULONG fault = 0U;

    DriverObject->DriverUnload = TissotWifiUnload;

    TissotWifiLogDword(RegistryPath, L"Stage", 2U);
    TissotWifiLogDword(RegistryPath, L"DriverEntryOk", 1U);

    /* 1. WCNSS MMIO window (0x0A000000, size 0x280000) */
    pa.QuadPart = 0x0A000000ULL;
    va = (PUCHAR)MmMapIoSpace(pa, 0x280000U, MmNonCached);
    TissotWifiLogDword(RegistryPath, L"WcnssMapped", (va != NULL) ? 1U : 0U);
    TissotWifiLogDword(RegistryPath, L"WcnssBaseLow", pa.LowPart);

    if (va != NULL) {
        __try {
            val = READ_REGISTER_ULONG((volatile ULONG *)(va + 0x21B000U));
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            fault = GetExceptionCode();
            val = 0xDEADDEADU;
        }
        TissotWifiLogDword(RegistryPath, L"ProntoReg00", val);
        TissotWifiLogDword(RegistryPath, L"WcnssReadFault", fault);
        MmUnmapIoSpace(va, 0x280000U);
        va = NULL;
    }

    /* 2. Separate Pronto window (0x0A21B000, size 0x3000) */
    val = 0xFFFFFFFFU;
    fault = 0U;
    pa.QuadPart = 0x0A21B000ULL;
    va = (PUCHAR)MmMapIoSpace(pa, 0x3000U, MmNonCached);
    TissotWifiLogDword(RegistryPath, L"ProntoMapped", (va != NULL) ? 1U : 0U);
    TissotWifiLogDword(RegistryPath, L"ProntoBaseLow", pa.LowPart);

    if (va != NULL) {
        __try {
            val = READ_REGISTER_ULONG((volatile ULONG *)va);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            fault = GetExceptionCode();
            val = 0xDEADDEADU;
        }
        TissotWifiLogDword(RegistryPath, L"ProntoDirectReg00", val);
        TissotWifiLogDword(RegistryPath, L"ProntoReadFault", fault);
        MmUnmapIoSpace(va, 0x3000U);
    }

    return STATUS_SUCCESS;
}
