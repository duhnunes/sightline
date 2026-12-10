// Translations: every text marked in the code (T("...") / TN("...")) has a
// translation in each language, with the same %-placeholders, and no
// translation is left over. Also the game language detection (a temporary
// folder) and the mapping from the game's language codes.
//
// --keys prints the marked texts, one per line (escapes kept), for writing a
// new language.

#include "i18n.h"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace sl::i18n;

static int g_failures = 0;
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            ++g_failures;                                                                                              \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                           \
            std::printf(__VA_ARGS__);                                                                                  \
            std::printf("\n");                                                                                         \
        }                                                                                                              \
    } while (0)

// A C string literal's value: escapes decoded like the compiler does.
static std::string decode(const std::string& lit)
{
    std::string out;
    for (size_t i = 0; i < lit.size(); ++i) {
        char c = lit[i];
        if (c != '\\') { out.push_back(c); continue; }
        c = lit[++i];
        switch (c) {
        case 'n': out.push_back('\n'); break;
        case 't': out.push_back('\t'); break;
        case '0': out.push_back('\0'); break;
        case 'x': {
            int v = 0;
            while (i + 1 < lit.size() && std::isxdigit(static_cast<unsigned char>(lit[i + 1])))
                v = v * 16 + std::stoi(std::string(1, lit[++i]), nullptr, 16);
            out.push_back(static_cast<char>(v));
            break;
        }
        default: out.push_back(c); // \" \\ \'
        }
    }
    return out;
}

struct Key {
    std::string value, raw, where;
};

// Every T("...") / TN("...") with literals only inside (adjacent literals
// across lines are one text).
static std::vector<Key> marked_texts(const fs::path& src)
{
    std::vector<Key> keys;
    for (const auto& e : fs::directory_iterator(src)) {
        if (e.path().extension() != ".cpp" || e.path().filename().string().rfind("lang_", 0) == 0) continue;
        std::ifstream f(e.path(), std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string s = ss.str();
        for (size_t p = 0; (p = s.find('(', p)) != std::string::npos; ++p) {
            const bool t = p >= 1 && s[p - 1] == 'T' && (p < 2 || !(std::isalnum(static_cast<unsigned char>(s[p - 2])) || s[p - 2] == '_'));
            const bool tn = p >= 2 && s.compare(p - 2, 2, "TN") == 0 &&
                            (p < 3 || !(std::isalnum(static_cast<unsigned char>(s[p - 3])) || s[p - 3] == '_'));
            if (!t && !tn) continue;
            size_t q = p + 1;
            std::string raw, value;
            bool any = false;
            for (;;) {
                while (q < s.size() && std::isspace(static_cast<unsigned char>(s[q]))) ++q;
                if (q >= s.size() || s[q] != '"') break;
                size_t r = q + 1;
                while (r < s.size() && s[r] != '"') r += s[r] == '\\' ? 2 : 1;
                raw += s.substr(q + 1, r - q - 1);
                any = true;
                q = r + 1;
            }
            while (q < s.size() && std::isspace(static_cast<unsigned char>(s[q]))) ++q;
            if (!any || q >= s.size() || s[q] != ')') continue; // T(variable): its text is marked where written
            const size_t line = static_cast<size_t>(std::count(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(p), '\n')) + 1;
            keys.push_back({decode(raw), raw, e.path().filename().string() + ":" + std::to_string(line)});
        }
    }
    return keys;
}

static void test_detection()
{
    CHECK(from_game("pt_br") == Lang::pt_br, "pt_br");
    CHECK(from_game("pt_pt") == Lang::pt_br, "pt_pt");
    CHECK(from_game("es_la") == Lang::es, "es_la");
    CHECK(from_game("es_es") == Lang::es, "es_es");
    CHECK(from_game("en_us") == Lang::en, "en_us");
    CHECK(from_game("de_de") == Lang::de, "de_de");
    CHECK(from_game("fr_ca") == Lang::fr, "fr_ca");
    CHECK(from_game("pl_si") == Lang::pl, "pl_si (Silesian): Polish");
    CHECK(from_game("sk_sk") == Lang::cs, "sk_sk: Czech");
    CHECK(from_game("ru_ru") == Lang::ru, "ru_ru");
    CHECK(from_game("uk_uk") == Lang::en, "uk_uk: English, never Russian");
    CHECK(from_game("ja_jp") == Lang::en, "ja_jp (no Japanese)");
    CHECK(from_game("") == Lang::en, "empty");
    for (int i = 0; i < static_cast<int>(Lang::count); ++i)
        CHECK(from_code(code(static_cast<Lang>(i))) == static_cast<Lang>(i), "code round trip %d", i);
    CHECK(from_code("auto") == Lang::count, "auto is not a language");

}

static void test_tables(const std::vector<Key>& keys)
{
    std::map<std::string, std::string> wanted; // value -> where (first)
    for (const Key& k : keys) wanted.emplace(k.value, k.where);
    for (int li = 1; li < static_cast<int>(Lang::count); ++li) {
        const Lang lang = static_cast<Lang>(li);
        size_t n = 0;
        const Entry* t = table(lang, &n);
        std::set<std::string> have;
        for (size_t i = 0; i < n; ++i) {
            const std::string en = t[i].en;
            CHECK(have.insert(en).second, "[%s] translated twice: \"%s\"", code(lang), en.c_str());
            CHECK(wanted.count(en), "[%s] not used in the code: \"%s\"", code(lang), en.c_str());
            CHECK(same_placeholders(t[i].en, t[i].text), "[%s] placeholders differ: \"%s\" -> \"%s\"", code(lang), t[i].en, t[i].text);
            CHECK(t[i].text && *t[i].text, "[%s] empty translation: \"%s\"", code(lang), en.c_str());
        }
        size_t missing = 0;
        for (const auto& [en, where] : wanted)
            if (!have.count(en)) {
                if (++missing <= 20) CHECK(false, "[%s] missing (%s): \"%s\"", code(lang), where.c_str(), en.c_str());
            }
        if (missing > 20) CHECK(false, "[%s] ... and %zu more missing", code(lang), missing - 20);
        set(lang);
        CHECK(n == 0 || std::string(tr(t[0].en)) == t[0].text, "[%s] tr() finds the translation", code(lang));
    }
    set(Lang::en);
    CHECK(std::string(tr("Save")) == "Save", "English: the text itself");
    CHECK(std::string(tr("no such text")) == "no such text", "unknown text: itself");
    CHECK(same_placeholders("'%s' moved to %.2f%%", "'%s' movida para %.1f%%"), "precision may differ");
    CHECK(!same_placeholders("%s and %d", "%d and %s"), "order matters");
    CHECK(format("%s %d", "a", 7) == "a 7", "format");
}

int main(int argc, char** argv)
{
    const std::vector<Key> keys = marked_texts("src");
    if (argc > 1 && std::string(argv[1]) == "--keys") {
        std::set<std::string> seen;
        for (const Key& k : keys)
            if (seen.insert(k.raw).second) std::printf("%s\t%s\n", k.where.c_str(), k.raw.c_str());
        return 0;
    }
    CHECK(keys.size() > 200, "found %zu marked texts", keys.size());
    test_detection();
    test_tables(keys);
    std::printf("%zu marked texts\n", keys.size());
    if (g_failures) {
        std::printf("%d FAILED\n", g_failures);
        return 1;
    }
    std::printf("PASS\n");
    return 0;
}
