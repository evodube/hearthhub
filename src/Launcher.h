// Hearthhub - one key for all of evodube's menus in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

struct IDXGISwapChain;

// The launcher: one key (or controller combo) brings up a small list of the mods that joined; pick one and its menu
// opens. Drawn with ImGui over the game (Present); input through the game's own input dispatch, which gets nothing
// while the launcher is up.
namespace Launcher
{
	bool InstallInput();                      // kDataLoaded
	void OnPresent(IDXGISwapChain* a_sc);     // render: inside Present (or the game's end of frame)
	void OnGameLoaded();                      // kPostLoadGame / kNewGame
	bool IsOpen();
	void OpenWhenPlaying();                   // from SKSE Menu Framework's page: opens once that menu is closed
	int  SehFilter(EXCEPTION_POINTERS* a_info, const char* a_where);
}
