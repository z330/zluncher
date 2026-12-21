#include "apps/common/run.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "content/api/backend.h"
#include "core/audio.h"
#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/startup_step.h"
#include "core/worker.h"
#include "gfx/font.h"
#include "launcher/launcher.h"
#include "net/http.h"
#include "platform/services.h"
#include "store/store.h"
#include "ui/app.h"
#include "ui/overlays.h"
#include "ui/screens.h"

namespace apps {

namespace {
#ifdef LIB_VERSION
const char* const kVersion = LIB_VERSION;
#else
const char* const kVersion = "dev";
#endif
}

void run(const pal::Services& services, content::Backend& backend, const Options& options) {
    pal::install(services);
    content::install(backend);
    store::Store store(services, backend);
    pal::System& system = *services.system;
    lib::log_configure(platform::log_policy());
    lib::fs_configure(platform::fs_policy());
    using lib::startup_step::Step;
    namespace startup = lib::startup_step;
    const std::string data_root = services.storage->data_root();
    lib::make_dirs(data_root);
    const Step stopped_at = startup::begin(lib::join_path(data_root, "startup-step.txt"));
    startup::enter(Step::System);
    if (!system.init()) {
        LOG("platform init failed");
        system.exit_app();
    }
    lib::log_previous_crash(lib::join_path(services.storage->data_root(), "crash.log"));
    if (stopped_at != Step::kCount)
        LOG("startup: the previous launch stopped at \"%s\"", startup::name(stopped_at));
    system.install_crash_handler();
    if (options.on_platform_ready) options.on_platform_ready();
    LOG("ZLuncher %s by ZeeO, %s", kVersion, system.memory_report().c_str());
    system.emulated();
    startup::enter(Step::Fonts);
    if (!gfx::fonts_init(lib::join_path(services.storage->assets_root(), "fonts"),
                         services.storage->system_fonts_root())) LOG("some fonts are missing");
    lib::set_language_directory(lib::join_path(services.storage->assets_root(), "i18n"));
    startup::enter(Step::Network);
    if (!lib::http_init()) LOG("network init failed");
    startup::enter(Step::UsbDrives);
    services.storage->enable_removable();
    startup::enter(Step::Video);
    if (!services.display->start(0)) {
        LOG("video could not start");
        system.exit_app();
    }
    startup::enter(Step::Sound);
    lib::audio::start(services.audio);
    startup::enter(Step::Store);
    lib::workers_start(6);
    launcher::service().init(data_root, backend.system_root());
    ui::App app(services, backend, store);
    startup::enter(Step::Catalog);
    ui::apply_saved_settings(app.context());
    lib::run_async([language = lib::language()] { gfx::fonts_preload_system(language); }, 0);
    launcher::service().poll_vitals_if_due(true);
    if (stopped_at != Step::kCount)
        ui::show_startup_report(app.context(), startup::name(stopped_at), kVersion,
                                startup::log_tail(lib::join_path(data_root, "zluncher.prev.log"), 20));
    startup::enter(Step::FirstScreen);

    app.run();
    launcher::service().shutdown();
    app.shutdown();
    system.exit_app();
    __builtin_unreachable();
}

}
