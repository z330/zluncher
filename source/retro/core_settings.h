#pragma once
// The settings our RetroArch cores start with, as RetroArch's own per-core override files
// (config/<core>/<core>.cfg and .opt). RetroArch reads them at every start, over retroarch.cfg.
#include <string>
#include <utility>
#include <vector>

#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"

namespace retro {

// The first line of our files. RetroArch leaves it out when it saves one, so a file without it holds the
// user's own choices and is never replaced.
inline const char* settings_mark() { return "# ZLuncher settings"; }

// Path under config/ and content.
inline std::vector<std::pair<std::string, std::string>> core_settings() {
    const std::string common = std::string(settings_mark()) + R"( 2
# Sound: match the core's speed to the display's, and hold enough for a late frame.
audio_driver = "ps3"
audio_sync = "true"
audio_rate_control = "true"
audio_rate_control_delta = "0.005000"
audio_latency = "96"
# The PS3 has two hardware threads: resampling on a third one only competes with the game.
audio_threaded_pipeline = "false"
# Picture: the core's own shape, enlarged by whole numbers, so every pixel has the same size.
video_vsync = "true"
video_smooth = "false"
video_scale_integer = "true"
aspect_ratio_index = "22"
# START+SELECT leaves the game and goes back to ZLuncher.
input_quit_gamepad_combo = "4"
confirm_quit = "false"
quit_on_close_content = "2"
)";
    // Beetle VB measured faster with threaded video on a PS3 (../retroarch-ps3/docs/cores.md).
    static const char* const kCores[] = {"FCEUmm", "Nestopia", "Snes9x 2010", "Snes9x", "Gambatte", "mGBA", "Beetle VB",
        "Genesis Plus GX", "PicoDrive", "FinalBurn Neo (neogeo subset)", "FB Alpha 2012", "MAME 2003-Plus",
        "Beetle NeoPop", "Beetle PCE Fast", "Stella 2014", "ProSystem", "Handy", "Beetle WonderSwan", "VecX", "Opera"};
    std::vector<std::pair<std::string, std::string>> files;
    for (const std::string core : kCores)
        files.emplace_back(core + "/" + core + ".cfg",
                           common + "video_threaded = \"" + (core == "Beetle VB" ? "true" : "false") + "\"\n");
    const auto options = [&files](const std::string& core, const std::string& lines) {
        files.emplace_back(core + "/" + core + ".opt", std::string(settings_mark()) + " 1\n" + lines);
    };
    options("Nestopia", "nestopia_blargg_ntsc_filter = \"disabled\"\n");       // a sharp picture, less work
    options("Genesis Plus GX", "genesis_plus_gx_left_border = \"left border\"\n");  // no blank column on Master System
    options("Gambatte", "gambatte_gb_colorization = \"auto\"\n");              // Game Boy games in colour
    options("Opera", "opera_high_resolution = \"disabled\"\n");                // too slow for a PS3
    return files;
}

inline void install_core_settings(const std::string& config_dir) {
    for (const auto& [name, content] : core_settings()) {
        const std::string path = lib::join_path(config_dir, name);
        std::string have;
        if (lib::file_exists(path) && (!lib::read_file(path, have, 256 * 1024) || !lib::starts_with(have, settings_mark())))
            continue;
        if (have == content) continue;
        lib::make_dirs(lib::parent_dir(path));
        if (!lib::write_file_atomic(path, content)) LOG("retro: could not write %s", path.c_str());
    }
}

}  // namespace retro
