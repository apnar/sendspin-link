// The settings page (src/web_page.h) against the settings' table (src/settings_schema.cpp): every setting has a form
// field of its name, a select offers exactly the setting's values, a number or range input has its limits, text has
// its length; and the table itself: keys unique, Home Assistant keys unique and only on settings it can show
#include <cstdio>
#include <regex>
#include <set>
#include <string>

#include "ha_keys.h"
#include "util/netinfo.h"
#include "settings.h"
#include "web_page.h"

static int fails = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++fails;
}

// The element with name="key": its tag and attributes, and for a select its options' values
struct Field {
    std::string tag, type, min, max, step, maxlength;
    std::set<std::string> options;
    bool found = false;
};

static std::string attr(const std::string& tag, const char* name) {
    std::smatch m;
    std::regex re(std::string("\\b") + name + "=\"([^\"]*)\"");
    return std::regex_search(tag, m, re) ? m[1].str() : "";
}

static Field field(const std::string& page, const std::string& key) {
    Field f;
    const std::string want = "name=\"" + key + "\"";
    for (size_t at = page.find(want); at != std::string::npos; at = page.find(want, at + 1)) {
        size_t open = page.rfind('<', at);
        size_t close = page.find('>', at);
        std::string tag = page.substr(open, close - open + 1);
        if (tag.rfind("<meta", 0) == 0) continue;
        f.found = true;
        f.tag = tag.substr(1, tag.find_first_of(" >") - 1);
        f.type = attr(tag, "type");
        f.min = attr(tag, "min");
        f.max = attr(tag, "max");
        f.step = attr(tag, "step");
        f.maxlength = attr(tag, "maxlength");
        if (f.tag == "select") {
            std::string body = page.substr(close, page.find("</select>", close) - close);
            std::regex opt("<option value=\"([^\"]*)\"");
            for (auto it = std::sregex_iterator(body.begin(), body.end(), opt); it != std::sregex_iterator(); ++it)
                f.options.insert((*it)[1].str());
        }
        return f;
    }
    return f;
}

int main() {
    const std::string page = WEB_PAGE;
    std::set<std::string> keys;
    std::set<uint32_t> ha;
    for (const auto& d : settings_schema()) {
        const std::string k = d.key;
        check(keys.insert(k).second, k + ": one entry");
        if (d.ha.key) {
            check(ha.insert(d.ha.key).second, k + ": its Home Assistant key is its own");
            check(d.type == SettingDef::BOOL || d.type == SettingDef::INT || d.type == SettingDef::CHOICE,
                  k + ": Home Assistant can show its type");
            check(d.ha.key < HK_SIGNAL || d.ha.key >= HK_KNOB_TARGET, k + ": a settings key (not a status or action key)");
        }
        Field f = field(page, k);
        check(f.found, k + ": a form field on the page");
        if (!f.found) continue;
        switch (d.type) {
            case SettingDef::BOOL:
                check(f.tag == "select" && f.options == std::set<std::string>{"on", "off"}, k + ": on / off");
                break;
            case SettingDef::CHOICE: {
                std::set<std::string> want;
                for (const auto& c : d.choices) want.insert(c.value);
                check(f.tag == "select" && f.options == want, k + ": the page offers its values");
                break;
            }
            case SettingDef::INT:
                check(f.min == std::to_string(d.lo) && f.max == std::to_string(d.hi), k + ": the page's limits");
                if (d.ha.key && d.ha.step != 1)
                    check(f.step == std::to_string(static_cast<int>(d.ha.step)), k + ": the page's step");
                break;
            case SettingDef::TEXT:
            case SettingDef::PASSWORD:
            case SettingDef::HOST:
            case SettingDef::REPO:
            case SettingDef::PUBKEY:
                check(f.maxlength == std::to_string(d.hi), k + ": the page's length");
                break;
            case SettingDef::LAST_OR_INT: {
                Field n = field(page, k);   // a hidden field, set from a mode select and a number
                size_t at = page.find("id=\"" + k + "_n\"");
                std::string num = at == std::string::npos ? "" : page.substr(at, 120);
                check(n.type == "hidden" && attr("<" + num, "min") == std::to_string(d.lo) &&
                          attr("<" + num, "max") == std::to_string(d.hi),
                      k + ": a hidden field and a number with its limits");
                break;
            }
        }
    }
    // and nothing on the page's settings forms that the table does not know
    std::regex form_re("<form data-api=\"/api/settings\">([\\s\\S]*?)</form>");
    std::regex name_re("name=\"([a-z_]+)\"");
    for (auto it = std::sregex_iterator(page.begin(), page.end(), form_re); it != std::sregex_iterator(); ++it) {
        std::string body = (*it)[1].str();
        for (auto n = std::sregex_iterator(body.begin(), body.end(), name_re); n != std::sregex_iterator(); ++n)
            check(keys.count((*n)[1].str()) == 1, std::string("page field ") + (*n)[1].str() + ": a setting");
    }
    // the layout: every section but the setup network's sits in a tab the menu links to; each field name once; the
    // page knows the setup network's address (it shows only the setup there)
    std::set<std::string> tabs;
    std::regex link_re("<nav id=\"tabs\"[\\s\\S]*?</nav>"), href_re("href=\"#([a-z]+)\"");
    std::smatch nav;
    check(std::regex_search(page, nav, link_re), "the page has its tab menu");
    std::string navs = nav.str();
    for (auto it = std::sregex_iterator(navs.begin(), navs.end(), href_re); it != std::sregex_iterator(); ++it)
        tabs.insert((*it)[1].str());
    check(tabs.size() == 6, "six tabs");
    std::regex sec_re("<section([^>]*)>");
    for (auto it = std::sregex_iterator(page.begin(), page.end(), sec_re); it != std::sregex_iterator(); ++it) {
        std::string a = (*it)[1].str();
        if (a.find("id=\"ap-sec\"") != std::string::npos) {
            check(a.find("data-tab") == std::string::npos, "the setup network's section is outside the tabs");
            continue;
        }
        std::string t = attr(a, "data-tab");
        check(tabs.count(t) == 1, "a section in tab \"" + t + "\"" + a);
    }
    std::set<std::string> names;
    for (auto it = std::sregex_iterator(page.begin(), page.end(), name_re); it != std::sregex_iterator(); ++it)
        check(names.insert((*it)[1].str()).second, "field " + (*it)[1].str() + ": named once");
    check(page.find(std::string("SETUP_ADDR = \"") + sl::net::SETUP_AP_ADDR + "\"") != std::string::npos,
          "the page's setup address is the access point's");
    std::printf(fails ? "%d failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
