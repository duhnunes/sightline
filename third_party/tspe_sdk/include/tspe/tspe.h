/*
 * TSPE (Truck Simulator Plugin Extender) public API for plugins.
 *
 * Unofficial community project, not affiliated with SCS Software.
 * MIT license.
 *
 * A plugin is a DLL <game>\bin\win_x64\tspe\<id>\<id>.dll, in a folder of its own named after the
 * ID it declares (with any other files the plugin needs), that exports:
 *
 *     const tspe_plugin_info* tspe_plugin_query(void);      describe the plugin, no side effects
 *     int  tspe_plugin_load(const tspe_host* host);      start; return 0 on success
 *     void tspe_plugin_unload(void);                      stop; stop your own threads here
 *
 * Rules that make safe reload work:
 *   - Never hook the game yourself; register through TSPE. Everything you register is
 *     removed by TSPE when your plugin unloads, even if you forget.
 *   - Callbacks run on the game's main thread. Threads you start yourself must be
 *     stopped and joined in tspe_plugin_unload.
 *   - Strings you pass to TSPE are copied; TSPE never keeps a pointer into your DLL's
 *     memory except the callbacks you registered, which it removes before unloading.
 *
 * Threads: call TSPE from the main thread, that is inside tspe_plugin_load, tspe_plugin_unload or a
 * callback. The exceptions say so: core->log works from any thread. A function that needs the
 * main thread and is called from another refuses (returns 0 or does nothing) and says so in
 * the log.
 *
 * All strings are UTF-8. A string TSPE returns stays valid until your plugin unloads, unless its
 * comment says otherwise.
 */
#ifndef TSPE_H
#define TSPE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#define TSPE_PLUGIN_EXPORT extern "C" __declspec(dllexport)
#else
#define TSPE_PLUGIN_EXPORT __declspec(dllexport)
#endif

/* ------------------------------------------------------------------ versions */

#define TSPE_MAKE_VERSION(major, minor, patch) \
    ((((uint32_t)(major)) << 22) | (((uint32_t)(minor)) << 12) | ((uint32_t)(patch)))
#define TSPE_VERSION_MAJOR(v) ((uint32_t)(v) >> 22)
#define TSPE_VERSION_MINOR(v) (((uint32_t)(v) >> 12) & 0x3FFu)
#define TSPE_VERSION_PATCH(v) ((uint32_t)(v) & 0xFFFu)

/* The TSPE version these headers describe. */
#define TSPE_VERSION TSPE_MAKE_VERSION(1, 0, 0)
/* A plugin loads on any TSPE of the same major version that is not older than its
   min_tspe_version: newer 1.x versions stay compatible. (Before 1.0, a plugin loaded only on the
   same 0.minor it was built for.) */

/* Every plugin built with these headers carries the TSPE SDK version it was built with, without
   any code of its own: TSPE reads it at load and shows it in the log and in "tspe list" (it
   helps when a player reports a problem). Nothing to do here; do not define TSPE_NO_SDK_VERSION
   in a plugin. */
#ifndef TSPE_NO_SDK_VERSION
/* Not const: MSVC merges a selectany variable from every file that includes this header only
   when it has external linkage, which const would take away in C++. */
__declspec(dllexport) __declspec(selectany) uint32_t tspe_sdk_version = TSPE_VERSION;
#endif

/* ------------------------------------------------------------------ basic types */

typedef struct tspe_plugin tspe_plugin; /* opaque: one per loaded plugin */
typedef uint64_t tspe_handle;     /* a registration; 0 means "failed" */

enum tspe_log_level {
    TSPE_LOG_DEBUG = 0,
    TSPE_LOG_INFO = 1,
    TSPE_LOG_WARNING = 2,
    TSPE_LOG_ERROR = 3
};

/* Returned by tspe_plugin_query. Keep it in static storage. */
typedef struct tspe_plugin_info {
    uint32_t struct_size;      /* sizeof(tspe_plugin_info) */
    const char* id;            /* unique ID: letters, digits, '_', '-', '.'; compared ignoring case.
                                  "tspe" and the prefix "tspe_" are reserved, and so is any
                                  name the game's console already has (its commands and
                                  settings, e.g. "warp") and "clear": such a plugin is refused */
    const char* name;          /* display name */
    uint32_t version;          /* TSPE_MAKE_VERSION(...) of the plugin */
    uint32_t min_tspe_version; /* usually TSPE_VERSION at build time */
    int32_t priority;          /* dispatch order: lower runs first; ties by id. 0 is a fine default */
} tspe_plugin_info;

/* ------------------------------------------------------------------ rendering */

/* The game picks its renderer at start (-rdevice). The frame says which one is running and
   carries a block for that backend only; the others are NULL. A plugin that does not support the
   running backend simply returns. Today TSPE implements DX11; the DX12 and Vulkan blocks are
   defined so plugins can be written against them once those backends exist. */
enum tspe_backend {
    TSPE_BACKEND_NONE = 0,
    TSPE_BACKEND_DX11 = 1,
    TSPE_BACKEND_DX12 = 2,  /* defined, not implemented yet */
    TSPE_BACKEND_VULKAN = 3 /* defined, not implemented yet */
};

/* DX11. Draw with the immediate context; restore any pipeline state you change. */
typedef struct tspe_frame_dx11 {
    uint32_t struct_size;
    void* device;    /* ID3D11Device* */
    void* context;   /* immediate ID3D11DeviceContext* */
    void* swapchain; /* IDXGISwapChain* of the game window */
} tspe_frame_dx11;

/* DX12. Record into command_list (open, back buffer in RENDER_TARGET state); TSPE executes it
   on queue before the game's Present. Keep per-frame resources for frames_in_flight frames. */
typedef struct tspe_frame_dx12 {
    uint32_t struct_size;
    void* device;        /* ID3D12Device* */
    void* queue;         /* ID3D12CommandQueue* the game presents with */
    void* swapchain;     /* IDXGISwapChain3* */
    void* command_list;  /* ID3D12GraphicsCommandList*, owned by TSPE */
    void* back_buffer;   /* ID3D12Resource* being presented */
    uint32_t buffer_index;
} tspe_frame_dx12;

/* What every render callback receives. Everything is owned by the game or TSPE: never Release. */
typedef struct tspe_frame {
    uint32_t struct_size;
    uint32_t backend;          /* enum tspe_backend */
    uint64_t index;            /* frames presented by the game since TSPE started */
    uint32_t width;            /* back buffer size in pixels */
    uint32_t height;
    uint32_t format;           /* back buffer format (DXGI_FORMAT for DX11/DX12, VkFormat for Vulkan) */
    uint32_t frames_in_flight; /* how many frames the GPU may still be working on (DX11: 1) */
    const tspe_frame_dx11* dx11;  /* set when backend == TSPE_BACKEND_DX11 */
    const tspe_frame_dx12* dx12;  /* set when backend == TSPE_BACKEND_DX12 */
    const void* vulkan;           /* reserved for TSPE_BACKEND_VULKAN */
} tspe_frame;

/* Called once per frame, right before the game's image is shown: draw on top of it. */
typedef void (*tspe_frame_fn)(const tspe_frame* frame, void* user);
/* The back buffers are about to change (resize, new swapchain): release every reference to
   them in "before", recreate what you need in "after". */
typedef void (*tspe_resize_fn)(const tspe_frame* frame, void* user);

/* ------------------------------------------------------------------ core interface */

#define TSPE_CORE_INTERFACE "tspe.core"
#define TSPE_CORE_INTERFACE_V1 1u

typedef struct tspe_core_v1 {
    uint32_t struct_size;

    /* Writes to Documents\<game>\.tspe\<id>\<id>.log (everything of a plugin sits in its own folder).
       Works from any thread. */
    void (*log)(tspe_plugin* plugin, int level, const char* message);

    /* Draw on the game's image, once per frame (see tspe_frame_fn). */
    tspe_handle (*on_render)(tspe_plugin* plugin, tspe_frame_fn fn, void* user);
    tspe_handle (*on_before_resize)(tspe_plugin* plugin, tspe_resize_fn fn, void* user);
    tspe_handle (*on_after_resize)(tspe_plugin* plugin, tspe_resize_fn fn, void* user);

    /* Removes one registration early. Returns 1 if it existed. */
    int (*unregister)(tspe_plugin* plugin, tspe_handle handle);

    /* Documents\<game>\.tspe\<id>\ : where the plugin writes (created on first call). */
    const char* (*data_dir)(tspe_plugin* plugin);
    /* <game>\bin\win_x64\tspe\<id>\ : the plugin's own folder, where its DLL and installed files
       are (read only). The DLLs the plugin imports are found there when it loads; a DLL it loads
       later (LoadLibrary, delay-load) needs its full path, built from this folder. */
    const char* (*install_dir)(tspe_plugin* plugin);
    /* "ats", "ets2" or "unknown". Valid for the whole game session. */
    const char* (*game)(void);
    uint32_t (*tspe_version)(void);
    /* 1 while the game is exiting (inside tspe_plugin_unload at exit): save, but skip GPU cleanup. */
    int (*game_exiting)(void);
    /* The game's version, as its program file states it ("1.62.2.2"), or "" if unknown. Valid
       for the whole game session. For logs and support: to know what the game can do, use the
       "available" functions of each interface instead. */
    const char* (*game_version)(void);
} tspe_core_v1;

/* ------------------------------------------------------------------ input interface */

#define TSPE_INPUT_INTERFACE "tspe.input"
#define TSPE_INPUT_INTERFACE_V1 1u

/* Modifier bits for hotkeys. A hotkey fires only when exactly these modifiers are held. */
#define TSPE_KEY_CTRL 1u
#define TSPE_KEY_SHIFT 2u
#define TSPE_KEY_ALT 4u

/* What a capture takes from the game. While any capture is active, the game sees none of it. */
#define TSPE_CAPTURE_MOUSE 1u    /* mouse movement, buttons and wheel; a virtual cursor is shown */
#define TSPE_CAPTURE_KEYBOARD 2u /* keys and text */

typedef struct tspe_hotkey_event {
    uint32_t struct_size;
    uint32_t vk;        /* Windows virtual-key code */
    uint32_t modifiers; /* TSPE_KEY_* */
} tspe_hotkey_event;
/* Runs on the main thread, once per press. The key is hidden from the game. */
typedef void (*tspe_hotkey_fn)(const tspe_hotkey_event* event, void* user);

typedef struct tspe_mouse_state {
    uint32_t struct_size;
    float x, y;         /* virtual cursor, back-buffer pixels */
    float dx, dy;       /* movement this frame (raw mouse counts) */
    float wheel;        /* notches this frame */
    uint8_t buttons[5]; /* 1 = held: left, right, middle, x1, x2 */
    uint32_t captured;  /* TSPE_CAPTURE_* currently active (by any plugin) */
} tspe_mouse_state;

typedef struct tspe_message {
    uint32_t struct_size;
    void* hwnd;
    uint32_t msg;
    uint64_t wparam;
    int64_t lparam;
} tspe_message;
/* Keyboard and text messages of the game window, given only while the keyboard is captured. */
typedef void (*tspe_message_fn)(const tspe_message* message, void* user);

typedef struct tspe_input_v1 {
    uint32_t struct_size;
    /* Registers vk + modifiers. The key is hidden from the game while the hotkey is held.
       Returns 0 if another plugin already has that combination, or if vk is a key that types or
       edits text (letters, digits, punctuation, number pad, Space, Enter, Backspace, Tab, Esc,
       Delete, arrows, Home, End) without TSPE_KEY_CTRL or TSPE_KEY_ALT: alone or with Shift it
       would be taken from the console, text fields and the game's own bindings. F1-F24 and the
       other keys may stand alone. The player sees why a hotkey was refused. Hotkeys fire also
       while a plugin captures the keyboard; see pause_hotkeys for a "press the new key" field. */
    tspe_handle (*add_hotkey)(tspe_plugin* plugin, uint32_t vk, uint32_t modifiers, tspe_hotkey_fn fn, void* user);
    /* Takes input from the game until core->unregister(handle) (or the plugin unloads).
       The newest capture is the owner; captures stack. */
    tspe_handle (*capture)(tspe_plugin* plugin, uint32_t what);
    /* 1 if the newest capture belongs to this plugin. */
    int (*owns_capture)(tspe_plugin* plugin);
    /* Mouse state for this frame: set out->struct_size = sizeof(tspe_mouse_state) first (if it
       is too small, nothing is written). */
    void (*mouse)(tspe_mouse_state* out);
    tspe_handle (*on_message)(tspe_plugin* plugin, tspe_message_fn fn, void* user);
    /* Why add_hotkey would refuse vk + modifiers right now (TSPE_HOTKEY_*), for a plugin that shows
       it in its own window. When the combination is taken, owner gets the ID of the plugin that
       has it (UTF-8, cut to owner_size; owner may be null). Added in TSPE 1.0.0. */
    int (*check_hotkey)(tspe_plugin* plugin, uint32_t vk, uint32_t modifiers, char* owner, uint32_t owner_size);
    /* For a "press the new key" field: while the returned handle lives, no hotkey fires (any
       plugin's, this one's too) and their keys are not hidden, so the field gets them like any key
       (capture the keyboard too, so the game does not). Call it when the field starts waiting
       and core->unregister(handle) when it stops; TSPE removes it if the plugin unloads. A key
       still held when the pause ends fires only when pressed again. During the pause every key is
       the field's: hidden from the game and its ImGui, so no window, menu or shortcut reacts to
       it too (read the keyboard with GetAsyncKeyState; Esc should cancel). Added in TSPE 1.0.0. */
    tspe_handle (*pause_hotkeys)(tspe_plugin* plugin);
} tspe_input_v1;

/* Results of check_hotkey(). */
#define TSPE_HOTKEY_OK 0          /* add_hotkey would accept it */
#define TSPE_HOTKEY_TAKEN 1       /* a plugin (owner, maybe this one) already has the combination */
#define TSPE_HOTKEY_TYPES_TEXT 2  /* the key types or edits text: it needs TSPE_KEY_CTRL or TSPE_KEY_ALT */
#define TSPE_HOTKEY_INVALID 3     /* vk is 0 or above 0xFF, or unknown modifier bits */

/* ------------------------------------------------------------------ console interface */

#define TSPE_CONSOLE_INTERFACE "tspe.console"
#define TSPE_CONSOLE_INTERFACE_V1 1u

/* Results of execute(). */
#define TSPE_CONSOLE_FAILED 0   /* not run: not available on this game version, bad input, off the
                                   main thread, it crashed, or the game rejected it */
#define TSPE_CONSOLE_ACCEPTED 1 /* the command exists and ran (a game command, "tspe ..." or a plugin's) */
#define TSPE_CONSOLE_UNKNOWN 2  /* no such command */

/* A command a plugin adds to the game console. The player types
       <plugin id> <name> [arguments]
   for example "myplugin reset" or "myplugin speed 80". "<plugin id>" alone (or "<plugin id> --help") lists
   the plugin's commands with their help text, and "<plugin id> <name> --help" prints that
   command's help (TSPE answers it; the command is not called). The game always comes first:
   a plugin whose ID is the name of a game command or setting is not loaded (tspe.log says so),
   so pick an ID the game does not use. */
typedef struct tspe_command_event {
    uint32_t struct_size;
    const char* name; /* the command, as registered */
    const char* args; /* the rest of the line, spaces around it trimmed; "" if none */
} tspe_command_event;
/* Runs on the main thread, inside the console's command handling. */
typedef void (*tspe_command_fn)(const tspe_command_event* event, void* user);

typedef struct tspe_console_v1 {
    uint32_t struct_size;
    /* 1 if the console functions work on this game version (a game update can make them
       unavailable until TSPE is updated). */
    int (*available)(void);
    /* Runs a console command exactly as if it were typed (up to 1000 characters): the game's
       commands, "tspe ..." and plugins' commands. Returns TSPE_CONSOLE_*. Main thread only. */
    int (*execute)(tspe_plugin* plugin, const char* line);
    /* Prints one line into the game console (and game.log), prefixed with [plugin id], at the
       game's own levels: TSPE_LOG_INFO (normal colour), TSPE_LOG_WARNING and TSPE_LOG_ERROR
       (shown by the console's "Errors & Warnings" filter; game.log marks them <WARNING> and
       <ERROR>). TSPE_LOG_DEBUG goes only to the plugin's own log file, never to the console.
       Also from tspe_plugin_load, even when it refuses to load: lines printed before the game's
       console exists wait and appear there, in order, when the game starts. Main thread only. */
    void (*print)(tspe_plugin* plugin, int level, const char* text);
    /* Adds the console command "<plugin id> <name>". name: 1-32 letters, digits, '_', '-', '.';
       compared ignoring case. help: one short line, usually the arguments and what it does
       (may be NULL). Both
       are copied. Returns 0 if the name is invalid or the plugin already has it. Removed with
       core->unregister(handle) or when the plugin unloads. */
    tspe_handle (*add_command)(tspe_plugin* plugin, const char* name, const char* help, tspe_command_fn fn, void* user);

    /* Reads one of the game's settings (its console variables) as the console shows it, without
       running anything. Writes the value as text into out and returns the size it needs,
       terminator included (like snprintf, plus one): a result larger than out_size means the
       value was cut to fit, so call again with a larger buffer. Returns 0 if the game has no
       such setting (or settings can't be read on this game version). Values are at most 256
       characters. Main thread only. Values change while the game runs (the player's settings,
       and the profile's own when a profile is set), so read them when needed instead of once.
       The game's language is "g_lang" ("en_us", "pt_br", "de_de", ...). The other regional
       settings are g_mph, g_pounds, g_psi, g_gallon, g_mpg, g_fahrenheit, g_currency and
       g_clock_24; typing a name in the game console shows its value.                       */
    int (*get_variable)(tspe_plugin* plugin, const char* name, char* out, uint32_t out_size);
} tspe_console_v1;

/* ------------------------------------------------------------------ profile interface */

/* The game's player profile. The game sets one on the title screen already (the last one used)
   and again whenever the player picks another. Each plugin gets a folder of its own per profile,
   inside TSPE's folder (never inside the game's profile folders):
       Documents\<game>\.tspe\<plugin id>\profiles\<profile folder>\                         */
#define TSPE_PROFILE_INTERFACE "tspe.profile"
#define TSPE_PROFILE_INTERFACE_V1 1u

#define TSPE_PROFILE_OTHER 0        /* a kind TSPE does not know (demo, academy, ...) */
#define TSPE_PROFILE_LOCAL 1        /* Documents\<game>\profiles\ */
#define TSPE_PROFILE_STEAM_CLOUD 2  /* synced by Steam Cloud */

typedef struct tspe_profile {
    uint32_t struct_size;
    int kind;              /* TSPE_PROFILE_* */
    const char* name;      /* as the game shows it (UTF-8) */
    const char* folder;    /* the game's folder name for it: the name in hexadecimal */
    const char* data_dir;  /* this plugin's folder for this profile, created, ending with a backslash */
    /* The game's own folders for this profile, each ending with a backslash, "" if unknown. The
       player's files: read them if you need to, never write there.
       game_dir: the profile itself (profile.sii, config.cfg, save\).
           local:       Documents\<game>\profiles\<folder>\
           Steam Cloud: <Steam>\userdata\<user>\<app id>\remote\profiles\<folder>\ (what Steam syncs)
       game_local_dir: the part that stays on this computer (config_local.cfg, controls.sii).
           local:       the same as game_dir
           Steam Cloud: Documents\<game>\steam_profiles\<folder>\                              */
    const char* game_dir;
    const char* game_local_dir;
} tspe_profile;
/* The strings stay valid for the whole game session. Main thread, between frames. */
typedef void (*tspe_profile_fn)(const tspe_profile* profile, void* user);

typedef struct tspe_profile_v1 {
    uint32_t struct_size;
    /* 1 if TSPE can tell when a profile is set on this game version (a game update can make it
       unavailable until TSPE is updated, like the console functions). */
    int (*available)(void);
    /* The profile set now: returns 1 and fills *out (struct_size set by the caller), or 0 if
       the game has not set one yet. */
    int (*current)(tspe_plugin* plugin, tspe_profile* out);
    /* Called each time the game sets a profile (also the same one again). A plugin loaded after
       that asks current() instead: this is not called for a profile already set. */
    tspe_handle (*on_profile)(tspe_plugin* plugin, tspe_profile_fn fn, void* user);
} tspe_profile_v1;

/* ------------------------------------------------------------------ entry points */

typedef struct tspe_host {
    uint32_t struct_size;
    uint32_t tspe_version;
    tspe_plugin* self; /* pass this to every API call */
    /* Returns the interface table, or NULL if this TSPE does not have that version. A table
       stays valid until your plugin unloads. Names starting with "tspe." are TSPE's own; any
       interface a plugin offers to other plugins will be named "<plugin id>.<name>". */
    const void* (*get_interface)(const char* name, uint32_t version);
} tspe_host;

typedef const tspe_plugin_info* (*tspe_plugin_query_fn)(void);
typedef int (*tspe_plugin_load_fn)(const tspe_host* host);
typedef void (*tspe_plugin_unload_fn)(void);

#ifdef __cplusplus
}
#endif

#endif /* TSPE_H */
