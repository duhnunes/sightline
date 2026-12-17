#include "theme.h"

#include "host.h"

#include <imgui.h>
#include <imgui_internal.h> // ItemAdd, ButtonBehavior: a button that does not move the layout cursor

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <string>

namespace sl::theme {

namespace {

ImGuiStyle g_style; // the look, built once (build()) and pushed around the window (push())
ImFont* g_pushed_font = nullptr;
float g_value_w = 0; // width row() gave the value of the last row

// Measured from screenshots of the game's option screens (1920x1080). The
// panels there are translucent over the scene; these are the colors seen
// over a dark background.
constexpr ImU32 kWindow = IM_COL32(0x1c, 0x1c, 0x1d, 0xff);
constexpr ImU32 kTopBar = IM_COL32(0x1a, 0x1b, 0x1d, 0xff);
constexpr ImU32 kRow = IM_COL32(0x39, 0x39, 0x39, 0xff);       // section bars, search box
constexpr ImU32 kRowHover = IM_COL32(0x44, 0x44, 0x44, 0xff);  // setting name rows
constexpr ImU32 kValue = IM_COL32(0x3c, 0x46, 0x4e, 0xff);     // buttons, drop-downs (blue gray)
constexpr ImU32 kValueHover = IM_COL32(0x4c, 0x5a, 0x65, 0xff); // the selected tab at the bottom
constexpr ImU32 kValueActive = IM_COL32(0x5a, 0x6b, 0x78, 0xff);
constexpr ImU32 kText = IM_COL32(0xf1, 0xf1, 0xf1, 0xff);
constexpr ImU32 kTextOff = IM_COL32(0x99, 0x99, 0x99, 0xff);   // disabled "Apply"
constexpr ImU32 kGrab = IM_COL32(0x72, 0x72, 0x72, 0xff);      // slider handle, scroll bar
constexpr ImU32 kCheck = IM_COL32(0xde, 0xde, 0xde, 0xff);
constexpr ImU32 kBorder = IM_COL32(0x5d, 0x5d, 0x5d, 0xff);    // search box outline
constexpr ImU32 kTab = IM_COL32(0x25, 0x25, 0x25, 0xff);
// Sightline's own color, the one the logo and the docs site use. The game's
// menus highlight in amber; Sightline keeps the game's grays but highlights
// in its own color, so the window reads as Sightline. Selection uses it as a
// faint fill, the main action as a solid button with dark text (white on this
// cyan would be 1.9:1, too faint to read).
constexpr ImU32 kCyan = IM_COL32(0x28, 0xc8, 0xff, 0xff);
constexpr ImU32 kCyanHover = IM_COL32(0x5a, 0xd6, 0xff, 0xff);
constexpr ImU32 kCyanActive = IM_COL32(0x12, 0xa8, 0xe0, 0xff);
constexpr ImU32 kOnCyan = IM_COL32(0x0b, 0x12, 0x16, 0xff);
constexpr ImU32 kDanger = IM_COL32(0xf0, 0x8a, 0x7a, 0xff); // warnings (app.cpp's kDangerText)

ImVec4 c(ImU32 v, float alpha = 1.0f)
{
    ImVec4 r = ImGui::ColorConvertU32ToFloat4(v);
    r.w *= alpha;
    return r;
}

} // namespace

void build()
{
    ImGuiStyle& s = g_style;
    s = ImGuiStyle(); // start from the defaults, then shape it like the game

    // Square, flat panels with roomy rows, like the game's menus.
    s.WindowRounding = s.ChildRounding = s.FrameRounding = s.PopupRounding = 0;
    s.ScrollbarRounding = s.GrabRounding = s.TabRounding = 0;
    s.WindowBorderSize = 0;
    s.FrameBorderSize = 0;
    s.PopupBorderSize = 1;
    s.WindowPadding = ImVec2(14, 12);
    s.FramePadding = ImVec2(10, 6);
    s.ItemSpacing = ImVec2(8, 6);
    s.ItemInnerSpacing = ImVec2(8, 6);
    s.ScrollbarSize = 12;
    s.GrabMinSize = 24; // the game's slider handle is a wide block
    s.WindowTitleAlign = ImVec2(0, 0.5f);
    s.SeparatorTextBorderSize = 2;
    s.TabBarOverlineSize = 2;
    s.TabBorderSize = 0;
    s.DisabledAlpha = 0.5f;

    ImVec4* col = s.Colors;
    col[ImGuiCol_Text] = c(kText);
    col[ImGuiCol_TextDisabled] = c(kTextOff);
    col[ImGuiCol_WindowBg] = c(kWindow);
    col[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    col[ImGuiCol_PopupBg] = c(kWindow, 0.98f);
    col[ImGuiCol_Border] = c(kBorder, 0.7f);
    col[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    col[ImGuiCol_FrameBg] = c(kRow);
    col[ImGuiCol_FrameBgHovered] = c(kRowHover);
    col[ImGuiCol_FrameBgActive] = c(kValue);
    col[ImGuiCol_TitleBg] = c(kTopBar);
    col[ImGuiCol_TitleBgActive] = c(kTopBar);
    col[ImGuiCol_TitleBgCollapsed] = c(kTopBar, 0.8f);
    col[ImGuiCol_MenuBarBg] = c(kTopBar);
    col[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    col[ImGuiCol_ScrollbarGrab] = c(kGrab);
    col[ImGuiCol_ScrollbarGrabHovered] = c(IM_COL32(0x85, 0x85, 0x85, 0xff));
    col[ImGuiCol_ScrollbarGrabActive] = c(IM_COL32(0x9a, 0x9a, 0x9a, 0xff));
    col[ImGuiCol_CheckMark] = c(kCheck);
    col[ImGuiCol_SliderGrab] = c(kGrab);
    col[ImGuiCol_SliderGrabActive] = c(IM_COL32(0x9a, 0x9a, 0x9a, 0xff));
    col[ImGuiCol_Button] = c(kValue);
    col[ImGuiCol_ButtonHovered] = c(kValueHover);
    col[ImGuiCol_ButtonActive] = c(kValueActive);
    col[ImGuiCol_Header] = c(kCyan, 0.28f); // the chosen row of a list (section bars push their own)
    col[ImGuiCol_HeaderHovered] = c(kRowHover);
    col[ImGuiCol_HeaderActive] = c(kCyan, 0.4f);
    col[ImGuiCol_Separator] = c(kRow);
    col[ImGuiCol_SeparatorHovered] = c(kValueHover);
    col[ImGuiCol_SeparatorActive] = c(kCyan);
    col[ImGuiCol_ResizeGrip] = c(kGrab, 0.3f);
    col[ImGuiCol_ResizeGripHovered] = c(kGrab, 0.7f);
    col[ImGuiCol_ResizeGripActive] = c(kCyan);
    col[ImGuiCol_Tab] = c(kTab);
    col[ImGuiCol_TabHovered] = c(kValueHover);
    col[ImGuiCol_TabSelected] = c(kValue);
    col[ImGuiCol_TabSelectedOverline] = c(kCyan);
    col[ImGuiCol_TabDimmed] = c(kTab);
    col[ImGuiCol_TabDimmedSelected] = c(kValue);
    col[ImGuiCol_TabDimmedSelectedOverline] = c(kCyan, 0.5f);
    col[ImGuiCol_PlotLines] = c(kGrab);
    col[ImGuiCol_PlotLinesHovered] = c(kCyan);
    col[ImGuiCol_PlotHistogram] = c(kCyan);
    col[ImGuiCol_PlotHistogramHovered] = c(kCyan);
    col[ImGuiCol_TableHeaderBg] = c(kRow);
    col[ImGuiCol_TableBorderStrong] = c(kBorder);
    col[ImGuiCol_TableBorderLight] = c(kRow);
    col[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
    col[ImGuiCol_TableRowBgAlt] = c(kRow, 0.3f);
    col[ImGuiCol_TextLink] = c(kCyan);
    col[ImGuiCol_TextSelectedBg] = c(kCyan, 0.35f);
    col[ImGuiCol_DragDropTarget] = c(kCyan);
    col[ImGuiCol_NavCursor] = c(kCyan);
    col[ImGuiCol_NavWindowingHighlight] = c(kText, 0.7f);
    col[ImGuiCol_NavWindowingDimBg] = c(kWindow, 0.4f);
    col[ImGuiCol_ModalWindowDimBg] = c(IM_COL32(0, 0, 0, 0xff), 0.5f);

}

// Every color and every style variable, pushed (not copied over the game's
// style): if Sightline crashes halfway, TSPE unwinds ImGui's stacks and the
// game's console gets its own look back.
void push()
{
    for (int i = 0; i < ImGuiCol_COUNT; ++i) ImGui::PushStyleColor(i, g_style.Colors[i]);
    for (int i = 0; i < ImGuiStyleVar_COUNT; ++i) {
        const ImGuiStyleVarInfo* info = ImGui::GetStyleVarInfo(i);
        const float* v = static_cast<const float*>(info->GetVarPtr(&g_style));
        if (info->Count == 1) ImGui::PushStyleVar(i, v[0]);
        else ImGui::PushStyleVar(i, ImVec2(v[0], v[1]));
    }
    g_pushed_font = host::font(host::Font::body);
    if (g_pushed_font) ImGui::PushFont(g_pushed_font);
}

void pop()
{
    if (g_pushed_font) ImGui::PopFont();
    g_pushed_font = nullptr;
    ImGui::PopStyleVar(ImGuiStyleVar_COUNT);
    ImGui::PopStyleColor(ImGuiCol_COUNT);
}

bool section(const char* label, bool default_open)
{
    // "Profiles" is shown as "PROFILES"; the id stays the label as written.
    std::string shown = label;
    for (char& ch : shown) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    shown += "###";
    shown += label;
    ImGui::Spacing();
    ImFont* const bold_font = bold();
    if (bold_font) ImGui::PushFont(bold_font);
    ImGui::PushStyleColor(ImGuiCol_Text, c(kCyan));
    ImGui::PushStyleColor(ImGuiCol_Header, c(kRow)); // a gray bar, not the selection color
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, c(kValueHover));
    const bool open = ImGui::CollapsingHeader(shown.c_str(), default_open ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    ImGui::PopStyleColor(3);
    if (bold_font) ImGui::PopFont();
    return open;
}

namespace {
// A pocket calculator: body, display, two rows of keys.
void draw_calculator(ImDrawList* dl, ImVec2 p, float s, ImU32 col)
{
    const float bw = std::floor(s * 0.44f), bh = std::floor(s * 0.58f);
    const ImVec2 a(std::floor(p.x + (s - bw) * 0.5f), std::floor(p.y + (s - bh) * 0.5f)), b(a.x + bw, a.y + bh);
    const float t = std::max(1.0f, std::floor(s * 0.06f));
    dl->AddRect(a, b, col, s * 0.06f, ImDrawFlags_None, t);
    const float m = std::floor(bw * 0.2f);
    dl->AddRectFilled(ImVec2(a.x + m, a.y + m), ImVec2(b.x - m, a.y + m + std::max(2.0f, bh * 0.16f)), col);
    const float k = std::max(2.0f, std::floor(bw * 0.17f));
    for (int row = 0; row < 2; ++row)
        for (int i = 0; i < 2; ++i) {
            const float x = i == 0 ? a.x + m : b.x - m - k;
            const float y = b.y - m - k - row * (k + std::floor(bh * 0.1f));
            dl->AddRectFilled(ImVec2(x, y), ImVec2(x + k, y + k), col);
        }
}

bool row_impl(const char* name, const char* help, float right_reserve, const char* warning, const char* tool_tooltip);
} // namespace

void row(const char* name, const char* help, float right_reserve, const char* warning)
{
    row_impl(name, help, right_reserve, warning, nullptr);
}

bool row_with_calculator(const char* name, const char* help, const char* button_tooltip, const char* warning)
{
    return row_impl(name, help, 0.0f, warning, button_tooltip);
}

namespace {
bool row_impl(const char* name, const char* help, float right_reserve, const char* warning, const char* tool_tooltip)
{
    const ImGuiStyle& s = ImGui::GetStyle();
    const float avail = ImGui::GetContentRegionAvail().x;
    // 40% for the name: the longest ("Forward / back") fits, and the value
    // gets the room it loses to the reset slot.
    const float h = ImGui::GetFrameHeight();
    const float full = std::floor(avail * 0.40f);
    // A tool button takes the end of the name bar: a square, after a thin gap.
    const float gap = 2.0f;
    const float w = tool_tooltip ? std::max(h, full - h - gap) : full;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(name);
    ImGui::InvisibleButton("##row", ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    bool tool_clicked = false;
    if (tool_tooltip) {
        ImGui::SameLine(0, gap);
        const ImVec2 tp = ImGui::GetCursorScreenPos();
        tool_clicked = ImGui::InvisibleButton("##tool", ImVec2(h, h));
        const bool tool_hovered = ImGui::IsItemHovered();
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        tdl->AddRectFilled(tp, ImVec2(tp.x + h, tp.y + h), ImGui::GetColorU32(tool_hovered ? c(kValueActive) : c(kRowHover)));
        draw_calculator(tdl, tp, h, ImGui::GetColorU32(tool_hovered ? c(kCyan) : c(kText)));
        if (tool_hovered) ImGui::SetTooltip("%s", tool_tooltip);
    }
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(c(hovered && help ? IM_COL32(0x4c, 0x4c, 0x4c, 0xff) : kRowHover)));
    dl->PushClipRect(p, ImVec2(p.x + w - 4, p.y + h), true);
    dl->AddText(ImVec2(p.x + s.FramePadding.x, p.y + s.FramePadding.y), ImGui::GetColorU32(ImGuiCol_Text), name); // dimmed inside BeginDisabled
    dl->PopClipRect();
    if (help) {
        // The game marks some settings with a small diamond; here it means "hover for help".
        const float r = std::floor(h * 0.13f), cx = p.x + w - s.FramePadding.x - r, cy = p.y + h * 0.5f;
        dl->AddQuadFilled(ImVec2(cx, cy - r), ImVec2(cx + r, cy), ImVec2(cx, cy + r), ImVec2(cx - r, cy),
                          ImGui::GetColorU32(hovered ? c(kCyan) : s.Colors[ImGuiCol_TextDisabled]));
        if (hovered) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
            ImGui::TextUnformatted(help);
            if (warning) {
                ImGui::PushStyleColor(ImGuiCol_Text, c(kDanger));
                ImGui::TextUnformatted(warning);
                ImGui::PopStyleColor();
            }
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }
    ImGui::SameLine(0, s.ItemSpacing.x);
    // Every row keeps the reset slot free at its right end, shown or not, so
    // all values end on the same line and a field never changes width while
    // it is dragged (the reset appears as soon as the value differs).
    g_value_w = std::max(1.0f, ImGui::GetContentRegionAvail().x - reset_slot() - right_reserve);
    ImGui::SetNextItemWidth(g_value_w);
    return tool_clicked;
}
} // namespace

float value_width() { return g_value_w; }

float reset_slot() { return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x; }

bool nav_item(const char* label, bool selected)
{
    const float h = std::floor(ImGui::GetFrameHeight() * 1.35f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const bool clicked = ImGui::InvisibleButton(label, ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (selected || hovered)
        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(c(kRow, selected ? 1.0f : 0.6f)));
    if (selected) dl->AddRectFilled(p, ImVec2(p.x + 3, p.y + h), ImGui::GetColorU32(c(kCyan)));
    const float th = ImGui::GetFontSize();
    dl->AddText(ImVec2(p.x + 14, p.y + (h - th) * 0.5f),
                ImGui::GetColorU32(selected ? c(kText) : ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]), label);
    return clicked;
}

void page_title(const char* text)
{
    ImFont* title = host::font(host::Font::title);
    if (title) ImGui::PushFont(title);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
    if (title) ImGui::PopFont();
}

void group(const char* title, bool with_buttons)
{
    ImGui::Dummy(ImVec2(0, ImGui::GetStyle().ItemSpacing.y));
    if (with_buttons) ImGui::AlignTextToFramePadding();
    ImFont* const bold_font = bold();
    if (bold_font) ImGui::PushFont(bold_font);
    ImGui::TextColored(c(kCyan), "%s", title);
    if (bold_font) ImGui::PopFont();
}

bool primary_button(const char* label, bool highlight, ImVec2 size)
{
    if (!highlight) return ImGui::Button(label, size);
    ImGui::PushStyleColor(ImGuiCol_Button, c(kCyan));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, c(kCyanHover));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, c(kCyanActive));
    ImGui::PushStyleColor(ImGuiCol_Text, c(kOnCyan));
    ImFont* const bold_font = bold();
    if (bold_font) ImGui::PushFont(bold_font);
    const bool r = ImGui::Button(label, size);
    if (bold_font) ImGui::PopFont();
    ImGui::PopStyleColor(4);
    return r;
}

bool reset_button(const char* tooltip)
{
    // In the slot row() keeps free to the right of the field, as a square as
    // tall as the field.
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    const float s = mx.y - mn.y;
    const ImVec2 p(mx.x + ImGui::GetStyle().ItemSpacing.x, mn.y);
    // Registered in place, without moving the layout cursor: moving it there
    // and back (SetCursorScreenPos) trips ImGui's check "code uses
    // SetCursorPos() to extend window boundaries" when this button is the
    // last item of a page (the HUD page's Width field).
    const ImRect bb(p, ImVec2(p.x + s, p.y + s));
    const ImGuiID id = ImGui::GetID("##reset");
    bool clicked = false, hovered = false, held = false;
    if (ImGui::ItemAdd(bb, id)) clicked = ImGui::ButtonBehavior(bb, id, &hovered, &held);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + s, p.y + s), ImGui::GetColorU32(hovered ? c(kValueActive) : c(kValue)));
    // Circular arrow: an open arc with a small head at its end.
    const ImVec2 ctr(p.x + s * 0.5f, p.y + s * 0.5f);
    const float r = s * 0.28f, a0 = 3.14159f * 1.25f, a1 = 3.14159f * 2.95f;
    const ImU32 col = ImGui::GetColorU32(hovered ? c(kCyan) : c(kText));
    dl->PathArcTo(ctr, r, a0, a1, 16);
    dl->PathStroke(col, ImDrawFlags_None, std::max(1.5f, s * 0.08f));
    const ImVec2 tip(ctr.x + std::cos(a0) * r, ctr.y + std::sin(a0) * r);
    const float h = s * 0.18f;
    dl->AddTriangleFilled(ImVec2(tip.x - h, tip.y - h * 0.2f), ImVec2(tip.x + h, tip.y - h * 0.2f), ImVec2(tip.x, tip.y + h * 1.1f), col);
    if (hovered && tooltip) ImGui::SetTooltip("%s", tooltip);
    return clicked;
}

float button_width(const char* label)
{
    return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2;
}

// Double-click (or Ctrl+click) on a number field turns it into a text box,
// which ImGui draws from the left, while the number is centered otherwise.
// A left padding of half the free width keeps the typed text where the number
// was. It is set before every field, not only while typing: the field turns
// into a text box inside the call that sees the double-click, so a padding
// set from the next frame on showed the text on the left for one frame.
// Outside typing the padding changes nothing: the number is drawn centered
// in the whole field, and the slider grab keeps its own fixed margin.
// ImGui has no centered text box. The text is the one being typed, or, before
// that, the one ImGui will put in the box (TempInputScalar: the format
// without its decorations, then the value).
namespace {
void push_centered_typing(const char* label, ImGuiDataType type, const void* value, const char* format)
{
    char buf[64];
    const char* text = buf;
    const char* end = nullptr;
    const ImGuiID id = ImGui::GetID(label);
    if (ImGuiInputTextState* state = ImGui::TempInputIsActive(id) ? ImGui::GetInputTextState(id) : nullptr) {
        text = state->TextA.Data; // 1.91: no GetText()
        end = text + state->TextLen;
    } else {
        char fmt[32];
        const char* f = ImParseFormatTrimDecorations(format, fmt, sizeof(fmt));
        if (!f[0]) f = type == ImGuiDataType_S32 ? "%d" : "%.3f";
        ImGui::DataTypeFormatString(buf, sizeof(buf), type, value, f);
        ImStrTrimBlanks(buf);
    }
    const float text_w = ImGui::CalcTextSize(text, end).x;
    const ImVec2 pad = ImGui::GetStyle().FramePadding;
    const float x = std::max(pad.x, (ImGui::CalcItemWidth() - text_w) * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(x, pad.y));
}
} // namespace

bool drag_float(const char* label, float* v, float speed, float min, float max, const char* format)
{
    push_centered_typing(label, ImGuiDataType_Float, v, format);
    const bool changed = ImGui::DragFloat(label, v, speed, min, max, format);
    ImGui::PopStyleVar();
    return changed;
}

bool slider_float(const char* label, float* v, float min, float max, const char* format)
{
    push_centered_typing(label, ImGuiDataType_Float, v, format);
    const bool changed = ImGui::SliderFloat(label, v, min, max, format);
    ImGui::PopStyleVar();
    return changed;
}

bool slider_int(const char* label, int* v, int min, int max)
{
    push_centered_typing(label, ImGuiDataType_S32, v, "%d");
    const bool changed = ImGui::SliderInt(label, v, min, max);
    ImGui::PopStyleVar();
    return changed;
}

ImFont* bold() { return host::font(host::Font::bold); }

ImVec4 accent() { return c(kCyan); }

} // namespace sl::theme
