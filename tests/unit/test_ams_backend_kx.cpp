// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Kobra X toolhead without an ACE: [kx_filament] states the slots,
// [kx_toolchanger] changes tools.

#include "test_helpers/registered_backend.h"
#include "ui_test_utils.h"

#include "ams_backend_kx.h"
#include "ams_types.h"
#include "lane_source_store.h"
#include "lvgl_test_fixture.h"
#include "printer_discovery.h"

#include <string>
#include <vector>

#include "../catch_amalgamated.hpp"

using helix::AmsBackendKx;
using helix::AmsType;
using helix::SlotInfo;
using helix::SlotStatus;
using json = nlohmann::json;

namespace {

class KxBackend : public AmsBackendKx {
  public:
    KxBackend() : AmsBackendKx(nullptr, nullptr) {
        running_ = true;
    }
    using AmsBackendKx::handle_status;

    helix::AmsError execute_gcode(const std::string& gcode) override {
        sent.push_back(gcode);
        return helix::AmsErrorHelper::success();
    }
    helix::AmsError execute_gcode(const std::string& gcode,
                                  helix::SharedCallback<void()> on_complete) override {
        sent.push_back(gcode);
        ack = std::move(on_complete);
        return helix::AmsErrorHelper::success();
    }
    helix::AmsError execute_gcode(const std::string& gcode,
                                  helix::SharedCallback<void()> on_complete,
                                  helix::SharedCallback<void(const MoonrakerError&)>,
                                  bool) override {
        return execute_gcode(gcode, std::move(on_complete));
    }

    std::vector<std::string> sent;
    helix::SharedCallback<void()> ack;
};

json slot(int tool, const char* status, const char* material, bool loaded, bool fed = true) {
    return {{"tool", tool},       {"inlet", tool + 1},  {"status", status},
            {"material", material}, {"color", {255, 0, 0}}, {"temp", 200},
            {"loaded", loaded},   {"fed", fed},         {"rfid", false}};
}

json status(int loaded_tool) {
    json unset = slot(2, "empty", "", false);
    unset["color"] = {0, 0, 0};
    return {{"kx_filament",
             {{"slots",
               {slot(0, "ready", "PLA", loaded_tool == 0), slot(1, "ready", "PETG", loaded_tool == 1),
                unset, slot(3, "ready", "TPU", false, false)}},
              {"ace_inlets", json::array()}}},
            {"kx_toolchanger", {{"tool", loaded_tool}, {"busy", false}}},
            {"kx_endless_spool", {{"enabled", false}, {"match", "exact"}}}};
}

struct KxFixture : LVGLTestFixture {
    KxFixture() {
        helix::ams::reset_lane_sources();
    }
    ~KxFixture() override {
        helix::ams::reset_lane_sources();
    }
    KxBackend kx;
};

} // namespace

TEST_CASE("Kobra X toolhead is its own system only without an ACE", "[ams][kx]") {
    helix::PrinterDiscovery alone;
    alone.parse_objects(json::array({"kx_toolchanger", "kx_filament", "extruder"}));
    REQUIRE(alone.detected_ams_systems().size() == 1);
    CHECK(alone.detected_ams_systems()[0].type == AmsType::KOBRA_X);
    CHECK(AmsBackendKx::required_status_objects(alone).contains("kx_filament"));

    helix::PrinterDiscovery with_ace;
    with_ace.parse_objects(json::array({"kx_toolchanger", "ace", "ace_instance_0", "extruder"}));
    REQUIRE(with_ace.detected_ams_systems().size() == 1);
    CHECK(with_ace.detected_ams_systems()[0].type == AmsType::ACE);
}

TEST_CASE_METHOD(KxFixture, "Kobra X slots and the loaded tool follow kx_filament", "[ams][kx]") {
    kx.handle_status(status(1));

    const auto info = kx.get_system_info();
    REQUIRE(info.total_slots == 4);
    CHECK(kx.get_slot_info(0).status == SlotStatus::AVAILABLE);
    CHECK(kx.get_slot_info(0).material == "PLA");
    CHECK(kx.get_slot_info(1).status == SlotStatus::LOADED);
    CHECK(kx.get_slot_info(2).status == SlotStatus::EMPTY);
    CHECK(kx.get_slot_info(3).error);
    CHECK(kx.get_current_slot() == 1);
    CHECK(kx.get_current_tool() == 1);
    CHECK(kx.is_filament_loaded());

    // A later frame carries only what changed.
    kx.handle_status({{"kx_toolchanger", {{"busy", true}}}});
    CHECK(kx.get_current_action() == helix::AmsAction::SELECTING);
    CHECK(kx.get_slot_info(1).material == "PETG");
}

TEST_CASE_METHOD(KxFixture, "Kobra X loads by T number and unloads through the changer",
                 "[ams][kx]") {
    kx.handle_status(status(1));

    REQUIRE(kx.load_filament(0).success());
    CHECK(kx.sent.back() == "T0");
    CHECK(kx.get_current_action() == helix::AmsAction::LOADING);
    kx.ack();
    CHECK(kx.get_current_action() == helix::AmsAction::IDLE);

    REQUIRE(kx.unload_filament(-1).success());
    CHECK(kx.sent.back() == "KX_CHANGE_TOOL TOOL=-1");
    kx.ack();

    REQUIRE(kx.eject_lane(3).success());
    CHECK(kx.sent.back() == "KX_UNLOAD_TOOL TOOL=3");
}

TEST_CASE_METHOD(KxFixture, "Kobra X slot edits go to KX_SET_SLOT", "[ams][kx]") {
    kx.handle_status(status(-1));

    SlotInfo edit = kx.get_slot_info(0);
    edit.material = "PLA Silk";
    edit.color_rgb = 0x00FF10;
    edit.nozzle_temp_min = edit.nozzle_temp_max = edit.nozzle_temp_recommended = 215;
    REQUIRE(kx.apply_user_edit(0, edit).success());
    CHECK(kx.sent.back() == "KX_SET_SLOT T=0 MATERIAL=\"PLA Silk\" COLOR=0,255,16 TEMP=215");

    edit.material.clear();
    REQUIRE(kx.apply_user_edit(0, edit).success());
    CHECK(kx.sent.back() == "KX_SET_SLOT T=0 EMPTY=1");

    CHECK_FALSE(kx.apply_user_edit(9, edit).success());
}

TEST_CASE_METHOD(KxFixture, "Kobra X panel actions send the changer's commands", "[ams][kx]") {
    kx.handle_status(status(-1));

    REQUIRE(kx.execute_device_action("kx_unload_all").success());
    CHECK(kx.sent.back() == "KX_UNLOAD_ALL");
    REQUIRE(kx.execute_device_action("kx_check_spools").success());
    CHECK(kx.sent.back() == "KX_CHECK_SPOOLS");
    REQUIRE(kx.execute_device_action("kx_endless_match", std::string("material")).success());
    CHECK(kx.sent.back() == "KX_SET_ENDLESS_SPOOL MATCH=material");
    REQUIRE(kx.set_endless_spool_enabled(true).success());
    CHECK(kx.sent.back() == "KX_SET_ENDLESS_SPOOL ENABLE=1");
}

TEST_CASE_METHOD(KxFixture, "A Kobra X edit waits only for what kx_filament states back",
                 "[ams][kx]") {
    helix::test::RegisteredBackend<KxBackend> registered;
    KxBackend& kx = *registered;
    kx.handle_status(status(-1));
    const SlotInfo before = kx.get_slot_info(0);
    SlotInfo edit = before;
    edit.brand = "Generic";
    edit.product_name = "PLA";
    edit.color_rgb = 0x102030;
    REQUIRE(kx.commit_user_edit(0, before, edit).success());
    REQUIRE(helix::ams::lane_sources(kx.lane_id(0)).pending.has_value());

    json frame = status(-1);
    frame["kx_filament"]["slots"][0]["color"] = {16, 32, 48};
    kx.handle_status(frame);

    CHECK_FALSE(helix::ams::lane_sources(kx.lane_id(0)).pending.has_value());
}
