#include "test_main.h"
#include "ui/update_check.h"

TEST(compare_versions_numeric) {
    CHECK(compare_versions("v0.10.0", "0.9.3") > 0);
    CHECK(compare_versions("0.1.0", "v0.1.0") == 0);
    CHECK(compare_versions("0.1.0", "0.1.1") < 0);
    CHECK(compare_versions("1.0", "1.0.0") == 0);
    CHECK(compare_versions("2.0.0", "10.0.0") < 0);
}

TEST(is_newer_only_when_greater) {
    CHECK(is_newer("0.1.0", "v0.2.0"));
    CHECK(!is_newer("0.1.0", "v0.1.0"));
    CHECK(!is_newer("0.2.0", "v0.1.9"));
    CHECK(!is_newer("0.1.0", "no-es-version"));
}

TEST(parse_latest_release_ok) {
    ReleaseInfo r;
    CHECK(parse_latest_release(R"({"tag_name":"v0.2.0","html_url":"https://github.com/o/r/releases/tag/v0.2.0","draft":false,"prerelease":false,"assets":[]})", &r));
    CHECK(r.tag == "v0.2.0");
    CHECK(r.url == "https://github.com/o/r/releases/tag/v0.2.0");
}

TEST(parse_latest_release_rejects) {
    ReleaseInfo r;
    CHECK(!parse_latest_release(R"({"tag_name":"v0.2.0","html_url":"https://x","draft":true})", &r));
    CHECK(!parse_latest_release(R"({"tag_name":"v0.2.0","html_url":"https://x","prerelease":true})", &r));
    CHECK(!parse_latest_release("{roto", &r));
    CHECK(!parse_latest_release(R"({"message":"Not Found"})", &r));
    CHECK(!parse_latest_release(R"({"tag_name":"v0.2.0","html_url":"http://malo.example/x"})", &r));   // solo enlaces de github.com
}

#include "netplay.h"

TEST(net_build_id_differs_per_release) {
    uint64_t c = 0x1234;
    CHECK(net_build_id(c, "0.1.0", "abc1234") == net_build_id(c, "0.1.0", "abc1234"));
    CHECK(net_build_id(c, "0.1.0", "abc1234") != net_build_id(c, "0.1.1", "abc1234"));
    CHECK(net_build_id(c, "0.1.0", "abc1234") != net_build_id(c, "0.1.0", "def5678"));
    CHECK(net_build_id(c, "0.1.0", "abc1234") != net_build_id(c + 1, "0.1.0", "abc1234"));
}
