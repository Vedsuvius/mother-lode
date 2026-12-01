/* The platform layer on Windows (see platform.h). */
#define COBJMACROS
#include <windows.h>
#include <dxgi.h>

#include "bridge.h"
#include "memory.h"
#include "platform.h"
#include "port.h"

/* ExceptionInformation[0] of an access violation caused by running code from memory that isn't executable. */
#define EXECUTE_ACCESS_VIOLATION 8
/* AddVectoredExceptionHandler's first argument: call this handler before any other. */
#define HANDLE_EXCEPTIONS_FIRST 1
/* The longest fopen mode, such as "rb+", in characters with its terminating zero. */
#define OPEN_MODE_SIZE 4
/*
 * No monitor refreshes a thousand times a second: a wait for a vblank that
 * returns sooner after the last, as with the monitor off, saw none.
 */
#define SHORTEST_VBLANK_SECONDS 0.001
/* How long the vblanks' thread rests when it has none to wait for, in milliseconds. */
#define REST_WITHOUT_VBLANKS_MS 100

/*
 * Native code called, or jumped to, an address in the PS1's RAM, which
 * isn't executable. The call has already put its arguments in place and
 * pushed its return address, so moving the CPU on to the bridge gives it
 * exactly what it would have had if it had been called itself.
 */
static LONG CALLBACK Platform_OnException(EXCEPTION_POINTERS *exception) {
    EXCEPTION_RECORD *record = exception->ExceptionRecord;
    CONTEXT *context = exception->ContextRecord;

    if (record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION
        || record->ExceptionInformation[0] != EXECUTE_ACCESS_VIOLATION
        || !Memory_IsRam(context->Rip)) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    gBridgeCalledAddress = (u32)context->Rip;
    context->Rip = (DWORD64)Bridge_EnterMips;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static double gSecondsPerTick;

/*
 * The vblanks of the monitor the window is on, which a thread of their own
 * waits for (Platform_LastVBlank). The compositor's timing, which
 * DwmGetCompositionTimingInfo gives, is only one monitor's: with monitors of
 * different refresh rates it needn't be the window's, and pictures timed by
 * it drift across the window's vblanks. The monitor is the one last asked
 * for; the last vblank is in QueryPerformanceCounter's ticks, or 0 until
 * one of that monitor's is seen. Aligned 64-bit reads and writes are whole
 * on x86-64.
 */
static HMONITOR volatile gVBlankMonitor;
static LONG64 volatile gLastVBlankTicks;
static HANDLE gVBlankThread;

/* 64-bit programs always run with DEP on, so a call into RAM faults rather than running the PS1's code as x86. */
void Platform_Init(void) {
    LARGE_INTEGER ticks_per_second;

    AddVectoredExceptionHandler(HANDLE_EXCEPTIONS_FIRST, Platform_OnException);

    QueryPerformanceFrequency(&ticks_per_second);
    gSecondsPerTick = 1.0 / ticks_per_second.QuadPart;

    if (ConvertThreadToFiber(NULL) == NULL) {
        Port_Fatal("can't make the main thread a fiber (error %lu)", GetLastError());
    }
}

void Platform_ReserveMemory(u32 address, u32 size) {
    void *wanted = (void *)(uintptr_t)address;
    void *reserved = VirtualAlloc(wanted, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);

    if (reserved != wanted) {
        Port_Fatal("can't reserve memory at 0x%08X (error %lu)", address, GetLastError());
    }
}

void *Platform_AllocateCode(u32 size) {
    void *code = VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);

    if (code == NULL) {
        Port_Fatal("can't allocate %u bytes for machine code (error %lu)", size, GetLastError());
    }
    return code;
}

double Platform_Seconds(void) {
    LARGE_INTEGER ticks;

    QueryPerformanceCounter(&ticks);
    return ticks.QuadPart * gSecondsPerTick;
}

void Platform_Yield(void) {
    Sleep(0);
}

/* DXGI's output that shows a monitor, of whichever adapter drives it, or NULL. */
static IDXGIOutput *Platform_OutputShowing(HMONITOR monitor) {
    IDXGIFactory1 *factory;
    IDXGIAdapter1 *adapter;
    IDXGIOutput *output;
    IDXGIOutput *found = NULL;
    DXGI_OUTPUT_DESC description;
    UINT adapter_index;
    UINT output_index;

    if (CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory) != S_OK) {
        return NULL;
    }
    for (adapter_index = 0; found == NULL && IDXGIFactory1_EnumAdapters1(factory, adapter_index, &adapter) == S_OK;
         adapter_index++) {
        for (output_index = 0; found == NULL && IDXGIAdapter1_EnumOutputs(adapter, output_index, &output) == S_OK;
             output_index++) {
            if (IDXGIOutput_GetDesc(output, &description) == S_OK && description.Monitor == monitor) {
                found = output;
            } else {
                IDXGIOutput_Release(output);
            }
        }
        IDXGIAdapter1_Release(adapter);
    }
    IDXGIFactory1_Release(factory);
    return found;
}

/*
 * Waits for one vblank after another of the monitor asked for, noting
 * when each came, and for another monitor's from when it is asked for.
 */
static DWORD WINAPI Platform_WatchVBlanks(LPVOID unused) {
    HMONITOR watched = NULL;
    IDXGIOutput *output = NULL;
    LARGE_INTEGER now;

    for (;;) {
        if (gVBlankMonitor != watched) {
            if (output != NULL) {
                IDXGIOutput_Release(output);
            }
            watched = gVBlankMonitor;
            output = watched != NULL ? Platform_OutputShowing(watched) : NULL;
            InterlockedExchange64(&gLastVBlankTicks, 0);
        }
        if (output == NULL || IDXGIOutput_WaitForVBlank(output) != S_OK) {
            Sleep(REST_WITHOUT_VBLANKS_MS);
            continue;
        }
        QueryPerformanceCounter(&now);
        if ((now.QuadPart - gLastVBlankTicks) * gSecondsPerTick < SHORTEST_VBLANK_SECONDS) {
            Sleep(REST_WITHOUT_VBLANKS_MS);
            continue;
        }
        InterlockedExchange64(&gLastVBlankTicks, now.QuadPart);
    }
    return 0;
}

/* The thread starts with the first ask, and then follows the monitor asked for. */
s32 Platform_LastVBlank(void *monitor, double *seconds) {
    LONG64 ticks;

    if (gVBlankThread == NULL) {
        gVBlankThread = CreateThread(NULL, 0, Platform_WatchVBlanks, NULL, 0, NULL);
        if (gVBlankThread == NULL) {
            Port_Fatal("can't start a thread to wait for vblanks (error %lu)", GetLastError());
        }
        SetThreadPriority(gVBlankThread, THREAD_PRIORITY_HIGHEST);
    }
    gVBlankMonitor = monitor;
    ticks = gLastVBlankTicks;
    if (ticks == 0) {
        return FALSE;
    }
    *seconds = ticks * gSecondsPerTick;
    return TRUE;
}

static VOID CALLBACK Platform_StartFiber(LPVOID start) {
    ((void (*)(void))start)();
    Port_Fatal("a fiber's start function returned");
}

PlatformFiber Platform_CreateFiber(void (*start)(void)) {
    /* A stack size of 0 means the executable's default. */
    PlatformFiber fiber = CreateFiber(0, Platform_StartFiber, (LPVOID)start);

    if (fiber == NULL) {
        Port_Fatal("can't create a fiber (error %lu)", GetLastError());
    }
    return fiber;
}

PlatformFiber Platform_CurrentFiber(void) {
    return GetCurrentFiber();
}

void Platform_SwitchToFiber(PlatformFiber fiber) {
    SwitchToFiber(fiber);
}

void Platform_DeleteFiber(PlatformFiber fiber) {
    DeleteFiber(fiber);
}

/* A string from the registry key where Windows keeps what the firmware says about the computer, or an empty one. */
static void Platform_ReadBiosString(const char *name, char *value, u32 size) {
    DWORD bytes = size;

    if (RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\BIOS", name, RRF_RT_REG_SZ, NULL, value,
                     &bytes) != ERROR_SUCCESS) {
        value[0] = '\0';
    }
}

void Platform_ComputerModel(char *maker, u32 maker_size, char *model, u32 model_size) {
    Platform_ReadBiosString("SystemManufacturer", maker, maker_size);
    Platform_ReadBiosString("SystemProductName", model, model_size);
}

FILE *Platform_OpenFile(const char *path, const char *mode) {
    wchar_t wide_path[PLATFORM_PATH_SIZE];
    wchar_t wide_mode[OPEN_MODE_SIZE];

    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide_path, PLATFORM_PATH_SIZE) == 0
        || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, mode, -1, wide_mode, OPEN_MODE_SIZE) == 0) {
        return NULL;
    }
    return _wfopen(wide_path, wide_mode);
}

/* A Windows program, as the port is, has a standard error handle only when whatever started it gave it one. */
s32 Platform_ErrorOutputSeen(void) {
    HANDLE error_output = GetStdHandle(STD_ERROR_HANDLE);

    return error_output != NULL && error_output != INVALID_HANDLE_VALUE;
}
