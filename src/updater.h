// sendspin-link: updates from the settings page, through link-update (its comment has the whole scheme: a release's
// system bundle, or an uploaded player, goes into the Link's other slot, which the Link then boots on trial; kept
// once it has run a minute with its parts up, the old slot booted again after three starts that ended in a crash or
// when it is still not up after 5 minutes; an orderly stop is reported and not counted).  Each call blocks for the
// script (a check up to 40 s, a download up to 6 minutes); the page shows that it waits.  Results are JSON for the
// page; true in *reboot when the Link should reboot into the other slot (after the page has had the answer).
#pragma once

#include <cstdint>
#include <string>

class Updater {
public:
    static constexpr const char* DEFAULT_REPO = "apnar/sendspin-link";   // (update_repo empty: this)
    // Where updates come from and how they are checked: the settings page's update_repo, update_key (written to a
    // file for link-update) and update_verify
    struct Source {
        std::string repo = DEFAULT_REPO;
        std::string key_file;   // empty: the root's built-in release keys
        bool verify = true;
        std::string error;      // set: no update can be checked or installed (the key file is not as the setting says)
    };
    Updater(bool enabled, std::string version) : enabled_(enabled), version_(std::move(version)) {}
    bool enabled() const { return enabled_; }

    std::string status_json() const;                          // for /api/settings: "update":{...}
    std::string check_json(const Source& src) const;          // the latest release against this version
    // the latest release, into the other slot; want_tag (the one the page showed): refused when the latest is
    // another by now
    std::string install_json(const Source& src, const std::string& want_tag, bool* reboot) const;
    std::string rollback_json(bool* reboot) const;            // the other slot (the version before) to boot
    std::string stage_json(const std::string& file, bool* reboot) const;    // an uploaded bundle or player
    std::string upload_path() const;                          // where the page's upload goes first
    // the main loop: a slot on trial kept after a minute's run with its parts up (healthy: the settings page, Home
    // Assistant's API and the sound card all started, and the network when the install had it; link-update knows
    // whether the slot is on trial).  One still
    // not healthy after FAIL_AFTER_MS is reported to link-update as failed (on trial, it reboots into the old slot)
    // and true is returned once: the caller ends the player without the orderly stop's report
    bool confirm_if_due(int64_t running_ms, bool healthy);
    void stopped() const;                                     // after an orderly stop: not a failed start
    static constexpr int64_t FAIL_AFTER_MS = 300000;

    // this version against a release's tag: "same", "ahead" (a later build on top of it), "older" (the tag is an
    // older vX.Y.Z than this one's) or "other"
    static std::string compare(const std::string& version, const std::string& tag);

private:
    bool enabled_;
    std::string version_;
    bool confirmed_ = false, failed_ = false;
    bool trial_known_ = false, need_network_ = false;   // link-update's answer, once it gave one
    int64_t next_ask_ms_ = 0;
};
