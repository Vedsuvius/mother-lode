#include "library.h"

#include "native.h"
#include "port.h"
#include "psyq/libapi.h"
#include "psyq/libds.h"
#include "psyq/libetc.h"
#include "psyq/libgpu.h"
#include "psyq/libgte.h"
#include "psyq/libpad.h"
#include "psyq/replacements.h"
#include "symbols.h"

/* Sony's library code: from LIBSPU's SpuInit to the end of the executable's code. */
#define LIBRARY_CODE_START 0x80053164
#define LIBRARY_CODE_END 0x80068040

typedef struct CodeRange {
    u32 start;
    u32 end;
} CodeRange;

/*
 * Libraries that run as they are on the interpreter, but for the functions
 * replaced below. libspu runs against the emulated SPU, and libgte only
 * uses the GTE and RAM.
 */
static const CodeRange gInterpretedLibraries[] = {
    {0x80053164, 0x80058564}, /* libspu */
    {0x8005EB38, 0x80060C88}, /* libgte */
};

/*
 * Functions of other libraries that run as they are on the interpreter:
 * they only fill in structures, or keep a setting in RAM, so the port has
 * nothing to do differently.
 */
static const char *const gInterpretedFunctions[] = {
    /* libetc */
    "SetVideoMode",
    "GetVideoMode",
    /* libds: these convert between sector numbers and positions */
    "DsIntToPos",
    "DsPosToInt",
    /* libgpu */
    "SetDefDrawEnv",
    "SetDefDispEnv",
    "GetTPage",
    "GetClut",
    "SetDrawArea",
    "SetDrawOffset",
    "SetDrawTPage",
    "SetDrawMove",
    "SetDrawMode",
    "AddPrim",
    NULL
};

/* Replaces a library function with a native one. */
#define LIBRARY_REPLACE_WITH(function, replacement) \
    Native_Register(Symbols_AddressOf(#function), NATIVE_FUNCTION(replacement))

/* Replaces a library function with the native one of the same name. */
#define LIBRARY_REPLACE(function) LIBRARY_REPLACE_WITH(function, function)

/* Sony's InitGeom has this patch the BIOS's exception handler for the GTE, which the port has none of. */
static void Library_PatchGte(void) {
}

/* Stands in for every library function with no replacement; gCpu->pc is still the function's address. */
static u32 Library_Missing(void) {
    Port_Fatal("the port has no replacement for this Sony library function");
}

static s32 Library_InRange(u32 address, u32 start, u32 end) {
    return address - start < end - start;
}

static s32 Library_IsInterpreted(u32 address) {
    u32 i;

    for (i = 0; i < sizeof(gInterpretedLibraries) / sizeof(gInterpretedLibraries[0]); i++) {
        if (Library_InRange(address, gInterpretedLibraries[i].start, gInterpretedLibraries[i].end)) {
            return TRUE;
        }
    }
    return FALSE;
}

static void Library_MarkMissing(void) {
    u32 i;

    for (i = 0; i < gSymbolCount; i++) {
        u32 address = gSymbols[i].address;

        if (Library_InRange(address, LIBRARY_CODE_START, LIBRARY_CODE_END) && !Library_IsInterpreted(address)) {
            Native_Register(address, NATIVE_FUNCTION(Library_Missing));
        }
    }
}

static void Library_AllowInterpreted(void) {
    u32 i;

    for (i = 0; gInterpretedFunctions[i] != NULL; i++) {
        Native_Register(Symbols_AddressOf(gInterpretedFunctions[i]), NULL);
    }
}

void Library_Init(void) {
    Library_MarkMissing();
    Library_AllowInterpreted();

    /* libapi */
    LIBRARY_REPLACE(InitHeap);
    LIBRARY_REPLACE_WITH(EnterCriticalSection, Libapi_EnterCriticalSection);
    LIBRARY_REPLACE_WITH(ExitCriticalSection, Libapi_ExitCriticalSection);
    LIBRARY_REPLACE(OpenTh);
    LIBRARY_REPLACE(ChangeTh);
    LIBRARY_REPLACE(CloseTh);
    LIBRARY_REPLACE(OpenEvent);
    LIBRARY_REPLACE(EnableEvent);
    LIBRARY_REPLACE(DisableEvent);
    LIBRARY_REPLACE(TestEvent);
    LIBRARY_REPLACE(WaitEvent);
    LIBRARY_REPLACE(DeliverEvent);
    LIBRARY_REPLACE(SetRCnt);
    LIBRARY_REPLACE(StartRCnt);
    LIBRARY_REPLACE(StopRCnt);

    /* libetc */
    LIBRARY_REPLACE(ResetCallback);
    LIBRARY_REPLACE(StopCallback);
    LIBRARY_REPLACE(VSyncCallback);
    LIBRARY_REPLACE(DMACallback);
    LIBRARY_REPLACE(InterruptCallback);
    LIBRARY_REPLACE(VSync);

    /* libgpu */
    LIBRARY_REPLACE(ResetGraph);
    LIBRARY_REPLACE(SetDispMask);
    LIBRARY_REPLACE(DrawSync);
    LIBRARY_REPLACE(ClearImage);
    LIBRARY_REPLACE(ClearImage2);
    LIBRARY_REPLACE(LoadImage);
    LIBRARY_REPLACE(LoadImage2);
    LIBRARY_REPLACE(StoreImage2);
    LIBRARY_REPLACE(MoveImage);
    LIBRARY_REPLACE(MoveImage2);
    LIBRARY_REPLACE(ClearOTagR);
    LIBRARY_REPLACE(DrawOTagEnv);
    LIBRARY_REPLACE(PutDispEnv);

    /* libgte */
    LIBRARY_REPLACE_WITH(_patch_gte, Library_PatchGte);

    /* libcard */
    LIBRARY_REPLACE(InitCARD);
    LIBRARY_REPLACE(StartCARD);
    LIBRARY_REPLACE(_bu_init);
    LIBRARY_REPLACE(_card_info);
    LIBRARY_REPLACE(_card_load);
    LIBRARY_REPLACE(_card_clear);
    LIBRARY_REPLACE(_card_format);
    LIBRARY_REPLACE_WITH(open, Libcard_Open);
    LIBRARY_REPLACE_WITH(read, Libcard_Read);
    LIBRARY_REPLACE_WITH(write, Libcard_Write);
    LIBRARY_REPLACE_WITH(close, Libcard_Close);
    LIBRARY_REPLACE(firstfile);
    LIBRARY_REPLACE(nextfile);

    /* libds */
    LIBRARY_REPLACE(DsInit);
    LIBRARY_REPLACE(DsReadySystemMode);
    LIBRARY_REPLACE(DsCommand);
    LIBRARY_REPLACE(DsPacket);
    LIBRARY_REPLACE(DsSync);
    LIBRARY_REPLACE(DsControl);
    LIBRARY_REPLACE(DsControlB);
    LIBRARY_REPLACE(DsFlush);
    LIBRARY_REPLACE(DsStatus);
    LIBRARY_REPLACE(DsSystemStatus);
    LIBRARY_REPLACE(DsGetDiskType);
    LIBRARY_REPLACE(DsSearchFile);
    LIBRARY_REPLACE(DsMix);
    LIBRARY_REPLACE(DsGetSector);
    LIBRARY_REPLACE(DsStartReadySystem);
    LIBRARY_REPLACE(DsEndReadySystem);

    /* libpad */
    LIBRARY_REPLACE(PadInitDirect);
    LIBRARY_REPLACE(PadStartCom);
    LIBRARY_REPLACE(PadGetState);
    LIBRARY_REPLACE(PadInfoMode);
    LIBRARY_REPLACE(PadSetMainMode);
    LIBRARY_REPLACE(PadSetAct);
    LIBRARY_REPLACE(PadSetActAlign);

    /* libc */
    LIBRARY_REPLACE_WITH(memset, Libc_Memset);
    LIBRARY_REPLACE_WITH(rand, Libc_Rand);
}
