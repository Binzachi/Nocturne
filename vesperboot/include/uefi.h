#ifndef NOCTURNE_UEFI_H
#define NOCTURNE_UEFI_H

/*
 * x86-64 UEFI declarations used by VesperBoot.
 * Layouts and service order follow UEFI Specification 2.11. Function pointers
 * use the x86-64 firmware calling convention.
 */

#include <stddef.h>
#include <stdint.h>

/* Reject another architecture instead of silently using a different ABI. */
#if !defined(__x86_64__)
#error "VesperBoot requires the x86-64 UEFI ABI"
#endif
#define EFIAPI __attribute__((ms_abi))

typedef uint8_t BOOLEAN;
typedef uint16_t CHAR16;
typedef uint64_t UINTN;
typedef int64_t INTN;
typedef int16_t INT16;
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef int32_t INT32;
typedef uint64_t UINT64;
typedef uint64_t EFI_STATUS;
typedef void *EFI_HANDLE;
typedef void *EFI_EVENT;
typedef UINT64 EFI_PHYSICAL_ADDRESS;
typedef UINT64 EFI_VIRTUAL_ADDRESS;
typedef UINTN EFI_TPL;
typedef struct _EFI_DEVICE_PATH_PROTOCOL EFI_DEVICE_PATH_PROTOCOL;
typedef struct _EFI_MEMORY_DESCRIPTOR EFI_MEMORY_DESCRIPTOR;
typedef struct _EFI_OPEN_PROTOCOL_INFORMATION_ENTRY EFI_OPEN_PROTOCOL_INFORMATION_ENTRY;
typedef struct _EFI_CONFIGURATION_TABLE EFI_CONFIGURATION_TABLE;

#define EFI_SUCCESS              UINT64_C(0)
#define EFI_LOAD_ERROR           UINT64_C(0x8000000000000001)
#define EFI_INVALID_PARAMETER    UINT64_C(0x8000000000000002)
#define EFI_UNSUPPORTED          UINT64_C(0x8000000000000003)
#define EFI_BAD_BUFFER_SIZE      UINT64_C(0x8000000000000004)
#define EFI_BUFFER_TOO_SMALL     UINT64_C(0x8000000000000005)
#define EFI_NOT_READY            UINT64_C(0x8000000000000006)
#define EFI_DEVICE_ERROR         UINT64_C(0x8000000000000007)
#define EFI_WRITE_PROTECTED      UINT64_C(0x8000000000000008)
#define EFI_OUT_OF_RESOURCES     UINT64_C(0x8000000000000009)
#define EFI_VOLUME_CORRUPTED     UINT64_C(0x800000000000000A)
#define EFI_NO_MEDIA             UINT64_C(0x800000000000000C)
#define EFI_MEDIA_CHANGED        UINT64_C(0x800000000000000D)
#define EFI_NOT_FOUND            UINT64_C(0x800000000000000E)
#define EFI_ACCESS_DENIED        UINT64_C(0x800000000000000F)
#define EFI_ALREADY_STARTED      UINT64_C(0x8000000000000014)
#define EFI_ABORTED              UINT64_C(0x8000000000000015)
#define EFI_TIMEOUT              UINT64_C(0x8000000000000012)
#define EFI_SECURITY_VIOLATION   UINT64_C(0x800000000000001A)
#define EFI_CRC_ERROR            UINT64_C(0x800000000000001B)
#define EFI_COMPROMISED_DATA     UINT64_C(0x8000000000000021)
#define EFI_ERROR(status)        ((((EFI_STATUS)(status)) >> 63) != 0)

#define EFI_ALLOCATE_ANY_PAGES   UINT32_C(0)
#define EFI_LOADER_CODE          UINT32_C(1)
#define EFI_LOADER_DATA          UINT32_C(2)
#define EFI_MEMORY_ACPI_RECLAIM  UINT32_C(9)
#define EFI_PAGE_SIZE            ((UINTN)4096)

#define EFI_FILE_MODE_READ       UINT64_C(0x0000000000000001)
#define EFI_FILE_MODE_WRITE      UINT64_C(0x0000000000000002)
#define EFI_FILE_MODE_CREATE     UINT64_C(0x8000000000000000)
#define EFI_FILE_READ_ONLY       UINT64_C(0x0000000000000001)
#define EFI_OPEN_PROTOCOL_BY_DRIVER UINT32_C(0x00000010)
#define EFI_OPEN_PROTOCOL_GET_PROTOCOL UINT32_C(0x00000002)

#define EVT_TIMER                UINT32_C(0x80000000)
#define TPL_APPLICATION          ((UINTN)4)
#define TIMER_PERIODIC           ((UINT32)1)
#define TIMER_RELATIVE           ((UINT32)2)

typedef struct __attribute__((aligned(8))) {
    UINT32 Data1;
    UINT16 Data2;
    UINT16 Data3;
    UINT8 Data4[8];
} EFI_GUID;

typedef struct _EFI_RNG_PROTOCOL EFI_RNG_PROTOCOL;
typedef EFI_STATUS (EFIAPI *EFI_RNG_GET_INFO)(EFI_RNG_PROTOCOL *, UINTN *, EFI_GUID *);
typedef EFI_STATUS (EFIAPI *EFI_RNG_GET_RNG)(EFI_RNG_PROTOCOL *, EFI_GUID *, UINTN, UINT8 *);
struct _EFI_RNG_PROTOCOL {
    EFI_RNG_GET_INFO GetInfo;
    EFI_RNG_GET_RNG GetRNG;
};

typedef struct {
    EFI_GUID PartitionTypeGUID;
    EFI_GUID UniquePartitionGUID;
    UINT64 StartingLBA;
    UINT64 EndingLBA;
    UINT64 Attributes;
    CHAR16 PartitionName[36];
} EFI_GPT_PARTITION_ENTRY;

#pragma pack(push, 1)
typedef struct {
    UINT32 Revision;
    UINT32 Type;
    UINT8 System;
    UINT8 Reserved[7];
    union {
        UINT8 Mbr[128];
        EFI_GPT_PARTITION_ENTRY Gpt;
    } Info;
} EFI_PARTITION_INFO_PROTOCOL;
#pragma pack(pop)

typedef struct {
    UINT32 MediaId;
    BOOLEAN RemovableMedia;
    BOOLEAN MediaPresent;
    BOOLEAN LogicalPartition;
    BOOLEAN ReadOnly;
    BOOLEAN WriteCaching;
    UINT32 BlockSize;
    UINT32 IoAlign;
    UINT64 LastBlock;
    UINT64 LowestAlignedLba;
    UINT32 LogicalBlocksPerPhysicalBlock;
    UINT32 OptimalTransferLengthGranularity;
} EFI_BLOCK_IO_MEDIA;

typedef struct _EFI_BLOCK_IO_PROTOCOL EFI_BLOCK_IO_PROTOCOL;
typedef EFI_STATUS (EFIAPI *EFI_BLOCK_IO_RESET)(EFI_BLOCK_IO_PROTOCOL *, BOOLEAN);
typedef EFI_STATUS (EFIAPI *EFI_BLOCK_IO_READ_BLOCKS)(EFI_BLOCK_IO_PROTOCOL *, UINT32, UINT64, UINTN, void *);
typedef EFI_STATUS (EFIAPI *EFI_BLOCK_IO_WRITE_BLOCKS)(EFI_BLOCK_IO_PROTOCOL *, UINT32, UINT64, UINTN, void *);
typedef EFI_STATUS (EFIAPI *EFI_BLOCK_IO_FLUSH_BLOCKS)(EFI_BLOCK_IO_PROTOCOL *);
struct _EFI_BLOCK_IO_PROTOCOL {
    UINT64 Revision;
    EFI_BLOCK_IO_MEDIA *Media;
    EFI_BLOCK_IO_RESET Reset;
    EFI_BLOCK_IO_READ_BLOCKS ReadBlocks;
    EFI_BLOCK_IO_WRITE_BLOCKS WriteBlocks;
    EFI_BLOCK_IO_FLUSH_BLOCKS FlushBlocks;
};

typedef struct {
    UINT64 Signature;
    UINT32 Revision;
    UINT32 HeaderSize;
    UINT32 CRC32;
    UINT32 Reserved;
} EFI_TABLE_HEADER;

typedef struct {
    UINT16 ScanCode;
    CHAR16 UnicodeChar;
} EFI_INPUT_KEY;

/* EFI_SIMPLE_TEXT_INPUT_PROTOCOL scan codes from the UEFI console tables. */
#define EFI_SCAN_UP UINT16_C(0x0001)
#define EFI_SCAN_DOWN UINT16_C(0x0002)
#define EFI_SCAN_RIGHT UINT16_C(0x0003)
#define EFI_SCAN_LEFT UINT16_C(0x0004)
#define EFI_SCAN_ESC UINT16_C(0x0017)

typedef struct _EFI_SIMPLE_TEXT_INPUT_PROTOCOL EFI_SIMPLE_TEXT_INPUT_PROTOCOL;
typedef struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;
typedef struct _EFI_BOOT_SERVICES EFI_BOOT_SERVICES;
typedef struct _EFI_RUNTIME_SERVICES EFI_RUNTIME_SERVICES;
typedef struct _EFI_TIME EFI_TIME;
typedef struct _EFI_TIME_CAPABILITIES EFI_TIME_CAPABILITIES;
typedef EFI_TPL (EFIAPI *EFI_RAISE_TPL)(EFI_TPL);
typedef void (EFIAPI *EFI_RESTORE_TPL)(EFI_TPL);
typedef EFI_STATUS (EFIAPI *EFI_GET_MEMORY_MAP)(UINTN *, EFI_MEMORY_DESCRIPTOR *, UINTN *, UINTN *, UINT32 *);
typedef EFI_STATUS (EFIAPI *EFI_GET_TIME)(EFI_TIME *, EFI_TIME_CAPABILITIES *);
typedef EFI_STATUS (EFIAPI *EFI_SET_TIME)(EFI_TIME *);
typedef EFI_STATUS (EFIAPI *EFI_GET_WAKEUP_TIME)(BOOLEAN *, BOOLEAN *, EFI_TIME *);
typedef EFI_STATUS (EFIAPI *EFI_SET_WAKEUP_TIME)(BOOLEAN, EFI_TIME *);
typedef EFI_STATUS (EFIAPI *EFI_SET_VIRTUAL_ADDRESS_MAP)(UINTN, UINTN, UINT32, EFI_MEMORY_DESCRIPTOR *);
typedef EFI_STATUS (EFIAPI *EFI_CONVERT_POINTER)(UINTN, void **);
typedef EFI_STATUS (EFIAPI *EFI_GET_NEXT_VARIABLE_NAME)(UINTN *, CHAR16 *, EFI_GUID *);
typedef EFI_STATUS (EFIAPI *EFI_GET_NEXT_HIGH_MONOTONIC_COUNT)(UINT32 *);
typedef EFI_STATUS (EFIAPI *EFI_SIGNAL_EVENT)(EFI_EVENT);
typedef EFI_STATUS (EFIAPI *EFI_CHECK_EVENT)(EFI_EVENT);
typedef EFI_STATUS (EFIAPI *EFI_REINSTALL_PROTOCOL_INTERFACE)(EFI_HANDLE, EFI_GUID *, void *, void *);
typedef EFI_STATUS (EFIAPI *EFI_REGISTER_PROTOCOL_NOTIFY)(EFI_GUID *, EFI_EVENT, void **);
typedef EFI_STATUS (EFIAPI *EFI_LOCATE_HANDLE)(UINT32, EFI_GUID *, void *, UINTN *, EFI_HANDLE *);
typedef EFI_STATUS (EFIAPI *EFI_EXIT)(EFI_HANDLE, EFI_STATUS, UINTN, CHAR16 *);
typedef EFI_STATUS (EFIAPI *EFI_EXIT_BOOT_SERVICES)(EFI_HANDLE, UINTN);
typedef EFI_STATUS (EFIAPI *EFI_DISCONNECT_CONTROLLER)(EFI_HANDLE, EFI_HANDLE, EFI_HANDLE);
typedef EFI_STATUS (EFIAPI *EFI_OPEN_PROTOCOL_INFORMATION)(EFI_HANDLE, EFI_GUID *, EFI_OPEN_PROTOCOL_INFORMATION_ENTRY **, UINTN *);
typedef EFI_STATUS (EFIAPI *EFI_PROTOCOLS_PER_HANDLE)(EFI_HANDLE, EFI_GUID ***, UINTN *);

typedef enum {
    EfiResetCold = 0,
    EfiResetWarm = 1,
    EfiResetShutdown = 2,
    EfiResetPlatformSpecific = 3
} EFI_RESET_TYPE;

typedef void (EFIAPI *EFI_RESET_SYSTEM)(EFI_RESET_TYPE, EFI_STATUS, UINTN, void *);

typedef EFI_STATUS (EFIAPI *EFI_INPUT_RESET)(EFI_SIMPLE_TEXT_INPUT_PROTOCOL *, BOOLEAN);
typedef EFI_STATUS (EFIAPI *EFI_READ_KEY_STROKE)(EFI_SIMPLE_TEXT_INPUT_PROTOCOL *, EFI_INPUT_KEY *);

typedef struct _EFI_SIMPLE_POINTER_PROTOCOL EFI_SIMPLE_POINTER_PROTOCOL;
typedef struct _EFI_ABSOLUTE_POINTER_PROTOCOL EFI_ABSOLUTE_POINTER_PROTOCOL;
typedef struct {
    UINT64 ResolutionX;
    UINT64 ResolutionY;
    UINT64 ResolutionZ;
    BOOLEAN LeftButton;
    BOOLEAN RightButton;
} EFI_SIMPLE_POINTER_MODE;
typedef struct {
    INT32 RelativeMovementX;
    INT32 RelativeMovementY;
    INT32 RelativeMovementZ;
    BOOLEAN LeftButton;
    BOOLEAN RightButton;
} EFI_SIMPLE_POINTER_STATE;
typedef EFI_STATUS (EFIAPI *EFI_SIMPLE_POINTER_RESET)(EFI_SIMPLE_POINTER_PROTOCOL *, BOOLEAN);
typedef EFI_STATUS (EFIAPI *EFI_SIMPLE_POINTER_GET_STATE)(EFI_SIMPLE_POINTER_PROTOCOL *, EFI_SIMPLE_POINTER_STATE *);
struct _EFI_SIMPLE_POINTER_PROTOCOL {
    EFI_SIMPLE_POINTER_RESET Reset;
    EFI_SIMPLE_POINTER_GET_STATE GetState;
    EFI_EVENT WaitForInput;
    EFI_SIMPLE_POINTER_MODE *Mode;
};

typedef struct {
    UINT64 AbsoluteMinX;
    UINT64 AbsoluteMinY;
    UINT64 AbsoluteMinZ;
    UINT64 AbsoluteMaxX;
    UINT64 AbsoluteMaxY;
    UINT64 AbsoluteMaxZ;
    UINT32 Attributes;
} EFI_ABSOLUTE_POINTER_MODE;
typedef struct {
    UINT64 CurrentX;
    UINT64 CurrentY;
    UINT64 CurrentZ;
    UINT32 ActiveButtons;
} EFI_ABSOLUTE_POINTER_STATE;
typedef EFI_STATUS (EFIAPI *EFI_ABSOLUTE_POINTER_RESET)(EFI_ABSOLUTE_POINTER_PROTOCOL *, BOOLEAN);
typedef EFI_STATUS (EFIAPI *EFI_ABSOLUTE_POINTER_GET_STATE)(EFI_ABSOLUTE_POINTER_PROTOCOL *, EFI_ABSOLUTE_POINTER_STATE *);
struct _EFI_ABSOLUTE_POINTER_PROTOCOL {
    EFI_ABSOLUTE_POINTER_RESET Reset;
    EFI_ABSOLUTE_POINTER_GET_STATE GetState;
    EFI_EVENT WaitForInput;
    EFI_ABSOLUTE_POINTER_MODE *Mode;
};

struct _EFI_SIMPLE_TEXT_INPUT_PROTOCOL {
    EFI_INPUT_RESET Reset;
    EFI_READ_KEY_STROKE ReadKeyStroke;
    EFI_EVENT WaitForKey;
};

typedef EFI_STATUS (EFIAPI *EFI_TEXT_RESET)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, BOOLEAN);
typedef EFI_STATUS (EFIAPI *EFI_TEXT_OUTPUT_STRING)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, CHAR16 *);
typedef EFI_STATUS (EFIAPI *EFI_TEXT_TEST_STRING)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, CHAR16 *);
typedef EFI_STATUS (EFIAPI *EFI_TEXT_QUERY_MODE)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, UINTN, UINTN *, UINTN *);
typedef EFI_STATUS (EFIAPI *EFI_TEXT_SET_MODE)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, UINTN);
typedef EFI_STATUS (EFIAPI *EFI_TEXT_SET_ATTRIBUTE)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, UINTN);
typedef EFI_STATUS (EFIAPI *EFI_TEXT_CLEAR_SCREEN)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *);
typedef EFI_STATUS (EFIAPI *EFI_TEXT_SET_CURSOR_POSITION)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, UINTN, UINTN);
typedef EFI_STATUS (EFIAPI *EFI_TEXT_ENABLE_CURSOR)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, BOOLEAN);

struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
    EFI_TEXT_RESET Reset;
    EFI_TEXT_OUTPUT_STRING OutputString;
    EFI_TEXT_TEST_STRING TestString;
    EFI_TEXT_QUERY_MODE QueryMode;
    EFI_TEXT_SET_MODE SetMode;
    EFI_TEXT_SET_ATTRIBUTE SetAttribute;
    EFI_TEXT_CLEAR_SCREEN ClearScreen;
    EFI_TEXT_SET_CURSOR_POSITION SetCursorPosition;
    EFI_TEXT_ENABLE_CURSOR EnableCursor;
    struct _EFI_SIMPLE_TEXT_OUTPUT_MODE *Mode;
};

typedef struct _EFI_SIMPLE_TEXT_OUTPUT_MODE {
    UINTN MaxMode;
    UINTN Mode;
    UINTN Attribute;
    UINTN CursorColumn;
    UINTN CursorRow;
    BOOLEAN CursorVisible;
} EFI_SIMPLE_TEXT_OUTPUT_MODE;

typedef EFI_STATUS (EFIAPI *EFI_ALLOCATE_POOL)(UINT32, UINTN, void **);
typedef EFI_STATUS (EFIAPI *EFI_FREE_POOL)(void *);
typedef EFI_STATUS (EFIAPI *EFI_ALLOCATE_PAGES)(UINT32, UINT32, UINTN, EFI_PHYSICAL_ADDRESS *);
typedef EFI_STATUS (EFIAPI *EFI_FREE_PAGES)(EFI_PHYSICAL_ADDRESS, UINTN);
typedef void (EFIAPI *EFI_EVENT_NOTIFY)(EFI_EVENT, void *);
typedef EFI_STATUS (EFIAPI *EFI_CREATE_EVENT)(UINT32, UINTN, EFI_EVENT_NOTIFY, void *, EFI_EVENT *);
typedef EFI_STATUS (EFIAPI *EFI_SET_TIMER)(EFI_EVENT, UINT32, UINT64);
typedef EFI_STATUS (EFIAPI *EFI_WAIT_FOR_EVENT)(UINTN, EFI_EVENT *, UINTN *);
typedef EFI_STATUS (EFIAPI *EFI_CLOSE_EVENT)(EFI_EVENT);
typedef EFI_STATUS (EFIAPI *EFI_HANDLE_PROTOCOL)(EFI_HANDLE, EFI_GUID *, void **);
typedef EFI_STATUS (EFIAPI *EFI_IMAGE_LOAD)(BOOLEAN, EFI_HANDLE, EFI_DEVICE_PATH_PROTOCOL *, void *, UINTN, EFI_HANDLE *);
typedef EFI_STATUS (EFIAPI *EFI_IMAGE_START)(EFI_HANDLE, UINTN *, CHAR16 **);
typedef EFI_STATUS (EFIAPI *EFI_IMAGE_UNLOAD)(EFI_HANDLE);
typedef EFI_STATUS (EFIAPI *EFI_STALL)(UINTN);
typedef EFI_STATUS (EFIAPI *EFI_SET_WATCHDOG_TIMER)(UINTN, UINT64, UINTN, CHAR16 *);
typedef EFI_STATUS (EFIAPI *EFI_CONNECT_CONTROLLER)(EFI_HANDLE, EFI_HANDLE *, EFI_DEVICE_PATH_PROTOCOL *, BOOLEAN);
typedef EFI_STATUS (EFIAPI *EFI_LOCATE_PROTOCOL)(EFI_GUID *, void *, void **);
typedef EFI_STATUS (EFIAPI *EFI_LOCATE_HANDLE_BUFFER)(UINT32, EFI_GUID *, void *, UINTN *, EFI_HANDLE **);
typedef EFI_STATUS (EFIAPI *EFI_OPEN_PROTOCOL)(EFI_HANDLE, EFI_GUID *, void **, EFI_HANDLE, EFI_HANDLE, UINT32);
typedef EFI_STATUS (EFIAPI *EFI_CLOSE_PROTOCOL)(EFI_HANDLE, EFI_GUID *, EFI_HANDLE, EFI_HANDLE);
typedef EFI_STATUS (EFIAPI *EFI_LOCATE_DEVICE_PATH)(EFI_GUID *, EFI_DEVICE_PATH_PROTOCOL **, EFI_HANDLE *);
typedef EFI_STATUS (EFIAPI *EFI_GET_NEXT_MONOTONIC_COUNT)(UINT64 *);
typedef EFI_STATUS (EFIAPI *EFI_INSTALL_PROTOCOL_INTERFACE)(EFI_HANDLE *, EFI_GUID *, UINT32, void *);
typedef EFI_STATUS (EFIAPI *EFI_UNINSTALL_PROTOCOL_INTERFACE)(EFI_HANDLE, EFI_GUID *, void *);
typedef EFI_STATUS (EFIAPI *EFI_INSTALL_CONFIGURATION_TABLE)(EFI_GUID *, void *);
typedef EFI_STATUS (EFIAPI *EFI_GET_VARIABLE)(CHAR16 *, EFI_GUID *, UINT32 *, UINTN *, void *);
typedef EFI_STATUS (EFIAPI *EFI_SET_VARIABLE)(CHAR16 *, EFI_GUID *, UINT32, UINTN, void *);

struct _EFI_BOOT_SERVICES {
    EFI_TABLE_HEADER Hdr;
    EFI_RAISE_TPL RaiseTPL;
    EFI_RESTORE_TPL RestoreTPL;
    EFI_ALLOCATE_PAGES AllocatePages;
    EFI_FREE_PAGES FreePages;
    EFI_GET_MEMORY_MAP GetMemoryMap;
    EFI_ALLOCATE_POOL AllocatePool;
    EFI_FREE_POOL FreePool;
    EFI_CREATE_EVENT CreateEvent;
    EFI_SET_TIMER SetTimer;
    EFI_WAIT_FOR_EVENT WaitForEvent;
    EFI_SIGNAL_EVENT SignalEvent;
    EFI_CLOSE_EVENT CloseEvent;
    EFI_CHECK_EVENT CheckEvent;
    EFI_INSTALL_PROTOCOL_INTERFACE InstallProtocolInterface;
    EFI_REINSTALL_PROTOCOL_INTERFACE ReinstallProtocolInterface;
    EFI_UNINSTALL_PROTOCOL_INTERFACE UninstallProtocolInterface;
    EFI_HANDLE_PROTOCOL HandleProtocol;
    void *Reserved;
    EFI_REGISTER_PROTOCOL_NOTIFY RegisterProtocolNotify;
    EFI_LOCATE_HANDLE LocateHandle;
    EFI_LOCATE_DEVICE_PATH LocateDevicePath;
    EFI_INSTALL_CONFIGURATION_TABLE InstallConfigurationTable;
    EFI_IMAGE_LOAD LoadImage;
    EFI_IMAGE_START StartImage;
    EFI_EXIT Exit;
    EFI_IMAGE_UNLOAD UnloadImage;
    EFI_EXIT_BOOT_SERVICES ExitBootServices;
    EFI_GET_NEXT_MONOTONIC_COUNT GetNextMonotonicCount;
    EFI_STALL Stall;
    EFI_SET_WATCHDOG_TIMER SetWatchdogTimer;
    EFI_CONNECT_CONTROLLER ConnectController;
    EFI_DISCONNECT_CONTROLLER DisconnectController;
    EFI_OPEN_PROTOCOL OpenProtocol;
    EFI_CLOSE_PROTOCOL CloseProtocol;
    EFI_OPEN_PROTOCOL_INFORMATION OpenProtocolInformation;
    EFI_PROTOCOLS_PER_HANDLE ProtocolsPerHandle;
    EFI_LOCATE_HANDLE_BUFFER LocateHandleBuffer;
    EFI_LOCATE_PROTOCOL LocateProtocol;
};

struct _EFI_RUNTIME_SERVICES {
    EFI_TABLE_HEADER Hdr;
    EFI_GET_TIME GetTime;
    EFI_SET_TIME SetTime;
    EFI_GET_WAKEUP_TIME GetWakeupTime;
    EFI_SET_WAKEUP_TIME SetWakeupTime;
    EFI_SET_VIRTUAL_ADDRESS_MAP SetVirtualAddressMap;
    EFI_CONVERT_POINTER ConvertPointer;
    EFI_GET_VARIABLE GetVariable;
    EFI_GET_NEXT_VARIABLE_NAME GetNextVariableName;
    EFI_SET_VARIABLE SetVariable;
    EFI_GET_NEXT_HIGH_MONOTONIC_COUNT GetNextHighMonotonicCount;
    EFI_RESET_SYSTEM ResetSystem;
};

struct _EFI_MEMORY_DESCRIPTOR {
    UINT32 Type;
    EFI_PHYSICAL_ADDRESS PhysicalStart;
    EFI_VIRTUAL_ADDRESS VirtualStart;
    UINT64 NumberOfPages;
    UINT64 Attribute;
};

struct _EFI_OPEN_PROTOCOL_INFORMATION_ENTRY {
    EFI_HANDLE AgentHandle;
    EFI_HANDLE ControllerHandle;
    UINT32 Attributes;
    UINT32 OpenCount;
};

typedef struct {
    EFI_TABLE_HEADER Hdr;
    CHAR16 *FirmwareVendor;
    UINT32 FirmwareRevision;
    EFI_HANDLE ConsoleInHandle;
    EFI_SIMPLE_TEXT_INPUT_PROTOCOL *ConIn;
    EFI_HANDLE ConsoleOutHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *ConOut;
    EFI_HANDLE StandardErrorHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *StdErr;
    EFI_RUNTIME_SERVICES *RuntimeServices;
    EFI_BOOT_SERVICES *BootServices;
    UINTN NumberOfTableEntries;
    EFI_CONFIGURATION_TABLE *ConfigurationTable;
} EFI_SYSTEM_TABLE;

struct _EFI_CONFIGURATION_TABLE {
    EFI_GUID VendorGuid;
    void *VendorTable;
};

typedef struct {
    UINT32 Version;
    UINT32 HorizontalResolution;
    UINT32 VerticalResolution;
    UINT32 PixelFormat;
    UINT32 PixelInformation[4];
    UINT32 PixelsPerScanLine;
} EFI_GRAPHICS_OUTPUT_MODE_INFORMATION;

typedef struct {
    UINT8 Blue;
    UINT8 Green;
    UINT8 Red;
    UINT8 Reserved;
} EFI_GRAPHICS_OUTPUT_BLT_PIXEL;

typedef struct {
    UINT32 MaxMode;
    UINT32 Mode;
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info;
    UINTN SizeOfInfo;
    EFI_PHYSICAL_ADDRESS FrameBufferBase;
    UINTN FrameBufferSize;
} EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE;

typedef struct _EFI_GRAPHICS_OUTPUT_PROTOCOL EFI_GRAPHICS_OUTPUT_PROTOCOL;
typedef EFI_STATUS (EFIAPI *EFI_GRAPHICS_QUERY_MODE)(EFI_GRAPHICS_OUTPUT_PROTOCOL *, UINT32, UINTN *, EFI_GRAPHICS_OUTPUT_MODE_INFORMATION **);
typedef EFI_STATUS (EFIAPI *EFI_GRAPHICS_SET_MODE)(EFI_GRAPHICS_OUTPUT_PROTOCOL *, UINT32);
typedef EFI_STATUS (EFIAPI *EFI_GRAPHICS_BLT)(EFI_GRAPHICS_OUTPUT_PROTOCOL *, EFI_GRAPHICS_OUTPUT_BLT_PIXEL *, UINT32, UINTN, UINTN, UINTN, UINTN, UINTN, UINTN, UINTN);

struct _EFI_GRAPHICS_OUTPUT_PROTOCOL {
    EFI_GRAPHICS_QUERY_MODE QueryMode;
    EFI_GRAPHICS_SET_MODE SetMode;
    EFI_GRAPHICS_BLT Blt;
    EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *Mode;
};

typedef struct {
    UINT32 Revision;
    EFI_HANDLE ParentHandle;
    EFI_SYSTEM_TABLE *SystemTable;
    EFI_HANDLE DeviceHandle;
    EFI_DEVICE_PATH_PROTOCOL *FilePath;
    void *Reserved;
    UINT32 LoadOptionsSize;
    void *LoadOptions;
    void *ImageBase;
    UINT64 ImageSize;
    UINT32 ImageCodeType;
    UINT32 ImageDataType;
    EFI_IMAGE_UNLOAD Unload;
} EFI_LOADED_IMAGE_PROTOCOL;

typedef struct _EFI_LOAD_FILE2_PROTOCOL EFI_LOAD_FILE2_PROTOCOL;
typedef EFI_STATUS (EFIAPI *EFI_LOAD_FILE2)(EFI_LOAD_FILE2_PROTOCOL *,
    EFI_DEVICE_PATH_PROTOCOL *, BOOLEAN, UINTN *, void *);
struct _EFI_LOAD_FILE2_PROTOCOL {
    EFI_LOAD_FILE2 LoadFile;
};

typedef struct _EFI_FILE_PROTOCOL EFI_FILE_PROTOCOL;
typedef struct _EFI_SIMPLE_FILE_SYSTEM_PROTOCOL EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;
typedef struct {
    EFI_EVENT Event;
    EFI_STATUS Status;
    UINTN BufferSize;
    void *Buffer;
} EFI_FILE_IO_TOKEN;
typedef EFI_STATUS (EFIAPI *EFI_SIMPLE_FILE_SYSTEM_OPEN_VOLUME)(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *, EFI_FILE_PROTOCOL **);
typedef EFI_STATUS (EFIAPI *EFI_FILE_OPEN)(EFI_FILE_PROTOCOL *, EFI_FILE_PROTOCOL **, CHAR16 *, UINT64, UINT64);
typedef EFI_STATUS (EFIAPI *EFI_FILE_OPEN_EX)(EFI_FILE_PROTOCOL *, EFI_FILE_PROTOCOL **, CHAR16 *, UINT64, UINT64, EFI_FILE_IO_TOKEN *);
typedef EFI_STATUS (EFIAPI *EFI_FILE_CLOSE)(EFI_FILE_PROTOCOL *);
typedef EFI_STATUS (EFIAPI *EFI_FILE_DELETE)(EFI_FILE_PROTOCOL *);
typedef EFI_STATUS (EFIAPI *EFI_FILE_READ)(EFI_FILE_PROTOCOL *, UINTN *, void *);
typedef EFI_STATUS (EFIAPI *EFI_FILE_READ_EX)(EFI_FILE_PROTOCOL *, EFI_FILE_IO_TOKEN *);
typedef EFI_STATUS (EFIAPI *EFI_FILE_WRITE)(EFI_FILE_PROTOCOL *, UINTN *, void *);
typedef EFI_STATUS (EFIAPI *EFI_FILE_WRITE_EX)(EFI_FILE_PROTOCOL *, EFI_FILE_IO_TOKEN *);
typedef EFI_STATUS (EFIAPI *EFI_FILE_GET_POSITION)(EFI_FILE_PROTOCOL *, UINT64 *);
typedef EFI_STATUS (EFIAPI *EFI_FILE_SET_POSITION)(EFI_FILE_PROTOCOL *, UINT64);
typedef EFI_STATUS (EFIAPI *EFI_FILE_GET_INFO)(EFI_FILE_PROTOCOL *, EFI_GUID *, UINTN *, void *);
typedef EFI_STATUS (EFIAPI *EFI_FILE_SET_INFO)(EFI_FILE_PROTOCOL *, EFI_GUID *, UINTN, void *);
typedef EFI_STATUS (EFIAPI *EFI_FILE_FLUSH)(EFI_FILE_PROTOCOL *);
typedef EFI_STATUS (EFIAPI *EFI_FILE_FLUSH_EX)(EFI_FILE_PROTOCOL *, EFI_FILE_IO_TOKEN *);

struct _EFI_TIME {
    UINT16 Year;
    UINT8 Month;
    UINT8 Day;
    UINT8 Hour;
    UINT8 Minute;
    UINT8 Second;
    UINT8 Pad1;
    UINT32 Nanosecond;
    INT16 TimeZone;
    UINT8 Daylight;
    UINT8 Pad2;
};

struct _EFI_TIME_CAPABILITIES {
    UINT32 Resolution;
    UINT32 Accuracy;
    BOOLEAN SetsToZero;
};

typedef struct {
    UINT64 Size;
    UINT64 FileSize;
    UINT64 PhysicalSize;
    EFI_TIME CreateTime;
    EFI_TIME LastAccessTime;
    EFI_TIME ModificationTime;
    UINT64 Attribute;
    CHAR16 FileName[1];
} EFI_FILE_INFO;

typedef struct {
    UINT64 Size;
    BOOLEAN ReadOnly;
    UINT64 VolumeSize;
    UINT64 FreeSpace;
    UINT32 BlockSize;
    CHAR16 VolumeLabel[1];
} EFI_FILE_SYSTEM_INFO;

struct _EFI_FILE_PROTOCOL {
    UINT64 Revision;
    EFI_FILE_OPEN Open;
    EFI_FILE_CLOSE Close;
    EFI_FILE_DELETE Delete;
    EFI_FILE_READ Read;
    EFI_FILE_WRITE Write;
    EFI_FILE_GET_POSITION GetPosition;
    EFI_FILE_SET_POSITION SetPosition;
    EFI_FILE_GET_INFO GetInfo;
    EFI_FILE_SET_INFO SetInfo;
    EFI_FILE_FLUSH Flush;
    EFI_FILE_OPEN_EX OpenEx;
    EFI_FILE_READ_EX ReadEx;
    EFI_FILE_WRITE_EX WriteEx;
    EFI_FILE_FLUSH_EX FlushEx;
};

struct _EFI_SIMPLE_FILE_SYSTEM_PROTOCOL {
    UINT64 Revision;
    EFI_SIMPLE_FILE_SYSTEM_OPEN_VOLUME OpenVolume;
};

#define EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID \
    {0x9042A9DE, 0x23DC, 0x4A38, {0x96,0xFB,0x7A,0xDE,0xD0,0x80,0x51,0x6A}}
#define EFI_SIMPLE_POINTER_PROTOCOL_GUID \
    {0x31878C87, 0x0B75, 0x11D5, {0x9A,0x4F,0x00,0x90,0x27,0x3F,0xC1,0x4D}}
#define EFI_ABSOLUTE_POINTER_PROTOCOL_GUID \
    {0x8D59D32B, 0xC655, 0x4AE9, {0x9B,0x15,0xF2,0x59,0x04,0x99,0x2A,0x43}}
#define EFI_ABSP_SupportsAltActive UINT32_C(0x00000001)
#define EFI_ABSP_SupportsPressureAsZ UINT32_C(0x00000002)
#define EFI_ABSP_TouchActive UINT32_C(0x00000001)
#define EFI_ABSP_AltActive UINT32_C(0x00000002)
#define EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID \
    {0x964E5B22, 0x6459, 0x11D2, {0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B}}
#define EFI_LOADED_IMAGE_PROTOCOL_GUID \
    {0x5B1B31A1, 0x9562, 0x11D2, {0x8E,0x3F,0x00,0xA0,0xC9,0x69,0x72,0x3B}}
#define EFI_FILE_INFO_GUID \
    {0x09576E92, 0x6D3F, 0x11D2, {0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B}}
#define EFI_FILE_SYSTEM_INFO_GUID \
    {0x09576E93, 0x6D3F, 0x11D2, {0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B}}
#define EFI_DEVICE_PATH_PROTOCOL_GUID \
    {0x09576E91, 0x6D3F, 0x11D2, {0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B}}
#define EFI_HTTP_SERVICE_BINDING_PROTOCOL_GUID \
    {0xBDC8E6AF, 0xD9BC, 0x4379, {0xA7,0x2A,0xE0,0xC4,0xE7,0x5D,0xAE,0x1C}}
#define EFI_TLS_SERVICE_BINDING_PROTOCOL_GUID \
    {0x952CB795, 0xFF36, 0x48CF, {0xA2,0x49,0x4D,0xF4,0x86,0xD6,0xAB,0x8D}}
#define EFI_LOAD_FILE2_PROTOCOL_GUID \
    {0x4006C0C1, 0xFCB3, 0x403E, {0x99,0x6D,0x4A,0x6C,0x87,0x24,0xE0,0x6D}}
#define EFI_GLOBAL_VARIABLE_GUID \
    {0x8BE4DF61, 0x93CA, 0x11D2, {0xAA,0x0D,0x00,0xE0,0x98,0x03,0x2B,0x8C}}
#define EFI_RNG_PROTOCOL_GUID \
    {0x3152BCA5, 0xEADE, 0x433D, {0x86,0x2E,0xC0,0x1C,0xDC,0x29,0x1F,0x44}}
#define LINUX_EFI_RANDOM_SEED_TABLE_GUID \
    {0x1CE1E5BC, 0x7CEB, 0x42F2, {0x81,0xE5,0x8A,0xAD,0xF1,0x80,0xF5,0x7B}}
#define EFI_LOADER_VARIABLE_GUID \
    {0x4A67B082, 0x0A4C, 0x41CF, {0xB6,0xC7,0x44,0x0B,0x29,0xBB,0x8C,0x4F}}
#define EFI_PARTITION_INFO_PROTOCOL_GUID \
    {0x8CF2F62C, 0xBC9B, 0x4821, {0x80,0x8D,0xEC,0x9E,0xC4,0x21,0xA1,0xA0}}
#define EFI_BLOCK_IO_PROTOCOL_GUID \
    {0x964E5B21, 0x6459, 0x11D2, {0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B}}

#define EFI_LOCATE_ALL_HANDLES UINT32_C(0)
#define EFI_LOCATE_BY_PROTOCOL UINT32_C(2)
#define EFI_FILE_DIRECTORY UINT64_C(0x0000000000000010)
#define EFI_BOOT_SERVICES_CODE UINT32_C(3)
#define EFI_RUNTIME_SERVICES_CODE UINT32_C(5)
#define EFI_LOAD_OPTION_ACTIVE UINT32_C(0x00000001)
#define EFI_LOAD_OPTION_FORCE_RECONNECT UINT32_C(0x00000002)
#define EFI_LOAD_OPTION_HIDDEN UINT32_C(0x00000008)
#define EFI_LOAD_OPTION_CATEGORY_MASK UINT32_C(0x00001F00)
#define EFI_LOAD_OPTION_CATEGORY_BOOT UINT32_C(0x00000000)
#define EFI_LOAD_OPTION_CATEGORY_APP UINT32_C(0x00000100)
#define EFI_VARIABLE_NON_VOLATILE UINT32_C(0x00000001)
#define EFI_VARIABLE_BOOTSERVICE_ACCESS UINT32_C(0x00000002)
#define EFI_VARIABLE_RUNTIME_ACCESS UINT32_C(0x00000004)
#define EFI_PARTITION_INFO_REVISION UINT32_C(0x00001000)

#define EFI_PARTITION_TYPE_OTHER UINT32_C(0)
#define EFI_PARTITION_TYPE_MBR UINT32_C(1)
#define EFI_PARTITION_TYPE_GPT UINT32_C(2)

_Static_assert(sizeof(EFI_TABLE_HEADER) == 24, "UEFI table header layout");
_Static_assert(sizeof(EFI_GUID) == 16 && _Alignof(EFI_GUID) == 8, "UEFI GUID size and alignment");
_Static_assert(sizeof(EFI_SIMPLE_POINTER_MODE) == 32, "UEFI Simple Pointer mode layout");
_Static_assert(sizeof(EFI_SIMPLE_POINTER_STATE) == 16, "UEFI Simple Pointer state layout");
_Static_assert(sizeof(EFI_SIMPLE_POINTER_PROTOCOL) == 32, "UEFI Simple Pointer protocol layout");
_Static_assert(sizeof(EFI_ABSOLUTE_POINTER_MODE) == 56, "UEFI Absolute Pointer mode layout");
_Static_assert(sizeof(EFI_ABSOLUTE_POINTER_STATE) == 32, "UEFI Absolute Pointer state layout");
_Static_assert(sizeof(EFI_ABSOLUTE_POINTER_PROTOCOL) == 32, "UEFI Absolute Pointer protocol layout");
_Static_assert(sizeof(EFI_MEMORY_DESCRIPTOR) == 40, "UEFI memory descriptor layout");
_Static_assert(sizeof(EFI_OPEN_PROTOCOL_INFORMATION_ENTRY) == 24,
               "UEFI open protocol information layout");
_Static_assert(sizeof(EFI_RNG_PROTOCOL) == 2 * sizeof(void *), "UEFI RNG protocol layout");
_Static_assert(offsetof(EFI_RNG_PROTOCOL, GetRNG) == sizeof(void *), "UEFI RNG method order");
_Static_assert(sizeof(EFI_TIME) == 16, "UEFI Time structure layout");
_Static_assert(sizeof(EFI_TIME_CAPABILITIES) == 12 &&
               offsetof(EFI_TIME_CAPABILITIES, SetsToZero) == 8,
               "UEFI Time Capabilities layout");
_Static_assert(sizeof(EFI_SIMPLE_TEXT_OUTPUT_MODE) == 48 &&
               offsetof(EFI_SIMPLE_TEXT_OUTPUT_MODE, CursorVisible) == 40,
               "UEFI text output mode layout");
_Static_assert(offsetof(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL, Mode) == 72,
               "UEFI text output protocol layout");
_Static_assert(sizeof(EFI_FILE_IO_TOKEN) == 32 &&
               offsetof(EFI_FILE_IO_TOKEN, Buffer) == 24,
               "UEFI file I/O token layout");
_Static_assert(offsetof(EFI_FILE_SYSTEM_INFO, VolumeSize) == 16, "UEFI file-system info layout");
_Static_assert(offsetof(EFI_FILE_SYSTEM_INFO, FreeSpace) == 24 &&
               offsetof(EFI_FILE_SYSTEM_INFO, BlockSize) == 32 &&
               offsetof(EFI_FILE_SYSTEM_INFO, VolumeLabel) == 36 &&
               sizeof(EFI_FILE_SYSTEM_INFO) == 40,
               "UEFI file-system info fields layout");
_Static_assert(sizeof(EFI_GPT_PARTITION_ENTRY) == 128, "UEFI GPT partition entry layout");
_Static_assert(offsetof(EFI_PARTITION_INFO_PROTOCOL, Info) == 16, "UEFI partition info layout");
_Static_assert(sizeof(EFI_PARTITION_INFO_PROTOCOL) == 144, "UEFI partition info size");
_Static_assert(offsetof(EFI_BLOCK_IO_MEDIA, LastBlock) == 24, "UEFI Block I/O media layout");
_Static_assert(sizeof(EFI_BLOCK_IO_MEDIA) == 48, "UEFI Block I/O media size");
_Static_assert(offsetof(EFI_BLOCK_IO_PROTOCOL, ReadBlocks) == 24, "UEFI Block I/O ReadBlocks offset");
_Static_assert(sizeof(EFI_BLOCK_IO_PROTOCOL) == 48, "UEFI Block I/O protocol layout");
_Static_assert(sizeof(EFI_GRAPHICS_OUTPUT_BLT_PIXEL) == 4, "UEFI GOP pixel layout");
_Static_assert(offsetof(EFI_BOOT_SERVICES, HandleProtocol) == 152, "UEFI HandleProtocol offset");
_Static_assert(offsetof(EFI_BOOT_SERVICES, InstallProtocolInterface) == 128, "UEFI InstallProtocolInterface offset");
_Static_assert(offsetof(EFI_BOOT_SERVICES, UninstallProtocolInterface) == 144, "UEFI UninstallProtocolInterface offset");
_Static_assert(offsetof(EFI_BOOT_SERVICES, LoadImage) == 200, "UEFI LoadImage offset");
_Static_assert(offsetof(EFI_BOOT_SERVICES, LocateProtocol) == 320, "UEFI LocateProtocol offset");
_Static_assert(offsetof(EFI_BOOT_SERVICES, LocateHandleBuffer) == 312, "UEFI LocateHandleBuffer offset");
_Static_assert(offsetof(EFI_BOOT_SERVICES, LocateDevicePath) == 184, "UEFI LocateDevicePath offset");
_Static_assert(offsetof(EFI_SYSTEM_TABLE, BootServices) == 96, "UEFI SystemTable layout");
_Static_assert(offsetof(EFI_SYSTEM_TABLE, RuntimeServices) == 88, "UEFI RuntimeServices pointer layout");
_Static_assert(offsetof(EFI_SYSTEM_TABLE, ConfigurationTable) == 112,
               "UEFI SystemTable configuration table layout");
_Static_assert(offsetof(EFI_RUNTIME_SERVICES, ResetSystem) == 104, "UEFI ResetSystem offset");
_Static_assert(offsetof(EFI_RUNTIME_SERVICES, GetVariable) == 72, "UEFI GetVariable offset");
_Static_assert(offsetof(EFI_RUNTIME_SERVICES, SetVariable) == 88, "UEFI SetVariable offset");
_Static_assert(EFI_NOT_FOUND == UINT64_C(0x800000000000000E), "UEFI EFI_NOT_FOUND status value");
_Static_assert(offsetof(EFI_LOADED_IMAGE_PROTOCOL, DeviceHandle) == 24, "UEFI LoadedImage layout");
_Static_assert(offsetof(EFI_LOADED_IMAGE_PROTOCOL, ImageCodeType) == 80,
               "UEFI LoadedImage ImageCodeType offset");
_Static_assert(sizeof(EFI_LOADED_IMAGE_PROTOCOL) == 96, "UEFI LoadedImage size");
_Static_assert(offsetof(EFI_FILE_PROTOCOL, Read) == 32, "UEFI FileProtocol layout");
_Static_assert(sizeof(EFI_FILE_PROTOCOL) == 120 && offsetof(EFI_FILE_PROTOCOL, OpenEx) == 88,
               "UEFI FileProtocol extended method layout");
_Static_assert(sizeof(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL) == 16 &&
               offsetof(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL, OpenVolume) == 8,
               "UEFI Simple File System protocol layout");
_Static_assert(offsetof(EFI_FILE_INFO, FileName) == 80, "UEFI FileInfo layout");
_Static_assert(sizeof(EFI_LOAD_FILE2_PROTOCOL) == sizeof(void *), "UEFI LoadFile2 protocol layout");

#endif
