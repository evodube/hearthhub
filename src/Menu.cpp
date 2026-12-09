// Hearthhub - one key for all of evodube's menus in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
//
// The settings page in SKSE Menu Framework (Hearthhub > Settings), when it's installed: the launcher's key and which
// mods are in it. Saved to Hearthhub.ini as they change.
#include "Menu.h"

#include "Config.h"
#include "Launcher.h"
#include "Registry.h"

#define _SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING
#include "SKSEMenuFramework.h"

namespace Menu
{
	namespace
	{
		namespace UI = ImGuiMCP;

		void Hint(const char* a_text)
		{
			UI::TextDisabled("%s", a_text);
			UI::Spacing();
		}

		bool g_binding = false;

		void __stdcall Settings()
		{
			auto& v = Config::Edit();
			bool  changed = false;

			UI::SeparatorText("The launcher");
			// the key: Bind (then press it; Esc gives up) and Unbind
			UI::Text("Launcher key:");
			UI::SameLine();
			if (g_binding) {
				UI::TextColored(UI::ImVec4{ 0.87f, 0.75f, 0.47f, 1.0f }, "Press a key... (Esc: never mind)");
				const int k = Config::PollKeyPress();
				if (k == 0x01) {
					g_binding = false;
				} else if (k > 0) {
					v.hotkey = k;
					g_binding = false;
					changed = true;
				}
			} else {
				UI::TextColored(v.hotkey > 0 ? UI::ImVec4{ 1.0f, 1.0f, 1.0f, 1.0f } : UI::ImVec4{ 0.6f, 0.6f, 0.6f, 1.0f }, "%s", Config::KeyName(v.hotkey));
				UI::SameLine();
				if (UI::Button("Bind##key")) {
					g_binding = true;
					Config::ResetKeyPoll();
				}
				UI::SameLine();
				if (UI::Button("Unbind##key") && v.hotkey > 0) {
					v.hotkey = 0;
					changed = true;
				}
			}
			Hint("Opens the launcher anywhere in the world; pressed again (or Esc), it closes. Unbound: only the button below opens it.");

			{
				const std::string preview = v.padHotkey.empty() ? std::string("None") : v.padHotkey;
				if (UI::BeginCombo("Controller##pad", preview.c_str())) {
					if (UI::Selectable("None", v.padHotkey.empty())) {
						v.padHotkey.clear();
						changed = true;
					}
					for (const char* p : Config::PadChoices()) {
						if (UI::Selectable(p, v.padHotkey == p)) {
							v.padHotkey = p;
							changed = true;
						}
					}
					UI::EndCombo();
				}
				Hint("On a controller: hold the first button, press the second. The press never reaches the game.");
			}

			float pct = v.uiScale * 100.0f;
			if (UI::SliderFloat("Size##scale", &pct, 60.0f, 200.0f, "%.0f%%")) {
				v.uiScale = std::clamp(pct / 100.0f, 0.6f, 2.0f);
				changed = true;
			}
			if (UI::Checkbox("Open on the mod picked last##last", &v.rememberLast)) {
				changed = true;
			}
			if (UI::Button("Open the launcher now##open")) {
				Launcher::OpenWhenPlaying();
			}
			Hint("It opens as soon as you close this menu.");

			UI::SeparatorText("Mods in the launcher");
			const auto all = Registry::All();
			if (all.empty()) {
				UI::TextWrapped("No mod has joined yet. Hearthsworn, Hearthquill, Hearthframe, Hearthshop, Hearthsong, Skyrim Songs, Thane Lord and "
				                "Hearthwardrobe join by themselves "
				                "in their versions with Hearthhub support.");
			} else {
				Hint("Ticked: in the launcher, and the mod's own key is switched off. Unticked: out of the launcher, its own key works again.");
				for (const auto& e : all) {
					UI::PushID(e.id.c_str());
					bool on = e.managed;
					const std::string label = e.label == e.modName ? e.modName : e.modName + "  -  " + e.label;
					if (UI::Checkbox(label.c_str(), &on)) {
						Registry::SetManaged(e.id, on);
					}
					if (!e.nativeKey.empty()) {
						UI::SameLine();
						UI::TextDisabled(on ? "(its own key %s is off)" : "(its own key: %s)", e.nativeKey.c_str());
					}
					UI::PopID();
				}
			}

			if (changed) {
				Config::Save();
			}
		}
	}

	void Register()
	{
		if (!SKSEMenuFramework::IsInstalled()) {
			spdlog::info("SKSE Menu Framework not installed: the settings are in Hearthhub.ini");
			return;
		}
		SKSEMenuFramework::SetSection("Hearthhub");
		SKSEMenuFramework::AddSectionItem("Settings", Settings);
		spdlog::info("Settings page added to SKSE Menu Framework");
	}
}
