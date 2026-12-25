// SPDX-License-Identifier: GPL-3.0-or-later
//
// The ACEPRO driver writes lane_data itself, numbering lanes by tool, so
// HelixScreen keeps its own lane records in a private namespace, by slot.

#include "../test_helpers/mock_printer.h"
#include "ams_backend_ace.h"
#include "ams_types.h"
#include "core/update_queue.h"
#include "fake_moonraker_client.h"
#include "lane_source_store.h"
#include "lvgl_test_fixture.h"
#include "printer_discovery.h"
#include "test_helpers/ace_backend_test_helper.h"
#include "test_helpers/ace_test_access.h"
#include "test_helpers/backend_user_edit.h"
#include "test_helpers/registered_backend.h"

#include <string>

#include "../catch_amalgamated.hpp"

using helix::SlotInfo;
using namespace ace_fixtures;

namespace {

constexpr const char* kPrivate = "helix-screen-ace-overrides";

// Two ACEPRO units behind three direct-fed inlets: unit N's slot i is tool 3 + 4N + i.
struct AceproRecords : LVGLTestFixture {
    MockPrinter printer;
    helix::test::FakeMoonrakerClient client;
    helix::test::RegisteredBackend<AmsBackendAceTestHelper> registered{&printer.api, &client};
    AmsBackendAceTestHelper& ace = *registered;

    AceproRecords() {
        helix::ams::reset_lane_sources();
    }
    ~AceproRecords() override {
        helix::ams::reset_lane_sources();
    }

    void seed(const char* ns, const char* key, const json& record) {
        printer.client.mock_db_set(ns, key, record);
    }
    json stored(const char* ns, const char* key) {
        return printer.client.mock_db_get(ns, key);
    }

    void start() {
        helix::PrinterDiscovery hw;
        hw.parse_objects(json::array({"ace", "ace_instance_0", "ace_instance_1", "extruder"}));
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
        REQUIRE_FALSE(client.rpc_calls.empty());
        auto call = client.rpc_calls.back();
        REQUIRE(call.method == "printer.objects.query");
        call.success_cb(response);
        helix::ui::UpdateQueue::instance().drain_until_empty();
    }
};

SlotInfo polymaker_spool() {
    SlotInfo edit;
    edit.brand = "Polymaker";
    edit.material = "PLA";
    edit.color_rgb = 0xFF5500;
    edit.spoolman_id = 42;
    return edit;
}

} // namespace

TEST_CASE_METHOD(AceproRecords, "ACEPRO edit is stored privately and leaves the driver's lane_data",
                 "[ams][ace][acepro][filament_slot_override]") {
    // The driver's record for tool 4, which is unit 0 slot 1.
    const json driver{{"lane", "4"}, {"material", "PETG"}, {"vendor", "Anycubic"}};
    seed("lane_data", "lane5", driver);
    start();
    // Its "lane" number is a tool, so it names no slot here.
    CHECK(ace.get_slot_info(4).brand.empty());

    REQUIRE(helix::test::apply_edit(ace, 4, polymaker_spool()).success());
    REQUIRE(ace.pending_ack);
    ace.pending_ack();
    helix::ui::UpdateQueue::instance().drain_until_empty();

    CHECK(stored("lane_data", "lane5") == driver);
    const json mine = stored(kPrivate, "lane5");
    REQUIRE_FALSE(mine.is_null());
    CHECK(mine["vendor_name"] == "Polymaker");
    CHECK(mine["spool_id"] == 42);
}
