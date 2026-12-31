// Copyright (C) 2026 356C LLC
// SPDX-License-Identifier: GPL-3.0-or-later
//
// AmsBackendAce on the Anycubic Kobra X: [kx_toolchanger] owns every change,
// and in shared mode its direct-fed inlets are one more unit, listed after the
// ACE units and numbered before them. [kx_filament] keeps each direct spool's
// material, color and temperature; the lane record keeps the rest.

#if HELIX_HAS_ACE

#include "ams_backend_ace.h"
#include "ams_status_json.h"
#include "kx_toolhead.h"

#include <spdlog/fmt/fmt.h>
#include <spdlog/spdlog.h>

#include <algorithm>

namespace helix {
namespace {

using json = nlohmann::json;

/// Units the ACE driver has in shared mode: every ACE tool reaches the printer
/// through one inlet. 0 for any other layout, which has no toolhead unit.
int shared_mode_ace_units(const json& changer) {
    const auto kinds = changer.value("inlet_kinds", json::array());
    const bool direct = std::find(kinds.begin(), kinds.end(), "direct") != kinds.end();
    const bool ace = std::find(kinds.begin(), kinds.end(), "ace") != kinds.end();
    if (!direct || !ace) {
        return 0;
    }
    const int tools = ams::read_field<int>(changer, "tool_count").value_or(0) -
                      ams::read_field<int>(changer, "ace_tool_offset").value_or(0);
    const int units = tools / helix::ace::kSlotsPerUnit;
    return units > 0 && units <= helix::ace::kMaxUnits ? units : 0;
}

} // namespace

void AmsBackendAce::kx_note_status(const json& status) {
    if (!kx_present_) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    (void)kx::merge_status(kx_snapshot_, status);
}

int AmsBackendAce::kx_direct_slots_locked() const {
    if (shared_mode_ace_units(kx_snapshot_.value(kx::kChanger, json::object())) == 0) {
        return 0;
    }
    const json filament = kx_snapshot_.value(kx::kFilament, json::object());
    return static_cast<int>(filament.value("slots", json::array()).size());
}

bool AmsBackendAce::kx_toolhead_slot_locked(int slot_index) const {
    if (kx_unit_ < 0 || static_cast<size_t>(kx_unit_) >= system_info_.units.size()) {
        return false;
    }
    const AmsUnit& unit = system_info_.units[static_cast<size_t>(kx_unit_)];
    return slot_index >= unit.first_slot_global_index &&
           slot_index < unit.first_slot_global_index + static_cast<int>(unit.slots.size());
}

bool AmsBackendAce::kx_toolhead_slot(int slot_index) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return kx_toolhead_slot_locked(slot_index);
}

std::string AmsBackendAce::change_tool_gcode(int tool) const {
    if (!kx_present_) {
        return "ACE_CHANGE_TOOL TOOL=" + std::to_string(tool);
    }
    // T<n> turns the turret and unloads whatever is loaded, direct or ACE.
    return tool < 0 ? "KX_CHANGE_TOOL TOOL=-1" : fmt::format("T{}", tool);
}

void AmsBackendAce::kx_forget_session_locked() {
    kx_snapshot_ = json::object();
    kx_readings_.clear();
    if (kx_unit_ >= 0 && static_cast<size_t>(kx_unit_) < system_info_.units.size()) {
        clear_seated_slot_stamp_locked();
        system_info_.units.erase(system_info_.units.begin() + kx_unit_);
        kx_unit_ = -1;
        (void)index_units_locked();
        publish_tool_map_locked();
    } else {
        kx_unit_ = -1;
    }
    kx_direct_seated_ = false;
    kx_busy_shown_ = false;
    driver_current_index_ = -1;
}

bool AmsBackendAce::kx_take_status(const json& status) {
    if (!kx_present_) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (!kx::merge_status(kx_snapshot_, status)) {
        return false;
    }
    clear_seated_slot_stamp_locked();
    kx_clear_busy_locked();
    kx_rebuild_unit_locked();
    kx_apply_overlay_locked();
    apply_seated_slot_stamp_locked();
    return true;
}

void AmsBackendAce::kx_rebuild_unit_locked() {
    const json changer = kx_snapshot_.value(kx::kChanger, json::object());
    const json filament = kx_snapshot_.value(kx::kFilament, json::object());
    const json slots = filament.value("slots", json::array());
    const int ace_units = shared_mode_ace_units(changer);
    // The count of ACE units comes from the changer, so the toolhead slots keep
    // their numbers however late a unit reports.
    if (ace_units == 0 || slots.empty()) {
        return;
    }
    AmsUnit& unit = unit_locked(ace_units);
    kx_unit_ = ace_units;
    unit.name = "ACE GEN2";
    unit.connected = true;
    unit.topology = PathTopology::HUB;
    unit.has_hub_sensor = false;
    unit.has_toolhead_sensor = false;
    unit.slots.resize(slots.size());
    (void)index_units_locked();
    for (size_t i = 0; i < slots.size(); ++i) {
        const int index = unit.first_slot_global_index + static_cast<int>(i);
        kx_drop_stale_record_locked(index, slots[i]);
        SlotInfo slot = kx::read_slot(slots[i], lane_id(index));
        slot.slot_index = static_cast<int>(i);
        slot.global_index = index;
        slot.extruder_name = "extruder";
        apply_resolved_lane(slot, index);
        unit.slots[i] = std::move(slot);
    }
    publish_tool_map_locked();
}

void AmsBackendAce::kx_clear_busy_locked() {
    if (kx_busy_shown_ && system_info_.action == AmsAction::SELECTING) {
        system_info_.action = AmsAction::IDLE;
    }
    kx_busy_shown_ = false;
}

void AmsBackendAce::kx_apply_overlay_locked() {
    if (!kx_present_) {
        return;
    }
    const json changer = kx_snapshot_.value(kx::kChanger, json::object());

    // A direct spool at its switch is the loaded one. ACEPRO's record knows
    // nothing of direct tools, so it is asked again once the spool is gone.
    const SlotInfo* direct = nullptr;
    if (kx_unit_ >= 0 && static_cast<size_t>(kx_unit_) < system_info_.units.size()) {
        for (const auto& slot : system_info_.units[static_cast<size_t>(kx_unit_)].slots) {
            if (slot.status == SlotStatus::LOADED) {
                direct = &slot;
            }
        }
    }
    if (direct) {
        kx_direct_seated_ = true;
        seat_loaded_ = true;
        system_info_.current_slot = direct->global_index;
        system_info_.current_tool = direct->mapped_tool;
    } else if (kx_direct_seated_) {
        kx_direct_seated_ = false;
        seat_from_tool_locked(driver_current_index_);
    }

    // busy does not say which way the filament moves.
    const bool busy = ams::read_field<bool>(changer, "busy").value_or(false);
    if (busy && system_info_.action == AmsAction::IDLE) {
        system_info_.action = AmsAction::SELECTING;
        kx_busy_shown_ = true;
    }
    system_info_.operation_detail = kx::spool_check_detail(changer);
}

helix::ams::EditPlan AmsBackendAce::kx_plan_edit_locked(int slot_index,
                                                        const SlotInfo& edited) const {
    helix::ams::EditPlan plan;
    const SlotInfo* slot = system_info_.get_slot_global(slot_index);
    AmsError valid = kx::set_slot_command(slot ? slot->mapped_tool : -1, slot_index, edited,
                                          plan.command);
    if (!valid.success()) {
        plan.refusal = valid;
    }
    // An emptied slot has nothing left to describe.
    plan.record = !edited.material.empty();
    return plan;
}

std::string AmsBackendAce::kx_slot_identity_locked(int slot_index) const {
    const json filament = kx_snapshot_.value(kx::kFilament, json::object());
    const json slots = filament.value("slots", json::array());
    const int i = slot_index - system_info_.units[static_cast<size_t>(kx_unit_)]
                                   .first_slot_global_index;
    return i >= 0 && i < static_cast<int>(slots.size())
               ? kx::spool_identity(slots[static_cast<size_t>(i)])
               : std::string();
}

void AmsBackendAce::kx_drop_stale_record_locked(int slot_index, const json& entry) {
    const bool present = kx::spool_present(entry);
    const std::string identity = kx::spool_identity(entry);
    const auto before = kx_readings_.find(slot_index);
    const bool pulled = before != kx_readings_.end() && before->second.first && !present;
    const bool restated = before != kx_readings_.end() && before->second.second != identity;
    kx_readings_[slot_index] = {present, identity};
    const auto held = overrides_.find(slot_index);
    if (held == overrides_.end() || held->second.fingerprint.empty()) {
        return;
    }
    // Our own edit restates the spool too, as the one its record describes.
    if (pulled || (restated && identity != held->second.fingerprint)) {
        clear_override_locked(slot_index, nullptr, helix::ams::WriteCause::Reading);
    }
}

void AmsBackendAce::kx_drop_restated_records() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (kx_unit_ < 0) {
            return;
        }
        std::vector<int> stale;
        for (const auto& [slot_index, record] : overrides_) {
            // A spool swapped while nothing watched: no frame will tell.
            if (kx_toolhead_slot_locked(slot_index) && !record.fingerprint.empty() &&
                record.fingerprint != kx_slot_identity_locked(slot_index) &&
                !helix::ams::lane_sources(lane_id(slot_index)).pending) {
                stale.push_back(slot_index);
            }
        }
        if (stale.empty()) {
            return;
        }
        for (const int slot_index : stale) {
            clear_override_locked(slot_index, nullptr, helix::ams::WriteCause::Reading);
        }
        kx_rebuild_unit_locked();
    }
    emit_event(EVENT_STATE_CHANGED);
}

std::string AmsBackendAce::with_kx_endless(const std::string& ace_gcode,
                                           const std::string& kx_argument) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!kx_snapshot_.contains(kx::kEndless)) {
        return ace_gcode;
    }
    return ace_gcode + "\nKX_SET_ENDLESS_SPOOL " + kx_argument;
}

// Single-spool eject: [kx_toolchanger] does it for direct inlets only

bool AmsBackendAce::unit_hub_on_toolhead(int unit_index) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return unit_index >= 0 && unit_index == kx_unit_;
}

bool AmsBackendAce::supports_lane_eject() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return kx_unit_ >= 0;
}

std::string AmsBackendAce::eject_unavailable_reason(int slot_index) const {
    if (!supports_lane_eject() || kx_toolhead_slot(slot_index)) {
        return {};
    }
    return lv_tr("Unload retracts ACE filament to its slot");
}

AmsError AmsBackendAce::eject_lane(int slot_index) {
    int tool = -1;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (AmsError refused = ready_for_locked(Need::Idle); !refused.success()) {
            return refused;
        }
        if (!kx_toolhead_slot_locked(slot_index)) {
            return AmsErrorHelper::not_supported("Eject of an ACE slot");
        }
        tool = tool_for_slot_locked(slot_index);
    }
    return execute_gcode(fmt::format("KX_UNLOAD_TOOL TOOL={}", tool));
}

std::string AmsBackendAce::clear_spool_refusal(int slot_index) const {
    if (kx_toolhead_slot(slot_index)) {
        return lv_tr("This filament system keeps its own spool records");
    }
    return AmsSubscriptionBackend::clear_spool_refusal(slot_index);
}

void AmsBackendAce::persist_slot_weight(int slot_index, float remaining_weight_g,
                                        float total_weight_g) {
    if (kx_toolhead_slot(slot_index)) {
        spdlog::debug("[ACE] weight of toolhead slot {} not written", slot_index);
        return;
    }
    AmsSubscriptionBackend::persist_slot_weight(slot_index, remaining_weight_g, total_weight_g);
}

void AmsBackendAce::persist_external_identity_impl(int slot_index,
                                                   const ams::Observation& spoolman) {
    if (kx_toolhead_slot(slot_index)) {
        spdlog::debug("[ACE] Spoolman identity of toolhead slot {} not written", slot_index);
        return;
    }
    AmsSubscriptionBackend::persist_external_identity_impl(slot_index, spoolman);
}

BackendTraits AmsBackendAce::traits() const {
    BackendTraits t = kTraits;
    if (kx_present_) {
        // T<n> unloads the loaded tool, heats and homes by itself.
        t.load_swaps_seated_lane = true;
        t.filament_ops_self_home = true;
        t.supports_auto_heat_on_load = true;
        t.supports_auto_heat_on_unload = true;
        t.supports_force_eject = true;
    }
    return t;
}

} // namespace helix

#endif // HELIX_HAS_ACE
