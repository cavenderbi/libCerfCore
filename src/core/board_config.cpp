#include "board_config.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/board_database.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/config_json.h>
#include <cerfcore/core/config_reader.h>
#include <cerfcore/core/device_config.h>
#include <cerfcore/core/device_config_keys.h>
#include <cerfcore/core/device_config_refresh.h>
#include <cerfcore/core/log.h>
#include "no_emulation_runtime_service.h"

#include <algorithm>

namespace cerfcore {

REGISTER_SERVICE(BoardConfig);

namespace {

std::string ValueList(const std::vector<std::string>& values) {
    std::string out;
    for (const std::string& v : values) out += (out.empty() ? "" : ", ") + v;
    return out;
}

}

void BoardConfig::OnReady() {
    emu_.Get<NoEmulationRuntimeService>().EnsureEmulationPrevented();
    const auto&    db    = emu_.Get<BoardDatabase>();
    const DbBoard& board = *db.FindBoard(emu_.Get<BoardContext>().GetBoardId());
    for (const DbBoardConfigSetting& s : board.config) {
        if (db.FindBoardConfigParam(s.param_id)->live) live_defaults_[s.param_id] = s.default_value;
        else                                           values_[s.param_id]        = s.default_value;
    }

    for (const auto& [id, entry] : emu_.Get<DeviceConfig>().board_config)
        if (Applies(board, id, entry)) values_[id] = entry.value;
    CheckLive();
    emu_.Get<DeviceConfigRefresh>().RegisterListener([this] { CheckLive(); });
}

bool BoardConfig::Applies(const DbBoard& board, const std::string& id, const BoardConfigEntry& entry) const {
    const std::string           key     = CfgKeyPath({config_key::kBoard, config_key::kConfig, id});
    const DbBoardConfigSetting* setting = FindBoardConfigSetting(board.config, id);
    if (!setting) {
        LOG(Cfg, "%s does not apply to this board\n", key.c_str());
        return false;
    }
    if (!setting->Accepts(entry.value))
        emu_.Get<ConfigReader>().Fail(entry.path, "'" + key + "' must be one of " + ValueList(setting->values));
    LOG(Cfg, "%s = %s from %s\n", key.c_str(), entry.value.c_str(), entry.path.c_str());
    return true;
}

void BoardConfig::CheckLive() const {
    const DbBoard& board = *emu_.Get<BoardDatabase>().FindBoard(emu_.Get<BoardContext>().GetBoardId());
    for (const auto& [id, entry] : emu_.Get<DeviceConfig>().Live()->board_config) Applies(board, id, entry);
}

std::string BoardConfig::LiveEnumId(std::string_view param_id) const {
    const auto live = emu_.Get<DeviceConfig>().Live();
    const auto it   = live->board_config.find(param_id);
    if (it != live->board_config.end()) return it->second.value;
    return live_defaults_.find(param_id)->second;
}

bool BoardConfig::Has(std::string_view param_id) const { return values_.find(param_id) != values_.end(); }

bool BoardConfig::HasLive(std::string_view param_id) const {
    return live_defaults_.find(param_id) != live_defaults_.end();
}

const std::string& BoardConfig::EnumId(std::string_view param_id) const { return values_.find(param_id)->second; }

const DbPart* BoardConfig::SelectedPart(std::string_view param_id) const {
    return emu_.Get<BoardDatabase>().FindPart(EnumId(param_id));
}

const DbPart& BoardConfig::Part(std::string_view param_id) const { return *SelectedPart(param_id); }

uint32_t BoardConfig::SelectedBytes(std::string_view param_id) const {
    const DbPart* part = SelectedPart(param_id);
    return part ? *part->size_mb << 20 : 0u;
}

}
