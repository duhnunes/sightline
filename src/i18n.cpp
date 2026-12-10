#include "i18n.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace sl::i18n {

namespace {

// Per language: settings.ini code, its name (as the game writes it in its own
// locale, lang_name), and the game's g_lang prefixes that use it.
struct Info {
    const char* code;
    const char* name;
    const char* game[3];
};
constexpr Info kInfo[] = {
    {"en", "English", {"en_"}},
    {"cs", "Česky", {"cs_", "sk_"}}, // Slovak: Czech reads closer than English
    {"de", "Deutsch", {"de_"}},
    {"es", "Español", {"es_"}}, // es_es and es_la
    {"fr", "Français", {"fr_"}}, // fr_fr and fr_ca
    {"it", "Italiano", {"it_"}},
    {"pl", "Polski", {"pl_"}}, // pl_pl and pl_si (Silesian)
    {"pt_br", "Português (Brasil)", {"pt_"}}, // pt_br, and pt_pt: closer than English
    {"ru", "Русский", {"ru_"}},
    {"tr", "Türkçe", {"tr_"}},
    // Not mapped on purpose: uk_uk (Ukrainian) stays English, never Russian.
};
static_assert(sizeof(kInfo) / sizeof(kInfo[0]) == static_cast<size_t>(Lang::count), "one Info per Lang");

Lang g_lang = Lang::en;
std::unordered_map<std::string_view, const char*> g_map;

// The %-conversions of a printf format, in order ("%s", "%.2f", "%zu"...),
// without their flags and precision: only what must match.
std::string conversions(const char* s)
{
    std::string out;
    for (const char* p = s; *p; ++p) {
        if (*p != '%') continue;
        ++p;
        if (*p == '%') continue;
        while (*p && std::strchr("-+ #0123456789.*", *p)) ++p;
        while (*p && std::strchr("hlLzjt", *p)) out.push_back(*p++);
        if (!*p) break;
        out.push_back(*p);
        out.push_back(',');
    }
    return out;
}

} // namespace

bool same_placeholders(const char* a, const char* b) { return conversions(a) == conversions(b); }

void set(Lang lang)
{
    g_lang = lang;
    g_map.clear();
    size_t n = 0;
    const Entry* t = table(lang, &n);
    for (size_t i = 0; i < n; ++i)
        if (t[i].text && *t[i].text && same_placeholders(t[i].en, t[i].text)) g_map.emplace(t[i].en, t[i].text);
}

Lang current() { return g_lang; }

const char* tr(const char* en)
{
    if (g_map.empty() || !en) return en;
    const auto it = g_map.find(en);
    return it == g_map.end() ? en : it->second;
}

std::string format(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    const int n = std::vsnprintf(nullptr, 0, fmt, copy);
    va_end(copy);
    std::string out(n > 0 ? static_cast<size_t>(n) : 0, ' ');
    if (n > 0) std::vsnprintf(out.data(), out.size() + 1, fmt, args);
    va_end(args);
    return out;
}

const char* native_name(Lang lang) { return lang < Lang::count ? kInfo[static_cast<int>(lang)].name : kInfo[0].name; }

const char* code(Lang lang) { return lang < Lang::count ? kInfo[static_cast<int>(lang)].code : kInfo[0].code; }

Lang from_code(std::string_view c)
{
    for (int i = 0; i < static_cast<int>(Lang::count); ++i)
        if (c == kInfo[i].code) return static_cast<Lang>(i);
    return Lang::count;
}

Lang from_game(std::string_view g)
{
    for (int i = 0; i < static_cast<int>(Lang::count); ++i)
        for (const char* prefix : kInfo[i].game)
            if (prefix && g.substr(0, 3) == prefix) return static_cast<Lang>(i);
    return Lang::en;
}

} // namespace sl::i18n
