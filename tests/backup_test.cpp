// The settings backup (backup.h): written and read back, the secrets only when asked for, a file that is not a
// backup refused, [network] turned into the page's form fields (the Wi-Fi cases), and the updater's version
// comparison (updater.h).
#include "backup.h"
#include "updater.h"

#include <cstdio>

static int failed = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); failed++; } } while (0)

int main() {
    Settings s;
    s.name = "Den Link";
    s.web_password = "pw secret";
    s.sub_crossover = 120;
    NetworkSettings n;
    n.hostname = "den-link";
    n.address = "192.0.2.9/24";
    n.gateway = "192.0.2.1";
    n.wifi_ssid = "My Net";
    n.wifi_psk = std::string(64, 'a');
    n.wifi_pass = "passphrase1";

    {   // without the secrets
        std::string t = backup_text(s, &n, false, "v1", "2026-12-13 10:00");
        CHECK(t.rfind("# sendspin-link backup: v1, Den Link, 2026-12-13 10:00\n", 0) == 0, "header: %s", t.c_str());
        CHECK(t.find("pw secret") == std::string::npos && t.find("web_password") == std::string::npos, "no page password");
        CHECK(t.find("WIFI_PSK") == std::string::npos && t.find("WIFI_PASS") == std::string::npos, "no Wi-Fi secret");
        std::map<std::string, std::string> set, net;
        std::string err;
        CHECK(backup_parse(t, &set, &net, &err), "parses: %s", err.c_str());
        CHECK(set["name"] == "Den Link" && set["sub_crossover"] == "120", "settings back: %s", set["name"].c_str());
        CHECK(net["HOSTNAME"] == "den-link" && net["ADDRESS"] == "192.0.2.9/24", "network back");

        // no secret: the same network keeps the Link's key, another network leaves the Wi-Fi alone
        std::string note;
        auto f = backup_network_form(net, "My Net", &note);
        CHECK(f["wifi_ssid"] == "My Net" && !f.count("wifi_password") && note.empty(), "same network: kept");
        CHECK(f["mode"] == "static" && f["address"] == "192.0.2.9/24" && f["gateway"] == "192.0.2.1", "static address");
        f = backup_network_form(net, "Other", &note);
        CHECK(!f.count("wifi_ssid") && !note.empty(), "another network: Wi-Fi left as it is");
        CHECK(f["hostname"] == "den-link", "the rest still restored");
    }
    {   // with the secrets
        std::string t = backup_text(s, &n, true, "v1", "");
        std::map<std::string, std::string> set, net;
        std::string err;
        CHECK(backup_parse(t, &set, &net, &err), "parses: %s", err.c_str());
        CHECK(set["web_password"] == "pw secret", "page password: '%s'", set["web_password"].c_str());
        std::string note;
        auto f = backup_network_form(net, "Other", &note);
        CHECK(f["wifi_ssid"] == "My Net" && f["wifi_password"] == "passphrase1" && note.empty(), "passphrase restored");
        net.erase("WIFI_PASS");
        f = backup_network_form(net, "Other", &note);
        CHECK(f["wifi_password"] == std::string(64, 'a'), "the key when there is no passphrase");
        net["WIFI_PSK"] = "";
        f = backup_network_form(net, "Other", &note);
        CHECK(f["wifi_open"] == "on" && !f.count("wifi_password"), "an open network");
        net.erase("WIFI_SSID");
        f = backup_network_form(net, "Other", &note);
        CHECK(f.count("wifi_ssid") && f["wifi_ssid"].empty(), "no Wi-Fi in the backup: none");
        net.erase("ADDRESS");
        f = backup_network_form(net, "", &note);
        CHECK(f["mode"] == "dhcp" && !f.count("address"), "DHCP");
    }
    {   // the unit in the header; an open network's empty key kept without the secrets; the settings round trip
        NetworkSettings open = n;
        open.wifi_psk.clear();
        open.wifi_pass.clear();
        std::string t = backup_text(s, &open, false, "v1", "2026-12-13", "echo-link-a1b2c3");
        CHECK(t.rfind("# sendspin-link backup: v1, Den Link, 2026-12-13; unit echo-link-a1b2c3\n", 0) == 0, "unit header: %s", t.c_str());
        std::map<std::string, std::string> set, net;
        std::string err, unit;
        CHECK(backup_parse(t, &set, &net, &err, &unit) && unit == "echo-link-a1b2c3", "unit back: '%s'", unit.c_str());
        std::string note;
        auto f = backup_network_form(net, "Other", &note);
        CHECK(f["wifi_open"] == "on" && f["wifi_ssid"] == "My Net", "an open network survives a backup without secrets");
        Settings back;
        std::string errs;
        settings_apply(back, set, &errs);
        Settings want = s;
        want.web_password.clear();
        CHECK(errs.empty() && settings_pairs(back) == settings_pairs(want), "every setting back as it was: %s", errs.c_str());
        CHECK(backup_parse("# sendspin-link backup: v1, x, y\n[settings]\n", &set, &net, &err, &unit) && unit.empty(),
              "an older header: no unit");
    }
    {   // a PC's backup: no [network]
        std::string t = backup_text(s, nullptr, false, "v1", "");
        CHECK(t.find("[network]") == std::string::npos, "no network section");
    }
    {   // not a backup
        std::map<std::string, std::string> set, net;
        std::string err;
        CHECK(!backup_parse("input=rca\n", &set, &net, &err) && !err.empty(), "no header, no section: refused");
        CHECK(!backup_parse("hello\n", &set, &net, &err), "text refused");
        CHECK(!backup_parse("# sendspin-link backup: v1\n[settings]\nnot a pair\n", &set, &net, &err) &&
              err.find("line 3") != std::string::npos, "a bad line named: %s", err.c_str());
    }
    CHECK(Updater::compare("v0.2.0", "v0.2.0") == "same", "same");
    CHECK(Updater::compare("v0.2.0-3-gabcdef0", "v0.2.0") == "ahead", "ahead");
    CHECK(Updater::compare("v0.1.0", "v0.2.0") == "other", "a newer release: other");
    CHECK(Updater::compare("v0.3.0", "v0.2.0") == "older", "an older release: older");
    CHECK(Updater::compare("v0.10.0", "v0.9.0") == "older", "older by number, not by text");
    CHECK(Updater::compare("v0.2.0-3-gabcdef0", "v0.1.9") == "older", "older than a build after a tag");
    CHECK(Updater::compare("v0.2.0", "v0.2.0-rc1") == "other", "its own release candidate: other");
    CHECK(Updater::compare("7727a04-dirty", "v0.2.0") == "other", "untagged");
    CHECK(Updater::compare("v0.2.0", "") == "other", "no tag");
    CHECK(Updater::compare("v0.2.0-3-gabcdef0-dirty", "v0.2.0") == "ahead", "ahead, dirty");
    CHECK(Updater::compare("v0.2.0-dirty", "v0.2.0") == "ahead", "the tag, dirty");
    CHECK(Updater::compare("v0.2.0-rc1", "v0.2.0") == "other", "a release candidate is not ahead");
    CHECK(Updater::compare("v0.2.0-rc1-3-gabcdef0", "v0.2.0") == "other", "nor a build on top of it");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("backup_test: all passed\n");
    return failed ? 1 : 0;
}
