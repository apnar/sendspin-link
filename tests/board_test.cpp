// The boards (src/board.cpp): the device tree's compatible to a board, each board's settings (board_offers), and the
// table itself: every id known, the Link offering every setting (it is the board every setting was written for)
#include <cstdint>
#include <cstdio>
#include <string>

#include "board.h"
#include "settings.h"
#include "util/netinfo.h"

static int fails = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++fails;
}

static std::string strs(std::initializer_list<const char*> l) {   // as /proc/device-tree/compatible: NUL after each
    std::string s;
    for (const char* x : l) s += std::string(x) + '\0';
    return s;
}

static bool offers(const char* board, const char* key) {
    return board_offers(*board_caps(board), *setting_def(std::string(key)));
}

int main() {
    // compatible: the first Amazon string names it, retail and earlier builds alike
    check(board_from_compatible(strs({"amzn,sapphire-pvt", "amzn,sapphire-dvt", "amzn,sapphire", "mediatek,mt8516"})) ==
                  "link", "the Link's retail tree");
    check(board_from_compatible(strs({"amzn,sapphire-hvt"})) == "link", "the Link's HVT tree");
    check(board_from_compatible(strs({"amzn,pablo-pvt", "mediatek,mt8516"})) == "sub", "the Sub's tree");
    check(board_from_compatible(strs({"mediatek,mt8516"})) == "none", "a tree with no Amazon board");
    check(board_from_compatible(strs({"amzn,octave-hvt", "mediatek,mt8516"})) == "none", "a board this build lacks");
    check(board_from_compatible("") == "none", "an empty compatible");
    check(board_from_compatible("amzn,pablo") == "sub", "no NUL at the end");

    for (const char* id : {"link", "sub", "host", "none"}) {
        const BoardCaps* c = board_caps(id);
        check(c && std::string(c->id) == id, std::string("board ") + id + " known by its id");
    }
    check(!board_caps("octave"), "an unknown id: none");
    check(resolve_board("sub") == "sub", "--board names a known board");
    check(resolve_board("nonsense") == "host", "--board names none: the default (the PC build's)");

    for (const auto& d : settings_schema()) check(offers("link", d.key), std::string("the Link offers ") + d.key);

    // the Sub: a woofer, no inputs or outputs to choose, no knob or ring; its crossover and the rest kept
    for (const char* k : {"input", "line_in", "line_in_gain", "monitor", "line_out", "digital_out", "hp_mutes_rca",
                          "sub_out", "mains_highpass", "bass", "treble", "balance", "rca_mono", "knob_step",
                          "visualizer", "led_volume", "button_color", "hires"})
        check(!offers("sub", k), std::string("the Sub lacks ") + k);
    for (const char* k : {"name", "max_volume", "sub_crossover", "sub_level", "sub_polarity", "sub_delay",
                          "button", "led_brightness", "status_light", "bluetooth_audio"})
        check(offers("sub", k), std::string("the Sub offers ") + k);

    // the PC: its line in (the stand-in's tone) and the settings with no hardware
    check(offers("host", "line_in") && offers("host", "signal_threshold"), "the PC offers its line in");
    check(!board_caps("host")->hardware && board_caps("link")->hardware && board_caps("sub")->hardware,
          "hardware: the boards, not the PC");

    check(board_caps("link")->ethernet && !board_caps("sub")->ethernet, "Ethernet: the Link's, not the Sub's");

    // an IDME mac_addr (netinfo.h parse_idme_mac): as the initramfs and link-net take it
    uint8_t m[6];
    check(sl::net::parse_idme_mac(std::string("689A87D4E5F6\0", 13), m) && m[0] == 0x68 && m[5] == 0xf6,
          "IDME MAC: 12 hex digits, the NUL ignored");
    check(sl::net::parse_idme_mac("689a87d4e5f6\n", m), "IDME MAC: lower case, a newline ignored");
    check(!sl::net::parse_idme_mac("000000000000", m), "IDME MAC: all zeros refused (an empty record)");
    check(!sl::net::parse_idme_mac("FFFFFFFFFFFF", m), "IDME MAC: all ones refused (erased flash)");
    check(!sl::net::parse_idme_mac("689A87D4E5", m), "IDME MAC: too short refused");
    check(!sl::net::parse_idme_mac("689A87D4E5F6AA", m), "IDME MAC: too long refused");
    check(!sl::net::parse_idme_mac("689A87D4E5G6", m), "IDME MAC: not hex refused");
    check(!sl::net::parse_idme_mac("", m), "IDME MAC: empty refused");

    std::printf("%s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
