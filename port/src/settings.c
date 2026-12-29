/*
 * The settings file: lines of a name, = and a value, with lines starting
 * with # and empty ones skipped.
 */
#include "settings.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu.h"
#include "platform.h"
#include "port.h"
#include "product.h"

/* Long enough for disc_image's line, a whole path's. */
#define LINE_SIZE (PLATFORM_PATH_SIZE + 64)
#define UTF8_BYTE_ORDER_MARK "\xEF\xBB\xBF"
#define MODEL_NAME_SIZE 64
/* resolution_scale's values in turn: RESOLUTION_SCALE_AUTOMATIC, which is 0, then 1 up to the most. */
#define RESOLUTION_SCALE_COUNT (GPU_RESOLUTION_SCALE_MAX + 1)
/* msaa's values in turn, each twice the one before: 1, 2, 4 and MSAA_MAX. */
#define MSAA_COUNT 4
#define MOUSE_SENSITIVITY_DEFAULT 5

Settings gSettings;
/* fps_cap's values in the file. */
static const char *const gFpsCapNames[FPS_CAP_COUNT] = {"30", "60", "144", "165", "display", "unlimited"};
/* crystals_last's and refills_last's values in the file. */
static const char *const gDropsLastNames[DROPS_LAST_COUNT] = {"normal", "double", "triple", "room"};
/* draw_distance's values in the file. */
static const char *const gDrawDistanceNames[DRAW_DISTANCE_COUNT] = {"original", "far", "very_far", "maximum"};
/*
 * The values files from before these names have, and what each is now. The
 * old far, now very_far, can't be told from the new one, and is read as it.
 */
static const struct {
    const char *name;
    DrawDistance distance;
} gOldDrawDistanceNames[] = {
    {"game", DRAW_DISTANCE_ORIGINAL},
    {"extended", DRAW_DISTANCE_FAR},
    {"farthest", DRAW_DISTANCE_MAXIMUM},
};
/* A binding's setting is named by its column's prefix and its control's name, such as "key_jump". */
static const char *const gColumnPrefixes[COLUMN_COUNT] = {"key_", "alternate_key_", "controller_"};
static const char *gPath;

/* Whether the computer is a Steam Deck, found as the settings are loaded. */
static s32 gSteamDeck;

/* Steam Decks are Valve's: the first, with an LCD, is model Jupiter, and the OLED one Galileo. */
static s32 Settings_FindSteamDeck(void) {
    char maker[MODEL_NAME_SIZE];
    char model[MODEL_NAME_SIZE];

    Platform_ComputerModel(maker, sizeof(maker), model, sizeof(model));
    return strcmp(maker, "Valve") == 0 && (strcmp(model, "Jupiter") == 0 || strcmp(model, "Galileo") == 0);
}

s32 Settings_IsSteamDeck(void) {
    return gSteamDeck;
}

/* What the control scheme has: its keyboard bindings, and the mouse used only with the keyboard and mouse scheme. */
static void Settings_SetSchemeDefaults(void) {
    Controls_SetKeyboardDefaults(gSettings.bindings, gSettings.control_scheme);
    gSettings.use_mouse = gSettings.control_scheme == SCHEME_KEYBOARD_AND_MOUSE;
}

/* What suits the computer: a Steam Deck plays on its whole screen, other computers in a window. */
static void Settings_SetDefaults(void) {
    gSettings.disc_image[0] = '\0';
    gSettings.resolution_scale = RESOLUTION_SCALE_AUTOMATIC;
    gSettings.true_color = FALSE;
    gSettings.precise_geometry = TRUE;
    gSettings.supersampling = FALSE;
    gSettings.msaa = 4;
    gSettings.bilinear_filtering = FALSE;
    gSettings.widescreen = FALSE;
    gSettings.full_detail_models = TRUE;
    gSettings.draw_distance = DRAW_DISTANCE_FAR;
    gSettings.fog = TRUE;
    gSettings.haze = TRUE;
    gSettings.drop_shadows = FALSE;
    gSettings.hidden_shadows = FALSE;
    gSettings.terrain_silhouette = FALSE;
    gSettings.fast_loading = TRUE;
    gSettings.skip_opening = FALSE;
    gSettings.camera_collision = FALSE;
    gSettings.crystals_last = DROPS_LAST_NORMAL;
    gSettings.refills_last = DROPS_LAST_NORMAL;
    gSettings.crosshair = FALSE;
    gSettings.fps_cap = FPS_CAP_DISPLAY;
    gSettings.show_fps = FALSE;
    gSettings.fullscreen = gSteamDeck;
    gSettings.check_for_updates = TRUE;
    gSettings.control_scheme = SCHEME_KEYBOARD_AND_MOUSE;
    Settings_SetSchemeDefaults();
    Controls_SetControllerDefaults(gSettings.bindings);
    gSettings.mouse_sensitivity = MOUSE_SENSITIVITY_DEFAULT;
    gSettings.stick_turn_speed = STICK_TURN_SPEED_GAME;
    gSettings.jump_and_move_dodge = TRUE;
}

/* Text without the white space around it, in place. */
static char *Settings_Trim(char *text) {
    char *end;

    while (isspace((unsigned char)*text)) {
        text++;
    }
    end = text + strlen(text);
    while (end > text && isspace((unsigned char)end[-1])) {
        end--;
    }
    *end = '\0';
    return text;
}

static s32 Settings_ParseWholeNumber(const char *value, u32 least, u32 most, u32 *number) {
    char *end;
    unsigned long parsed = strtoul(value, &end, 10);

    if (end == value || *end != '\0' || parsed < least || parsed > most) {
        return FALSE;
    }
    *number = parsed;
    return TRUE;
}

static s32 Settings_ParseResolutionScale(const char *value, u32 *scale) {
    if (strcmp(value, "auto") == 0) {
        *scale = RESOLUTION_SCALE_AUTOMATIC;
        return TRUE;
    }
    return Settings_ParseWholeNumber(value, 1, GPU_RESOLUTION_SCALE_MAX, scale);
}

/* A number of samples: a power of 2 up to MSAA_MAX. */
static s32 Settings_ParseSamples(const char *value, u32 *samples) {
    return Settings_ParseWholeNumber(value, 1, MSAA_MAX, samples) && (*samples & (*samples - 1)) == 0;
}

static s32 Settings_ParseFpsCap(const char *value, FpsCap *cap) {
    for (*cap = 0; *cap < FPS_CAP_COUNT; (*cap)++) {
        if (strcmp(value, gFpsCapNames[*cap]) == 0) {
            return TRUE;
        }
    }
    return FALSE;
}

static s32 Settings_ParseDropsLast(const char *value, DropsLast *last) {
    for (*last = 0; *last < DROPS_LAST_COUNT; (*last)++) {
        if (strcmp(value, gDropsLastNames[*last]) == 0) {
            return TRUE;
        }
    }
    return FALSE;
}

static s32 Settings_ParseDrawDistance(const char *value, DrawDistance *distance) {
    u32 old;

    for (*distance = 0; *distance < DRAW_DISTANCE_COUNT; (*distance)++) {
        if (strcmp(value, gDrawDistanceNames[*distance]) == 0) {
            return TRUE;
        }
    }
    for (old = 0; old < sizeof(gOldDrawDistanceNames) / sizeof(gOldDrawDistanceNames[0]); old++) {
        if (strcmp(value, gOldDrawDistanceNames[old].name) == 0) {
            *distance = gOldDrawDistanceNames[old].distance;
            return TRUE;
        }
    }
    return FALSE;
}

static s32 Settings_ParseYesNo(const char *value, s32 *yes) {
    if (strcmp(value, "yes") == 0 || strcmp(value, "no") == 0) {
        *yes = strcmp(value, "yes") == 0;
        return TRUE;
    }
    return FALSE;
}

/*
 * extended_draw_distance, which files from before draw_distance have in its
 * place: yes for far, no for original. Saving writes draw_distance instead.
 */
static s32 Settings_ParseExtendedDrawDistance(const char *value, DrawDistance *distance) {
    s32 extended;

    if (!Settings_ParseYesNo(value, &extended)) {
        return FALSE;
    }
    *distance = extended ? DRAW_DISTANCE_FAR : DRAW_DISTANCE_ORIGINAL;
    return TRUE;
}

/* The control a setting's name gives after its prefix, such as "jump" in "key_jump", or CONTROL_COUNT. */
static Control Settings_ControlNamed(const char *name, const char *prefix) {
    u32 prefix_length = strlen(prefix);
    u32 i;

    if (strncmp(name, prefix, prefix_length) != 0) {
        return CONTROL_COUNT;
    }
    for (i = 0; i < CONTROL_COUNT; i++) {
        if (strcmp(name + prefix_length, Controls_Name(i)) == 0) {
            return i;
        }
    }
    return CONTROL_COUNT;
}

/* The binding a setting's name is for, and its column, or CONTROL_COUNT if it isn't one. */
static Control Settings_BindingNamed(const char *name, BindingColumn *column) {
    Control control;

    for (*column = 0; *column < COLUMN_COUNT; (*column)++) {
        control = Settings_ControlNamed(name, gColumnPrefixes[*column]);
        if (control != CONTROL_COUNT) {
            return control;
        }
    }
    return CONTROL_COUNT;
}

static s32 Settings_ParseControlScheme(const char *value, ControlScheme *scheme) {
    for (*scheme = 0; *scheme < SCHEME_COUNT; (*scheme)++) {
        if (strcmp(value, Controls_SchemeName(*scheme)) == 0) {
            return TRUE;
        }
    }
    return FALSE;
}

static s32 Settings_ParseBinding(const char *value, BindingColumn column, Binding *binding) {
    if (column == COLUMN_CONTROLLER) {
        return Controls_ParseControllerBinding(value, binding);
    }
    return Controls_ParseKeyboardBinding(value, binding);
}

/*
 * Settings the port once had and has taken out. A file an older build
 * wrote may still have them: they are skipped, and the file loses them
 * the next time it is written.
 */
static const char *const gTakenOutSettings[] = {"backpedal", "smooth_motion", "invert_camera_y", "mouse_speed"};

static s32 Settings_IsTakenOut(const char *name) {
    u32 i;

    for (i = 0; i < sizeof(gTakenOutSettings) / sizeof(gTakenOutSettings[0]); i++) {
        if (strcmp(name, gTakenOutSettings[i]) == 0) {
            return TRUE;
        }
    }
    return FALSE;
}

static void Settings_Set(const char *name, const char *value, u32 line_number) {
    BindingColumn column;
    Control control = Settings_BindingNamed(name, &column);
    s32 valid;

    if (Settings_IsTakenOut(name)) {
        return;
    }
    if (control != CONTROL_COUNT) {
        valid = Settings_ParseBinding(value, column, &gSettings.bindings[control][column]);
    } else if (strcmp(name, "disc_image") == 0) {
        valid = strlen(value) < sizeof(gSettings.disc_image);
        if (valid) {
            strcpy(gSettings.disc_image, value);
        }
    } else if (strcmp(name, "control_scheme") == 0) {
        valid = Settings_ParseControlScheme(value, &gSettings.control_scheme);
    } else if (strcmp(name, "use_mouse") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.use_mouse);
    } else if (strcmp(name, "mouse_sensitivity") == 0) {
        valid = Settings_ParseWholeNumber(value, 1, MOUSE_SENSITIVITY_MAX, &gSettings.mouse_sensitivity);
    } else if (strcmp(name, "stick_turn_speed") == 0) {
        valid = Settings_ParseWholeNumber(value, STICK_TURN_SPEED_GAME, STICK_TURN_SPEED_MAX,
                                          &gSettings.stick_turn_speed);
    } else if (strcmp(name, "jump_and_move_dodge") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.jump_and_move_dodge);
    } else if (strcmp(name, "resolution_scale") == 0) {
        valid = Settings_ParseResolutionScale(value, &gSettings.resolution_scale);
    } else if (strcmp(name, "true_color") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.true_color);
    } else if (strcmp(name, "precise_geometry") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.precise_geometry);
    } else if (strcmp(name, "supersampling") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.supersampling);
    } else if (strcmp(name, "msaa") == 0) {
        valid = Settings_ParseSamples(value, &gSettings.msaa);
    } else if (strcmp(name, "bilinear_filtering") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.bilinear_filtering);
    } else if (strcmp(name, "widescreen") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.widescreen);
    } else if (strcmp(name, "full_detail_models") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.full_detail_models);
    } else if (strcmp(name, "draw_distance") == 0) {
        valid = Settings_ParseDrawDistance(value, &gSettings.draw_distance);
    } else if (strcmp(name, "extended_draw_distance") == 0) {
        valid = Settings_ParseExtendedDrawDistance(value, &gSettings.draw_distance);
    } else if (strcmp(name, "fog") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.fog);
    } else if (strcmp(name, "haze") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.haze);
    } else if (strcmp(name, "drop_shadows") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.drop_shadows);
    } else if (strcmp(name, "hidden_shadows") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.hidden_shadows);
    } else if (strcmp(name, "terrain_silhouette") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.terrain_silhouette);
    } else if (strcmp(name, "fast_loading") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.fast_loading);
    } else if (strcmp(name, "skip_opening") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.skip_opening);
    } else if (strcmp(name, "camera_collision") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.camera_collision);
    } else if (strcmp(name, "crystals_last") == 0) {
        valid = Settings_ParseDropsLast(value, &gSettings.crystals_last);
    } else if (strcmp(name, "refills_last") == 0) {
        valid = Settings_ParseDropsLast(value, &gSettings.refills_last);
    } else if (strcmp(name, "crosshair") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.crosshair);
    } else if (strcmp(name, "fps_cap") == 0) {
        valid = Settings_ParseFpsCap(value, &gSettings.fps_cap);
    } else if (strcmp(name, "show_fps") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.show_fps);
    } else if (strcmp(name, "fullscreen") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.fullscreen);
    } else if (strcmp(name, "check_for_updates") == 0) {
        valid = Settings_ParseYesNo(value, &gSettings.check_for_updates);
    } else {
        Port_Fatal("%s, line %u: there is no setting %s", gPath, line_number, name);
    }
    if (!valid) {
        Port_Fatal("%s, line %u: %s can't be %s", gPath, line_number, name, value);
    }
}

void Settings_Load(const char *path) {
    FILE *file = Platform_OpenFile(path, "r");
    char line[LINE_SIZE];
    u32 line_number = 0;

    gPath = path;
    gSteamDeck = Settings_FindSteamDeck();
    Settings_SetDefaults();
    if (file == NULL) {
        Settings_Save();
        return;
    }
    while (fgets(line, sizeof(line), file) != NULL) {
        char *text = Settings_Trim(line);
        char *equals;

        /* Notepad on older Windows starts a file it saves with UTF-8's byte order mark. */
        if (line_number == 0 && strncmp(text, UTF8_BYTE_ORDER_MARK, strlen(UTF8_BYTE_ORDER_MARK)) == 0) {
            text = Settings_Trim(text + strlen(UTF8_BYTE_ORDER_MARK));
        }
        equals = strchr(text, '=');

        line_number++;
        if (text[0] == '\0' || text[0] == '#') {
            continue;
        }
        if (equals == NULL) {
            Port_Fatal("%s, line %u: a setting is a name, =, and a value", path, line_number);
        }
        *equals = '\0';
        Settings_Set(Settings_Trim(text), Settings_Trim(equals + 1), line_number);
    }
    fclose(file);
}

static void Settings_SaveBindings(FILE *file, BindingColumn column) {
    char name[BINDING_NAME_SIZE];
    u32 i;

    for (i = 0; i < CONTROL_COUNT; i++) {
        Controls_BindingName(gSettings.bindings[i][column], name, sizeof(name));
        fprintf(file, "%s%s = %s\n", gColumnPrefixes[column], Controls_Name(i), name);
    }
}

static void Settings_SaveControls(FILE *file) {
    fputs("# Whether a click in the window gives the game the mouse, to turn with and to press its buttons, yes or\n",
          file);
    fputs("# no. The game lets go of it in menus and when a controller is used.\n", file);
    fprintf(file, "use_mouse = %s\n\n", gSettings.use_mouse ? "yes" : "no");
    fprintf(file, "# How fast moving the mouse turns, 1 to %d.\n", MOUSE_SENSITIVITY_MAX);
    fprintf(file, "mouse_sensitivity = %u\n\n", gSettings.mouse_sensitivity);
    fprintf(file, "# How fast a controller's stick turns, as a percentage of the game's own speed, %d to %d.\n",
            STICK_TURN_SPEED_GAME, STICK_TURN_SPEED_MAX);
    fprintf(file, "stick_turn_speed = %u\n\n", gSettings.stick_turn_speed);
    fputs("# Whether jumping while moving sideways hops sideways, the game's own dodge, yes or no. Without, only\n",
          file);
    fputs("# Dodge left, Dodge right and Strafe do.\n", file);
    fprintf(file, "jump_and_move_dodge = %s\n\n", gSettings.jump_and_move_dodge ? "yes" : "no");
    fprintf(file, "# The keyboard's bindings, and use_mouse, that Reset controls puts back: %s or %s.\n",
            Controls_SchemeName(SCHEME_KEYBOARD_AND_MOUSE), Controls_SchemeName(SCHEME_KEYBOARD_ONLY));
    fprintf(file, "control_scheme = %s\n\n", Controls_SchemeName(gSettings.control_scheme));
    fputs("# Each control's key or mouse button, or none, then a second. Field controls are for Mega Man, and\n",
          file);
    fputs("# menu ones the PS1 controller's buttons for everything else. Keys go by SDL's\n",
          file);
    fputs("# names for them; the mouse's buttons are Mouse Left, Mid, Right, Back, Fwd, then Mouse 6 and on,\n", file);
    fputs("# and its wheel's turns Wheel Up and Wheel Down.\n", file);
    Settings_SaveBindings(file, COLUMN_KEY);
    fputc('\n', file);
    Settings_SaveBindings(file, COLUMN_ALTERNATE_KEY);
    fputs("\n# A game controller's button for each, or none, named as an Xbox 360 controller's in its place is:\n",
          file);
    fputs("# A, B, X and Y for the face buttons, LB, LT, LS, D-pad Up, Back, Start, Guide, P1 and so on.\n", file);
    Settings_SaveBindings(file, COLUMN_CONTROLLER);
}

void Settings_Save(void) {
    FILE *file = Platform_OpenFile(gPath, "w");

    if (file == NULL) {
        Port_Fatal("can't write the settings to %s", gPath);
    }
    fputs("# " PRODUCT_TITLE "'s settings, which its menu (F1, or both sticks pressed in) changes.\n", file);
    fputs("# The port rewrites this file whenever one changes.\n\n", file);
    fputs("# The disc image to play, a CUE sheet, a CHD or a raw .bin, chosen the first time the port starts.\n", file);
    fputs("# Left empty, or if it can't be found, the port asks for it again.\n", file);
    fprintf(file, "disc_image = %s\n\n", gSettings.disc_image);
    fprintf(file, "# How many times the PS1's resolution to draw at, 1 to %d, or auto for enough to fill the window.\n",
            GPU_RESOLUTION_SCALE_MAX);
    if (gSettings.resolution_scale == RESOLUTION_SCALE_AUTOMATIC) {
        fputs("resolution_scale = auto\n\n", file);
    } else {
        fprintf(file, "resolution_scale = %u\n\n", gSettings.resolution_scale);
    }
    fputs("# Whether to keep colours at 8 bits a channel, undithered, rather than the PS1's 5, yes or no.\n", file);
    fprintf(file, "true_color = %s\n\n", gSettings.true_color ? "yes" : "no");
    fputs("# Whether to draw polygons where the GTE really put them, without wobbling, with their textures in\n", file);
    fputs("# perspective and whatever is nearer always in front, yes or no.\n", file);
    fprintf(file, "precise_geometry = %s\n\n", gSettings.precise_geometry ? "yes" : "no");
    fputs("# Whether to work out each of msaa's samples of a pixel on its own, which smooths the shimmer of\n", file);
    fputs("# textures and the edges of their see-through parts too, for that many times the work, yes or no.\n", file);
    fprintf(file, "supersampling = %s\n\n", gSettings.supersampling ? "yes" : "no");
    fputs("# How many samples to keep of each pixel, averaged where an edge crosses it, which smooths edges:\n", file);
    fprintf(file, "# 1 (none), 2, 4 or %d.\n", MSAA_MAX);
    fprintf(file, "msaa = %u\n\n", gSettings.msaa);
    fputs("# Whether to blend each pixel of a 3D polygon from the texels nearest it, smoothing textures up close,\n",
          file);
    fputs("# rather than show the PS1's sharp texels, yes or no. Text and menus stay sharp.\n", file);
    fprintf(file, "bilinear_filtering = %s\n\n", gSettings.bilinear_filtering ? "yes" : "no");
    fputs("# Whether to fill a window wider than a TV's 4:3, showing more of the scene, yes or no.\n", file);
    fprintf(file, "widescreen = %s\n\n", gSettings.widescreen ? "yes" : "no");
    fputs("# Whether to draw every character, object and piece of the ground at its finest model, however far\n", file);
    fputs("# away, rather than at the coarser ones the game swaps in with distance, yes or no.\n", file);
    fprintf(file, "full_detail_models = %s\n\n", gSettings.full_detail_models ? "yes" : "no");
    fputs("# How far off to draw the world, short of where the ruins' fog hides everything: original, as far as\n",
          file);
    fputs("# each area says; far, as far as the game draws anywhere; very_far, twice that; or maximum, as far as\n",
          file);
    fputs("# the PS1's depth reaches, the whole of most areas.\n", file);
    fprintf(file, "draw_distance = %s\n\n", gDrawDistanceNames[gSettings.draw_distance]);
    fputs("# Whether the ruins fade into darkness with distance, as the game has them, yes or no. Without, each\n",
          file);
    fputs("# room shows all the way back, drawn as far off as the game draws anywhere.\n", file);
    fprintf(file, "fog = %s\n\n", gSettings.fog ? "yes" : "no");
    fputs("# Whether what is far off above ground fades paler with distance, as the game has it, yes or no.\n", file);
    fputs("# Without, it keeps its colours, drawn as far off as the game draws anywhere.\n", file);
    fprintf(file, "haze = %s\n\n", gSettings.haze ? "yes" : "no");
    fputs("# Whether the crystals and refills enemies leave have a round shadow, yes or no. The game has none.\n",
          file);
    fprintf(file, "drop_shadows = %s\n\n", gSettings.drop_shadows ? "yes" : "no");
    fputs("# Whether a shadow is hidden by a wall or block in front of it, and by the feet that stand on it, yes\n",
          file);
    fputs("# or no. Without, it is drawn over them whenever the game's order has it later. Needs precise geometry.\n",
          file);
    fprintf(file, "hidden_shadows = %s\n\n", gSettings.hidden_shadows ? "yes" : "no");
    fputs("# Whether the ground between Mega Man and the camera stays solid, with what it hides of him drawn over\n",
          file);
    fputs("# it as a tinted shape, rather than whole pieces of it turning see-through as the game has them, yes or\n",
          file);
    fputs("# no. Needs precise geometry.\n", file);
    fprintf(file, "terrain_silhouette = %s\n\n", gSettings.terrain_silhouette ? "yes" : "no");
    fputs("# Whether to load as fast as the game takes its files in, rather than at the PS1's disc speed, with the\n",
          file);
    fputs("# music and the screen fading out faster between areas, yes or no. Audio played straight from the\n",
          file);
    fputs("# disc, such as voices, keeps its pace.\n", file);
    fprintf(file, "fast_loading = %s\n\n", gSettings.fast_loading ? "yes" : "no");
    fputs("# Whether the game goes from the logos it starts with to the title, without the opening, yes or no.\n",
          file);
    fputs("# The opening New Game plays still plays.\n", file);
    fprintf(file, "skip_opening = %s\n\n", gSettings.skip_opening ? "yes" : "no");
    fputs("# Whether the camera stops at walls, nearer Mega Man, yes or no. The original game lets it go through\n",
          file);
    fputs("# them and look in from outside the room, where nothing is drawn.\n", file);
    fprintf(file, "camera_collision = %s\n\n", gSettings.camera_collision ? "yes" : "no");
    fputs("# How long the refractor crystals enemies leave lie there before they vanish: normal, as the game has\n",
          file);
    fputs("# them, double or triple as long, or room, until Mega Man leaves the room.\n", file);
    fprintf(file, "crystals_last = %s\n\n", gDropsLastNames[gSettings.crystals_last]);
    fputs("# The same for the life and energy refills enemies leave, which change the game's balance more.\n", file);
    fprintf(file, "refills_last = %s\n\n", gDropsLastNames[gSettings.refills_last]);
    fputs("# Whether a dot shows where Mega Man's shots go while he fires, unless he is locked on, yes or no.\n",
          file);
    fprintf(file, "crosshair = %s\n\n", gSettings.crosshair ? "yes" : "no");
    fputs("# The most pictures to show a second: 30, 60, 144 or 165; display, as many as the monitor shows; or\n",
          file);
    fputs("# unlimited, as many as can be drawn, without vsync. Above 30, pictures are drawn between the game's\n",
          file);
    fputs("# own frames, so that everything moves smoothly, a frame late; at 30, the game's are shown as they are.\n",
          file);
    fprintf(file, "fps_cap = %s\n\n", gFpsCapNames[gSettings.fps_cap]);
    fputs("# Whether to show how many pictures the window shows a second, in its top left corner, yes or no.\n", file);
    fprintf(file, "show_fps = %s\n\n", gSettings.show_fps ? "yes" : "no");
    fputs("# Whether to fill the screen, yes or no.\n", file);
    fprintf(file, "fullscreen = %s\n\n", gSettings.fullscreen ? "yes" : "no");
    fputs("# Whether to ask github.com for the latest version each time the port starts, for its first screen to\n",
          file);
    fputs("# offer, yes or no.\n", file);
    fprintf(file, "check_for_updates = %s\n\n", gSettings.check_for_updates ? "yes" : "no");
    Settings_SaveControls(file);
    fclose(file);
}

void Settings_SetDiscImage(const char *path) {
    snprintf(gSettings.disc_image, sizeof(gSettings.disc_image), "%s", path);
    Settings_Save();
}

void Settings_Toggle(s32 *setting) {
    *setting = !*setting;
    Settings_Save();
}

/* The value `step` places on from `value`, among `count` values numbered from 0, going round. */
static u32 Settings_StepAround(u32 value, s32 step, u32 count) {
    return (value + count + step % (s32)count) % count;
}

void Settings_StepResolutionScale(s32 step) {
    gSettings.resolution_scale = Settings_StepAround(gSettings.resolution_scale, step, RESOLUTION_SCALE_COUNT);
    Settings_Save();
}

void Settings_StepMsaa(s32 step) {
    u32 place = 0;

    while ((1u << place) < gSettings.msaa) {
        place++;
    }
    gSettings.msaa = 1u << Settings_StepAround(place, step, MSAA_COUNT);
    Settings_Save();
}

void Settings_StepFpsCap(s32 step) {
    gSettings.fps_cap = Settings_StepAround(gSettings.fps_cap, step, FPS_CAP_COUNT);
    Settings_Save();
}

void Settings_StepCrystalsLast(s32 step) {
    gSettings.crystals_last = Settings_StepAround(gSettings.crystals_last, step, DROPS_LAST_COUNT);
    Settings_Save();
}

void Settings_StepRefillsLast(s32 step) {
    gSettings.refills_last = Settings_StepAround(gSettings.refills_last, step, DROPS_LAST_COUNT);
    Settings_Save();
}

void Settings_StepDrawDistance(s32 step) {
    gSettings.draw_distance = Settings_StepAround(gSettings.draw_distance, step, DRAW_DISTANCE_COUNT);
    Settings_Save();
}

void Settings_StepMouseSensitivity(s32 step) {
    u32 place = gSettings.mouse_sensitivity - 1;

    gSettings.mouse_sensitivity = Settings_StepAround(place, step, MOUSE_SENSITIVITY_MAX) + 1;
    Settings_Save();
}

/* A speed set in the file between the menu's steps counts as the step below it. */
void Settings_StepStickTurnSpeed(s32 step) {
    u32 place = (gSettings.stick_turn_speed - STICK_TURN_SPEED_GAME) / STICK_TURN_SPEED_STEP;
    u32 count = (STICK_TURN_SPEED_MAX - STICK_TURN_SPEED_GAME) / STICK_TURN_SPEED_STEP + 1;

    place = Settings_StepAround(place, step, count);
    gSettings.stick_turn_speed = STICK_TURN_SPEED_GAME + place * STICK_TURN_SPEED_STEP;
    Settings_Save();
}

/* The keyboard's two columns hold bindings of the same keys and mouse buttons. */
static s32 Settings_SameDevice(BindingColumn first, BindingColumn second) {
    return (first == COLUMN_CONTROLLER) == (second == COLUMN_CONTROLLER);
}

void Settings_Bind(Control control, BindingColumn column, Binding binding) {
    u32 other;
    u32 other_column;

    for (other = 0; other < CONTROL_COUNT; other++) {
        for (other_column = 0; other_column < COLUMN_COUNT; other_column++) {
            Binding *taken = &gSettings.bindings[other][other_column];

            if (Controls_Overlap(control, other) && Settings_SameDevice(column, other_column)
                && taken->kind == binding.kind && taken->code == binding.code) {
                taken->kind = BINDING_NONE;
            }
        }
    }
    gSettings.bindings[control][column] = binding;
    Settings_Save();
}

void Settings_StepControlScheme(s32 step) {
    gSettings.control_scheme = Settings_StepAround(gSettings.control_scheme, step, SCHEME_COUNT);
    Settings_SetSchemeDefaults();
    Settings_Save();
}

void Settings_ResetControls(void) {
    Settings_SetSchemeDefaults();
    Controls_SetControllerDefaults(gSettings.bindings);
    gSettings.mouse_sensitivity = MOUSE_SENSITIVITY_DEFAULT;
    gSettings.stick_turn_speed = STICK_TURN_SPEED_GAME;
    gSettings.jump_and_move_dodge = TRUE;
    Settings_Save();
}
