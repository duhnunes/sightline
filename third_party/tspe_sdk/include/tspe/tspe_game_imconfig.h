/*
 * Dear ImGui configuration matching the game's own ImGui (ATS / ETS2 1.62, ImGui 1.91.9b).
 * Used by TSPE's UI module (game canvas) and by every plugin built against it: it changes the
 * memory layout of ImGui's types, so everything sharing the game's ImGui must agree.
 *
 * Unofficial community project, not affiliated with SCS Software. MIT license.
 */
#ifndef TSPE_GAME_IMCONFIG_H
#define TSPE_GAME_IMCONFIG_H

/* The game stores each vertex as position, colour, texture coordinate (ImGui's default is
   position, texture coordinate, colour). Same 20 bytes, other order. */
#define IMGUI_OVERRIDE_DRAWVERT_STRUCT_LAYOUT \
    struct ImDrawVert {                       \
        ImVec2 pos;                           \
        ImU32 col;                            \
        ImVec2 uv;                            \
    }

#endif
