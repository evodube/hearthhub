// Hearthhub - one key for all of evodube's menus in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// Hearthhub.ini (Data\SKSE\Plugins): the launcher's key, its look, and which mods are in it.
namespace Config
{
	struct Values
	{
		int         hotkey = 0x3D;          // DirectInput scan code: F3 (0 = no key)
		std::string padHotkey = "LB+Up";    // controller: hold LB, press D-pad Up ("" = none)
		float       uiScale = 1.0f;         // 0.6 - 2.0
		bool        rememberLast = true;    // the launcher opens on the entry picked last
		bool        logInput = false;       // [Debug] every key the launcher sees, in Hearthhub.log
	};

	void          Load();  // plugin load
	const Values& Get();
	Values&       Edit();  // then Save()
	void          Save();

	// [Mods] <id>=1|0: in the launcher (own key off) or not. Unknown ids are in it.
	bool Managed(const std::string& a_id);
	void SetManaged(const std::string& a_id, bool a_on);
	// [State] Last: the entry picked last
	std::string Last();
	void        SetLast(const std::string& a_id);

	// keys
	const char* KeyName(int a_scan);  // "F3", "Unbound", ...
	void        ResetKeyPoll();       // before PollKeyPress: keys already held don't count
	int         PollKeyPress();       // a key pressed since the last poll (its DirectInput scan code), else -1

	// controller combos ("LB+Up"): the buttons as BSWin32GamepadDevice numbers them, LT and RT as their own bits
	inline constexpr std::uint32_t kPadLT = 0x10000, kPadRT = 0x20000;
	std::uint32_t PadBit(std::uint32_t a_code);
	std::uint32_t ParsePad(const std::string& a_text);
	const std::vector<const char*>& PadChoices();
}
