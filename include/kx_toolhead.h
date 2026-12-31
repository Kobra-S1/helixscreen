// Copyright (C) 2026 356C LLC
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ams_error.h"
#include "ams_types.h"
#include "lane_source_store.h"

#include <string>

#include "hv/json.hpp"

/// What the Kobra Klipper fork's `[kx_filament]` and `[kx_toolchanger]` state,
/// read once for both backends that show the toolhead: AmsBackendKx (no ACE)
/// and AmsBackendAce (direct inlets beside ACE units).
namespace helix::kx {

inline constexpr const char* kFilament = "kx_filament";
inline constexpr const char* kChanger = "kx_toolchanger";
inline constexpr const char* kEndless = "kx_endless_spool";
inline constexpr const char* kObjects[] = {kFilament, kChanger, kEndless};

/// Fold the kx_* objects of one status frame into @p snapshot, which keeps the
/// fields an update leaves out. @return true when the frame carried any.
bool merge_status(nlohmann::json& snapshot, const nlohmann::json& status);

/// One `kx_filament.slots` entry as a slot, its readings filed on @p lane.
/// The caller numbers it and lays the resolved lane over it.
SlotInfo read_slot(const nlohmann::json& entry, ams::LaneId lane);

/// The KX_SET_SLOT command writing @p info to tool @p tool into @p gcode, or
/// why [kx_filament] would refuse it.
AmsError set_slot_command(int tool, int slot_index, const SlotInfo& info, std::string& gcode);

/// What tells one spool from another in [kx_filament]'s words: material and
/// color. Empty for a slot with no material.
std::string spool_identity(const std::string& material, uint32_t rgb);
std::string spool_identity(const nlohmann::json& entry);
/// Whether a `kx_filament.slots` entry has a spool at the inlet.
bool spool_present(const nlohmann::json& entry);

/// Let the edit pending on @p lane wait only for what [kx_filament] states back,
/// material and color. It stores no brand, product or spool link.
void await_stated_only(ams::LaneId lane);

/// "Checking T<n>" while a spool check runs, else empty.
std::string spool_check_detail(const nlohmann::json& changer);

} // namespace helix::kx
