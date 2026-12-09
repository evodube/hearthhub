// Hearthhub - one key for all of evodube's menus in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

#include "HearthhubAPI.h"

// The mods that joined (HearthhubAPI::RegisterEntry), and what the launcher does with them.
namespace Registry
{
	struct Entry
	{
		std::string   id, modName, label, description, nativeKey;
		std::int32_t  order = 0;
		std::uint32_t flags = 0;
		std::uint32_t accent = 0;
		bool          managed = true;  // in the launcher, its own key off
	};

	// A row of the launcher's first page: a mod, with its entries in the launcher (one: picking the row opens it).
	struct Mod
	{
		std::string        name;
		std::uint32_t      accent = 0;
		std::vector<Entry> entries;
	};

	const HearthhubAPI::InterfaceV1* Interface();

	std::vector<Entry> All();       // every entry, managed or not (the settings page), by mod then order
	std::vector<Mod>   Launcher();  // the managed ones, grouped by mod (alphabetical)
	std::size_t        Count();

	void SetManaged(const std::string& a_id, bool a_on);  // saved to the ini; tells the mod (own key on / off)

	// main thread
	bool Open(const std::string& a_id);  // false: the mod said not now (it's told to the player)
	bool AnyOpen();                      // a managed entry's menu is open
	void CloseOpen();                    // close the managed entries' open menus
}
