// sendspin-link: updates through link-update (updater.h)
#include "updater.h"

#include <unistd.h>

#include <map>
#include <sstream>

#include "util/fs.h"
#include "util/log.h"
#include "util/proc.h"
#include "util/text.h"

namespace {

constexpr const char* LINK_UPDATE = "/usr/local/bin/link-update";
constexpr const char* UPDATE_DIR = "/data/sendspin-linux/update";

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

}  // namespace

std::string Updater::compare(const std::string& version, const std::string& tag) {
    if (version == tag) return "same";
    if (!tag.empty() && version.rfind(tag + "-", 0) == 0) return "ahead";
    return "other";
}

std::string Updater::status_json() const {
    if (!enabled_) return "null";
    auto r = kv(sl::proc::capture({LINK_UPDATE, "status"}, 10));
    return sl::Json()
        .add("prev", r["prev"] == "1")
        .add("prev_version", r["prev_version"])
        .add("trial", !r["trial"].empty())
        .add("last", r["last"])
        .str();
}

std::string Updater::check_json() const {
    if (!enabled_) return sl::json_fail("no updates in this build");
    auto r = kv(sl::proc::capture({LINK_UPDATE, "check"}, 40));
    if (!r.count("tag")) return failed(r);
    return sl::Json()
        .add("ok", true)
        .add("current", version_)
        .add("latest", r["tag"])
        .add("compare", compare(version_, r["tag"]))
        .str();
}

std::string Updater::install_json(bool* restart) const {
    if (!enabled_) return sl::json_fail("no updates in this build");
    auto c = kv(sl::proc::capture({LINK_UPDATE, "check"}, 40));
    if (!c.count("tag")) return failed(c);
    if (compare(version_, c["tag"]) == "same") return sl::json_fail("already on " + c["tag"]);
    LOGI("update", "downloading %s", c["tag"].c_str());
    auto r = kv(sl::proc::capture({LINK_UPDATE, "fetch", c["url"], c["sum"]}, 180));
    if (!r.count("version")) return failed(r);
    LOGI("update", "%s staged: restarting into it", r["version"].c_str());
    *restart = true;
    return sl::Json().add("ok", true).add("version", r["version"]).str();
}

std::string Updater::rollback_json(bool* restart) const {
    if (!enabled_) return sl::json_fail("no updates in this build");
    auto r = kv(sl::proc::capture({LINK_UPDATE, "rollback"}, 20));
    if (!r.count("version")) return failed(r);
    LOGI("update", "going back to %s", r["version"].c_str());
    *restart = true;
    return sl::Json().add("ok", true).add("version", r["version"]).str();
}

std::string Updater::upload_path() const { return std::string(UPDATE_DIR) + "/upload"; }

std::string Updater::stage_json(const std::string& file, bool* restart) const {
    if (!enabled_) return sl::json_fail("no updates in this build");
    auto r = kv(sl::proc::capture({LINK_UPDATE, "stage", file}, 30));
    if (!r.count("version")) {
        ::unlink(file.c_str());
        return failed(r);
    }
    LOGI("update", "uploaded %s staged: restarting into it", r["version"].c_str());
    *restart = true;
    return sl::Json().add("ok", true).add("version", r["version"]).str();
}

void Updater::confirm_if_due(int64_t running_ms) {
    if (!enabled_ || confirmed_ || running_ms < 60000) return;
    confirmed_ = true;
    if (!sl::fs::exists(std::string(UPDATE_DIR) + "/trial")) return;
    LOGI("update", "%s has run for a minute: kept", version_.c_str());
    sl::proc::run({LINK_UPDATE, "confirm", version_});
}
