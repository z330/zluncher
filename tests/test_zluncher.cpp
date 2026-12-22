#include <map>
#include "core/sha256.h"
#include "launcher/cover_names.h"
#include "launcher/rom_cache.h"
#include "launcher/webman_return.h"
#include "retro/emulator_store.h"
#include "retro/core_settings.h"
#include "retro/retro_cores.h"
#include "webman/rom_identify.h"
#include "launcher/game_info.h"
#include "test.h"

#include <string>
#include <vector>

#include "core/fs.h"
#include "db/game_db.h"
#include "webman/webman_client.h"
#include "webman/webman_parser.h"

TEST(webman_parse_cpursx) {
    const std::string html =
        "<html><body>"
        "CPU: 61&deg;C | RSX: 64&deg;C | FAN: 38% (Dynamic Max 68&deg;C)<br>"
        "HDD: 245.50 GB free | MEM: 1920 KB<br>"
        "Firmware: 4.91 CEX Cobra 8.5 | Uptime: 01:23:45 | IP: 192.168.1.50"
        "</body></html>";

    const webman::WebmanVitals v = webman::parse_cpursx_html(html);
    CHECK(v.reachable);
    CHECK(v.cpu_c == 61);
    CHECK(v.rsx_c == 64);
    CHECK(v.fan_percent == 38);
    CHECK(v.fan_mode == "Dynamic");
    CHECK(v.target_temp_c == 68);
    CHECK(v.hdd_free_bytes > 240ULL * 1024 * 1024 * 1024);
    CHECK(v.ram_free_kb == 1920);
    CHECK(v.firmware.find("4.91") != std::string::npos);
    CHECK(v.ip_address.find("192.168.1.50") != std::string::npos);
}

TEST(webman_parse_mygames_xml_and_html) {
    const std::string xml =
        "<XMBML version=\"1.0\">"
        "<Table key=\"g1\">"
        "<Pair key=\"title\"><String>Gran Turismo 6 [BCUS98296]</String></Pair>"
        "<Pair key=\"icon\"><String>/dev_hdd0/tmp/wmtmp/BCUS98296.PNG</String></Pair>"
        "<Pair key=\"module_action\"><String>http://127.0.0.1/mount_ps3/dev_hdd0/PS3ISO/Gran%20Turismo%206.iso</String></Pair>"
        "</Table>"
        "<Table key=\"g2\">"
        "<Pair key=\"title\"><String>Silent Hill 2</String></Pair>"
        "<Pair key=\"module_action\"><String>/mount_ps3/net0/PS2ISO/Silent%20Hill%202.iso</String></Pair>"
        "</Table>"
        "</XMBML>";

    const auto xml_games = webman::parse_mygames_xml(xml);
    CHECK(xml_games.size() == 2);
    CHECK(xml_games[0].title == "Gran Turismo 6 [BCUS98296]");
    CHECK(xml_games[0].id == "BCUS98296");
    CHECK(xml_games[0].platform == webman::GamePlatform::PS3);
    CHECK(xml_games[0].mount == "dev_hdd0");
    CHECK(xml_games[0].is_iso);
    CHECK(xml_games[1].platform == webman::GamePlatform::PS2);
    CHECK(xml_games[1].mount == "net0");

    const std::string html =
        "<a href=\"/mount_ps3/dev_usb000/PSXISO/Metal%20Gear%20Solid.bin\">Metal Gear Solid</a>"
        "<a href=\"/mount.ps3?/net1/PSPISO/Crisis%20Core.cso\">Crisis Core</a>";
    const auto html_games = webman::parse_games_html(html, "http://127.0.0.1");
    CHECK(html_games.size() == 2);
    CHECK(html_games[0].platform == webman::GamePlatform::PS1);
    CHECK(html_games[0].mount == "dev_usb000");
    CHECK(html_games[1].platform == webman::GamePlatform::PSP);
    CHECK(html_games[1].mount == "net1");
}

TEST(webman_classify_roms_and_urls) {
    std::string sys, core;
    CHECK(webman::classify_path_platform("/dev_hdd0/ROMS/snes/Super Metroid.sfc", &sys, &core) ==
          webman::GamePlatform::ROM);
    CHECK(sys == "SNES");
    CHECK(core == "snes9x2010_libretro_ps3.SELF");

    CHECK(webman::classify_path_platform("/dev_usb000/ROMS/gba/Minish Cap.gba", &sys, &core) ==
          webman::GamePlatform::ROM);
    CHECK(sys == "GBA");
    CHECK(core == "mgba_libretro_ps3.SELF");

    CHECK(webman::classify_path_platform("/net0/ROMS/fba/mslug3.zip", &sys, &core) == webman::GamePlatform::ROM);
    CHECK(sys == "Arcade");
    CHECK(core == "fbneo_libretro_ps3.SELF");

    CHECK(webman::classify_path_platform("/dev_hdd0/ROMS/3DO/Game (USA).chd", &sys, &core) ==
          webman::GamePlatform::ROM);
    CHECK(sys == "3DO");
    CHECK(core == "opera_libretro_ps3.SELF");
    CHECK(webman::classify_path_platform("/dev_usb000/ROMS/Game.Z64", &sys, &core) ==
          webman::GamePlatform::ROM);
    CHECK(sys == "N64");

    CHECK(webman::classify_path_platform("/dev_usb001/ROMS/MasterSystem/Game.zip", &sys, &core) ==
          webman::GamePlatform::ROM);
    CHECK(sys == "Master System");
    CHECK(webman::classify_path_platform("/dev_usb001/ROMS/NeoGeoPocket/Game.zip", &sys, &core) ==
          webman::GamePlatform::ROM);
    CHECK(sys == "Neo Geo Pocket");

    webman::WebmanConfig cfg;
    cfg.host = "192.168.1.99";
    cfg.port = 80;
    CHECK(webman::mount_url(cfg, "/dev_hdd0/PS3ISO/My Game.iso") ==
          "http://192.168.1.99/mount_ps3/dev_hdd0/PS3ISO/My%20Game.iso");
    CHECK(webman::play_url(cfg) == "http://192.168.1.99/play.ps3");
    CHECK(webman::auto_play_url(cfg) == "http://192.168.1.99/wait.ps3?xmb;/wait.ps3?2;/play.ps3");
    CHECK(webman::fan_manual_url(cfg, 45) == "http://192.168.1.99/cpursx.ps3?fan=45");
    CHECK(webman::fan_auto_url(cfg, 68) == "http://192.168.1.99/cpursx.ps3?max=68");
    CHECK(webman::unmount_url(cfg) == "http://192.168.1.99/mount.ps3?unmount");
    CHECK(webman::disable_syscalls_url(cfg) == "http://192.168.1.99/syscall.ps3?0");
}

TEST(large_database_25000_entries) {
    const std::string db_file = lib::join_path(test::temp_dir(), "zluncher_large.db");
    std::vector<webman::WebmanGameEntry> batch;
    batch.reserve(25000);
    for (int i = 0; i < 25000; ++i) {
        webman::WebmanGameEntry g;
        g.id = "TEST" + std::to_string(10000 + i);
        g.title = "Title Number " + std::to_string(i);
        g.path = "/dev_hdd0/ROMS/snes/game_" + std::to_string(i) + ".sfc";
        g.mount = (i % 3 == 0) ? "dev_hdd0" : (i % 3 == 1 ? "dev_usb000" : "net0");
        g.platform = (i % 5 == 0) ? webman::GamePlatform::PS3 : webman::GamePlatform::ROM;
        g.rom_system = (g.platform == webman::GamePlatform::ROM) ? "SNES" : "";
        g.size_bytes = 1024ULL * (uint64_t)(i + 1);
        batch.push_back(std::move(g));
    }

    db::GameDatabase db1;
    db1.merge_scan(std::move(batch), 123456789ULL, true);
    CHECK(db1.count() == 25000);
    CHECK(db1.count(webman::GamePlatform::PS3) == 5000);
    CHECK(db1.count(webman::GamePlatform::ROM) == 20000);

    db1.toggle_favorite(0);
    db1.record_launch(0, 999999ULL);
    CHECK(db1.save(db_file));

    db::GameDatabase db2;
    CHECK(db2.load(db_file));
    CHECK(db2.count() == 25000);
    CHECK(db2.stats().last_sync_ms == 123456789ULL);

    webman::WebmanGameEntry first;
    CHECK(db2.get(0, first));
    CHECK(first.favorite);
    CHECK(first.play_count == 1);

    db::QueryFilter f;
    f.platform = webman::GamePlatform::ROM;
    f.search = "Title Number 24999";
    const auto hits = db2.query(f);
    CHECK(hits.size() == 1);
    webman::WebmanGameEntry hit;
    CHECK(db2.get(hits[0], hit));
    CHECK(hit.title == "Title Number 24999");

    // Verify merge_scan preserves play_count & favorite on re-sync
    std::vector<webman::WebmanGameEntry> resync;
    webman::WebmanGameEntry g0;
    g0.id = "TEST10000";
    g0.title = "Title Number 0";
    g0.path = "/dev_hdd0/ROMS/snes/game_0.sfc";
    g0.mount = "dev_hdd0";
    g0.platform = webman::GamePlatform::PS3;
    resync.push_back(g0);
    db2.merge_scan(std::move(resync), 200000000ULL, true);
    CHECK(db2.count() == 1);
    CHECK(db2.get(0, first));
    CHECK(first.favorite);
    CHECK(first.play_count == 1);
}

TEST(local_mount_scanner) {
    const std::string sys = lib::join_path(test::temp_dir(), "ps3_fs");
    lib::make_dirs(lib::join_path(sys, "dev_hdd0/PS3ISO"));
    lib::make_dirs(lib::join_path(sys, "dev_hdd0/PS2ISO"));
    lib::make_dirs(lib::join_path(sys, "dev_usb000/ROMS/nes"));
    lib::write_file_atomic(lib::join_path(sys, "dev_hdd0/PS3ISO/Uncharted 2 [BCUS98123].iso"), "iso");
    lib::write_file_atomic(lib::join_path(sys, "dev_hdd0/PS2ISO/Persona 4.iso"), "iso");
    lib::write_file_atomic(lib::join_path(sys, "dev_usb000/ROMS/nes/Super Mario Bros.nes"), "nes");

    webman::WebmanConfig cfg;
    cfg.host = "127.0.0.1";
    cfg.port = 1;  // unreachable HTTP so only local mounts are scanned
    cfg.timeout_s = 1;
    cfg.enabled_mounts = {"/dev_hdd0", "/dev_usb000"};

    const auto found = webman::scan_all_sources(cfg, sys);
    CHECK(found.size() == 3);
}

TEST(webman_rom_dotted_directories) {
    const std::string root = "/net0/ROMS/3DO";
    std::unordered_set<std::string> dirs;
    const auto entries = webman::parse_directory_html(
        "<tr><td><a class=\"d\" href=\"Mr.+Test+(USA)\">Mr. Test (USA)</a>"
        "<td><a href=\"/mount.ps3/net0/ROMS/3DO/Mr.+Test+(USA)\">&lt;dir></a>"
        "<tr><td><a class=\"w rom\" href=\"Game.chd\">Game.chd</a>", root, &dirs);
    CHECK(entries.size() == 2);
    CHECK(dirs.size() == 1);
    CHECK(dirs.count(root + "/Mr. Test (USA)") == 1);
}

TEST(cover_candidates_generation) {
    webman::WebmanConfig cfg;
    cfg.host = "127.0.0.1";
    webman::WebmanGameEntry ps3;
    ps3.id = "BCUS98123";
    ps3.title = "Uncharted 2";
    ps3.platform = webman::GamePlatform::PS3;
    const auto ps3_urls = webman::cover_candidates(cfg, ps3);
    CHECK(!ps3_urls.empty());
    CHECK(ps3_urls[0] == "https://art.gametdb.com/ps3/cover/US/BCUS98123.jpg");

    webman::WebmanGameEntry snes;
    snes.title = "Super Metroid";
    snes.platform = webman::GamePlatform::ROM;
    snes.rom_system = "SNES";
    const auto snes_urls = webman::cover_candidates(cfg, snes);
    CHECK(snes_urls.size() == 4);
    CHECK(snes_urls[0].find("raw.githubusercontent.com") != std::string::npos);
    webman::WebmanGameEntry opera;
    opera.title = "Gex";
    opera.path = "/dev_hdd0/ROMS/3DO/Gex (USA) (Rev 1).chd";
    opera.platform = webman::GamePlatform::ROM;
    opera.rom_system = "3DO";
    const auto opera_urls = webman::cover_candidates(cfg, opera);
    CHECK(!opera_urls.empty());
    CHECK(opera_urls.front().find("The_3DO_Company_-_3DO/master/Named_Boxarts/Gex%20%28USA%29%20%28Rev%201%29.png") !=
          std::string::npos);
}

TEST(compact_webman) {
    auto entries = webman::parse_mygames_xml(
        "<T key=\"0000\"><P key=\"icon\"><>/dev_hdd0//covers/BLUS30031.JPG</></P>"
        "<P key=\"title\"><>Spider-Man 3 [BLUS30031]</></P>"
        "<P key=\"module_action\"><>/mount_ps3/net0/PS3ISO/Spider-Man+3.iso</></P></T>");
    CHECK(entries.size() == 1);
    if (entries.empty()) return;
    CHECK(entries.front().cover_url == "/dev_hdd0/covers/BLUS30031.JPG");
    CHECK(entries.front().path == "/net0/PS3ISO/Spider-Man 3.iso");
}

TEST(gamecube_library) {
    const auto dir = webman::parse_directory_html(
        "<a href=\"/setup.ps3\">Setup</a><a href=\"Animal Crossing (USA).rvz\">Animal Crossing</a>", "/net0/GAMECUBE");
    CHECK(dir.size() == 1);
    if (dir.empty()) return;
    webman::WebmanGameEntry game;
    game.path = dir.front();
    game.platform = webman::classify_path_platform(game.path);
    game.title = webman::title_from_filename(game.path);
    CHECK(game.platform == webman::GamePlatform::GameCube);
    auto urls = webman::cover_candidates({}, game);
    CHECK(!urls.empty() && urls.front().find("Nintendo_-_GameCube/master/Named_Boxarts/Animal%20Crossing%20%28USA%29.png") != std::string::npos);
    db::GameDatabase db;
    db.merge_scan({game}, 1, true);
    const auto path = test::temp_dir() + "/gamecube.db";
    CHECK(db.save(path));
    db::GameDatabase copy;
    CHECK(copy.load(path));
    CHECK(copy.count(game.platform) == 1);
}

TEST(optional_console_capture) {
    const char* xml = getenv("ZLUNCHER_XML");
    const char* html = getenv("ZLUNCHER_GC");
    if (!xml || !html) return;
    std::string raw;
    CHECK(lib::read_file(xml, raw, 1024*1024));
    auto entries = webman::parse_mygames_xml(raw);
    size_t ps3 = 0;
    for (auto& e : entries) if (e.platform == webman::GamePlatform::PS3 && !e.cover_url.empty()) ++ps3;
    printf("webMAN XML %zu entries, %zu PS3 with icons\n", entries.size(), ps3);
    CHECK(ps3 > 0);
    CHECK(lib::read_file(html, raw, 1024*1024));
    auto paths = webman::parse_directory_html(raw, "/net0/GAMECUBE");
    printf("GameCube paths %zu\n",paths.size());
    CHECK(paths.size() == 613);
    int genres = 0, descriptions = 0;
    for (const auto& path : paths) {
        webman::WebmanGameEntry game;
        game.title = webman::title_from_filename(path);
        game.platform = webman::classify_path_platform(path);
        const auto info = launcher::game_info("assets", game);
        genres += !info.genre.empty();
        descriptions += !info.description.empty();
    }
    printf("GameCube genres %d and descriptions %d\n", genres, descriptions);
    CHECK(genres > 590 && descriptions > 590);
}

TEST(local_details_and_art_sources) {
    webman::WebmanGameEntry game;
    game.title = "Animal Crossing (USA)";
    game.platform = webman::GamePlatform::GameCube;
    const auto info = launcher::game_info("assets", game);
    CHECK(info.genre.find("simulation") != std::string::npos);
    CHECK(info.description.find("Animal Crossing") != std::string::npos);
    webman::WebmanConfig config;
    config.art_source = 2;
    const auto urls = webman::cover_candidates(config, game);
    CHECK(!urls.empty() && urls[0].find("cdn.jsdelivr.net/gh/libretro-thumbnails/") != std::string::npos);
    config.art_source = 3;
    CHECK(webman::cover_candidates(config, game).empty());
}

TEST(installed_apps_and_covers_last) {
    using P = webman::GamePlatform;
    db::GameDatabase db;
    std::vector<webman::WebmanGameEntry> items;
    for (const auto& id : {"BLES80616","ZLUN00001","NP0APOLLO","NPUB31154","PCSR00002","BLUS30031"}) {
        webman::WebmanGameEntry g;
        g.id = g.title = id;
        g.path = "/dev_hdd0/game/" + g.id;
        g.is_installed_pkg = true;
        if (g.id == "NPUB31154") g.cover_url = "/dev_hdd0/cover.jpg";
        items.push_back(g);
    }
    db.merge_scan(std::move(items),1,true);
    CHECK(db.count(P::Homebrew)==3);
    CHECK(db.count(P::Emulator)==1);
    CHECK(db.count(P::PS3)==2);
    db::QueryFilter f;
    f.platform=P::PS3;
    for (auto sort : {db::SortMode::NameAsc,db::SortMode::NameDesc,db::SortMode::RecentlyPlayed,db::SortMode::MostPlayed}) {
        f.sort=sort;
        auto matches=db.query(f);
        CHECK(matches.size()==2 && matches.front()==3);
    }
}

TEST(optional_existing_console_library) {
    const auto file = getenv("ZLUNCHER_DB");
    if (!file) return;
    db::GameDatabase db;
    CHECK(db.load(file));
    using P=webman::GamePlatform;
    printf("Migrated PS3 %zu, homebrew %zu, emulators %zu\n",db.count(P::PS3),db.count(P::Homebrew),db.count(P::Emulator));
    CHECK(db.count(P::PS3)==12);
    CHECK(db.count(P::Homebrew)==19);
    CHECK(db.count(P::Emulator)==6);
}

namespace test { std::map<std::string, std::string>& web(); }

TEST(rom_systems_from_folders_and_names) {
    const auto system = [](const std::string& path) {
        std::string s;
        return webman::classify_path_platform(path, &s) == webman::GamePlatform::ROM ? s : "-";
    };
    CHECK(system("/net0/ROMS/MegaDrive/Sonic.zip") == "Genesis");
    CHECK(system("/net0/ROMS/Sega - Mega Drive - Genesis (Verified)/Sonic.bin") == "Genesis");
    CHECK(system("/net0/ROMS/Nintendo - Super Nintendo Entertainment System/Zelda.zip") == "SNES");
    CHECK(system("/net0/ROMS/SNES ROMs/Zelda.zip") == "SNES");
    CHECK(system("/net0/ROMS/GBC/Zelda.zip") == "GBC");
    CHECK(system("/net0/ROMS/GB/Zelda.zip") == "GB");
    CHECK(system("/net0/ROMS/N64/Game.rom") == "N64");
    CHECK(system("/net0/ROMS/NDS/Game.zip") == "NDS");
    CHECK(system("/net0/ROMS/3DO/Arcade Classics (USA)/Arcade Classics.cue") == "3DO");
    CHECK(system("/net0/ROMS/32X/Doom.md") == "Sega 32X");
    CHECK(system("/net0/ROMS/Ggame/x.bin") == "ROM");
    CHECK(system("/net0/ROMS/sf2.zip") == "Arcade");
    CHECK(webman::rom_system_is_guess("/net0/ROMS/sf2.zip"));
    CHECK(!webman::rom_system_is_guess("/net0/ROMS/snes/a.zip"));
    CHECK(webman::system_core("N64") == "salsa64.self");
    CHECK(webman::title_from_filename("/r/Emit Vol. 1 - Lost (Japan).cue") == "Emit Vol. 1 - Lost (Japan)");
    CHECK(webman::title_from_filename("/r/Emit Vol. 1 - Lost (Japan)") == "Emit Vol. 1 - Lost (Japan)");
    CHECK(webman::title_from_filename("/r/Dr. Mario.v64") == "Dr. Mario");
    CHECK(webman::title_from_filename("/r/Game v1.2") == "Game v1.2");
}

TEST(rom_sets) {
    const std::string dir = "/net0/ROMS/GENESIS/";
    CHECK(webman::title_from_filename(dir + "Comix Zone (4) [c][!].bin") == "Comix Zone (4)");
    CHECK(webman::title_from_filename(dir + "Road Rash (U) [b1].bin") == "Road Rash (U) [b1]");
    const auto drop = webman::redundant_dumps({dir + "A (U) [!].bin", dir + "A (U) [b1].bin", dir + "A (U) [h1C].bin",
                                               dir + "B (U) [b2].bin", dir + "C (E) [c].bin", dir + "A (E) [a1].bin"});
    CHECK(drop.size() == 2 && drop.count(dir + "A (U) [b1].bin") && drop.count(dir + "A (U) [h1C].bin"));
    std::string system;
    webman::classify_path_platform(dir + "Darxide 32X (A) [!].bin", &system, nullptr);
    CHECK(system == "Sega 32X");
    std::unordered_map<std::string, uint64_t> sizes;
    const auto files = webman::parse_directory_html(
        "<a class=\"w cfg\" href=\"Genesis.zip\">Genesis.zip</a><td> <a href=\"/mount.ps3/net0/ROMS/GENESIS/Genesis.zip\" "
        "title=\"661,220,314 b\">630 MB</a>", "/net0/ROMS/GENESIS", nullptr, &sizes);
    CHECK(files.size() == 1 && sizes[files[0]] == 661220314u);
    CHECK(webman::is_rom_collection(files[0], "Genesis", sizes[files[0]]));
    CHECK(!webman::is_rom_collection("/r/Sonic.zip", "Genesis", 2000000));
    CHECK(webman::is_bios_file("/net0/ROMS/3DO/PANAFZ10.bin"));
    CHECK(!webman::is_bios_file("/net0/ROMS/3DO/Gex.bin"));
    CHECK(!webman::is_rom_collection("/r/mslug5.zip", "Arcade", 90000000));
}

TEST(rom_headers) {
    const auto with = [](size_t size, size_t at, const std::string& bytes) {
        std::string d(size, '\0');
        d.replace(at, bytes.size(), bytes);
        return d;
    };
    const std::string logo("\x24\xFF\xAE\x51\x69\x9A\xA2\x21", 8);
    CHECK(webman::identify_rom("") == "");
    CHECK(webman::identify_rom(std::string(70000, '\0')) == "");
    CHECK(webman::identify_rom(with(64, 0, "NES\x1A")) == "NES");
    CHECK(webman::identify_rom(with(64, 0, "\x37\x80\x40\x12")) == "N64");
    CHECK(webman::identify_rom(with(512, 4, logo)) == "GBA");
    CHECK(webman::identify_rom(with(512, 0xC0, logo)) == "NDS");
    CHECK(webman::identify_rom(with(512, 0x100, "SEGA MEGA DRIVE")) == "Genesis");
    CHECK(webman::identify_rom(with(512, 0x100, "SEGA 32X")) == "Sega 32X");
    CHECK(webman::identify_rom(with(4096, 16, "\x01\x5A\x5A\x5A\x5A\x5A\x01")) == "3DO");
    CHECK(webman::identify_rom(with(4096, 16, "SEGADISCSYSTEM")) == "Sega CD");
    std::string gb = with(512, 0x104, std::string("\xCE\xED\x66\x66\xCC\x0D\x00\x0B", 8));
    CHECK(webman::identify_rom(gb) == "GB");
    gb[0x143] = (char)0xC0;
    CHECK(webman::identify_rom(gb) == "GBC");
    std::string sms = with(0x8000, 0x7FF0, "TMR SEGA");
    sms[0x7FFF] = 0x4C;
    CHECK(webman::identify_rom(sms) == "Master System");
    sms[0x7FFF] = 0x6C;
    CHECK(webman::identify_rom(sms) == "Game Gear");
    std::string snes = with(0x8000, 0x7FC0, "SUPER METROID        ");
    snes.replace(0x7FDC, 4, "\x00\xFF\xFF\x00", 4);
    CHECK(webman::identify_rom(snes) == "SNES");
    std::string zip("PK\x03\x04", 4);
    zip.resize(30, '\0');
    zip[26] = 8;
    CHECK(webman::identify_rom(zip + "game.gba") == "GBA");
    CHECK(webman::identify_rom(zip + "game.bin") == "");
    std::string nds = with(512, 0xC0, logo);
    nds.replace(0x0C, 4, "ADME");
    CHECK(webman::nds_game_code(nds) == "ADME");
    CHECK(webman::nds_game_code(std::string(512, 'A')) == "");
}

#ifdef FAKE_WEB  // launcher_runner.cpp answers the requests
TEST(network_scan_reads_headers_and_groups_discs) {
    webman::end_quiet_time();
    webman::WebmanConfig cfg;
    cfg.host = "ps3";
    cfg.enabled_mounts = {"/net0"};
    const std::string root = "http://ps3/net0/ROMS";
    auto& web = test::web();
    web[root] = "<a class=\"d\" href=\"3DO\">3DO</a><a class=\"d\" href=\"Mixed\">Mixed</a><a class=\"d\" href=\"MegaDrive\">x</a>";
    web[root + "/3DO"] = "<a class=\"d\" href=\"Gex\">Gex</a>";
    web[root + "/3DO/Gex"] = "<a class=\"w\" href=\"Gex.cue\">c</a><a class=\"w\" href=\"Track 1.bin\">b</a>";
    web[root + "/MegaDrive"] = "<a class=\"w\" href=\"CD.cue\">c</a><a class=\"w\" href=\"CD (Track 1).bin\">b</a><a class=\"w\" href=\"Sonic.bin\">b</a>";
    web[root + "/Mixed"] = "<a class=\"w\" href=\"a.bin\">a</a><a class=\"w\" href=\"b.bin\">b</a>";
    std::string cart(70000, '\0');
    cart.replace(0x100, 4, "SEGA");
    web[root + "/Mixed/a.bin"] = cart;
    std::map<std::string, std::string> found;
    for (const auto& g : webman::scan_all_sources(cfg, test::temp_dir())) found[g.path] = g.rom_system;
    web.clear();
    CHECK(found.size() == 5);
    CHECK(found["/net0/ROMS/3DO/Gex/Gex.cue"] == "3DO");
    CHECK(found.count("/net0/ROMS/MegaDrive/Sonic.bin") == 1);
    CHECK(found.count("/net0/ROMS/MegaDrive/CD (Track 1).bin") == 0);
    CHECK(found["/net0/ROMS/Mixed/a.bin"] == "Genesis");
    CHECK(found["/net0/ROMS/Mixed/b.bin"] == "ROM");

    // A folder that cannot be reached ends the walk and is reported; so is one webMAN cuts off.
    std::string warning, big;
    web[root] = "<a class=\"d\" href=\"NES\">n</a><a class=\"d\" href=\"SNES\">s</a>";
    for (int i = 0; i < 738; ++i) big += "<a class=\"w\" href=\"Game " + std::to_string(i) + ".nes\">g</a>";
    web[root + "/NES"] = big;
    web[root + "/SNES"] = "<a class=\"w\" href=\"Zool.smc\">z</a>";
    CHECK(webman::scan_all_sources(cfg, test::temp_dir(), nullptr, &warning).size() == 739);
    CHECK(warning.find("/net0/ROMS/NES") != std::string::npos);
    web.erase(root + "/NES");
    web["DOWN"] = "";
    warning.clear();
    CHECK(webman::scan_all_sources(cfg, test::temp_dir(), nullptr, &warning).empty());
    CHECK(warning.find("stopped answering") != std::string::npos);
    // ...and nothing more is sent for a while.
    web.clear();
    web[root] = "<a class=\"d\" href=\"SNES\">s</a>";
    std::string error;
    CHECK(!webman::fetch_vitals(cfg, &error).reachable && error.find("not answering") != std::string::npos);
    webman::end_quiet_time();
    web.clear();
}
#endif

TEST(cover_name_matching) {
    const auto dir = lib::join_path(test::temp_dir(), "covers");
    lib::make_dirs(dir);
    lib::write_file_atomic(lib::join_path(dir, "Repo.txt"),
                           "GoldenEye 007 (USA)\nMega Man X (USA)\nMega Man X2 (USA)\nMega Man X3 (Europe)\n"
                           "Legend of Zelda, The - Ocarina of Time (USA)\nLegend of Zelda, The - Ocarina of Time (Europe)\n"
                           "Boogerman - A Pick and Flick Adventure (USA)\nStreet Fighter II (USA)\nPok\xC3\xA9mon Snap (USA)\n"
                           "Tarzan (USA)\nSonic Adventure One (USA)\nSonic Adventure Two (USA)\n");
    launcher::CoverNames names(dir);
    const auto match = [&](const std::string& title) {
        webman::WebmanGameEntry g;
        g.title = title;
        g.path = "/net0/ROMS/N64/" + title + ".z64";
        return names.match("Repo", g);
    };
    CHECK(match("007 - GoldenEye (U) [!]") == "GoldenEye 007 (USA)");
    CHECK(match("The Legend of Zelda - Ocarina of Time (E)") == "Legend of Zelda, The - Ocarina of Time (Europe)");
    CHECK(match("Mega Man X 2 (U)") == "Mega Man X2 (USA)");
    CHECK(match("Mega Man X4 (U)") == "");
    CHECK(match("Street Fighter 2") == "Street Fighter II (USA)");
    CHECK(match("Boogerman") == "Boogerman - A Pick and Flick Adventure (USA)");
    CHECK(match("Pokemon Snap (U)") == "Pok\xC3\xA9mon Snap (USA)");
    CHECK(match("Disney's Tarzan (U) [!]") == "Tarzan (USA)");
    CHECK(match("Sonic Adventure (U)") == "");  // two games fit equally well
    CHECK(match("Unknown Homebrew") == "");
}

#ifdef FAKE_WEB  // launcher_runner.cpp answers the requests
TEST(network_rom_is_copied_with_its_tracks) {
    webman::WebmanConfig cfg;
    cfg.host = "ps3";
    const std::string root = lib::join_path(test::temp_dir(), "data");
    auto& web = test::web();
    web["http://ps3/net0/ROMS/3DO/G/G.cue"] = "FILE \"G (Track 1).bin\" BINARY\r\n  TRACK 01 MODE1/2352\r\nFILE \"G (Track 2).bin\" BINARY\r\n";
    web["http://ps3/net0/ROMS/3DO/G/G%20%28Track%201%29.bin"] = std::string(3000, 'a');
    web["http://ps3/net0/ROMS/3DO/G/G%20%28Track%202%29.bin"] = std::string(3000, 'b');
    web["http://ps3/net0/ROMS/SNES/Z.sfc"] = std::string(5000, 'z');
    auto job = std::make_shared<launcher::TransferJob>();
    std::string disc, cart;
    const launcher::CacheLimits none_at_all;
    launcher::CacheLimits small;
    small.total = 5500;
    CHECK(launcher::prepare_rom(cfg, "/net0/ROMS/3DO/G/G.cue", "3DO", 0, root, job, lib::make_token(), disc, none_at_all) == "");
    CHECK(lib::file_size(disc) > 0);
    CHECK(lib::file_size(lib::join_path(lib::parent_dir(disc), "G (Track 2).bin")) == 3000);
    // A small limit drops the older game, never the one about to start.
    CHECK(launcher::prepare_rom(cfg, "/net0/ROMS/SNES/Z.sfc", "SNES", 5000, root, job, lib::make_token(), cart, small) == "");
    CHECK(lib::file_exists(cart));
    CHECK(!lib::file_exists(disc));
    std::string none;
    CHECK(launcher::prepare_rom(cfg, "/net0/ROMS/SNES/missing.sfc", "SNES", 0, root, job, lib::make_token(), none, none_at_all) != "");
    CHECK(launcher::sheet_files("FILE \"../../x.bin\" BINARY\nFILE \"/dev_flash/x\" BINARY\n", true).empty());
    web.clear();
}
#endif

#ifdef FAKE_WEB  // launcher_runner.cpp answers the requests
TEST(emulator_installer) {
    const std::string body = "emulator";
    const std::string good = [&] { lib::Sha256 s; s.update(body.data(), body.size()); return s.hex(); }();
    const std::string assets = lib::join_path(test::temp_dir(), "assets"), cores = lib::join_path(test::temp_dir(), "cores");
    lib::make_dirs(assets);
    const auto manifest = [&](const std::string& file, const std::string& hash) {
        return "{\"base_url\":\"https://example.org/emu\",\"emulators\":[{\"file\":\"" + file +
               "\",\"name\":\"X\",\"systems\":[\"SNES\",\"NES\"],\"size\":8,\"sha256\":\"" + hash + "\"}]}";
    };
    retro::EmulatorManifest parsed;
    CHECK(!retro::parse_manifest(manifest("../EBOOT.BIN", good), parsed));
    CHECK(!retro::parse_manifest(manifest("x.self", "abc"), parsed));
    CHECK(!retro::parse_manifest("nonsense", parsed));

    lib::write_file_atomic(lib::join_path(assets, "emulators.json"), manifest("x.self", good));
    retro::EmulatorStore store;
    CHECK(store.load(assets, cores));
    CHECK(store.missing({"SNES", "NES"}).size() == 1);
    CHECK(store.missing({"3DO"}).empty());
    webman::WebmanConfig cfg;
    std::string message;
    test::web()["https://example.org/emu/x.self"] = "tampered";
    CHECK(store.install_async(cfg, {"SNES"}, message));
    CHECK(!store.status().error.empty());
    CHECK(!lib::file_exists(lib::join_path(cores, "x.self")));
    test::web()["https://example.org/emu/x.self"] = body;
    CHECK(store.install_async(cfg, {"SNES"}, message));
    CHECK(store.status().error.empty());
    CHECK(store.missing({"SNES"}).empty());
    test::web().clear();
}
#endif

TEST(emulator_choice_and_arguments) {
    const std::vector<retro::InstalledCore> cores = {
        {"fceumm_libretro_ps3.SELF", "/old/fceumm", "SSNE10000", ""},
        {"nestopia_libretro_ps3.SELF", "/old/nestopia", "SSNE10000", ""},
        {"fceumm_libretro_ps3.SELF", "/own/fceumm", "ZLUN00001", ""},
        {"snes9x2010_libretro_ps3.SELF", "/old/snes9x2010", "SSNE10000", ""},
    };
    CHECK(retro::pick_core(cores, "NES", "nestopia_libretro_ps3.SELF") == "/own/fceumm");  // ours returns here
    CHECK(retro::pick_core(cores, "SNES", "snes9x_libretro_ps3.SELF") == "/old/snes9x2010");
    CHECK(retro::pick_core(cores, "3DO", "") == "");
    const auto args = retro::launch_arguments("/dev_hdd0/a b.sfc");
    CHECK(args.size() == 2);
    CHECK(args[0] == "/dev_hdd0/a b.sfc");
    CHECK(args[1] == "--return=/dev_hdd0/game/ZLUN00001/USRDIR/ZLuncher.self");
}

TEST(core_settings_keep_the_users_choices) {
    const auto dir = lib::join_path(test::temp_dir(), "config");
    const auto nes = lib::join_path(dir, "Nestopia/Nestopia.cfg"), snes = lib::join_path(dir, "Snes9x 2010/Snes9x 2010.cfg");
    lib::make_dirs(lib::parent_dir(nes));
    lib::make_dirs(lib::parent_dir(snes));
    lib::write_file_atomic(nes, "video_smooth = \"true\"\n");
    lib::write_file_atomic(snes, std::string(retro::settings_mark()) + " 0\nold\n");
    retro::install_core_settings(dir);
    std::string text;
    CHECK(lib::read_file(nes, text, 9999) && text == "video_smooth = \"true\"\n");
    CHECK(lib::read_file(snes, text, 9999) && text.find("audio_rate_control = \"true\"") != std::string::npos);
    CHECK(lib::file_exists(lib::join_path(dir, "Opera/Opera.opt")));
    CHECK(retro::launch_arguments("/a.sfc").size() == 2 && retro::launch_arguments("/a.sfc", true)[2] == "--return-always");
}

TEST(rom_cache_keeps_each_system_to_its_share) {
    const auto root = lib::join_path(test::temp_dir(), "RomCache");
    const auto add = [&root](const std::string& name, size_t bytes) {
        lib::make_dirs(lib::join_path(root, name));
        lib::write_file_atomic(lib::join_path(root, name + "/game"), std::string(bytes, 'x'));
    };
    const std::string a(16, 'a'), b(16, 'b'), c(16, 'c'), d(16, 'd');
    add(a, 100); add(b, 100); add(c, 100); add(d, 100);
    std::vector<launcher::CacheEntry> order{{a, "NES"}, {b, "3DO"}, {c, "NES"}, {d, "NES"}};
    launcher::CacheLimits limits;
    limits.system = [](const std::string& system) { return uint64_t(system == "NES" ? 200 : 0); };
    launcher::trim_rom_cache(root, order, limits);  // the oldest NES game goes, the 3DO game stays
    CHECK(order.size() == 3 && order[1].name == b && order[2].name == c && !lib::dir_exists(lib::join_path(root, d)));
    launcher::write_cache_index(root, order);
    CHECK(launcher::read_cache_index(root)[1].system == "3DO");
    limits.total = 150;
    launcher::trim_rom_cache(root, order, limits);
    CHECK(order.size() == 1 && order[0].name == a);
    webman::WebmanConfig cfg;
    cfg.cache_gb["NES"] = 7;
    CHECK(webman::cache_limit_gb(cfg, "NES") == 7 && webman::cache_limit_gb(cfg, "SNES") == 1);
}

TEST(webman_setup_form) {
    const std::string page =
        "<input name=\"outside\"><form action=\"/setup.ps3\" method=\"get\"><b><a class=\"tg\" href=\"x\"> Scan </a></b><br>"
        "<label><input type=\"checkbox\" name=\"u0\" value=\"1\"  checked=\"checked\"/> /dev_usb000</label><br>"
        "<label><input type=\"checkbox\" name=\"u1\" value=\"1\" /> /dev_usb001</label><br>"
        "<a href=\"/net0\">PS3NETSRV#1 IP:</a><input name=\"neth0\" type=\"text\" value=\"10.0.0.2\" maxlength=\"15\">"
        "<b><a class=\"tg\" href=\"x\"> Setup </a></b><br><input name=\"autop\" type=\"text\" value=\"/dev_hdd0/A B.ISO\">"
        "<select name=\"ic\" id=\"ic\"><option value=0>MM<option value=3>ONLINE</select><script>document.getElementById(\"ic\").value=0003</script>"
        "<select id=\"xi\" name=\"xi\"><option value=\"0x03\">None<option value=\"0x13\">Tags</select>"
        "<script>document.getElementById(\"xi\").value=\"0x\"+(\"0\"+(1*\"0019\").toString(16)).slice(-2);</script>"
        "<input name=\"vID1\" type=\"text\" value=\"0011223344556677\"><input type=\"button\" value=\" \">"
        "<label><input type=\"radio\" name=\"b\" value=\"0\" id=\"b_0\"/> 0 sec</label><label><input type=\"radio\" name=\"b\" value=\"5\" id=\"b_5\"/> 5 sec</label>";
    const std::string chosen = "<script>id=1*\"0005\";document.getElementById(\"b_\"+id).checked=true;</script>";
    const auto form = webman::parse_setup_form(page + chosen + "</form>");
    CHECK(form.complete);
    CHECK(webman::setup_query(form) == "u0=1&neth0=10.0.0.2&autop=%2Fdev_hdd0%2FA%20B.ISO&ic=3&xi=0x13&vID1=0011223344556677&b=5");
    CHECK(form.fields[0].label == "/dev_usb000" && form.fields[0].section == "Scan" && form.fields[2].label == "/net0: server address");
    for (const auto& f : form.fields) CHECK(f.secret == (f.name == "vID1"));
    CHECK(!webman::parse_setup_form(page + chosen).complete);    // cut off
    CHECK(!webman::parse_setup_form(page + "</form>").complete);  // an unknown choice would be lost
    webman::WebmanConfig cfg;
    std::string error;
    CHECK(!webman::save_setup(cfg, webman::SetupForm{}, error) && !error.empty());
    cfg.host = "ps3";
    CHECK(webman::play_title_url(cfg, "NPUA80966") == "http://ps3/wait.ps3?xmb;/wait.ps3?2;/play.ps3?NPUA80966");
}

TEST(webman_return_scripts) {
    const auto hdd = lib::join_path(test::temp_dir(), "hdd");
    lib::make_dirs(hdd);
    const auto xmb = lib::join_path(hdd, "onxmb.bat"), game = lib::join_path(hdd, "ingame.bat");
    lib::write_file_atomic(xmb, "popup Hello\n");
    std::string text;
    CHECK(launcher::update_return_scripts(hdd, true));
    CHECK(launcher::update_return_scripts(hdd, true));  // no second copy
    lib::read_file(xmb, text);
    CHECK(text.find("popup Hello\n# ZLuncher begin\n") == 0);
    CHECK(text.find("# ZLuncher begin") == text.rfind("# ZLuncher begin"));
    CHECK(text.find("/play.ps3?ZLUN00001") != std::string::npos);
    CHECK(lib::file_exists(game));
    CHECK(launcher::update_return_scripts(hdd, false));
    lib::read_file(xmb, text);
    CHECK(text == "popup Hello\n");
    CHECK(!lib::file_exists(game));
}
