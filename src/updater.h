// sendspin-link: the player's updates from the settings page, through link-update (its comment has the whole scheme:
// a staged binary, put in place at the next start, on trial for a minute, the previous one back after three starts
// that ended in a crash; an orderly stop is reported and not counted).  Each call blocks for the script (a check up to 40 s, a download up to 3 minutes); the page shows that
// it waits.  Results are JSON for the page; true in *restart when the player should restart into a staged binary.
#pragma once

#include <string>

class Updater {
public:
    Updater(bool enabled, std::string version) : enabled_(enabled), version_(std::move(version)) {}
    bool enabled() const { return enabled_; }

    std::string status_json() const;                          // for /api/settings: "update":{...}
    std::string check_json() const;                           // the latest release against this version
    std::string install_json(bool* restart) const;            // the latest release, downloaded and staged
    std::string rollback_json(bool* restart) const;           // the previous binary staged
    std::string stage_json(const std::string& file, bool* restart) const;   // an uploaded binary
    std::string upload_path() const;                          // where the page's upload goes first
    // the main loop: the trial kept after a minute's run with its parts up (healthy: the settings page serving)
    void confirm_if_due(int64_t running_ms, bool healthy);
    void stopped() const;                                     // after an orderly stop: not a failed start

    // this version against a release's tag: "same", "ahead" (a later build on top of it) or "other"
    static std::string compare(const std::string& version, const std::string& tag);

private:
    bool enabled_;
    std::string version_;
    bool confirmed_ = false;
};
