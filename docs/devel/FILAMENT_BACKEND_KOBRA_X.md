# Kobra X toolhead backend

`AmsBackendKx` (`src/printer/ams_backend_kx.cpp`) serves an Anycubic Kobra X under the
Kobra Klipper fork **without an ACE unit**: four inlets on a turret, direct-fed spools.
With ACE objects present discovery gives the printer to the ACE backend instead, which
does not yet show the direct-fed inlets.

## Detection

A `kx_toolchanger` object, after every MMU and before the Snapmaker and tool-changer
fallbacks (`PrinterDiscovery::register_detected_ams_systems()`).

## Status read

| Object | Used for |
|---|---|
| `kx_filament.slots[]` | one slot per entry: `tool`, `status`, `material`, `color`, `temp`, `loaded`, `fed` |
| `kx_toolchanger` | `busy`, `spool_check` (progress only) |
| `kx_endless_spool` | `enabled`, `match` |

`loaded` is checked against the inlet switch and decides the loaded slot;
`kx_toolchanger.tool` is a record that outlives a hand pull and is not read.

## Commands

| Screen action | G-code |
|---|---|
| Load | `T<n>` |
| Unload | `KX_CHANGE_TOOL TOOL=-1` |
| Eject a slot | `KX_UNLOAD_TOOL TOOL=<n>` |
| Edit a slot | `KX_SET_SLOT T=<n> MATERIAL= COLOR=r,g,b TEMP=`, or `EMPTY=1` |
| Unload All / Check Spools | `KX_UNLOAD_ALL` / `KX_CHECK_SPOOLS` |
| Endless spool | `KX_SET_ENDLESS_SPOOL ENABLE=` / `MATCH=` |

`[kx_filament]` owns the slot records and publishes `lane_data`, so the backend keeps no
record of its own: brand and Spoolman links are not edited here.

## Not covered

Unload All and Check Spools run without a confirmation. The spool check report and the
RFID assign page are not shown; `[kx_rfid]`'s own Klipper prompt is. Not run on hardware.
