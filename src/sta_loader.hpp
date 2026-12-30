// license:BSD-3-Clause
// copyright-holders:leoric
#pragma once

#include <string>

#include "pgm2_bus.hpp"
#include "rom_loader.hpp"

namespace pgm2 {

// Imports a MAME 0.264 orleg2_104cn .sta savestate into Pgm2MachineState.
// Ensures roms.mainrom_decrypted is populated (thread-safely, once per RomSet).
void load_mame_sta(const std::string& sta_path, RomSet& roms, Pgm2MachineState& out);

// Saves a compact native binary snapshot (.pgm2snap) of Pgm2MachineState.
void save_native_snapshot(const std::string& snap_path, const Pgm2MachineState& state);

// Loads a native binary snapshot (.pgm2snap) into Pgm2MachineState and ensures ROM decryption.
void load_native_snapshot(const std::string& snap_path, RomSet& roms, Pgm2MachineState& out);

}  // namespace pgm2
