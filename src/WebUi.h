// Hearthhub - one key for all of evodube's menus in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// The launcher as an HTML page drawn by Magelight UI (an optional SKSE plugin, Data\SKSE\Plugins\Magelight.dll), in the
// Dear Diary look: Data\Magelight\Hearthhub\views\launcher\index.html. It gets the joined mods as JSON (hhState) and
// answers with the one picked. Without Magelight, the launcher is drawn with ImGui instead (Launcher.cpp).
namespace WebUi
{
	void Startup();    // kDataLoaded: finds Magelight, makes the page (hidden until wanted)
	bool Available();  // Magelight is there and the page loaded
	bool IsOpen();     // open, or opening
	void Open();       // main thread
	void Close();
}
