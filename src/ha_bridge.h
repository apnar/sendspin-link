// sendspin-link: what Home Assistant sees of the Link (esphome_api.h): its entities, and for the settings among them
// their states and commands, from the settings' table (settings.h, SettingDef).  The status entities' states come
// from the main loop's status (app_ha.cpp)
#pragma once

#include <map>
#include <string>
#include <vector>

#include "esphome_api.h"
#include "ha_keys.h"
#include "settings.h"

// caps: the board's (board.h: its hardware, and the settings and sensors that go with it); net: link-net runs (the
// connection); soc_temp: the SoC has a thermal zone
struct BoardCaps;
std::vector<EsphomeApi::Entity> ha_entities(const BoardCaps& caps, bool net, bool soc_temp);

// A setting's state for Home Assistant (false: key is no setting's)
bool ha_setting_state(const Settings& s, uint32_t key, EsphomeApi::State* out);
// Home Assistant's command for a setting as a settings form ({key: value}, for settings_apply); false: no setting's
bool ha_setting_command(uint32_t key, const EsphomeApi::State& v, std::map<std::string, std::string>* form);

// The input as Home Assistant shows it ("RCA", "Optical", "Coaxial", "Off")
std::string ha_input_label(const std::string& input);
