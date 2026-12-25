// Copyright (C) 2026 356C LLC
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ams_backend_kx.h"

#include "ams_device_sections.h"
#include "ams_status_json.h"
#include "i_moonraker_api.h"
#include "lane_source_store.h"
#include "lane_translation.h"
#include "printer_discovery.h"

#include <spdlog/fmt/fmt.h>
#include <spdlog/spdlog.h>

#include <algorithm>

#include "hv/json.hpp"

namespace helix {
namespace {

using json = nlohmann::json;

constexpr const char* kFilament = "kx_filament";
constexpr const char* kChanger = "kx_toolchanger";
constexpr const char* kEndless = "kx_endless_spool";
constexpr const char* kObjects[] = {kFilament, kChanger, kEndless};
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

json AmsBackendKx::required_status_objects(const PrinterDiscovery& hw) {
    json objects = json::object();
    if (hw.mmu_type() == AmsType::KOBRA_X) {
        for (const char* name : kObjects) {
            objects[name] = nullptr;
        }
    }
    return objects;
}

AmsBackendKx::AmsBackendKx(IMoonrakerAPI* api, IMoonrakerClient* client)
    : AmsSubscriptionBackend(api, client), snapshot_(json::object()) {
    system_info_.type = AmsType::KOBRA_X;
    system_info_.type_name = ams_type_to_string(AmsType::KOBRA_X);
    system_info_.supports_bypass = false;
}

void AmsBackendKx::handle_status(const json& status) {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const char* name : kObjects) {
            const auto update = status.find(name);
            if (update == status.end() || !update->is_object()) {
                continue;
            }
            for (auto it = update->begin(); it != update->end(); ++it) {
                snapshot_[name][it.key()] = it.value();
            }
            changed = true;
        }
        if (changed) {
            rebuild_locked();
        }
    }
    if (changed) {
        emit_event(EVENT_STATE_CHANGED);
    }
}

void AmsBackendKx::rebuild_locked() {
    const json filament = snapshot_.value(kFilament, json::object());
    const json changer = snapshot_.value(kChanger, json::object());
    const json slots = filament.value("slots", json::array());

    AmsUnit unit;
    unit.unit_index = 0;
    unit.name = "Toolhead";
    unit.topology = PathTopology::HUB;
    int current_slot = -1;
    std::vector<int> tool_map;

    for (const auto& entry : slots) {
        if (!entry.is_object()) {
            continue;
        }
        const int index = static_cast<int>(unit.slots.size());
        const int tool = field(entry, "tool", -1);
        SlotInfo slot;
        slot.slot_index = index;
        slot.global_index = index;
        slot.mapped_tool = tool;

        const bool ready = field(entry, "status", std::string()) == "ready";
        // Checked against the inlet switch, where the changer's record of the
        // loaded tool outlives a filament pulled out by hand.
        const bool loaded = field(entry, "loaded", false);
        slot.status = loaded ? SlotStatus::LOADED
                             : (ready ? SlotStatus::AVAILABLE : SlotStatus::EMPTY);
        if (loaded) {
            current_slot = index;
        } else if (ready && !field(entry, "fed", true)) {
            slot.error = SlotError{lv_tr("Push the filament into the toolhead until it beeps"),
                                   SlotError::INFO};
        }
        const int temp = field(entry, "temp", 0);
        slot.nozzle_temp_recommended = temp;
        slot.nozzle_temp_min = temp;
        slot.nozzle_temp_max = temp;

        const ams::LaneId lane = lane_id(index);
        ams::Observation firmware(ams::ObservationSource::Firmware);
        // A slot with no material has no known colour: its [0, 0, 0] is a
        // placeholder, not black filament.
        if (const std::string material = field(entry, "material", std::string());
            !material.empty()) {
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
        apply_resolved_lane(slot, index);

        if (tool >= 0) {
            if (tool >= static_cast<int>(tool_map.size())) {
                tool_map.resize(static_cast<size_t>(tool) + 1, -1);
            }
            tool_map[static_cast<size_t>(tool)] = index;
        }
        unit.slots.push_back(std::move(slot));
    }
    unit.slot_count = static_cast<int>(unit.slots.size());

    system_info_.total_slots = unit.slot_count;
    system_info_.current_slot = current_slot;
    system_info_.current_tool =
        current_slot >= 0 ? unit.slots[static_cast<size_t>(current_slot)].mapped_tool : -1;
    system_info_.filament_loaded = current_slot >= 0;
    system_info_.tool_to_slot_map = std::move(tool_map);
    system_info_.units.clear();
    if (unit.slot_count > 0) {
        system_info_.units.push_back(std::move(unit));
    }
    // busy does not say which way the filament moves.
    system_info_.action = own_op_ != AmsAction::IDLE     ? own_op_
                          : field(changer, "busy", false) ? AmsAction::SELECTING
                                                          : AmsAction::IDLE;
    const json check = changer.value("spool_check", json::object());
    system_info_.operation_detail.clear();
    if (field(check, "running", false)) {
        const int tool = field(check, "current", -1);
        system_info_.operation_detail =
            tool >= 0 ? fmt::format("{} T{}", lv_tr("Checking"), tool)
                      : std::string(lv_tr("Checking spools"));
    }
    const json endless = snapshot_.value(kEndless, json::object());
    system_info_.endless_spool_enabled = field(endless, "enabled", false);
}

AmsSystemInfo AmsBackendKx::get_system_info() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return system_info_;
}

PathSegment AmsBackendKx::get_filament_segment() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return system_info_.filament_loaded ? PathSegment::NOZZLE : PathSegment::NONE;
}

PathSegment AmsBackendKx::get_slot_filament_segment(int slot_index) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const SlotInfo* slot = system_info_.get_slot_global(slot_index);
    if (!slot) {
        return PathSegment::NONE;
    }
    if (slot->status == SlotStatus::LOADED) {
        return PathSegment::NOZZLE;
    }
    return slot->is_present() ? PathSegment::SPOOL : PathSegment::NONE;
}

PathSegment AmsBackendKx::infer_error_segment() const {
    return PathSegment::NONE;
}

// Operations

int AmsBackendKx::tool_of_locked(int slot_index) const {
    const SlotInfo* slot = system_info_.get_slot_global(slot_index);
    return slot ? slot->mapped_tool : -1;
}

AmsError AmsBackendKx::run_operation(const std::string& gcode, AmsAction action) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        own_op_ = action;
        system_info_.action = action;
    }
    emit_event(EVENT_STATE_CHANGED);

    auto token = lifetime_.token();
    auto finish = [this]() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            own_op_ = AmsAction::IDLE;
            rebuild_locked();
        }
        emit_event(EVENT_STATE_CHANGED);
    };
    // An acknowledged change states nothing about the slots: a failed one
    // mid-print answers success and offers a retry. The status does.
    return execute_gcode(
        gcode,
        [token, finish]() {
            if (!token.expired()) { // L081_OK: AmsSubscriptionBackend runs this on main
                finish();
            }
        },
        [token, finish](const MoonrakerError&) {
            token.defer("AmsBackendKx::operation_err", finish);
        },
        /*silent=*/false);
}

AmsError AmsBackendKx::do_load_filament(int slot_index) {
    int tool = -1;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (AmsError valid = validate_slot_index_locked(slot_index); !valid.success()) {
            return valid;
        }
        tool = tool_of_locked(slot_index);
    }
    if (tool < 0) {
        return AmsErrorHelper::invalid_parameter(
            fmt::format("Kobra X slot {} names no tool", slot_index));
    }
    return run_operation(fmt::format("T{}", tool), AmsAction::LOADING);
}

AmsError AmsBackendKx::do_unload_filament(int /*slot_index*/) {
    return run_operation("KX_CHANGE_TOOL TOOL=-1", AmsAction::UNLOADING);
}

AmsError AmsBackendKx::do_select_slot(int /*slot_index*/) {
    return AmsErrorHelper::not_supported("Selection without loading on the Kobra X");
}

AmsError AmsBackendKx::do_change_tool(int tool_number) {
    int slot = -1;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto& map = system_info_.tool_to_slot_map;
        if (tool_number >= 0 && tool_number < static_cast<int>(map.size())) {
            slot = map[static_cast<size_t>(tool_number)];
        }
    }
    return do_load_filament(slot);
}

AmsError AmsBackendKx::do_cancel() {
    return AmsErrorHelper::not_supported("Cancel on the Kobra X");
}

AmsError AmsBackendKx::eject_lane(int slot_index) {
    int tool = -1;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (AmsError precondition = check_preconditions(); !precondition) {
            return precondition;
        }
        tool = tool_of_locked(slot_index);
    }
    if (tool < 0) {
        return AmsErrorHelper::invalid_parameter(
            fmt::format("Kobra X slot {} names no tool", slot_index));
    }
    return run_operation(fmt::format("KX_UNLOAD_TOOL TOOL={}", tool), AmsAction::UNLOADING);
}

AmsError AmsBackendKx::recover() {
    return AmsErrorHelper::not_supported("Recovery on the Kobra X");
}

AmsError AmsBackendKx::reset() {
    return AmsErrorHelper::not_supported("Reset on the Kobra X");
}

// Slot records: [kx_filament]'s

AmsError AmsBackendKx::apply_user_edit(int slot_index, const SlotInfo& info) {
    int tool = -1;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tool = tool_of_locked(slot_index);
    }
    if (tool < 0) {
        return AmsErrorHelper::invalid_parameter(
            fmt::format("Kobra X slot {} names no tool", slot_index));
    }
    if (info.material.empty()) {
        return execute_gcode(fmt::format("KX_SET_SLOT T={} EMPTY=1", tool));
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
    return execute_gcode(fmt::format(
        "KX_SET_SLOT T={} MATERIAL={} COLOR={},{},{} TEMP={}", tool,
        IMoonrakerAPI::quoted_gcode_param_value(info.material), (rgb >> 16) & 0xFF,
        (rgb >> 8) & 0xFF, rgb & 0xFF, temp));
}

void AmsBackendKx::clear_slot_override(int slot_index) {
    spdlog::info("[AMS KobraX] Clear of slot {} skipped: kx_filament keeps the records",
                 slot_index);
}

std::string AmsBackendKx::clear_spool_refusal(int /*slot_index*/) const {
    return lv_tr("This filament system keeps its own spool records");
}

void AmsBackendKx::persist_slot_weight(int slot_index, float /*remaining_weight_g*/,
                                       float /*total_weight_g*/) {
    spdlog::debug("[AMS KobraX] weight of slot {} not written: kx_filament keeps none",
                  slot_index);
}

void AmsBackendKx::persist_external_identity_impl(int slot_index,
                                                  const ams::Observation& /*spoolman*/) {
    spdlog::debug("[AMS KobraX] Spoolman identity of slot {} not written", slot_index);
}

AmsError AmsBackendKx::can_set_tool_mapping(int /*tool_number*/, int /*slot_index*/) const {
    return AmsErrorHelper::not_supported("Tool mapping on the Kobra X");
}

AmsError AmsBackendKx::enable_bypass() {
    return AmsErrorHelper::not_supported("Bypass on the Kobra X");
}

AmsError AmsBackendKx::disable_bypass() {
    return AmsErrorHelper::not_supported("Bypass on the Kobra X");
}

// Endless spool and the panel's buttons

helix::printer::EndlessSpoolCapabilities AmsBackendKx::get_endless_spool_capabilities() const {
    using namespace helix::printer;
    std::lock_guard<std::mutex> lock(mutex_);
    EndlessSpoolCapabilities caps;
    if (!snapshot_.contains(kEndless)) {
        return caps;
    }
    caps.availability = EndlessSpoolAvailability::Available;
    caps.enabled = system_info_.endless_spool_enabled ? EndlessSpoolEnabled::On
                                                      : EndlessSpoolEnabled::Off;
    caps.switchable = true;
    return caps;
}

AmsError AmsBackendKx::apply_endless_spool_enabled(bool enabled) {
    return execute_gcode(fmt::format("KX_SET_ENDLESS_SPOOL ENABLE={}", enabled ? 1 : 0));
}

std::vector<helix::printer::DeviceSection> AmsBackendKx::get_device_sections() const {
    using helix::printer::device_section;
    return {
        device_section("filament_control", 0, TR_NOOP("Unload and check every spool")),
        device_section("endless_spool", 1, TR_NOOP("Which spool continues a runout")),
    };
}

std::vector<helix::printer::DeviceAction> AmsBackendKx::get_device_actions() const {
    using DA = helix::printer::DeviceAction;
    std::vector<DA> actions = {
        DA::button("kx_unload_all", "Unload All", "filament_control", "",
                   "Clears every inlet: spools park, loose pieces are ejected")
            .with_machine_motion(),
        DA::button("kx_check_spools", "Check Spools", "filament_control", "",
                   "Feeds every spool to its switch and back")
            .with_machine_motion(),
    };
    std::lock_guard<std::mutex> lock(mutex_);
    if (const auto endless = snapshot_.find(kEndless); endless != snapshot_.end()) {
        actions.push_back(DA::dropdown(
            "kx_endless_match", "Match Mode", "endless_spool", {"exact", "material", "next"},
            field(*endless, "match", std::string("exact")), "",
            "exact: same material and color. material: same material. next: any fed spool"));
    }
    return actions;
}

AmsError AmsBackendKx::do_execute_device_action(const std::string& action_id,
                                                const std::any& value) {
    if (action_id == "kx_unload_all") {
        return run_operation("KX_UNLOAD_ALL", AmsAction::UNLOADING);
    }
    if (action_id == "kx_check_spools") {
        return run_operation("KX_CHECK_SPOOLS", AmsAction::CHECKING);
    }
    if (action_id == "kx_endless_match") {
        const auto* mode = std::any_cast<std::string>(&value);
        if (!mode || (*mode != "exact" && *mode != "material" && *mode != "next")) {
            return AmsErrorHelper::invalid_parameter("Unknown endless spool match mode");
        }
        return execute_gcode("KX_SET_ENDLESS_SPOOL MATCH=" + *mode);
    }
    return AmsErrorHelper::not_supported("Unknown action: " + action_id);
}

} // namespace helix
