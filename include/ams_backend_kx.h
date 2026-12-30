// Copyright (C) 2026 356C LLC
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ams_subscription_backend.h"

#include <string>
#include <vector>

namespace helix {

/// The Anycubic Kobra X toolhead under the Kobra Klipper fork: a turret of
/// four inlets, its direct-fed spools kept by `[kx_filament]` and its changes
/// run by `[kx_toolchanger]`. This backend serves a printer with no ACE unit;
/// with one, discovery gives the printer to the ACE backend.
///
/// `[kx_filament]` owns the slot records and writes `lane_data`, so nothing
/// here keeps a record of its own.
class AmsBackendKx : public AmsSubscriptionBackend {
  public:
    AmsBackendKx(IMoonrakerAPI* api, helix::IMoonrakerClient* client);
    ~AmsBackendKx() override = default;

    [[nodiscard]] static nlohmann::json required_status_objects(const helix::PrinterDiscovery& hw);

    [[nodiscard]] AmsType get_type() const override {
        return AmsType::KOBRA_X;
    }
    [[nodiscard]] AmsSystemInfo get_system_info() const override;
    [[nodiscard]] bool stores_multi_color() const override {
        return false;
    }

    /// The four inlets meet in one nozzle.
    [[nodiscard]] PathTopology get_topology() const override {
        return PathTopology::HUB;
    }
    [[nodiscard]] PathSegment get_filament_segment() const override;
    [[nodiscard]] PathSegment get_slot_filament_segment(int slot_index) const override;
    [[nodiscard]] PathSegment infer_error_segment() const override;

    /// Constant capability answers; see BackendTraits.
    static constexpr BackendTraits kTraits = [] {
        BackendTraits t;
        t.supports_reset = false;
        // KX_UNLOAD_TOOL reaches a filament the toolhead has no record of.
        t.supports_force_eject = true;
        // T<n> unloads the loaded tool, heats and homes by itself.
        t.load_swaps_seated_lane = true;
        t.filament_ops_self_home = true;
        t.supports_auto_heat_on_load = true;
        t.supports_auto_heat_on_unload = true;
        return t;
    }();
    [[nodiscard]] BackendTraits traits() const override {
        return kTraits;
    }

    AmsError apply_user_edit(int slot_index, const SlotInfo& info) override;
    void clear_slot_override(int slot_index) override;
    [[nodiscard]] std::string clear_spool_refusal(int slot_index) const override;
    [[nodiscard]] AmsError can_set_tool_mapping(int tool_number, int slot_index) const override;

    [[nodiscard]] bool supports_lane_eject() const override {
        return true;
    }
    AmsError eject_lane(int slot_index) override;

    AmsError recover() override;
    AmsError reset() override;
    [[nodiscard]] bool reset_available() const override {
        return false;
    }
    [[nodiscard]] bool recover_available() const override {
        return false;
    }

    AmsError enable_bypass() override;
    AmsError disable_bypass() override;
    [[nodiscard]] bool is_bypass_active() const override {
        return false;
    }

    [[nodiscard]] helix::printer::EndlessSpoolCapabilities
    get_endless_spool_capabilities() const override;
    [[nodiscard]] std::vector<helix::printer::DeviceSection> get_device_sections() const override;
    [[nodiscard]] std::vector<helix::printer::DeviceAction> get_device_actions() const override;

  protected:
    AmsError do_load_filament(int slot_index) override;
    AmsError do_unload_filament(int slot_index) override;
    AmsError do_select_slot(int slot_index) override;
    AmsError do_change_tool(int tool_number) override;
    AmsError do_cancel() override;
    AmsError do_execute_device_action(const std::string& action_id, const std::any& value) override;
    AmsError apply_endless_spool_enabled(bool enabled) override;

    void handle_status(const nlohmann::json& status) override;
    const char* backend_log_tag() const override {
        return "[AMS KobraX]";
    }
    SlotInfo* cached_slot_locked(int slot_index) override {
        return system_info_.get_slot_global(slot_index);
    }
    void persist_slot_weight(int slot_index, float remaining_weight_g,
                             float total_weight_g) override;
    void persist_external_identity_impl(int slot_index,
                                        const helix::ams::Observation& spoolman) override;

  private:
    /// Rebuild system_info_ from snapshot_. Caller holds mutex_.
    void rebuild_locked();
    /// The printer tool of @p slot_index, or -1. Caller holds mutex_.
    [[nodiscard]] int tool_of_locked(int slot_index) const;
    /// Send @p gcode for an operation shown as @p action until it ends.
    AmsError run_operation(const std::string& gcode, AmsAction action);

    /// The kx_* objects so far: an update carries only the changed fields.
    nlohmann::json snapshot_;
    /// The operation this screen sent and Klipper has not acknowledged.
    AmsAction own_op_ = AmsAction::IDLE;
};

} // namespace helix
