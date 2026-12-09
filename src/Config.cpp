// Hearthhub - one key for all of evodube's menus in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Config.h"

namespace Config
{
	namespace
	{
		Values     g_v;
		std::mutex g_mtx;  // the [Mods] / [State] cache
		std::map<std::string, bool> g_managed;
		std::string                 g_last;

		std::string Path() { return (std::filesystem::current_path() / "Data\\SKSE\\Plugins\\Hearthhub.ini").string(); }

		std::string Str(const char* a_sec, const char* a_key, const char* a_def)
		{
			char buf[512]{};
			::GetPrivateProfileStringA(a_sec, a_key, a_def, buf, sizeof(buf), Path().c_str());
			std::string s = buf;
			// (an inline "; comment" after the value)
			if (const auto semi = s.find(';'); semi != std::string::npos) {
				s.erase(semi);
			}
			while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
				s.pop_back();
			}
			while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
				s.erase(s.begin());
			}
			return s;
		}

		int Int(const char* a_sec, const char* a_key, int a_def)
		{
			const auto s = Str(a_sec, a_key, "");
			if (s.empty()) {
				return a_def;
			}
			char*      end = nullptr;
			const long v = std::strtol(s.c_str(), &end, 0);  // 0x3D or 61
			return end && end != s.c_str() ? static_cast<int>(v) : a_def;
		}

		float Float(const char* a_sec, const char* a_key, float a_def)
		{
			const auto s = Str(a_sec, a_key, "");
			if (s.empty()) {
				return a_def;
			}
			char*       end = nullptr;
			const float v = std::strtof(s.c_str(), &end);
			return end && end != s.c_str() ? v : a_def;
		}

		void Put(const char* a_sec, const char* a_key, const std::string& a_value)
		{
			::WritePrivateProfileStringA(a_sec, a_key, a_value.c_str(), Path().c_str());
		}

		const std::map<int, const char*>& KeyTable()
		{
			static const std::map<int, const char*> s_names = { { 0x01, "Esc" }, { 0x02, "1" }, { 0x03, "2" }, { 0x04, "3" }, { 0x05, "4" },
				{ 0x06, "5" }, { 0x07, "6" }, { 0x08, "7" }, { 0x09, "8" }, { 0x0A, "9" }, { 0x0B, "0" }, { 0x0C, "-" }, { 0x0D, "=" },
				{ 0x0E, "Backspace" }, { 0x0F, "Tab" }, { 0x10, "Q" }, { 0x11, "W" }, { 0x12, "E" }, { 0x13, "R" }, { 0x14, "T" }, { 0x15, "Y" },
				{ 0x16, "U" }, { 0x17, "I" }, { 0x18, "O" }, { 0x19, "P" }, { 0x1A, "[" }, { 0x1B, "]" }, { 0x1C, "Enter" }, { 0x1D, "Left Ctrl" },
				{ 0x1E, "A" }, { 0x1F, "S" }, { 0x20, "D" }, { 0x21, "F" }, { 0x22, "G" }, { 0x23, "H" }, { 0x24, "J" }, { 0x25, "K" }, { 0x26, "L" },
				{ 0x27, ";" }, { 0x28, "'" }, { 0x29, "`" }, { 0x2A, "Left Shift" }, { 0x2B, "\\" }, { 0x2C, "Z" }, { 0x2D, "X" }, { 0x2E, "C" },
				{ 0x2F, "V" }, { 0x30, "B" }, { 0x31, "N" }, { 0x32, "M" }, { 0x33, "," }, { 0x34, "." }, { 0x35, "/" }, { 0x36, "Right Shift" },
				{ 0x37, "Num *" }, { 0x38, "Left Alt" }, { 0x39, "Space" }, { 0x3A, "Caps Lock" }, { 0x3B, "F1" }, { 0x3C, "F2" }, { 0x3D, "F3" },
				{ 0x3E, "F4" }, { 0x3F, "F5" }, { 0x40, "F6" }, { 0x41, "F7" }, { 0x42, "F8" }, { 0x43, "F9" }, { 0x44, "F10" }, { 0x45, "Num Lock" },
				{ 0x46, "Scroll Lock" }, { 0x47, "Num 7" }, { 0x48, "Num 8" }, { 0x49, "Num 9" }, { 0x4A, "Num -" }, { 0x4B, "Num 4" }, { 0x4C, "Num 5" },
				{ 0x4D, "Num 6" }, { 0x4E, "Num +" }, { 0x4F, "Num 1" }, { 0x50, "Num 2" }, { 0x51, "Num 3" }, { 0x52, "Num 0" }, { 0x53, "Num ." },
				{ 0x57, "F11" }, { 0x58, "F12" }, { 0x9C, "Num Enter" }, { 0x9D, "Right Ctrl" }, { 0xB5, "Num /" }, { 0xB8, "Right Alt" },
				{ 0xC7, "Home" }, { 0xC8, "Up" }, { 0xC9, "Page Up" }, { 0xCB, "Left" }, { 0xCD, "Right" }, { 0xCF, "End" }, { 0xD0, "Down" },
				{ 0xD1, "Page Down" }, { 0xD2, "Insert" }, { 0xD3, "Delete" } };
			return s_names;
		}

		bool g_wasDown[256]{};

		std::string Upper(std::string a_s)
		{
			for (auto& c : a_s) {
				c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
			}
			return a_s;
		}
	}

	void Load()
	{
		Values d;
		g_v.hotkey = std::clamp(Int("General", "Hotkey", d.hotkey), 0, 255);
		g_v.padHotkey = Str("General", "GamepadHotkey", d.padHotkey.c_str());
		g_v.uiScale = std::clamp(Float("General", "UIScale", d.uiScale), 0.6f, 2.0f);
		g_v.rememberLast = Int("General", "RememberLast", d.rememberLast ? 1 : 0) != 0;
		g_v.logInput = Int("Debug", "LogInput", 0) != 0;

		std::lock_guard lk(g_mtx);
		g_last = Str("State", "Last", "");
		g_managed.clear();
		// [Mods]: every key in the section
		std::vector<char> buf(32768);
		const auto        n = ::GetPrivateProfileSectionA("Mods", buf.data(), static_cast<DWORD>(buf.size()), Path().c_str());
		for (const char* p = buf.data(); p < buf.data() + n && *p; p += std::strlen(p) + 1) {
			std::string line = p;
			if (line.empty() || line[0] == ';') {
				continue;
			}
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			std::string key = line.substr(0, eq), val = line.substr(eq + 1);
			while (!key.empty() && key.back() == ' ') {
				key.pop_back();
			}
			while (!val.empty() && val.front() == ' ') {
				val.erase(val.begin());
			}
			g_managed[key] = !val.empty() && val[0] != '0';
		}
		spdlog::info("Settings: launcher key {} (0x{:02X}), controller '{}', size {:.2f}, {} mod choices in [Mods]", KeyName(g_v.hotkey), g_v.hotkey,
			g_v.padHotkey, g_v.uiScale, g_managed.size());
	}

	const Values& Get() { return g_v; }
	Values&       Edit() { return g_v; }

	void Save()
	{
		Put("General", "Hotkey", fmt::format("0x{:02X}", g_v.hotkey));
		Put("General", "GamepadHotkey", g_v.padHotkey);
		Put("General", "UIScale", fmt::format("{:.2f}", g_v.uiScale));
		Put("General", "RememberLast", g_v.rememberLast ? "1" : "0");
	}

	bool Managed(const std::string& a_id)
	{
		std::lock_guard lk(g_mtx);
		const auto      it = g_managed.find(a_id);
		return it == g_managed.end() || it->second;
	}

	void SetManaged(const std::string& a_id, bool a_on)
	{
		{
			std::lock_guard lk(g_mtx);
			g_managed[a_id] = a_on;
		}
		Put("Mods", a_id.c_str(), a_on ? "1" : "0");
	}

	std::string Last()
	{
		std::lock_guard lk(g_mtx);
		return g_last;
	}

	void SetLast(const std::string& a_id)
	{
		{
			std::lock_guard lk(g_mtx);
			if (g_last == a_id) {
				return;
			}
			g_last = a_id;
		}
		Put("State", "Last", a_id);
	}

	const char* KeyName(int a_scan)
	{
		if (a_scan <= 0) {
			return "Unbound";
		}
		const auto& t = KeyTable();
		const auto  it = t.find(a_scan);
		return it != t.end() ? it->second : "?";
	}

	void ResetKeyPoll()
	{
		for (int vk = 0; vk < 256; ++vk) {
			g_wasDown[vk] = (::GetAsyncKeyState(vk) & 0x8000) != 0;
		}
	}

	int PollKeyPress()
	{
		int found = -1;
		for (int vk = 0x08; vk < 0xFF; ++vk) {
			if (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2 || vk == VK_SHIFT ||
				vk == VK_CONTROL || vk == VK_MENU) {
				continue;  // the mouse, and the either-side modifiers (their left / right keys are read instead)
			}
			const bool down = (::GetAsyncKeyState(vk) & 0x8000) != 0;
			const bool pressed = down && !g_wasDown[vk];
			g_wasDown[vk] = down;
			if (!pressed || found >= 0) {
				continue;
			}
			// the key's scan code, as DirectInput numbers it (extended keys have 0x80 added)
			const UINT sc = ::MapVirtualKeyA(static_cast<UINT>(vk), MAPVK_VK_TO_VSC_EX);
			if (!sc) {
				continue;
			}
			int code = static_cast<int>(sc & 0xFF);
			if ((sc & 0xFF00) == 0xE000) {
				code |= 0x80;
			}
			// the arrows, Insert, Delete, Home, End, Page Up and Down share scan codes with the number pad: Windows
			// tells them apart only by the virtual key
			switch (vk) {
			case VK_UP: code = 0xC8; break;
			case VK_DOWN: code = 0xD0; break;
			case VK_LEFT: code = 0xCB; break;
			case VK_RIGHT: code = 0xCD; break;
			case VK_INSERT: code = 0xD2; break;
			case VK_DELETE: code = 0xD3; break;
			case VK_HOME: code = 0xC7; break;
			case VK_END: code = 0xCF; break;
			case VK_PRIOR: code = 0xC9; break;
			case VK_NEXT: code = 0xD1; break;
			case VK_DIVIDE: code = 0xB5; break;
			case VK_RCONTROL: code = 0x9D; break;
			case VK_RMENU: code = 0xB8; break;
			default: break;
			}
			found = code;
		}
		return found;
	}

	std::uint32_t PadBit(std::uint32_t a_code)
	{
		using Pad = RE::BSWin32GamepadDevice::Key;
		return a_code == Pad::kLeftTrigger ? kPadLT : a_code == Pad::kRightTrigger ? kPadRT : (a_code & 0xFFFF);
	}

	std::uint32_t ParsePad(const std::string& a_text)
	{
		static const std::pair<const char*, std::uint32_t> kNames[] = { { "A", 0x1000 }, { "B", 0x2000 }, { "X", 0x4000 }, { "Y", 0x8000 },
			{ "LB", 0x0100 }, { "RB", 0x0200 }, { "LT", kPadLT }, { "RT", kPadRT }, { "LS", 0x0040 }, { "RS", 0x0080 }, { "L3", 0x0040 },
			{ "R3", 0x0080 }, { "BACK", 0x0020 }, { "VIEW", 0x0020 }, { "START", 0x0010 }, { "MENU", 0x0010 }, { "UP", 0x0001 },
			{ "DOWN", 0x0002 }, { "LEFT", 0x0004 }, { "RIGHT", 0x0008 } };
		std::uint32_t mask = 0;
		std::string   word;
		const auto    flush = [&] {
			const auto w = Upper(word);
			word.clear();
			for (const auto& [name, bit] : kNames) {
				if (w == name) {
					mask |= bit;
				}
			}
		};
		for (const char c : a_text) {
			if (c == '+' || c == ' ' || c == ',') {
				flush();
			} else {
				word += c;
			}
		}
		flush();
		return mask;
	}

	const std::vector<const char*>& PadChoices()
	{
		static const std::vector<const char*> s = { "LB+Up", "LB+Down", "LB+Left", "LB+Right", "RB+Up", "RB+Down", "LB+RB", "Back+Up" };
		return s;
	}
}
