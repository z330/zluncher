#pragma once
#include "core/fs.h"
#include "core/text.h"
#include "webman/webman_types.h"

namespace launcher {
struct GameInfo {
    std::string genre, description, developer, source;
};

// Match tools/game-info.py. Read a single small bucket when opening details.
inline GameInfo game_info(const std::string& assets, const webman::WebmanGameEntry& game) {
    const auto lookup = [&](const std::string& title) -> GameInfo {
        std::string key = std::string(webman::platform_name(game.platform)) + "/";
        for (unsigned char ch : title) {
            if (ch == '(' || ch == '[') break;
            if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
            if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) key += char(ch);
        }
        if (key == "GameCube/cubivore") key += "survivalofthefittest";
        if (key == "GameCube/tomjerryinwarofthewhiskers") key = "GameCube/tomandjerryinwarofthewhiskers";
        unsigned bucket = 0;
        for (unsigned char ch : key) bucket = (bucket * 33 + ch) & 255;
        std::string data;
        if (!lib::read_file(lib::join_path(assets, "info/" + std::to_string(bucket) + ".tsv"), data, 65536)) return {};
        const auto start = data.find(key + "\t");
        if (start == std::string::npos || (start && data[start-1] != '\n')) return {};
        const auto row = lib::split(data.substr(start, data.find('\n',start) - start), '\t');
        if (row.size() != 5) return {};
        return {row[1], row[2], row[3], row[4]};
    };
    auto info = lookup(game.title);
    if (game.platform == webman::GamePlatform::PS3 && !game.id.empty()) {
        const auto exact = lookup(game.id);
        if (!exact.genre.empty()) info.genre = exact.genre;
        if (!exact.description.empty()) info.description = exact.description;
        if (!exact.developer.empty()) info.developer = exact.developer;
        if (!exact.source.empty()) info.source = exact.source;
    }
    return info;
}
}
