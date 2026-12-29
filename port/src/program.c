#include "program.h"

SDL_Process *Program_Start(const char *const *arguments, s32 read_output) {
    SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_Process *process;

    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)arguments);
    SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    if (read_output) {
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    }
    process = SDL_CreateProcessWithProperties(properties);
    SDL_DestroyProperties(properties);
    return process;
}

s32 Program_Run(const char *const *arguments) {
    SDL_Process *process = Program_Start(arguments, FALSE);

    if (process == NULL) {
        return FALSE;
    }
    SDL_WaitProcess(process, true, NULL);
    SDL_DestroyProcess(process);
    return TRUE;
}
