// sendspin-link: the boards' capabilities and the choice of board (board.h)
#include "board.h"

#include "settings.h"
#include "util/fs.h"
#include "util/log.h"

#include <array>
#include <string_view>

namespace {

//         id      model        host         hw     in     hp     line   dig    sub    woof   knob   ring   eth
constexpr std::array<BoardCaps, 4> BOARDS = {{
        {"link", "Echo Link", "echo-link", true,  true,  true,  true,  true,  true,  false, true,  true,  true},
        // The Echo Sub (pablo): one amplified woofer (a TLV320AIC32x4 into an external amplifier), the action button,
        // an AW9110 LED driver, Wi-Fi only (its tree disables the Ethernet MAC).  No board class yet: the network,
        // the protocol and the page, without its hardware
        {"sub",  "Echo Sub",  "echo-sub",  true,  false, false, false, false, false, true,  false, false, false},
        // A PC: stand-ins, named as a Link (the protocol tests and their snapshots know it as one); its line in a tone
        {"host", "Echo Link", "echo-link", false, true,  false, false, false, false, false, false, false, true},
        {"none", "Echo",      "sendspin",  false, false, false, false, false, false, false, false, false, false},
}};

}  // namespace

const BoardCaps* board_caps(const std::string& id) {
    for (const auto& b : BOARDS)
        if (id == b.id) return &b;
    return nullptr;
}

std::string board_from_compatible(const std::string& compatible) {
    // the strings, most specific first ("amzn,sapphire-pvt", ..., "mediatek,mt8516"): the board is the first Amazon one
    size_t at = 0;
    while (at < compatible.size()) {
        size_t end = compatible.find('\0', at);
        if (end == std::string::npos) end = compatible.size();
        std::string_view s(compatible.data() + at, end - at);
        if (s.starts_with("amzn,sapphire")) return "link";
        if (s.starts_with("amzn,pablo")) return "sub";
        at = end + 1;
    }
    return "none";
}

bool board_offers(const BoardCaps& c, const SettingDef& d) {
    switch (d.need) {
        case SettingDef::INPUTS: return c.inputs;
        case SettingDef::LINE_OUT: return c.line_out;
        case SettingDef::DIGITAL_OUT: return c.digital_out;
        case SettingDef::HEADPHONES: return c.headphones;
        case SettingDef::SUB_OUT: return c.sub_out;
        case SettingDef::CROSSOVER: return c.sub_out || c.woofer;
        case SettingDef::STEREO: return !c.woofer;
        case SettingDef::KNOB: return c.knob;
        case SettingDef::RING: return c.ring;
        default: return true;
    }
}

const char* board_input_name(Board::Input i) {
    switch (i) {
        case Board::Input::OPTICAL: return "optical";
        case Board::Input::COAX: return "coax";
        default: return "RCA";
    }
}

std::string resolve_board(const std::string& asked) {
    if (!asked.empty()) {
        if (board_caps(asked)) return asked;
        LOGW("board", "no board \"%s\" (link, sub, host, none): the default", asked.c_str());
    }
#ifdef SL_DEVICE
    std::string compatible;
    if (!sl::fs::read_all("/proc/device-tree/compatible", &compatible, 4096)) {
        LOGW("board", "no device tree compatible: no board");
        return "none";
    }
    return board_from_compatible(compatible);
#else
    return "host";
#endif
}
