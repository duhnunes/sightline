/*
 * TSPE UI module (tspe_ui.dll): plugins draw their windows in the game's own Dear ImGui.
 *
 * Unofficial community project, not affiliated with SCS Software. MIT license.
 *
 * Use:
 *   - link tspe_ui.lib and include this header (it includes imgui.h with the right IMGUI_API
 *     and the game's ImGui configuration, tspe/tspe_game_imconfig.h);
 *   - ask for the "tspe.ui" interface in tspe_plugin_load;
 *   - register a draw callback with on_draw and call ImGui::Begin/End inside it.
 *
 * The ImGui code lives inside tspe_ui.dll: do not compile your own copy of imgui.cpp.
 * Plugins must be built against the same ImGui version as the game (1.91.9b,
 * TSPE_UI_IMGUI_VERSION_NUM) and the same configuration (this header sets it).
 * Your windows live in the game's ImGui, next to its console: the game's cursor, the game's
 * look and the game's scaling. TSPE has no look of its own; styling is up to each plugin
 * (push/pop style inside your callback).
 * While a plugin captures the input (tspe.input), the game feeds its ImGui the mouse and keys,
 * the same way it does while its console is open.
 *
 * Fonts: ask with add_font in tspe_plugin_load, then in your draw callback
 *     ImFont* f = ui->font(id);  if (f) ImGui::PushFont(f);  ...  if (f) ImGui::PopFont();
 * The game builds its ImGui fonts once, when its ImGui starts (after TSPE loads the plugins). A font
 * asked for later (your plugin reloaded with a new font) comes at the next game start; until then
 * font() returns null and you draw with the game's font. Do not add fonts to io.Fonts yourself:
 * the game's font texture is already made.
 *
 * Reload safety: do not hand ImGui pointers into your DLL that outlive your callback
 * (for example ImGuiSettingsHandler). Fonts from add_font are safe: TSPE keeps them.
 */
#ifndef TSPE_UI_H
#define TSPE_UI_H

#include "tspe.h"

#ifndef IMGUI_API
#ifdef TSPE_UI_BUILD
#define IMGUI_API __declspec(dllexport)
#else
#define IMGUI_API __declspec(dllimport)
#endif
#endif
/* The game's ImGui configuration: it changes the memory layout of ImGui's types. */
#ifndef IMGUI_USER_CONFIG
#define IMGUI_USER_CONFIG "tspe/tspe_game_imconfig.h"
#endif
#include "imgui.h"
#ifdef __cplusplus
static_assert(sizeof(ImDrawVert) == 20 && offsetof(ImDrawVert, col) == 8,
              "build with IMGUI_USER_CONFIG=\"tspe/tspe_game_imconfig.h\" (the game's vertex layout)");
#endif

#define TSPE_UI_INTERFACE "tspe.ui"
#define TSPE_UI_INTERFACE_V1 1u
#define TSPE_UI_IMGUI_VERSION_NUM IMGUI_VERSION_NUM

/* Called between ImGui::NewFrame and ImGui::Render, on the main thread, every frame. */
typedef void (*tspe_draw_fn)(const tspe_frame* frame, void* user);

/* Glyph sets for add_font, any combination (0 = LATIN). Basic Latin and Latin-1 (enough for
   Portuguese, Spanish, French, German, ...) are always in. */
#define TSPE_UI_GLYPHS_LATIN 1u    /* + Latin Extended-A/B, punctuation (dashes, quotes, bullet), currency */
#define TSPE_UI_GLYPHS_CYRILLIC 2u
#define TSPE_UI_GLYPHS_GREEK 4u

typedef struct tspe_ui_font_desc {
    uint32_t struct_size; /* sizeof(tspe_ui_font_desc) */
    /* A TrueType/OpenType file, UTF-8: a full path; or a path relative to the plugin's own folder
       (core install_dir: "fonts/x.ttf"); or else a file name in Windows' Fonts folder
       ("segoeuib.ttf"). */
    const char* file;
    float size;      /* pixels, in the game's ImGui units (a 1920x1080 screen): 6 to 96 */
    uint32_t glyphs; /* TSPE_UI_GLYPHS_* */
} tspe_ui_font_desc;

/* A plugin's hotkey, kept by hotkey_set and hotkey_field. Lives as long as the plugin (a static). */
typedef struct tspe_ui_hotkey {
    uint32_t struct_size;   /* sizeof(tspe_ui_hotkey) */
    uint32_t vk;            /* the key (a Windows virtual-key code); 0: none. Save it and modifiers */
    uint32_t modifiers;     /* TSPE_KEY_* */
    tspe_hotkey_fn fn;      /* what the key runs */
    void* user;
    /* Written by TSPE: */
    tspe_handle handle;     /* the registration; 0: not registered */
    int problem;            /* TSPE_HOTKEY_* (tspe.h) of the last key refused; TSPE_HOTKEY_OK: none */
    uint32_t refused_vk, refused_modifiers;  /* that key */
    char owner[64];         /* with TSPE_HOTKEY_TAKEN: the ID of the plugin that has it */
} tspe_ui_hotkey;

/* How a hotkey field looks and what it says. Null (or a null field): the default. Texts are
   UTF-8, in your plugin's language; in taken and types_text, {key} becomes the key and {plugin} the
   other plugin's ID. The field is drawn with ImGui's current style, so push styles around it as
   for any widget. */
typedef struct tspe_ui_hotkey_options {
    uint32_t struct_size;     /* sizeof(tspe_ui_hotkey_options) */
    const char* none;         /* "None" */
    const char* waiting;      /* "Press a key (Esc cancels)" */
    const char* taken;        /* "{key} is already used by {plugin}" */
    const char* types_text;   /* "{key} types text: use it with Ctrl or Alt" */
    uint32_t error_color;     /* the border and message of a refused key, IM_COL32; 0: red */
    ImFont* message_font;     /* the font of the message under the field (e.g. a smaller one from
                                 ui->font); null: the current font */
    uint32_t flags;           /* TSPE_UI_HOTKEY_* flags below */
} tspe_ui_hotkey_options;

/* hotkey_field flags. */
#define TSPE_UI_HOTKEY_KEEP_MESSAGE_LINE 1u /* the message line is always there, empty without a
                                               refusal: the layout does not move when one appears */

/* Results of hotkey_picker and hotkey_field. */
#define TSPE_UI_HOTKEY_UNCHANGED 0 /* nothing new this frame */
#define TSPE_UI_HOTKEY_CHANGED 1   /* the player chose a key and it works now: save key->vk, ->modifiers */
#define TSPE_UI_HOTKEY_REFUSED 2   /* the player chose a key TSPE refused: the field says why, the old key stays */

/* What your own hotkey widget asks of hotkey_picker this call. */
#define TSPE_UI_HOTKEY_KEEP 0      /* nothing: just run it and give the state */
#define TSPE_UI_HOTKEY_START 1     /* the player clicked your widget: start waiting for a key */
#define TSPE_UI_HOTKEY_CANCEL 2    /* stop waiting (a click elsewhere, your own cancel button) */

/* Everything your own hotkey widget needs to draw itself, from hotkey_picker. */
typedef struct tspe_ui_hotkey_state {
    uint32_t struct_size;  /* sizeof(tspe_ui_hotkey_state) */
    int waiting;           /* 1 while it waits for the player's key */
    int result;            /* TSPE_UI_HOTKEY_UNCHANGED / CHANGED / REFUSED, this call */
    char key_text[64];     /* the key as the player knows it ("Ctrl+Shift+M"); options->none for none */
    char waiting_text[128];/* options->waiting, for your widget while it waits */
    char message[256];     /* why the last chosen key was refused, from the options' texts; "" none */
} tspe_ui_hotkey_state;

typedef struct tspe_ui_v1 {
    uint32_t struct_size;
    uint32_t imgui_version_num; /* compare with TSPE_UI_IMGUI_VERSION_NUM; refuse to load on mismatch */
    /* Your windows are in the game's ImGui units, which the game scales to the screen: place them
       with ImGui::GetIO().DisplaySize, not with the frame's back-buffer size. */
    tspe_handle (*on_draw)(tspe_plugin* plugin, tspe_draw_fn fn, void* user);
    /* A font for your windows. Returns an id (>= 0), or -1 (the reason is in your log). The same
       file, size and glyphs (from any plugin, or after a reload) give the same id. */
    int (*add_font)(tspe_plugin* plugin, const tspe_ui_font_desc* desc);
    /* The font for an id, or null: not built (asked after the game built its fonts, or the
       file could not be used: see your log). Call it when you draw; do not keep the pointer. */
    ImFont* (*font)(int id);
    /* Keeps a drag going past the screen edge. Call it every frame while a drag field is being
       dragged, for example right after ImGui::DragFloat:
           if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) ui->hold_cursor(self);
       As long as you keep calling it, the cursor stays where the drag started, hidden, and the
       drag follows the mouse's movement, so it never stops at the screen edge. When you stop
       calling it (the button is released), the cursor shows again where it was. Only while the
       game is the foreground window. */
    void (*hold_cursor)(tspe_plugin* plugin);
    /* Registers key->vk + key->modifiers to run key->fn (input add_hotkey), in place of the key it
       had. Call it in tspe_plugin_load with the key the player saved (or your default). 1: it works;
       0: refused, key->problem says why (the player sees TSPE's message on screen, and your
       hotkey field shows it). 1 clears the problem: after a refused saved key, hotkey_set with
       your default leaves no refusal in the field (log your fallback if you want it known).
       vk 0 removes the key. Added in TSPE 1.0.0. */
    int (*hotkey_set)(tspe_plugin* plugin, tspe_ui_hotkey* key);
    /* TSPE's ready-made key field: hotkey_picker drawn as an ImGui button, for a plugin that does
       not want to draw its own. In your window (inside your draw callback):
           if (ui->hotkey_field(self, "Open window", &key, nullptr) == TSPE_UI_HOTKEY_CHANGED) save();
       It shows the key; clicked, it waits for a new one: no hotkey fires meanwhile (any plugin's)
       and no key reaches the game or its ImGui (no window or shortcut reacts). Esc, a click elsewhere or the window closing cancel. A key TSPE
       refuses (another plugin has it, or it types text without Ctrl or Alt) is not taken: the field
       gets a red border and says why under it, and the old key stays. Everything else is
       TSPE's: the pause, the check, the registration, the key still held after choosing.
       Its width is ImGui's item width (ImGui::SetNextItemWidth before it, as for ImGui's
       widgets). The reason for a refusal is one more line right under the field, wrapped to
       that width, only while there is one; with TSPE_UI_HOTKEY_KEEP_MESSAGE_LINE the line is
       always kept (a longer message may still wrap to a second line).
       options->none shows only for vk 0.
       label: shown to the right, as ImGui's own widgets do ("##id" for none); also the field's
       ImGui ID. Added in TSPE 1.0.0. */
    int (*hotkey_field)(tspe_plugin* plugin, const char* label, tspe_ui_hotkey* key, const tspe_ui_hotkey_options* options);
    /* Choosing a hotkey, without TSPE's look: everything a key field does except drawing. Draw
       your widget as you like (an icon inside, the message anywhere, an animation while it
       waits) from the state it gives. Inside your draw callback, every frame the widget shows:
           tspe_ui_hotkey_state s = {sizeof(s)};
           ui->hotkey_picker(self, "open", &key, TSPE_UI_HOTKEY_KEEP, &opt, &s);  // state first
           bool clicked = MyHotkeyWidget(s);  // draws s.waiting ? s.waiting_text : s.key_text, s.message
           if (clicked) ui->hotkey_picker(self, "open", &key, TSPE_UI_HOTKEY_START, &opt, &s);
       TSPE does the rest, as for hotkey_field: while it waits no hotkey fires and no key reaches
       the game or its ImGui; it reads the key, Esc cancels, it checks and registers the key (or
       keeps the old one and fills s.message), and a key still held afterwards does not fire.
       Pass TSPE_UI_HOTKEY_CANCEL to stop waiting (a click outside your widget, say). A picker
       not called for a frame (its window closed) stops waiting. id: the picker's name, unique in
       your window (ImGui's ID stack). options: only the texts are used. Returns s.result.
       Added in TSPE 1.0.0. */
    int (*hotkey_picker)(tspe_plugin* plugin, const char* id, tspe_ui_hotkey* key, int action,
                         const tspe_ui_hotkey_options* options, tspe_ui_hotkey_state* state);
} tspe_ui_v1;

#endif /* TSPE_UI_H */
