/* SPDX-License-Identifier: GPL-3.0-only */
#include "DictionaryData.h"
#include "ResourceDirectory.h"
#include "engine/CommonPhonemeNames.h"

#include <algorithm>
#include <charconv>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

// Anchor the search to this module, including when the host changes directory.
std::filesystem::path stimmverkResourceDirectory()
{
    static const char anchor = 0;
#ifdef _WIN32
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&anchor), &module)) return {};
    std::wstring name(32768, L'\0');
    DWORD length = GetModuleFileNameW(module, name.data(), static_cast<DWORD>(name.size()));
    if (!length || length >= name.size()) return {};
    name.resize(length);
#else
    Dl_info info{};
    if (!dladdr(&anchor, &info) || !info.dli_fname) return {};
    const char *name = info.dli_fname;
#endif
    std::error_code error;
    const auto binary = std::filesystem::canonical(name, error);
    if (error) return {};
    const auto parent = binary.parent_path();
    for (auto dir = parent; dir.has_relative_path(); dir = dir.parent_path())
        if (dir.extension() == ".vst3") return dir.parent_path();
    return parent;
}

namespace {
namespace fs = std::filesystem;
using Columns = std::vector<std::string_view>;
constexpr unsigned lastPhone = std::size(common_names) - 1;

Columns split(std::string_view text, char delimiter)
{
    Columns parts;
    for (;;) {
        auto end = text.find(delimiter);
        parts.push_back(text.substr(0, end));
        if (end == text.npos) return parts;
        text.remove_prefix(end + 1);
    }
}

bool validKey(std::string_view word)
{
    return !word.empty() && word.size() <= 127 &&
           word.find_first_not_of("abcdefghijklmnopqrstuvwxyz'") == word.npos;
}

template<class F>
void readRows(const fs::path& file, F accept, bool french = false)
{
    std::error_code ec;
    if (!fs::is_regular_file(file, ec) || fs::file_size(file, ec) > 8 * 1024 * 1024 || ec) return;
    std::ifstream input(file);
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.front() == '#' || line.size() > 4096) continue;
        auto parts = split(line, '\t');
        if (french ? (!parts.front().empty() && parts.front().size() <= 127) : validKey(parts.front()))
            accept(parts);
    }
}

template<class T>
bool number(std::string_view text, T& dest, unsigned limit)
{
    unsigned n = 0;
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, n);
    if (result.ec != std::errc{} || result.ptr != end || n > limit) return false;
    dest = static_cast<T>(n);
    return true;
}

bool phonemes(std::string_view text, uint8_t (&phones)[JV_WORD_MAX_PHONES], uint8_t& count)
{
    bool start = true;
    for (auto token : split(text, ' ')) {
        if (token.empty()) continue;
        if (token == "/") {
            if (start) return false;
            start = true;
            continue;
        }
        auto it = std::find(std::begin(common_names), std::end(common_names), token);
        if (it == std::end(common_names) || count == JV_WORD_MAX_PHONES) return false;
        unsigned code = static_cast<unsigned>(it - std::begin(common_names));
        if (!start && code == 0) return false; // zero terminates a layer
        phones[count++] = static_cast<uint8_t>(code | (start ? SYB : 0));
        start = false;
    }
    return !start;
}

bool setting(lex_layer& layer, std::string_view field)
{
    auto pos = field.find('=');
    if (pos == field.npos) return false;
    auto key = field.substr(0, pos), value = field.substr(pos + 1);
    if (key == "locus") {
        auto v = split(value, ',');
        auto& l = layer.vs6_locus;
        return v.size() == 5 && number(v[0], l.phone, lastPhone) &&
            number(v[1], l.f1, 15) && number(v[2], l.f2, 15) &&
            number(v[3], l.f3, 15) && number(v[4], l.glide_ms, 255);
    }
    if (key == "syllable") {
        auto v = split(value, ',');
        if (v.size() != 8 || layer.syllables == std::size(layer.syllable)) return false;
        auto& s = layer.syllable[layer.syllables++];
        return number(v[0], s.nucleus_code, 63) && number(v[1], s.onset_code, 63) &&
            number(v[2], s.preceding_code, 63) && number(v[3], s.short_aspirate, lastPhone) &&
            number(v[4], s.aspiration_ms, 255) && number(v[5], s.onset_phase, 255) &&
            number(v[6], s.hold_second_vowel, 1) && number(v[7], s.tract_art_divisor, 8);
    }
    if (key == "target_phone") return number(value, layer.target_phone, lastPhone);
    if (key == "target_profile") return number(value, layer.target_profile, lastPhone);
    if (key == "noise_phone") return number(value, layer.noise_phone, lastPhone);
    if (key == "coda_air_phone") return number(value, layer.coda_air_phone, lastPhone);
    if (key == "dental_ms") return number(value, layer.dental_ms, 255);
    if (key == "coda_air_ms") return number(value, layer.coda_air_ms, 255);
    if (key == "final_ich") return number(value, layer.final_ich, 1);
    if (key == "long_e") return number(value, layer.long_e, 1);
    return key == "noise_limit_hz" && number(value, layer.noise_limit_hz, 24000);
}

struct Bank {
    std::deque<std::string> strings;
    std::vector<lex_entry> lex{lex_entry{}};
    std::vector<ru_word> ru;
    std::vector<pronunciation_word> cmu, fr;
    std::vector<de_word> de;
    dict_data view{};

    const char *keep(std::string_view text) { return strings.emplace_back(text).c_str(); }

    void overrides(const fs::path& file, unsigned language)
    {
        std::map<std::string, size_t, std::less<>> indices;
        constexpr std::string_view models[] = {"VOICE", "VT06", "VT06HF", "SV01", "SV02"};
        static_assert(std::size(models) == JV_VTRX_COUNT);
        readRows(file, [&](const Columns& c) {
            if (c.size() < 3) return;
            auto model = std::find(std::begin(models), std::end(models), c[1]);
            // Both VS-6 profiles select the VT06 layer during playback.
            if (c[1] == "VT06HF" || (model == std::end(models) && c[1] != "all")) return;
            lex_layer layer{};
            uint8_t count = 0;
            if (!c[2].empty() && !phonemes(c[2], layer.phones, count)) return;
            for (size_t i = 3; i < c.size(); ++i)
                if (!setting(layer, c[i])) return;
            auto it = indices.find(c[0]);
            if (it == indices.end()) {
                if (lex.size() > UINT16_MAX) return;
                it = indices.emplace(c[0], lex.size()).first;
                lex.emplace_back();
                lex.back().word = keep(c[0]);
                lex.back().language = language;
            }
            auto& entry = lex[it->second];
            if (c[1] == "all") entry.common = layer;
            else entry.voice[model - std::begin(models)] = layer;
        });
    }

    Bank()
    {
        auto dir = stimmverkResourceDirectory();
        if (!dir.empty()) dir /= "dictionaries";
#ifdef __APPLE__
        std::error_code ec;
        if (dir.empty() || !fs::is_directory(dir, ec))
            dir = "/Library/Application Support/STIMMVERK/dictionaries";
#endif
        if (!dir.empty()) {
            auto readPhones = [&](const char *file, std::vector<pronunciation_word>& words, bool french) {
                readRows(dir / file, [&](const Columns& c) {
                    pronunciation_word w{};
                    if (c.size() != 2 || !phonemes(c[1], w.phones, w.count)) return;
                    if (french && words.size() >= 65536) return;
                    w.key = keep(c[0]);
                    words.push_back(w);
                }, french);
            };
            readPhones("cmudict.tsv", cmu, false);
            readPhones("french-base.tsv", fr, true);
            readRows(dir / "russian.tsv", [&](const Columns& c) {
                ru_word w{};
                if ((c.size() != 4 && c.size() != 5) || (c[1] != "-" && !validKey(c[1])) ||
                    !number(c[3], w.vowels, 127) || !number(c[2], w.stress, w.vowels)) return;
                w.key = keep(c[0]);
                w.reading = c[1] == "-" ? nullptr : keep(c[1]);
                ru.push_back(w);
            });
            readRows(dir / "german-base.tsv", [&](const Columns& c) {
                de_word w{};
                uint8_t count = 0;
                if (c.size() != 5 || !phonemes(c[1], w.phones, count)) return;
                auto syllables = std::count_if(w.phones, w.phones + count,
                    [](uint8_t p) { return (p & SYB) != 0; });
                uint32_t mask = UINT32_MAX >> (32 - count);
                if (!number(c[2], w.stress, static_cast<unsigned>(syllables)) ||
                    !number(c[3], w.ich_mask, mask) || !number(c[4], w.long_vowel_mask, mask)) return;
                w.key = keep(c[0]);
                de.push_back(w);
            });
            auto byKey = [](const auto& a, const auto& b) { return std::string_view(a.key) < b.key; };
            std::sort(fr.begin(), fr.end(), byKey);
            std::sort(de.begin(), de.end(), byKey);
            std::sort(ru.begin(), ru.end(), byKey);
            std::sort(cmu.begin(), cmu.end(), byKey);
            overrides(dir / "english.tsv", LG_EN);
            overrides(dir / "german.tsv", LG_DE);
            std::sort(lex.begin() + 1, lex.end(), [](const lex_entry& a, const lex_entry& b) {
                if (a.language != b.language) return a.language < b.language;
                return std::string_view(a.word) < b.word;
            });
        }
        view = {lex.data(), lex.size(), ru.data(), ru.size(), cmu.data(), cmu.size(), de.data(), de.size(), fr.data(), fr.size()};
    }
};
} // namespace

const dict_data *jv_dictionaries(void)
{
    static const Bank bank;
    return &bank.view;
}

int jv_fr_find(const char *key, size_t length, int *compound)
{
    const auto *data = jv_dictionaries();
    if (compound) *compound=0;
    if (!data->fr_count) return -1;
    std::string_view text(key, length);
    const auto *end = data->fr + data->fr_count;
    auto word = std::lower_bound(data->fr, end, text, [](const pronunciation_word& row, std::string_view k) {
        return std::string_view(row.key) < k;
    });
    bool exact = word != end && word->key == text;
    const auto *next = exact ? word+1 : word;
    if (compound && next != end) {
        const std::string_view longer(next->key);
        *compound = longer.size()>length && longer[length]=='-' && longer.substr(0,length)==text;
    }
    return exact ? static_cast<int>(word - data->fr) : -1;
}
