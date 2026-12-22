#pragma once
// Matches ROM titles to the picture names of the libretro-thumbnails repositories (assets/covers).
#include <algorithm>
#include <cctype>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "webman/webman_parser.h"
#include "webman/webman_types.h"

namespace launcher {

// One key for the spellings of GoodTools, Redump and No-Intro: no region tags, articles, accents or
// punctuation, and Roman numerals as digits.
inline std::vector<std::string> cover_words(std::string name) {
    // From the second character: a name may start with a bracket.
    const size_t tags = name.find_first_of("([", 1);
    if (tags != std::string::npos) name.resize(tags);
    // "Dungeons & Dragons" is stored with an underscore for the ampersand.
    name = lib::replace_all(name, " & ", " and ");
    name = lib::replace_all(name, " _ ", " and ");
    std::vector<std::string> words;
    std::string word;
    const auto flush = [&] {
        static const std::unordered_map<std::string, const char*> kWords = {
            {"the", ""},  {"a", ""},    {"an", ""},    {"ii", "2"},  {"iii", "3"}, {"iv", "4"},
            {"vi", "6"},  {"vii", "7"}, {"viii", "8"}, {"ix", "9"},  {"xi", "11"}, {"xii", "12"},
            {"vs", "versus"}, {"disneys", ""},
        };
        const auto it = kWords.find(word);
        const std::string plain = it == kWords.end() ? word : std::string(it->second);
        if (!plain.empty()) words.push_back(plain);
        word.clear();
    };
    for (size_t i = 0; i < name.size(); ++i) {
        const unsigned char c = name[i];
        if (std::isalnum(c)) word += (char)std::tolower(c);
        else if (c == 0xC3 && i + 1 < name.size()) {
            // Latin-1 letters: "Pokémon" and "Pokemon" are one game.
            static const char kPlain[] = "aaaaaaaceeeeiiiidnooooo ouuuuypsaaaaaaaceeeeiiiidnooooo ouuuuypy";
            const unsigned char d = (unsigned char)name[++i];
            if (d >= 0x80 && d < 0xC0 && kPlain[d - 0x80] != ' ') word += kPlain[d - 0x80];
        } else if (c == '\'' || c == '.') continue;  // "Bubsy's", "F.1"
        else if (c < 0x80) flush();
    }
    flush();
    return words;
}

inline std::string cover_key(const std::string& name) {
    std::string key;
    for (const auto& word : cover_words(name)) key += word;
    return key;
}

class CoverNames {
public:
    explicit CoverNames(std::string root) : root_(std::move(root)) {}

    // The picture's name, or empty.
    std::string match(const std::string& repository, const webman::WebmanGameEntry& game) {
        if (repository.empty() || root_.empty()) return "";
        load(repository);
        std::string title = game.title;
        if (game.rom_system == "Arcade" || game.rom_system == "Neo Geo") title = arcade_title(title);
        std::string file = webman::title_from_filename(game.path);
        if (game.rom_system == "Sega 32X")
            for (auto* name : {&title, &file}) *name = lib::replace_all(*name, " 32X", "");
        for (const auto& name : {title, file}) {
            const auto key = alias(cover_key(name));
            if (key.empty()) continue;
            std::string found = best(names_.equal_range(key), name + file);
            if (found.empty()) found = longer(key, name + file);
            if (found.empty()) found = same_words(cover_words(name), name + file);
            if (!found.empty()) return found;
        }
        return "";
    }

private:
    using Names = std::unordered_multimap<std::string, std::string>;

    static std::string alias(const std::string& key) {
        if (key == "007goldeneye" || key == "goldeneye") return "goldeneye007";
        return key;
    }

    void load(const std::string& repository) {
        if (repository == repository_) return;
        repository_ = repository;
        names_.clear();
        sorted_.clear();
        word_sets_.clear();
        std::string data;
        if (!lib::read_file(lib::join_path(root_, repository + ".txt"), data, 2 * 1024 * 1024)) {
            LOG("covers: no name index for %s", repository.c_str());
            return;
        }
        for (const auto& line : lib::split(data, '\n')) {
            const auto tab = line.find('\t');
            const auto name = line.substr(0, tab);
            auto words = cover_words(name);
            std::string key;
            for (const auto& word : words) key += word;
            if (!key.empty() && !names_.count(key)) {
                std::sort(words.begin(), words.end());
                words.erase(std::unique(words.begin(), words.end()), words.end());
                word_sets_.emplace_back(key, std::move(words));
            }
            if (!key.empty()) names_.emplace(key, tab == std::string::npos ? name : line.substr(tab + 1));
        }
        for (const auto& [key, name] : names_)
            if (sorted_.empty() || sorted_.back() != key) sorted_.push_back(key);
        std::sort(sorted_.begin(), sorted_.end());
        sorted_.erase(std::unique(sorted_.begin(), sorted_.end()), sorted_.end());
        LOG("covers: index %s loaded (%zu names)", repository.c_str(), names_.size());
    }

    static std::string best(std::pair<Names::const_iterator, Names::const_iterator> range, const std::string& title) {
        const auto has = [&title](const char* text) { return title.find(text) != std::string::npos; };
        const char* region = has("(E)") || has("(Europe") ? "(Europe" : has("(J)") || has("(Japan") ? "(Japan" : "(USA";
        int best_score = -1;
        std::string found;
        for (auto it = range.first; it != range.second; ++it) {
            const auto& name = it->second;
            const int score = lib::starts_with(title, name) ? 4 : name.find(region) != std::string::npos ? 3
                            : name.find("(World") != std::string::npos ? 2 : 1;
            if (score > best_score || (score == best_score && name < found)) {
                found = name;
                best_score = score;
            }
        }
        return found;
    }

    // "Super Mario RPG" for "Super Mario RPG - Legend of the Seven Stars": accepted only if one game fits.
    std::string longer(const std::string& key, const std::string& title) const {
        if (key.size() < 8 || std::isdigit((unsigned char)key.back())) return "";
        const auto it = std::lower_bound(sorted_.begin(), sorted_.end(), key);
        if (it == sorted_.end() || !lib::starts_with(*it, key) || std::isdigit((unsigned char)(*it)[key.size()])) return "";
        if (it + 1 != sorted_.end() && lib::starts_with(*(it + 1), key)) return "";
        return best(names_.equal_range(*it), title);
    }

    // "Nagano Olympic Hockey '98" for "Olympic Hockey Nagano '98", or one extra word such as a sponsor's name.
    // Numbers must agree, so a sequel never gets another part's cover, and two equally good games give none.
    std::string same_words(std::vector<std::string> words, const std::string& title) const {
        const auto digits = [](const std::string& w) { return std::isdigit((unsigned char)w[0]) != 0; };
        std::sort(words.begin(), words.end());
        words.erase(std::unique(words.begin(), words.end()), words.end());
        if (words.size() < 2) return "";
        std::string found;
        size_t best_shared = 0, best_total = 1;
        bool tie = false;
        for (const auto& [key, other] : word_sets_) {
            size_t shared = 0;
            bool numbers = true;
            auto a = words.begin();
            auto b = other.begin();
            while (a != words.end() || b != other.end()) {
                if (b == other.end() || (a != words.end() && *a < *b)) { numbers &= !digits(*a++); }
                else if (a == words.end() || *b < *a) { numbers &= !digits(*b++); }
                else { ++shared; ++a; ++b; }
            }
            const size_t total = words.size() + other.size() - shared;
            if (!numbers || shared < 2 || shared * 3 < total * 2) continue;
            const size_t left = shared * best_total, right = best_shared * total;
            if (left > right) { found = key; best_shared = shared; best_total = total; tie = false; }
            else if (left == right) tie = true;
        }
        return found.empty() || tie ? "" : best(names_.equal_range(found), title);
    }

    std::string arcade_title(const std::string& set) {
        if (arcade_.empty()) {
            std::string data;
            lib::read_file(lib::join_path(root_, "arcade-names.txt"), data, 2 * 1024 * 1024);
            for (const auto& line : lib::split(data, '\n')) {
                const auto tab = line.find('\t');
                if (tab != std::string::npos) arcade_.emplace(line.substr(0, tab), line.substr(tab + 1));
            }
        }
        const auto found = arcade_.find(set);
        return found == arcade_.end() ? set : found->second;
    }

    std::string root_, repository_;
    Names names_;
    std::vector<std::string> sorted_;
    std::vector<std::pair<std::string, std::vector<std::string>>> word_sets_;
    std::unordered_map<std::string, std::string> arcade_;
};

}  // namespace launcher
