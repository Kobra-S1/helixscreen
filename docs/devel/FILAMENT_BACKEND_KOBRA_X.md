# Kobra X toolhead backend

`AmsBackendKx` (`src/printer/ams_backend_kx.cpp`) serves an Anycubic Kobra X under the
Kobra Klipper fork **without an ACE unit**: four inlets on a turret, direct-fed spools.
With ACE objects present discovery gives the printer to the ACE backend instead, which
shows the direct-fed inlets itself (see Beside ACE units). `src/printer/kx_toolhead.cpp`
reads the `kx_*` objects for both.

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

## Beside ACE units

`AmsBackendAce` with a `kx_toolchanger` (`src/printer/ams_backend_ace_kx.cpp`). Every
change goes through the tool changer, which turns the turret: load `T<n>`, unload and
cancel `KX_CHANGE_TOOL TOOL=-1`.

In shared mode (`inlet_kinds` holds both `direct` and `ace`) the direct inlets are one
more unit, "ACE GEN2". It is listed after the ACE units, so a unit's position stays its
ACEPRO instance number, but its slots are numbered first: a slot number is its tool number
(direct T0-T2, ACE from T3). The overview and the home strip draw units in slot-number order.
Its list index is the ACE unit count, `(tool_count - ace_tool_offset) / 4`, and the ACE
numbering skips the direct slots from the first frame, so no number depends on which unit
reports first.

The direct inlets merge inside the toolhead, so this unit's view draws its hub on the head
(`unit_hub_on_toolhead()`); the ACE units keep theirs under the spools.

- A loaded direct spool (`kx_filament.slots[].loaded`) outranks ACEPRO's `current_index`.
- A busy tool changer reads as an operation under way.
- A direct slot is edited with `KX_SET_SLOT`. Its lane record keeps what `[kx_filament]`
  cannot store (brand, product, Spoolman link, weight) and names the spool's material and
  color (`helix_fingerprint`). The record is dropped when the spool is pulled or
  `[kx_filament]` states another material or color.
- The endless spool switch and match mode set ACEPRO's and the toolhead's together.
- Eject, Unload All and Check Spools are offered; eject only for direct slots.

Combo mode (one ACE, a tube per inlet) adds no unit. It gets the tool changer commands.

## Not covered

Unload All and Check Spools run without a confirmation. The spool check report and the
RFID assign page are not shown; `[kx_rfid]`'s own Klipper prompt is. Combo mode draws one
shared path.
