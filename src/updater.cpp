// sendspin-link: updates through link-update (updater.h)
#include "updater.h"
#include "options.h"

#include <unistd.h>

#include <algorithm>
#include <cctype>

#include <map>
#include <sstream>
#include <vector>

#include "util/log.h"
#include "util/netinfo.h"
#include "util/proc.h"
#include "util/text.h"

namespace {

constexpr const char* LINK_UPDATE = "/usr/local/bin/link-update";
constexpr const char* UPDATE_DIR = "/data/sendspin-link/system/update";

std::map<std::string, std::string> kv(const std::string& out) {
    std::map<std::string, std::string> m;
    std::istringstream in(out);
    std::string l;
    while (std::getline(in, l))
        if (size_t eq = l.find('='); eq != std::string::npos) m[l.substr(0, eq)] = l.substr(eq + 1);
    return m;
}

// The script's result: its error= line, or that it did not answer
std::string failed(const std::map<std::string, std::string>& r) {
    auto it = r.find("error");
    return sl::json_fail(it != r.end() ? it->second : "link-update did not answer");
}

// link-update with the source's options before the command
std::vector<std::string> cmd(const Updater::Source& src, std::initializer_list<std::string> rest) {
    std::vector<std::string> a{LINK_UPDATE, "--repo", src.repo};
    if (!src.key_file.empty()) { a.push_back("--key"); a.push_back(src.key_file); }
    if (!src.verify) a.push_back("--no-verify");
    a.insert(a.end(), rest);
    return a;
}

// vX.Y.Z (a "-..." tail ignored) as three numbers; false for anything else
bool ver3(const std::string& v, long out[3]) {
    if (v.size() < 6 || v[0] != 'v') return false;
    size_t i = 1;
    for (int k = 0; k < 3; k++) {
        size_t j = i;
        while (j < v.size() && std::isdigit(static_cast<unsigned char>(v[j])) && j - i < 5) j++;
        if (j == i) return false;
        out[k] = std::stol(v.substr(i, j - i));
        if (k < 2) { if (j >= v.size() || v[j] != '.') return false; i = j + 1; }
        else if (j < v.size() && v[j] != '-') return false;
    }
    return true;
}

}  // namespace

// "ahead" only for what git describe makes of a later build on top of the tag: <tag>-<commits>-g<hash>[-dirty], or
// <tag>-dirty (so v0.2.0-rc1 is not ahead of v0.2.0)
std::string Updater::compare(const std::string& version, const std::string& tag) {
    if (version == tag) return "same";
    long a[3], b[3];
    if (ver3(version, a) && ver3(tag, b) && std::lexicographical_compare(b, b + 3, a, a + 3)) return "older";
    if (tag.empty() || version.rfind(tag + "-", 0) != 0) return "other";
    std::string rest = version.substr(tag.size() + 1);
    if (rest == "dirty") return "ahead";
    if (rest.size() > 6 && rest.compare(rest.size() - 6, 6, "-dirty") == 0) rest.resize(rest.size() - 6);
    size_t dash = rest.find("-g");
    if (dash == 0 || dash == std::string::npos || dash + 2 >= rest.size()) return "other";
    for (size_t i = 0; i < dash; i++)
        if (rest[i] < '0' || rest[i] > '9') return "other";
    for (size_t i = dash + 2; i < rest.size(); i++)
        if (!std::isxdigit(static_cast<unsigned char>(rest[i]))) return "other";
    return "ahead";
}

std::string Updater::status_json() const {
    if (!enabled_) return "null";
    auto r = kv(sl::proc::capture({LINK_UPDATE, "status"}, 10));
    return sl::Json()
        .add("slot", r["slot"])
        .add("prev", r["prev"] == "1")
        .add("prev_version", r["other_version"])
        .add("other_state", r["other_state"])
        .add("trial", !r["trial"].empty())
        .add("last", r["last"])
        .add("root", static_cast<int>(sl::to_long(r["root"], 0)))
        .add("root_needed", ROOT_NEEDED)
        .str();
}

std::string Updater::check_json(const Source& src) const {
    if (!enabled_) return sl::json_fail("no updates in this build");
    if (!src.error.empty()) return sl::json_fail(src.error);
    auto r = kv(sl::proc::capture(cmd(src, {"check"}), 40));
    if (!r.count("tag")) return failed(r);
    return sl::Json()
        .add("ok", true)
        .add("current", version_)
        .add("latest", r["tag"])
        .add("compare", compare(version_, r["tag"]))
        .add("signed", r["signed"] == "1")
        .add("verify", src.verify)
        .add("repo", src.repo)
        .str();
}

std::string Updater::install_json(const Source& src, const std::string& want_tag, bool* reboot) const {
    if (!enabled_) return sl::json_fail("no updates in this build");
    if (!src.error.empty()) return sl::json_fail(src.error);
    auto c = kv(sl::proc::capture(cmd(src, {"check"}), 40));
    if (!c.count("tag")) return failed(c);
    const std::string& tag = c["tag"];
    if (!want_tag.empty() && want_tag != tag) return sl::json_fail("the latest release is " + tag + " by now: check again");
    const std::string cmp = compare(version_, tag);
    if (cmp == "same") return sl::json_fail("already on " + tag);
    if (cmp == "older") return sl::json_fail(tag + " is older than this version: going back is Go back, or an upload");
    if (src.verify && c["signed"] != "1") return sl::json_fail(tag + " is not signed yet: it can be installed once it is");
    LOGI("update", "downloading %s from %s%s", tag.c_str(), src.repo.c_str(), src.verify ? "" : " (signature checking off)");
    auto r = kv(sl::proc::capture(src.verify ? cmd(src, {"fetch", tag, c["url"], c["sums"], c["sig"]})
                                             : cmd(src, {"fetch", tag, c["url"], c["sums"]}), 360));
    if (!r.count("version")) return failed(r);
    LOGI("update", "%s installed into the other slot: rebooting into it", r["version"].c_str());
    *reboot = r["reboot"] == "1";
    return sl::Json().add("ok", true).add("version", r["version"]).str();
}

std::string Updater::rollback_json(bool* reboot) const {
    if (!enabled_) return sl::json_fail("no updates in this build");
    auto r = kv(sl::proc::capture({LINK_UPDATE, "rollback"}, 20));
    if (!r.count("version")) return failed(r);
    LOGI("update", "going back to %s: rebooting into the other slot", r["version"].c_str());
    *reboot = r["reboot"] == "1";
    return sl::Json().add("ok", true).add("version", r["version"]).str();
}

std::string Updater::upload_path() const { return std::string(UPDATE_DIR) + "/upload"; }

std::string Updater::stage_json(const std::string& file, bool* reboot) const {
    if (!enabled_) return sl::json_fail("no updates in this build");
    auto r = kv(sl::proc::capture({LINK_UPDATE, "stage", file}, 180));
    if (!r.count("version")) {
        ::unlink(file.c_str());
        return failed(r);
    }
    LOGI("update", "uploaded %s installed into the other slot: rebooting into it", r["version"].c_str());
    *reboot = r["reboot"] == "1";
    return sl::Json().add("ok", true).add("version", r["version"]).str();
}

bool Updater::confirm_if_due(int64_t running_ms, bool healthy) {
    if (!enabled_ || confirmed_ || failed_ || running_ms < 60000) return false;
    // link-update decides whether the slot is on trial: asked until it answers (every 10 s), then the answer kept
    if (!trial_known_) {
        if (running_ms < next_ask_ms_) return false;
        auto r = kv(sl::proc::capture({LINK_UPDATE, "status"}, 10));
        if (!r.count("slot")) {
            next_ask_ms_ = running_ms + 10000;
            return false;
        }
        trial_known_ = true;
        need_network_ = r["need_network"] == "1";
        if (r["trial"].empty()) {
            confirmed_ = true;
            return false;
        }
    }
    // installed while on the network: kept only once it is on the network again (a kernel or root that loses
    // Ethernet and Wi-Fi must not be kept on a Link nobody can reach)
    if (need_network_ && !sl::net::lan_online()) healthy = false;
    if (healthy) {
        confirmed_ = true;
        LOGI("update", "%s has run for a minute with its parts up: kept", version_.c_str());
        sl::proc::run({LINK_UPDATE, "confirm", version_});
        return false;
    }
    if (running_ms < FAIL_AFTER_MS) return false;
    // runs, but does not work (its page, Home Assistant's API, the sound card or the network never came up): not kept
    failed_ = true;
    LOGW("update", "%s is still not working after %lld minutes: going back to the previous version", version_.c_str(),
         static_cast<long long>(FAIL_AFTER_MS / 60000));
    sl::proc::run({LINK_UPDATE, "failed"});
    return true;
}

void Updater::stopped() const {
    if (enabled_) sl::proc::run({LINK_UPDATE, "stopped"});
}
