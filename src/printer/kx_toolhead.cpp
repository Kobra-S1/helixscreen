// Copyright (C) 2026 356C LLC
// SPDX-License-Identifier: GPL-3.0-or-later

#include "kx_toolhead.h"

#include "ams_status_json.h"
#include "i_moonraker_api.h"
#include "lane_translation.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>

namespace helix::kx {
namespace {

using json = nlohmann::json;

/// [kx_filament] refuses a hotter slot.
constexpr int kMaxSlotTemp = 300;

template <class T> T field(const json& object, const char* key, T fallback) {
    return ams::read_field<T>(object, key).value_or(std::move(fallback));
}

/// [r, g, b] 0..255 as 0xRRGGBB; nullopt for anything else.
std::optional<uint32_t> read_color(const json& slot) {
    const auto it = slot.find("color");
    if (it == slot.end() || !it->is_array() || it->size() != 3) {
        return std::nullopt;
    }
    uint32_t rgb = 0;
    for (const auto& channel : *it) {
        if (!channel.is_number_integer()) {
            return std::nullopt;
        }
        rgb = (rgb << 8) | static_cast<uint32_t>(std::clamp(channel.get<int>(), 0, 255));
    }
    return rgb;
}

} // namespace

bool merge_status(json& snapshot, const json& status) {
    bool changed = false;
    for (const char* name : kObjects) {
        const auto update = status.find(name);
        if (update == status.end() || !update->is_object()) {
            continue;
        }
        for (auto it = update->begin(); it != update->end(); ++it) {
            snapshot[name][it.key()] = it.value();
        }
        changed = true;
    }
    return changed;
}

SlotInfo read_slot(const json& entry, ams::LaneId lane) {
    SlotInfo slot;
    slot.mapped_tool = field(entry, "tool", -1);

    const bool ready = field(entry, "status", std::string()) == "ready";
    // Checked against the inlet switch, where the changer's record of the
    // loaded tool outlives a filament pulled out by hand.
    const bool loaded = field(entry, "loaded", false);
    slot.status =
        loaded ? SlotStatus::LOADED : (ready ? SlotStatus::AVAILABLE : SlotStatus::EMPTY);
    if (!loaded && ready && !field(entry, "fed", true)) {
        slot.error = SlotError{lv_tr("Push the filament into the toolhead until it beeps"),
                               SlotError::INFO};
    }
    const int temp = field(entry, "temp", 0);
    slot.nozzle_temp_recommended = temp;
    slot.nozzle_temp_min = temp;
    slot.nozzle_temp_max = temp;

    ams::Observation firmware(ams::ObservationSource::Firmware);
    // A slot with no material has no known colour: its [0, 0, 0] is a
    // placeholder, not black filament.
    if (const std::string material = field(entry, "material", std::string()); !material.empty()) {
        firmware.material = material;
        firmware.color_rgb = read_color(entry);
        slot.material = material;
        slot.color_rgb = firmware.color_rgb.value_or(slot.color_rgb);
        ams::ingest(lane, firmware);
    } else {
        ams::drop_lane_source(lane, ams::ObservationSource::Firmware);
    }
    ams::Observation sensed(ams::ObservationSource::Sensed);
    sensed.present = ready || loaded;
    ams::ingest(lane, sensed);
    return slot;
}

AmsError set_slot_command(int tool, int slot_index, const SlotInfo& info, std::string& gcode) {
    if (info.material.empty()) {
        gcode = fmt::format("KX_SET_SLOT T={} EMPTY=1", tool);
        return AmsErrorHelper::success();
    }
    const int temp = info.nozzle_temp_recommended > 0 ? info.nozzle_temp_recommended
                                                      : info.nozzle_temp_max;
    if (temp <= 0 || temp > kMaxSlotTemp || !IMoonrakerAPI::is_safe_text_param(info.material)) {
        return AmsError(AmsResult::WRONG_STATE,
                        fmt::format("KX_SET_SLOT refuses material '{}' at {} C", info.material,
                                    temp),
                        lv_tr("The toolhead slot needs a material and its nozzle temperature"), "",
                        slot_index);
    }
    const uint32_t rgb = info.color_rgb & 0xFFFFFFu;
    gcode = fmt::format("KX_SET_SLOT T={} MATERIAL={} COLOR={},{},{} TEMP={}", tool,
                        IMoonrakerAPI::quoted_gcode_param_value(info.material), (rgb >> 16) & 0xFF,
                        (rgb >> 8) & 0xFF, rgb & 0xFF, temp);
    return AmsErrorHelper::success();
}

std::string spool_identity(const std::string& material, uint32_t rgb) {
    return material.empty() ? std::string() : fmt::format("{}|{:06X}", material, rgb & 0xFFFFFFu);
}

std::string spool_identity(const json& entry) {
    return spool_identity(field(entry, "material", std::string()), read_color(entry).value_or(0));
}

bool spool_present(const json& entry) {
    return field(entry, "status", std::string()) == "ready" || field(entry, "loaded", false);
}

void await_stated_only(ams::LaneId lane) {
    const auto pending = ams::lane_sources(lane).pending;
    if (!pending) {
        return;
    }
    ams::Observation never_stated = *pending;
    never_stated.material.reset();
    never_stated.color_rgb.reset();
    ams::echo_pending(lane, never_stated);
}

std::string spool_check_detail(const json& changer) {
    const json check = changer.value("spool_check", json::object());
    if (!field(check, "running", false)) {
        return {};
    }
    const int tool = field(check, "current", -1);
    return tool >= 0 ? fmt::format("{} T{}", lv_tr("Checking"), tool)
                     : std::string(lv_tr("Checking spools"));
}

} // namespace helix::kx
