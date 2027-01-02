#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "audio.h"
#include "banner.h"
#include "beams.h"
#include "boot.h"
#include "bridge.h"
#include "button_glyphs.h"
#include "camera_collision.h"
#include "capture.h"
#include "cheats.h"
#include "cloud_rings.h"
#include "cpu.h"
#include "crosshair.h"
#include "disc_choice.h"
#include "exact_camera.h"
#include "effects.h"
#include "fast_loading.h"
#include "gl.h"
#include "glow_strands.h"
#include "gpu.h"
#include "ground_packets.h"
#include "gte.h"
#include "haze.h"
#include "hud.h"
#include "input.h"
#include "interpolation.h"
#include "interrupts.h"
#include "island_map.h"
#include "launcher.h"
#include "library.h"
#include "memory.h"
#include "menu_background.h"
#include "message_motion.h"
#include "message_open.h"
#include "mods.h"
#include "mouse_look.h"
#include "options_screen.h"
#include "ordered_drawers.h"
#include "part_motion.h"
#include "pickups.h"
#include "quit.h"
#include "platform.h"
#include "player_input.h"
#include "port.h"
#include "product.h"
#include "psyq/replacements.h"
#include "saves.h"
#include "screen_fade.h"
#include "screen_trails.h"
#include "settings.h"
#include "shadows.h"
#include "shining_laser.h"
#include "silhouette.h"
#include "snow.h"
#include "target_switch.h"
#include "tile_layers.h"
#include "video.h"
#include "widescreen.h"
#include "wisps.h"
#include "window.h"
#include "world_table.h"

/*
 * The player's files, the settings and the saves, are in the folder SDL
 * keeps for the port: %APPDATA%\motherlode on Windows and
 * ~/.local/share/motherlode on Linux. SDL allows leaving out an
 * organisation's folder above it, which the port has no use for. The saves
 * are in a folder of their own in it, copied once from the memory card file
 * the port kept before (saves.h), and so are captures (capture.h) and mods
 * (mods.h).
 */
#define USER_FOLDER_NAME PRODUCT_NAME
/* What the folder was called before the port was named Mother Lode. */
#define OLD_USER_FOLDER_NAME "mml2"
#define SETTINGS_NAME "settings.ini"
#define SAVES_FOLDER_NAME "saves"
#define CAPTURES_FOLDER_NAME "captures"
#define MODS_FOLDER_NAME "mods"
#define OLD_MEMORY_CARD_NAME "card1.mcd"

static char gUserFolder[PLATFORM_PATH_SIZE];
static char gSettingsPath[PLATFORM_PATH_SIZE];
static char gSavesFolder[PLATFORM_PATH_SIZE];
static char gCapturesFolder[PLATFORM_PATH_SIZE];
static char gModsFolder[PLATFORM_PATH_SIZE];
static char gOldMemoryCardPath[PLATFORM_PATH_SIZE];

/*
 * Moves the files of a player who had the port under its old name to
 * `folder`, the one it keeps now, which SDL has just made: the new folder,
 * empty, is taken away and the old one renamed to it. A new folder that
 * already holds files can't be taken away, so both are then left as they
 * are. `folder` ends with the host's separator, which the paths given to
 * SDL here leave off.
 */
static void Main_MoveOldUserFolder(const char *folder) {
    char new_folder[PLATFORM_PATH_SIZE];
    char old_folder[PLATFORM_PATH_SIZE];
    s32 new_length = strlen(folder) - 1;
    s32 parent_length = new_length - strlen(USER_FOLDER_NAME);

    snprintf(new_folder, sizeof(new_folder), "%.*s", new_length, folder);
    snprintf(old_folder, sizeof(old_folder), "%.*s%s", parent_length, folder, OLD_USER_FOLDER_NAME);
    if (!SDL_GetPathInfo(old_folder, NULL) || !SDL_RemovePath(new_folder)) {
        return;
    }
    if (!SDL_RenamePath(old_folder, new_folder)) {
        Port_Fatal("can't move the settings and saves from %s to %s (%s)", old_folder, new_folder, SDL_GetError());
    }
}

/* SDL ends the folder's path with the host's separator, which the saves' folder ends with too. */
static void Main_FindUserFiles(void) {
    char *folder = SDL_GetPrefPath(NULL, USER_FOLDER_NAME);
    char separator;

    if (folder == NULL) {
        Port_Fatal("can't make a folder for the settings and saves (%s)", SDL_GetError());
    }
    Main_MoveOldUserFolder(folder);
    separator = folder[strlen(folder) - 1];
    snprintf(gUserFolder, sizeof(gUserFolder), "%s", folder);
    snprintf(gSettingsPath, sizeof(gSettingsPath), "%s%s", folder, SETTINGS_NAME);
    snprintf(gSavesFolder, sizeof(gSavesFolder), "%s%s%c", folder, SAVES_FOLDER_NAME, separator);
    snprintf(gCapturesFolder, sizeof(gCapturesFolder), "%s%s%c", folder, CAPTURES_FOLDER_NAME, separator);
    snprintf(gModsFolder, sizeof(gModsFolder), "%s%s%c", folder, MODS_FOLDER_NAME, separator);
    snprintf(gOldMemoryCardPath, sizeof(gOldMemoryCardPath), "%s%s", folder, OLD_MEMORY_CARD_NAME);
    SDL_free(folder);
}

/*
 * The port is built for processors with SSE4.2 (-march in the Makefile). On
 * an older one it says so, rather than stop at the first such instruction.
 */
static void Main_CheckProcessor(void) {
    if (!SDL_HasSSE42()) {
        Port_Fatal("this processor is too old: it needs SSE4.2, which processors since about 2009 have");
    }
}

/*
 * The window opens on the launcher (launcher.h), before there is a game to
 * show. Started with a disc image, the port goes straight to the game, as
 * whatever started it that way asked.
 */
static void Main_OpenWindow(s32 show_launcher) {
    /* SDL shuts down whenever the port exits, which stops the controller's motors. */
    atexit(SDL_Quit);
    Window_Open(PRODUCT_TITLE);
    Video_Init();
    Input_Init();
    if (show_launcher) {
        Launcher_Run(gUserFolder);
    }
}

int main(int argument_count, char **arguments) {
    Cpu *main_thread;

    if (argument_count > 2) {
        fputs("usage: " PRODUCT_NAME " [disc image: .cue, .chd, or a raw .bin, .iso or .img]\n", stderr);
        return EXIT_FAILURE;
    }

    Main_CheckProcessor();
    Platform_Init();
    Main_FindUserFiles();
    Settings_Load(gSettingsPath);
    Capture_Init(gCapturesFolder, gSettingsPath);
    Memory_Init();
    Gte_Init();
    Library_Init();
    ExactCamera_Init();
    CameraCollision_Init();
    Interpolation_Init();
    PartMotion_Init();
    Hud_Init();
    MenuBackground_Init();
    Widescreen_Init();
    MouseLook_Init();
    PlayerInput_Init();
    MessageOpen_Init();
    ButtonGlyphs_Init();
    OptionsScreen_Init();
    FastLoading_Init();
    Snow_Init();
    Effects_Init();
    CloudRings_Init();
    GlowStrands_Init();
    Wisps_Init();
    ScreenTrails_Init();
    Beams_Init();
    OrderedDrawers_Init();
    ShiningLaser_Init();
    ScreenFade_Init();
    Shadows_Init();
    Silhouette_Init();
    Cheats_Init();
    TargetSwitch_Init();
    MessageMotion_Init();
    TileLayers_Init();
    IslandMap_Init();
    Banner_Init();
    Pickups_Init();
    Quit_Init();
    Crosshair_Init();
    Haze_Init();
    WorldTable_Init();
    Main_OpenWindow(argument_count != 2);
    DiscChoice_Open(argument_count == 2 ? arguments[1] : NULL);
    Mods_Load(gModsFolder);

    main_thread = Libapi_Init();
    Boot_LoadExecutable(main_thread);
    GroundPackets_Init();
    Mods_PointFileTable();
    Gpu_Init();
    Gl_CheckForErrors();
    Audio_Init();
    Interrupts_Init(main_thread->registers[REGISTER_GP]);
    Libetc_Init();
    Libcard_Init();
    Saves_Init(gSavesFolder, gOldMemoryCardPath);

    Cpu_Run(main_thread, HOST_RETURN_ADDRESS);
    Port_Fatal("the executable returned");
}
