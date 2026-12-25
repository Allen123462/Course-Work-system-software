/*
 * DiskStat - файловий міні-фільтр (minifilter), що рахує читання/запис по процесах і томах.
 * Програма на Qt підключається до порту \DiskStatPort і запитує статистику.
 */
#include <fltKernel.h>
#include <ntstrsafe.h>
#include "DiskStatShared.h"

#define DS_TAG          'tSsD'
#define DS_MAX_VOLUMES  32
#define DS_MAX_ENTRIES  512

 // Експортується ядром, але не оголошена в публічних заголовках
NTKERNELAPI PUCHAR PsGetProcessImageFileName(_In_ PEPROCESS Process);

typedef struct _VOL_SLOT {
    PFLT_VOLUME Volume;                      // NULL = слот вільний
    WCHAR       Name[DS_VOLUME_NAME_CHARS];
} VOL_SLOT;

typedef struct _PROC_ENTRY {
    BOOLEAN   InUse;
    LONG      VolIdx;
    ULONG     Pid;
    CHAR      Name[DS_PROC_NAME_CHARS];
    ULONGLONG ReadOps, WriteOps, ReadBytes, WriteBytes;
    LONGLONG  LastTime;
} PROC_ENTRY;

static PFLT_FILTER g_Filter;
static PFLT_PORT   g_ServerPort;
static PFLT_PORT   g_ClientPort;
static KSPIN_LOCK  g_Lock;
static VOL_SLOT    g_Vols[DS_MAX_VOLUMES];
static PROC_ENTRY  g_Entries[DS_MAX_ENTRIES];
static ULONG       g_Dropped;

DRIVER_INITIALIZE DriverEntry;

/* ---------- допоміжні функції ---------- */

static BOOLEAN NameEquals(const WCHAR* a, const WCHAR* b)
{
    for (ULONG i = 0; i < DS_VOLUME_NAME_CHARS; i++) {
        if (a[i] != b[i]) return FALSE;
        if (a[i] == 0)    return TRUE;
    }
    return TRUE;
}

static VOID RecordIo(PFLT_VOLUME Volume, ULONG Pid, const CHAR* Name, BOOLEAN IsWrite, ULONG Length)
{
    KIRQL irql;
    LONG vi = -1, freeIdx = -1, found = -1;
    LARGE_INTEGER now;
    PROC_ENTRY* e;

    KeQuerySystemTime(&now);
    KeAcquireSpinLock(&g_Lock, &irql);

    for (LONG i = 0; i < DS_MAX_VOLUMES; i++) {
        if (g_Vols[i].Volume == Volume) { vi = i; break; }
    }
    if (vi < 0) {
        KeReleaseSpinLock(&g_Lock, irql);
        return;
    }

    for (LONG i = 0; i < DS_MAX_ENTRIES; i++) {
        e = &g_Entries[i];
        if (!e->InUse) {
            if (freeIdx < 0) freeIdx = i;
            continue;
        }
        if (e->VolIdx == vi && e->Pid == Pid &&
            RtlCompareMemory(e->Name, Name, DS_PROC_NAME_CHARS) == DS_PROC_NAME_CHARS) {
            found = i;
            break;
        }
    }

    if (found < 0) {
        if (freeIdx < 0) {
            g_Dropped++;
            KeReleaseSpinLock(&g_Lock, irql);
            return;
        }
        e = &g_Entries[freeIdx];
        RtlZeroMemory(e, sizeof(*e));
        e->InUse = TRUE;
        e->VolIdx = vi;
        e->Pid = Pid;
        RtlCopyMemory(e->Name, Name, DS_PROC_NAME_CHARS);
    }
    else {
        e = &g_Entries[found];
    }

    if (IsWrite) { e->WriteOps++; e->WriteBytes += Length; }
    else { e->ReadOps++;  e->ReadBytes += Length; }
    e->LastTime = now.QuadPart;

    KeReleaseSpinLock(&g_Lock, irql);
}

static VOID BuildReply(const DS_REQUEST* Req, DS_REPLY* Reply)
{
    KIRQL irql;
    BOOLEAN all = (Req->VolumeName[0] == 0);

    RtlZeroMemory(Reply, sizeof(*Reply));
    KeAcquireSpinLock(&g_Lock, &irql);

    for (LONG i = 0; i < DS_MAX_ENTRIES; i++) {
        PROC_ENTRY* e = &g_Entries[i];
        LONG j;
        DS_PROC_STAT* s = NULL;

        if (!e->InUse) continue;
        if (!all && !NameEquals(g_Vols[e->VolIdx].Name, Req->VolumeName)) continue;

        // Об'єднуємо записи одного процесу з різних томів
        for (j = 0; j < (LONG)Reply->Count; j++) {
            if (Reply->Entries[j].Pid == e->Pid &&
                RtlCompareMemory(Reply->Entries[j].Name, e->Name, DS_PROC_NAME_CHARS) == DS_PROC_NAME_CHARS) {
                s = &Reply->Entries[j];
                break;
            }
        }
        if (!s) {
            if (Reply->Count >= DS_MAX_REPLY_ENTRIES) continue;
            s = &Reply->Entries[Reply->Count++];
            s->Pid = e->Pid;
            RtlCopyMemory(s->Name, e->Name, DS_PROC_NAME_CHARS);
        }
        s->ReadOps += e->ReadOps;
        s->WriteOps += e->WriteOps;
        s->ReadBytes += e->ReadBytes;
        s->WriteBytes += e->WriteBytes;
        if (e->LastTime > s->LastTime) s->LastTime = e->LastTime;
    }
    Reply->Dropped = g_Dropped;

    KeReleaseSpinLock(&g_Lock, irql);
}

static VOID ResetCounters(VOID)
{
    KIRQL irql;
    KeAcquireSpinLock(&g_Lock, &irql);
    RtlZeroMemory(g_Entries, sizeof(g_Entries));
    g_Dropped = 0;
    KeReleaseSpinLock(&g_Lock, irql);
}

/* ---------- колбеки фільтра ---------- */

static FLT_PREOP_CALLBACK_STATUS
PreReadWrite(_Inout_ PFLT_CALLBACK_DATA Data,
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _Flt_CompletionContext_Outptr_ PVOID* CompletionContext)
{
    BOOLEAN isWrite;
    ULONG length, pid;
    PEPROCESS proc;
    CHAR name[DS_PROC_NAME_CHARS] = { 0 };

    UNREFERENCED_PARAMETER(CompletionContext);

    // Paging I/O виконується від імені System і дублює кешовані запити, тому його пропускаємо
    if (FlagOn(Data->Iopb->IrpFlags, IRP_PAGING_IO | IRP_SYNCHRONOUS_PAGING_IO))
        return FLT_PREOP_SUCCESS_NO_CALLBACK;

    isWrite = (Data->Iopb->MajorFunction == IRP_MJ_WRITE);
    length = isWrite ? Data->Iopb->Parameters.Write.Length
        : Data->Iopb->Parameters.Read.Length;
    if (length == 0)
        return FLT_PREOP_SUCCESS_NO_CALLBACK;

    pid = FltGetRequestorProcessId(Data);
    proc = FltGetRequestorProcess(Data);
    if (proc) {
        const CHAR* src = (const CHAR*)PsGetProcessImageFileName(proc);
        if (src) {
            for (ULONG i = 0; i < DS_PROC_NAME_CHARS - 1 && src[i]; i++)
                name[i] = src[i];
        }
    }

    RecordIo(FltObjects->Volume, pid, name, isWrite, length);
    return FLT_PREOP_SUCCESS_NO_CALLBACK;
}

static NTSTATUS
InstanceSetup(_In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ FLT_INSTANCE_SETUP_FLAGS Flags,
    _In_ DEVICE_TYPE VolumeDeviceType,
    _In_ FLT_FILESYSTEM_TYPE VolumeFilesystemType)
{
    WCHAR buf[DS_VOLUME_NAME_CHARS] = { 0 };
    UNICODE_STRING us;
    ULONG needed = 0;
    KIRQL irql;
    LONG slot = -1;

    UNREFERENCED_PARAMETER(Flags);

    if (VolumeDeviceType != FILE_DEVICE_DISK_FILE_SYSTEM ||
        VolumeFilesystemType == FLT_FSTYPE_RAW)
        return STATUS_FLT_DO_NOT_ATTACH;

    us.Buffer = buf;
    us.Length = 0;
    us.MaximumLength = (USHORT)((DS_VOLUME_NAME_CHARS - 1) * sizeof(WCHAR));
    if (!NT_SUCCESS(FltGetVolumeName(FltObjects->Volume, &us, &needed)))
        buf[0] = 0;

    KeAcquireSpinLock(&g_Lock, &irql);
    for (LONG i = 0; i < DS_MAX_VOLUMES; i++) {
        if (g_Vols[i].Volume == FltObjects->Volume) { slot = i; break; }
        if (g_Vols[i].Volume == NULL && slot < 0)    slot = i;
    }
    if (slot >= 0) {
        g_Vols[slot].Volume = FltObjects->Volume;
        RtlCopyMemory(g_Vols[slot].Name, buf, sizeof(buf));
    }
    KeReleaseSpinLock(&g_Lock, irql);

    return STATUS_SUCCESS;
}

static VOID
InstanceTeardownStart(_In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ FLT_INSTANCE_TEARDOWN_FLAGS Reason)
{
    KIRQL irql;
    UNREFERENCED_PARAMETER(Reason);

    KeAcquireSpinLock(&g_Lock, &irql);
    for (LONG i = 0; i < DS_MAX_VOLUMES; i++) {
        if (g_Vols[i].Volume == FltObjects->Volume) {
            for (LONG k = 0; k < DS_MAX_ENTRIES; k++) {
                if (g_Entries[k].InUse && g_Entries[k].VolIdx == i)
                    g_Entries[k].InUse = FALSE;
            }
            RtlZeroMemory(&g_Vols[i], sizeof(g_Vols[i]));
            break;
        }
    }
    KeReleaseSpinLock(&g_Lock, irql);
}

/* ---------- комунікація з програмою ---------- */

static NTSTATUS
ConnectNotify(_In_ PFLT_PORT ClientPort, _In_ PVOID ServerPortCookie,
    _In_ PVOID ConnectionContext, _In_ ULONG SizeOfContext,
    _Outptr_result_maybenull_ PVOID* ConnectionCookie)
{
    UNREFERENCED_PARAMETER(ServerPortCookie);
    UNREFERENCED_PARAMETER(ConnectionContext);
    UNREFERENCED_PARAMETER(SizeOfContext);

    g_ClientPort = ClientPort;
    *ConnectionCookie = NULL;
    return STATUS_SUCCESS;
}

static VOID DisconnectNotify(_In_opt_ PVOID ConnectionCookie)
{
    UNREFERENCED_PARAMETER(ConnectionCookie);
    FltCloseClientPort(g_Filter, &g_ClientPort);
}

static NTSTATUS
MessageNotify(_In_opt_ PVOID PortCookie,
    _In_reads_bytes_opt_(InputBufferLength) PVOID InputBuffer,
    _In_ ULONG InputBufferLength,
    _Out_writes_bytes_to_opt_(OutputBufferLength, *ReturnOutputBufferLength) PVOID OutputBuffer,
    _In_ ULONG OutputBufferLength,
    _Out_ PULONG ReturnOutputBufferLength)
{
    DS_REQUEST req;
    DS_REPLY* reply;
    NTSTATUS status = STATUS_SUCCESS;
    ULONG outSize;

    UNREFERENCED_PARAMETER(PortCookie);
    *ReturnOutputBufferLength = 0;

    if (InputBuffer == NULL || InputBufferLength < sizeof(DS_REQUEST))
        return STATUS_INVALID_PARAMETER;

    __try {
        RtlCopyMemory(&req, InputBuffer, sizeof(req));
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
    req.VolumeName[DS_VOLUME_NAME_CHARS - 1] = 0;

    switch (req.Command) {
    case DS_CMD_RESET:
        ResetCounters();
        return STATUS_SUCCESS;

    case DS_CMD_GET_STATS:
        if (OutputBuffer == NULL || OutputBufferLength < sizeof(DS_REPLY))
            return STATUS_BUFFER_TOO_SMALL;

        reply = (DS_REPLY*)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(DS_REPLY), DS_TAG);
        if (!reply) return STATUS_INSUFFICIENT_RESOURCES;

        BuildReply(&req, reply);
        outSize = FIELD_OFFSET(DS_REPLY, Entries) + reply->Count * sizeof(DS_PROC_STAT);

        __try {
            RtlCopyMemory(OutputBuffer, reply, outSize);
            *ReturnOutputBufferLength = outSize;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            status = GetExceptionCode();
        }
        ExFreePoolWithTag(reply, DS_TAG);
        return status;

    default:
        return STATUS_INVALID_PARAMETER;
    }
}

/* ---------- реєстрація та вивантаження ---------- */

static NTSTATUS Unload(_In_ FLT_FILTER_UNLOAD_FLAGS Flags)
{
    UNREFERENCED_PARAMETER(Flags);
    if (g_ServerPort) FltCloseCommunicationPort(g_ServerPort);
    FltUnregisterFilter(g_Filter);
    return STATUS_SUCCESS;
}

static CONST FLT_OPERATION_REGISTRATION g_Callbacks[] = {
    { IRP_MJ_READ,  0, PreReadWrite, NULL },
    { IRP_MJ_WRITE, 0, PreReadWrite, NULL },
    { IRP_MJ_OPERATION_END }
};

static CONST FLT_REGISTRATION g_Registration = {
    sizeof(FLT_REGISTRATION),   // Size
    FLT_REGISTRATION_VERSION,   // Version
    0,                          // Flags
    NULL,                       // ContextRegistration
    g_Callbacks,                // OperationRegistration
    Unload,                     // FilterUnloadCallback
    InstanceSetup,              // InstanceSetupCallback
    NULL,                       // InstanceQueryTeardownCallback
    InstanceTeardownStart,      // InstanceTeardownStartCallback
    NULL,                       // InstanceTeardownCompleteCallback
    NULL, NULL, NULL            // GenerateFileName / NormalizeNameComponent / NormalizeContextCleanup
};

NTSTATUS DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    NTSTATUS status;
    PSECURITY_DESCRIPTOR sd = NULL;
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING portName;

    UNREFERENCED_PARAMETER(RegistryPath);

    KeInitializeSpinLock(&g_Lock);

    status = FltRegisterFilter(DriverObject, &g_Registration, &g_Filter);
    if (!NT_SUCCESS(status)) return status;

    // Типовий дескриптор безпеки: доступ лише для SYSTEM та адміністраторів
    status = FltBuildDefaultSecurityDescriptor(&sd, FLT_PORT_ALL_ACCESS);
    if (NT_SUCCESS(status)) {
        RtlInitUnicodeString(&portName, DISKSTAT_PORT_NAME);
        InitializeObjectAttributes(&oa, &portName,
            OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, sd);
        status = FltCreateCommunicationPort(g_Filter, &g_ServerPort, &oa, NULL,
            ConnectNotify, DisconnectNotify, MessageNotify, 4);
        FltFreeSecurityDescriptor(sd);
    }

    if (NT_SUCCESS(status))
        status = FltStartFiltering(g_Filter);

    if (!NT_SUCCESS(status)) {
        if (g_ServerPort) FltCloseCommunicationPort(g_ServerPort);
        FltUnregisterFilter(g_Filter);
    }
    return status;
}