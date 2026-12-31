// SPDX-License-Identifier: GPL-3.0-or-later
//
// Kobra X shared mode: inlets 1-3 are direct-fed T0-T2 ([kx_filament]), inlet 4
// takes every ACE slot (ACEPRO), and [kx_toolchanger] changes all of them. The
// direct inlets show as one more unit, numbered before the ACE slots so that a
// slot's number is its tool's.

#include "ui_ams_detail.h"
#include "ui_filament_path_canvas.h"
#include "ui_unit_art.h"

#include "../test_helpers/mock_printer.h"
#include "ams_backend_ace.h"
#include "ams_types.h"
#include "ams_unit_shell.h"
#include "core/update_queue.h"
#include "fake_moonraker_client.h"
#include "lane_source_store.h"
#include "lvgl_test_fixture.h"
#include "printer_detector.h"
#include "printer_discovery.h"
#include "src/ui/filament/ui_filament_path_internal.h"
#include "test_helpers/ace_test_access.h"
#include "test_helpers/ace_backend_test_helper.h"
#include "test_helpers/backend_user_edit.h"
#include "test_helpers/registered_backend.h"
#include "ui/ams_drawing_utils.h"

#include <string>

#include "../catch_amalgamated.hpp"

using helix::SlotInfo;
using helix::SlotStatus;
using namespace ace_fixtures;

namespace {

constexpr int kToolheadUnit = 2; // listed after two ACE units
constexpr int kFirstDirect = 0;  // numbered before them, as T0-T2
constexpr int kFirstAce = 3;     // the ACE slots are T3 and up

json direct_slot(int tool, const char* material, bool loaded) {
    return {{"tool", tool},         {"inlet", tool + 1},    {"status", "ready"},
            {"material", material}, {"color", {0, 255, 0}}, {"temp", 200},
            {"loaded", loaded},     {"fed", true},          {"rfid", false}};
}

json kx_filament(int loaded_tool) {
    return {{"slots",
             {direct_slot(0, "PLA", loaded_tool == 0), direct_slot(1, "PETG", loaded_tool == 1),
              direct_slot(2, "TPU", loaded_tool == 2)}},
            {"ace_inlets", json::array()}};
}

json kx_changer(int loaded_tool) {
    return {{"tool", loaded_tool},
            {"tool_count", 11},
            {"ace_tool_offset", 3},
            {"inlet_kinds", {"direct", "direct", "direct", "ace"}},
            {"busy", false}};
}

struct SharedMode : LVGLTestFixture {
    MockPrinter printer;
    helix::test::FakeMoonrakerClient client;
    helix::test::RegisteredBackend<AmsBackendAceTestHelper> registered{&printer.api, &client};
    AmsBackendAceTestHelper& ace = *registered;

    SharedMode() {
        helix::ams::reset_lane_sources();
    }
    ~SharedMode() override {
        helix::ams::reset_lane_sources();
    }

    void start(bool with_toolchanger = true) {
        helix::PrinterDiscovery hw;
        json objects = {"ace", "ace_instance_0", "ace_instance_1", "extruder"};
        if (with_toolchanger) {
            objects.push_back("kx_toolchanger");
            objects.push_back("kx_filament");
            objects.push_back("kx_endless_spool");
        }
        hw.parse_objects(objects);
        ace.set_discovery(hw);
        REQUIRE(ace.start().success());
        helix::ui::UpdateQueue::instance().drain_until_empty();

        json response = make_acepro_objects_query_response(-1);
        json& status = response["result"]["status"];
        status["ace"]["ace_instances"] = 2;
        status["ace_instance_1"] = make_acepro_second_unit_object();
        for (int unit = 0; unit < 2; ++unit) {
            for (int i = 0; i < 4; ++i) {
                status["ace_instance_" + std::to_string(unit)]["slots"][static_cast<size_t>(i)]
                      ["tool"] = 3 + 4 * unit + i;
            }
        }
        if (with_toolchanger) {
            status["kx_toolchanger"] = kx_changer(-1);
            status["kx_filament"] = kx_filament(-1);
            status["kx_endless_spool"] = {{"enabled", false}, {"match", "exact"}};
        }
        REQUIRE_FALSE(client.rpc_calls.empty());
        auto call = client.rpc_calls.back();
        REQUIRE(call.method == "printer.objects.query");
        REQUIRE(call.params["objects"].contains("kx_toolchanger") == with_toolchanger);
        call.success_cb(response);
        helix::ui::UpdateQueue::instance().drain_until_empty();
    }

    void update(const json& status) {
        ace.test_handle_status_update({{"params", json::array({status, 0.0})}});
        helix::ui::UpdateQueue::instance().drain_until_empty();
    }

    void direct_loaded(int tool) {
        update({{"kx_filament", kx_filament(tool)}, {"kx_toolchanger", {{"tool", tool}}}});
    }

    std::string sent() {
        REQUIRE_FALSE(ace.captured_gcodes.empty());
        return ace.captured_gcodes.back();
    }
};

} // namespace

TEST_CASE_METHOD(SharedMode, "Kobra X direct inlets are a unit numbered before the ACE slots",
                 "[ams][ace][kx]") {
    start();
    const auto info = ace.get_system_info();
    REQUIRE(info.units.size() == 3);
    CHECK(info.total_slots == 11);
    const auto& toolhead = info.units[kToolheadUnit];
    CHECK(toolhead.name == "ACE GEN2");
    CHECK_FALSE(toolhead.absent);
    CHECK(toolhead.first_slot_global_index == kFirstDirect);
    REQUIRE(toolhead.slots.size() == 3);
    CHECK(toolhead.slots[1].material == "PETG");
    CHECK(toolhead.slots[1].mapped_tool == 1);
    CHECK(info.units[0].first_slot_global_index == kFirstAce);
    CHECK(info.units[1].first_slot_global_index == kFirstAce + 4);
    REQUIRE(info.tool_to_slot_map.size() == 11);
    for (int tool = 0; tool < 11; ++tool) {
        CHECK(info.tool_to_slot_map[static_cast<size_t>(tool)] == tool);
        REQUIRE(info.get_slot_global(tool) != nullptr);
        CHECK(info.get_slot_global(tool)->mapped_tool == tool);
    }
    // The overview's cards and pages: the toolhead first.
    CHECK(ams_draw::compute_system_tool_layout(info, &ace).display_order ==
          std::vector<int>{kToolheadUnit, 0, 1});
    // The ACE slots are filed under their final numbers from the first frame.
    CHECK(helix::ams::lane_sources(ace.lane_id(kFirstAce + 7)).sensed.has_value());
    CHECK_FALSE(ace.get_dryer_info(kToolheadUnit).supported);

    helix::PrinterDiscovery hw;
    hw.parse_objects(json::array({"ace", "ace_instance_0", "kx_toolchanger", "kx_filament"}));
    CHECK(AmsBackendAce::required_status_objects(hw).contains("kx_filament"));
}

TEST_CASE_METHOD(SharedMode, "Without a tool changer the ACE system has no extra unit",
                 "[ams][ace][kx]") {
    start(false);
    CHECK(ace.get_system_info().units.size() == 2);
    REQUIRE(ace.load_filament(1).success());
    CHECK(sent() == "ACE_CHANGE_TOOL TOOL=4");
}

TEST_CASE_METHOD(SharedMode, "Every Kobra X change goes through the tool changer",
                 "[ams][ace][kx]") {
    start();
    SECTION("direct slot") {
        REQUIRE(ace.load_filament(kFirstDirect + 2).success());
        CHECK(sent() == "T2");
    }
    SECTION("ACE slot on the second unit") {
        REQUIRE(ace.load_filament(kFirstAce + 5).success());
        CHECK(sent() == "T8");
    }
    SECTION("unload") {
        direct_loaded(1);
        REQUIRE(ace.unload_filament(kFirstDirect + 1).success());
        CHECK(sent() == "KX_CHANGE_TOOL TOOL=-1");
    }
    SECTION("cancel") {
        REQUIRE(ace.load_filament(kFirstAce).success());
        const std::string load = sent();
        // Not offered, as on any ACE: an unload queued behind the change would undo it.
        CHECK_FALSE(ace.cancel().success());
        CHECK(sent() == load);
    }
}

TEST_CASE_METHOD(SharedMode, "A loaded direct spool outranks ACEPRO's empty record",
                 "[ams][ace][kx]") {
    start();
    direct_loaded(1);
    // ACEPRO knows nothing of direct tools and restates "nothing loaded".
    update({{"ace", {{"current_index", -1}}}});
    CHECK(ace.get_current_slot() == kFirstDirect + 1);
    CHECK(ace.get_current_tool() == 1);
    CHECK(ace.is_filament_loaded());
    CHECK(ace.get_slot_info(kFirstDirect + 1).status == SlotStatus::LOADED);

    direct_loaded(-1);
    CHECK_FALSE(ace.is_filament_loaded());
    CHECK(ace.get_current_slot() == -1);
    CHECK(ace.get_slot_info(kFirstDirect + 1).status == SlotStatus::AVAILABLE);
}

TEST_CASE_METHOD(SharedMode, "An acknowledged Kobra X load states no seat", "[ams][ace][kx]") {
    start();
    REQUIRE(ace.load_filament(kFirstDirect).success());
    REQUIRE(ace.pending_ack);
    ace.pending_ack();
    helix::ui::UpdateQueue::instance().drain_until_empty();
    CHECK_FALSE(ace.is_filament_loaded());
    CHECK(ace.get_current_action() == helix::AmsAction::IDLE);
}

TEST_CASE_METHOD(SharedMode, "A direct slot edit goes to kx_filament, an ACE one to ACEPRO",
                 "[ams][ace][kx]") {
    start();
    SlotInfo edit;
    edit.material = "ASA";
    edit.color_rgb = 0x102030;
    edit.nozzle_temp_recommended = 250;
    edit.nozzle_temp_min = 250;
    edit.nozzle_temp_max = 250;
    REQUIRE(helix::test::apply_edit(ace, kFirstDirect + 2, edit).success());
    CHECK(sent() == "KX_SET_SLOT T=2 MATERIAL=\"ASA\" COLOR=16,32,48 TEMP=250");

    REQUIRE(helix::test::apply_edit(ace, kFirstAce + 4, edit).success());
    CHECK(sent().rfind("ACE_SET_SLOT INSTANCE=1 INDEX=0", 0) == 0);
}

TEST_CASE_METHOD(SharedMode, "One endless spool switch sets ACEPRO's and the toolhead's",
                 "[ams][ace][kx]") {
    start();
    update({{"ace", {{"endless_spool_enabled", false}, {"endless_spool_match_mode", "exact"}}}});
    REQUIRE(ace.set_endless_spool_enabled(true).success());
    CHECK(sent() == "ACE_ENABLE_ENDLESS_SPOOL\nKX_SET_ENDLESS_SPOOL ENABLE=1");
    REQUIRE(ace.execute_device_action("ace_endless_spool_mode", std::string("material")).success());
    CHECK(sent() == "ACE_SET_ENDLESS_SPOOL_MODE MODE=material\n"
                    "KX_SET_ENDLESS_SPOOL MATCH=material");
}

TEST_CASE_METHOD(SharedMode, "A later unit frame leaves the toolhead unit alone",
                 "[ams][ace][kx]") {
    start();
    update({{"ace_instance_1", make_acepro_second_unit_object()}});
    const auto info = ace.get_system_info();
    REQUIRE(info.units.size() == 3);
    CHECK_FALSE(info.units[kToolheadUnit].absent);
    CHECK(info.units[kToolheadUnit].slots.size() == 3);
}

TEST_CASE_METHOD(SharedMode, "A busy tool changer reads as an operation under way",
                 "[ams][ace][kx]") {
    start();
    update({{"kx_toolchanger", {{"busy", true}}}});
    CHECK(ace.get_current_action() == helix::AmsAction::SELECTING);
    update({{"ace_instance_0", {{"status", "ready"}}}});
    CHECK(ace.get_current_action() == helix::AmsAction::SELECTING);
    update({{"kx_toolchanger", {{"busy", false}}}});
    CHECK(ace.get_current_action() == helix::AmsAction::IDLE);
}

TEST_CASE_METHOD(SharedMode, "Eject and the toolhead buttons reach the tool changer",
                 "[ams][ace][kx]") {
    start();
    CHECK(ace.supports_lane_eject());
    CHECK(ace.eject_unavailable_reason(kFirstDirect).empty());
    CHECK_FALSE(ace.eject_unavailable_reason(kFirstAce).empty());
    CHECK_FALSE(ace.clear_spool_refusal(kFirstDirect).empty());

    REQUIRE(ace.eject_lane(kFirstDirect + 1).success());
    CHECK(sent() == "KX_UNLOAD_TOOL TOOL=1");
    CHECK_FALSE(ace.eject_lane(kFirstAce).success());

    REQUIRE(ace.execute_device_action("kx_unload_all").success());
    CHECK(sent() == "KX_UNLOAD_ALL");
    REQUIRE(ace.execute_device_action("kx_check_spools").success());
    CHECK(sent() == "KX_CHECK_SPOOLS");
}

TEST_CASE_METHOD(SharedMode, "Kobra X direct spools are drawn on the machine's holder",
                 "[ams][ace][kx][unit-art]") {
    start();
    const auto info = ace.get_system_info();
    const auto drawing = [](const helix::AmsSystemInfo& system, int unit) {
        const auto* shell = helix::ui::tray::unit_shell_for(system, unit, false, {});
        REQUIRE(shell != nullptr);
        CHECK(helix::ui::tray::unit_shell_has_art_for(*shell, system.units[unit].slot_count));
        return std::string(shell->id);
    };
    CHECK(drawing(info, 0) == "ace_pro");
    CHECK(drawing(info, kToolheadUnit) == "kx_holder");

    // Four spools and no ACE is the Kobra X backend's own system.
    helix::AmsSystemInfo direct = info;
    direct.type = helix::AmsType::KOBRA_X;
    direct.units = {info.units[kToolheadUnit]};
    direct.units[0].slots.resize(4);
    direct.units[0].slot_count = 4;
    CHECK(drawing(direct, 0) == "kx_holder");

    CHECK(PrinterDetector::get_toolhead_style("Anycubic Kobra X") == "anycubic_kobra_x");
}

TEST_CASE_METHOD(SharedMode, "An empty Kobra X holder draws no spool, an empty ACE bay its reel",
                 "[ams][ace][kx][unit-art]") {
    start();
    helix::ui::register_unit_art_widget();
    lv_obj_t* art = helix::ui::unit_art_create(test_screen(), helix::ui::UnitArtTier::Full);
    lv_obj_set_size(art, 320, 270);
    auto info = ace.get_system_info();
    const auto reel_shown = [&](int unit) {
        helix::ui::unit_art_set_unit(art, info, unit);
        helix::ui::UpdateQueue::instance().drain_until_empty();
        lv_obj_t* reel = lv_obj_find_by_name(art, "lane0_body");
        REQUIRE(reel != nullptr);
        return !lv_obj_has_flag(reel, LV_OBJ_FLAG_HIDDEN);
    };
    const auto empty = [&](int slot) {
        *info.get_slot_global(slot) = SlotInfo{};
        info.get_slot_global(slot)->status = SlotStatus::EMPTY;
    };

    CHECK(reel_shown(kToolheadUnit));
    empty(kFirstDirect);
    CHECK_FALSE(reel_shown(kToolheadUnit));

    empty(kFirstAce);
    CHECK(reel_shown(0));
    lv_obj_delete(art);
}

TEST_CASE_METHOD(SharedMode, "Only the Kobra X direct inlets merge on the toolhead",
                 "[ams][ace][kx]") {
    start();
    CHECK(ace.unit_hub_on_toolhead(kToolheadUnit));
    CHECK_FALSE(ace.unit_hub_on_toolhead(0));
    CHECK_FALSE(ace.unit_hub_on_toolhead(1));
    CHECK_FALSE(ace.unit_hub_on_toolhead(-1));

    lv_obj_t* canvas = ui_filament_path_canvas_create(test_screen());
    for (int unit : {kToolheadUnit, 0}) {
        CAPTURE(unit);
        ams_detail_setup_path_canvas(canvas, nullptr, unit);
        CHECK(helix::ui::fpath::get_data(canvas)->hub_on_toolhead == (unit == kToolheadUnit));
    }
}

namespace {

// The toolhead slot the record tests edit, and its lane_data key.
constexpr int kRecorded = kFirstDirect + 2;
constexpr const char* kRecordKey = "lane3";

struct SharedModeRecords : SharedMode {
    SharedModeRecords() {
        start();
        // [kx_filament] publishes lane_data here, so the records are private.
        const json settings = {
            {"ace", {{"moonraker_lane_sync_enabled", false}}},
            {"kx_filament",
             {{"moonraker_lane_sync", true}, {"moonraker_namespace", "lane_data"}}}};
        for (auto& call : std::vector(client.rpc_calls)) {
            if (call.method == "printer.objects.query" &&
                call.params["objects"].contains("configfile")) {
                call.success_cb(
                    {{"result", {{"status", {{"configfile", {{"settings", settings}}}}}}}});
            }
        }
        settle();
        REQUIRE(ace.lane_records_ready());
    }

    void settle() {
        helix::ui::UpdateQueue::instance().drain_until_empty();
        helix::AceTestAccess::poll_lane_records(ace);
        helix::ui::UpdateQueue::instance().drain_until_empty();
    }

    /// Slot 2 as [kx_filament] states it.
    void states(const char* status, const char* material, const json& color) {
        json filament = kx_filament(-1);
        filament["slots"][2].update(
            {{"status", status}, {"material", material}, {"color", color}});
        update({{"kx_filament", filament}});
        settle();
    }

    json record() {
        return printer.client.mock_db_get(AmsBackendAce::kOverrideNamespace, kRecordKey);
    }

    void save_branded_spool() {
        const SlotInfo before = ace.get_slot_info(kRecorded);
        SlotInfo edit = before;
        edit.brand = "Polymaker";
        edit.material = "PLA";
        edit.color_rgb = 0x102030;
        REQUIRE(ace.commit_user_edit(kRecorded, before, edit).success());
        settle();
        states("ready", "PLA", {16, 32, 48});
        REQUIRE_FALSE(record().is_null());
    }
};

} // namespace

TEST_CASE_METHOD(SharedModeRecords, "A toolhead slot keeps what kx_filament cannot store",
                 "[ams][ace][kx]") {
    save_branded_spool();

    CHECK(sent().rfind("KX_SET_SLOT T=2 MATERIAL=\"PLA\" COLOR=16,32,48", 0) == 0);
    CHECK(ace.get_slot_info(kRecorded).brand == "Polymaker");
    REQUIRE_FALSE(record().is_null());
    CHECK(record()["helix_fingerprint"] == "PLA|102030");
    CHECK_FALSE(helix::ams::lane_sources(ace.lane_id(kRecorded)).pending.has_value());
}

TEST_CASE_METHOD(SharedModeRecords, "A toolhead record goes with its spool", "[ams][ace][kx]") {
    save_branded_spool();
    SECTION("the spool is pulled out") {
        states("empty", "PLA", {16, 32, 48});
    }
    SECTION("another client states another spool") {
        states("ready", "PETG", {16, 32, 48});
    }

    CHECK(ace.get_slot_info(kRecorded).brand.empty());
    CHECK(record().is_null());
}

TEST_CASE_METHOD(SharedModeRecords, "A record of a spool swapped unwatched is dropped",
                 "[ams][ace][kx]") {
    save_branded_spool();
    json other = record();
    other["helix_fingerprint"] = "PETG|000000";
    printer.client.mock_db_set(AmsBackendAce::kOverrideNamespace, kRecordKey, other);
    settle();

    CHECK(ace.get_slot_info(kRecorded).brand.empty());
    CHECK(record().is_null());
}
