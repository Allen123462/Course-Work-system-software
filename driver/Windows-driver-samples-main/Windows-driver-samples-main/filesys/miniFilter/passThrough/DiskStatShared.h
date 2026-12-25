// Спільний заголовок: використовується і драйвером (kernel), і програмою на Qt (user mode).
#ifndef DISKSTAT_SHARED_H
#define DISKSTAT_SHARED_H

#ifdef _KERNEL_MODE
#include <fltKernel.h>
#else
#include <windows.h>
#endif

// Ім'я комунікаційного порту між драйвером і програмою
#define DISKSTAT_PORT_NAME    L"\\DiskStatPort"

#define DS_VOLUME_NAME_CHARS  64
#define DS_PROC_NAME_CHARS    16
#define DS_MAX_REPLY_ENTRIES  128

#define DS_CMD_GET_STATS      1
#define DS_CMD_RESET          2

#pragma pack(push, 8)

// Запит програми до драйвера
typedef struct _DS_REQUEST {
    ULONG Command;
    ULONG Reserved;
    // Ім'я тому, напр. \Device\HarddiskVolume3. Порожнє = усі томи.
    WCHAR VolumeName[DS_VOLUME_NAME_CHARS];
} DS_REQUEST;

// Статистика одного процесу
typedef struct _DS_PROC_STAT {
    ULONG     Pid;
    CHAR      Name[DS_PROC_NAME_CHARS];
    ULONGLONG ReadOps;
    ULONGLONG WriteOps;
    ULONGLONG ReadBytes;
    ULONGLONG WriteBytes;
    LONGLONG  LastTime;   // системний час, одиниці по 100 нс від 1601 року
} DS_PROC_STAT;

// Відповідь драйвера
typedef struct _DS_REPLY {
    ULONG        Count;     // скільки елементів у Entries заповнено
    ULONG        Dropped;   // скільки подій не записано через переповнення таблиці
    DS_PROC_STAT Entries[DS_MAX_REPLY_ENTRIES];
} DS_REPLY;

#pragma pack(pop)

#endif // DISKSTAT_SHARED_H