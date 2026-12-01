#pragma once

#include <cerfcore/core/service.h>

#include "name_table.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace cerfcore {

struct BoardConfigEntry;
struct DbBoard;
struct DbPart;

class BoardConfig : public Service {
public:
    using Service::Service;

    void OnReady() override;

    bool               Has(std::string_view param_id) const;
    bool               HasLive(std::string_view param_id) const;
    const std::string& EnumId(std::string_view param_id) const;
    const DbPart*      SelectedPart(std::string_view param_id) const;
    const DbPart&      Part(std::string_view param_id) const;
    uint32_t           SelectedBytes(std::string_view param_id) const;

    template <typename T, size_t N>
    T Enum(std::string_view param_id, const std::pair<std::string_view, T> (&table)[N]) const {
        return ValueByName(table, EnumId(param_id));
    }

    template <typename T, size_t N>
    T LiveEnum(std::string_view param_id, const std::pair<std::string_view, T> (&table)[N]) const {
        return ValueByName(table, LiveEnumId(param_id));
    }

private:
    bool        Applies(const DbBoard& board, const std::string& id, const BoardConfigEntry& entry) const;
    void        CheckLive() const;
    std::string LiveEnumId(std::string_view param_id) const;

    std::map<std::string, std::string, std::less<>> values_;
    std::map<std::string, std::string, std::less<>> live_defaults_;
};

}
