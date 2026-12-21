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
    CHECK(core == "snes9x_libretro_ps3.SELF");

    CHECK(webman::classify_path_platform("/dev_usb000/ROMS/gba/Minish Cap.gba", &sys, &core) ==
          webman::GamePlatform::ROM);
    CHECK(sys == "GBA");
    CHECK(core == "mgba_libretro_ps3.SELF");

    CHECK(webman::classify_path_platform("/net0/ROMS/fba/mslug3.zip", &sys, &core) == webman::GamePlatform::ROM);
    CHECK(sys == "Arcade");
    CHECK(core == "fbneo_libretro_ps3.SELF");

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
    CHECK(snes_urls.size() == 2);
    CHECK(snes_urls[0].find("raw.githubusercontent.com") != std::string::npos);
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
