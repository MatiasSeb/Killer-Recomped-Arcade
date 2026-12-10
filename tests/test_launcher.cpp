#include "test_main.h"
#include "ui/launcher_core.h"
#include "embedded.h"
#include "content/library.h"
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
static std::string slurp(const fs::path& p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }

TEST(start_wizard_without_library) {
    CHECK(decide_start(kt::temp_dir("ls_empty")) == StartScreen::Wizard);
}

TEST(start_wizard_with_partial_library) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path data = kt::temp_dir("ls_partial");
    Library lib; std::string err;
    CHECK(install(scan({cd / "kinst.zip"}), data, &lib, &err));
    CHECK(decide_start(data) == StartScreen::Wizard);
}

TEST(start_main_with_complete_library) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path data = kt::temp_dir("ls_full");
    Library lib; std::string err;
    CHECK(install(scan({cd}), data, &lib, &err));
    CHECK(decide_start(data) == StartScreen::Main);
}

TEST(ensure_config_creates_and_keeps) {
    fs::path data = kt::temp_dir("ls_cfg");
    std::string err;
    CHECK(ensure_config(data, &err));
    fs::path ini = data / "config" / "game.ini";
    CHECK(slurp(ini) == std::string((const char*)kGameExampleIni, kGameExampleIniSize));
    std::ofstream(ini, std::ios::binary) << "[audio]\nvolume = 7\n";
    CHECK(ensure_config(data, &err));
    CHECK(slurp(ini) == "[audio]\nvolume = 7\n");
}

TEST(import_job_completes) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path data = kt::temp_dir("ls_job");
    ImportJob job;
    job.scan({cd});
    job.wait();
    CHECK(job.scan_result().complete());
    job.install(data);
    job.wait();
    CHECK(job.ok());
    CHECK(job.library().complete());
    CHECK(decide_start(data) == StartScreen::Main);
}

TEST(import_job_destructor_waits) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path data = kt::temp_dir("ls_job_dtor");
    {
        ImportJob job;
        job.scan({cd});
        job.wait();
        job.install(data);
    }   // se destruye con la instalación en marcha
    if (fs::exists(data / "library.json")) {
        Library lib; std::string err;
        CHECK(load_library(data, &lib, &err));
    }
}

TEST(import_job_unwritable_dir_reports) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path file = kt::temp_dir("ls_job_bad") / "soy_un_archivo";
    std::ofstream(file) << "x";
    ImportJob job;
    job.scan({cd / "kinst.zip"});
    job.wait();
    job.install(file);
    job.wait();
    CHECK(!job.ok());
    CHECK(job.error().find("soy_un_archivo") != std::string::npos);
}
