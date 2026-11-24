#include "message_open.h"

#include "bridge.h"
#include "button_glyphs.h"
#include "button_pieces.h"
#include "button_words.h"
#include "native.h"
#include "pause_text.h"
#include "saves.h"
#include "symbols.h"

static u32 gOpenAddress;

/*
 * As Message_Open, which returns the window it opened, or -1. A message
 * the save screens take isn't opened at all; any other may show glyphs.
 */
static u32 MessageOpen_Open(s32 window, u32 messages, s32 number) {
    if (Saves_TakeMessage(window, messages, number)) {
        return window;
    }
    ButtonGlyphs_Install();
    ButtonPieces_Prepare();
    PauseText_Prepare(messages, number);
    ButtonWords_Prepare(messages, number);
    return Bridge_CallReplaced(gOpenAddress);
}

void MessageOpen_Init(void) {
    gOpenAddress = Symbols_AddressOf("Message_Open");
    Native_Register(gOpenAddress, NATIVE_FUNCTION(MessageOpen_Open));
}
