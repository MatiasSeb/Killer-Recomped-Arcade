#include "test_main.h"
#include "content/fsutil.h"
#include "content/library.h"
#include "content/scan.h"
#include "disk.h"

namespace fs = std::filesystem;

TEST(disk_opens_accented_path) {
    fs::path src = kt::env_dir("KI_TEST_DUMPS");
    fs::path data = kt::temp_dir("Sebasti\xc3\xa1n \xc3\xb1") / "datos";
    Library lib; std::string err;
    CHECK(install(scan({src}), data, &lib, &err));
    Disk d;
    CHECK(d.open(path_to_utf8(lib.disk()), path_to_utf8(lib.overlay()), &err));
    CHECK(d.sectors() == 256009);
}

TEST(utf8_args_roundtrip) {
    char a0[] = "ki1", a1[] = "--data";
    char* argv[] = {a0, a1};
    auto v = utf8_args(2, argv);
    CHECK(v.size() >= 1);
}
