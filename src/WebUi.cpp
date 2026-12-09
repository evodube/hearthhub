// Hearthhub - one key for all of evodube's menus in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "WebUi.h"

#include "Config.h"
#include "GameCursor.h"
#include "Registry.h"

#include "magelight/MagelightUI_API.h"  // Magelight UI's public API (MIT, src/magelight/LICENSE-MagelightUI.txt)

namespace WebUi
{
	namespace
	{
		namespace ML = MAGELIGHT_API;
		using json = nlohmann::json;

		const ML::MagelightApi4* g_api = nullptr;
		ML::ModId                g_mod = 0;
		ML::ViewId               g_view = 0;
		std::atomic<bool>        g_dead{ false };
		std::atomic<bool>        g_open{ false };
		std::atomic<bool>        g_wantOpen{ false };

		// the entry picked: opened once the launcher has let go of UI mode and the game runs again
		std::mutex   g_pickMtx;
		std::string  g_pick;
		bool         g_pickReady = false;  // the launcher has closed
		std::int64_t g_pickAt = 0;

		std::int64_t NowMs()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		}

		bool Host(std::uint32_t a_version) { return g_api && g_api->hostVersionNumber >= a_version; }

		void Call(const char* a_fn, const std::string& a_arg)
		{
			if (g_api && g_view) {
				g_api->InteropCall(g_view, a_fn, a_arg.c_str());
			}
		}

		bool PadConnected()
		{
			if (!Host(10600) || !g_api->GetViewGamepadState) {
				return false;
			}
			ML::GamepadState st{};
			st.size = sizeof(st);
			return g_api->GetViewGamepadState(g_view, &st) == ML::Result::Ok && st.enabled && st.connected;
		}

		// what the page shows: the mods in the launcher, the one picked last, the key that closes it
		std::string Serialize()
		{
			json mods = json::array();
			for (const auto& m : Registry::Launcher()) {
				json entries = json::array();
				for (const auto& e : m.entries) {
					entries.push_back({ { "id", e.id }, { "label", e.label }, { "desc", e.description }, { "toggle", (e.flags & HearthhubAPI::Flag_Toggle) != 0 } });
				}
				mods.push_back({ { "name", m.name }, { "entries", std::move(entries) } });
			}
			const auto& c = Config::Get();
			json        j;
			j["mods"] = std::move(mods);
			j["last"] = c.rememberLast ? Config::Last() : std::string();
			j["hotkey"] = c.hotkey;
			j["keyName"] = Config::KeyName(c.hotkey);
			j["scale"] = c.uiScale;
			j["pad"] = PadConnected();
			return j.dump(-1, ' ', false, json::error_handler_t::replace);
		}

		void Shown(bool a_on)
		{
			if (!g_api || !g_view) {
				return;
			}
			if (a_on) {
				Call("hhState", Serialize());
			}
			g_api->ShowView(g_view, a_on);
			Call("hhOpen", a_on ? "1" : "0");
		}

		// the page's messages: {"pick": id}, {"close": 1}, {"ready": 1}
		void OnUi(ML::ViewId, const char* a_arg, void*)
		{
			json m = json::parse(a_arg ? a_arg : "{}", nullptr, false);
			if (m.is_discarded() || !m.is_object()) {
				return;
			}
			if (m.contains("pick") && m["pick"].is_string()) {
				const std::string id = m["pick"].get<std::string>();
				{
					std::lock_guard lk(g_pickMtx);
					g_pick = id;
					g_pickReady = false;
					g_pickAt = NowMs();
				}
				spdlog::info("Launcher page: picked {}", id);
				Close();
			} else if (m.contains("close")) {
				Close();
			} else if (m.contains("ready") && g_open) {
				Call("hhState", Serialize());
			}
		}

		void OnEvent(const ML::EventData* a_ev, void*)
		{
			if (!a_ev || (a_ev->view && a_ev->view != g_view)) {
				return;
			}
			switch (a_ev->type) {
			case ML::Event::ViewDomReady:
			case ML::Event::ViewReloaded:
				if (g_open) {
					Call("hhState", Serialize());
				}
				break;
			case ML::Event::ViewLoadFailed:
				spdlog::error("Launcher page: couldn't load ({}) - the ImGui launcher takes over", a_ev->detail ? a_ev->detail : "");
				g_dead = true;
				break;
			case ML::Event::RenderDead:
				spdlog::error("Launcher page: Magelight UI turned its overlay off - the ImGui launcher takes over");
				g_dead = true;
				g_open = false;
				g_wantOpen = false;
				break;
			case ML::Event::UIModeEntered:
				g_open = true;
				g_wantOpen = false;
				Shown(true);
				spdlog::info("Launcher opened (Magelight)");
				break;
			case ML::Event::UIModeExited:
			case ML::Event::UIModeRefused:
				if (a_ev->type == ML::Event::UIModeRefused) {
					spdlog::info("Launcher page: Magelight didn't open it ({})", a_ev->detail ? a_ev->detail : "");
				}
				g_open = false;
				g_wantOpen = false;
				Shown(false);
				{
					std::lock_guard lk(g_pickMtx);
					if (!g_pick.empty()) {
						g_pickReady = true;
					}
				}
				break;
			case ML::Event::ConsoleMessage:
				if (a_ev->x >= 1) {
					spdlog::warn("Launcher page{} line {}: {}", a_ev->x >= 2 ? " error" : "", a_ev->y, a_ev->detail ? a_ev->detail : "");
				}
				break;
			default:
				break;
			}
		}

		void OnLog(int a_level, const char* a_msg, void*)
		{
			if (a_level >= 1) {
				spdlog::warn("Magelight: {}", a_msg ? a_msg : "");
			}
		}

		std::string PagePath()
		{
			wchar_t buf[MAX_PATH]{};
			::GetModuleFileNameW(nullptr, buf, MAX_PATH);
			const auto      p = std::filesystem::path(buf).parent_path() / L"Data" / L"Magelight" / L"Hearthhub" / L"views" / L"launcher" / L"index.html";
			std::error_code ec;
			if (!std::filesystem::exists(p, ec)) {
				return {};
			}
			const auto u = p.u8string();
			return std::string(reinterpret_cast<const char*>(u.data()), u.size());
		}

		// The picked mod's menu opens once the game runs again (the launcher paused it, and a mod's menu won't open
		// over a paused game); after 2 s it's tried anyway.
		void OpenPick()
		{
			std::string id;
			{
				std::lock_guard lk(g_pickMtx);
				if (g_pick.empty() || !g_pickReady) {
					return;
				}
				auto* ui = RE::UI::GetSingleton();
				if (ui && ui->GameIsPaused() && NowMs() - g_pickAt < 2000) {
					return;
				}
				id = std::move(g_pick);
				g_pick.clear();
				g_pickReady = false;
			}
			Config::SetLast(id);
			Registry::Open(id);
		}

		void Loop()
		{
			static std::atomic<bool> queued{ false };
			for (;;) {
				std::this_thread::sleep_for(50ms);
				bool waiting = false;
				{
					std::lock_guard lk(g_pickMtx);
					waiting = g_pickReady && !g_pick.empty();
				}
				if (!waiting || queued.exchange(true)) {
					continue;
				}
				SKSE::GetTaskInterface()->AddTask([] {
					queued = false;
					OpenPick();
				});
			}
		}
	}

	void Startup()
	{
		g_api = ML::RequestApi4();
		if (!g_api) {
			spdlog::info("Magelight UI isn't installed: the launcher is drawn with ImGui");
			return;
		}
		const std::string page = PagePath();
		if (page.empty()) {
			spdlog::warn("Magelight UI {} is there, but Data\\Magelight\\Hearthhub\\views\\launcher\\index.html isn't: the ImGui launcher", g_api->hostVersion);
			g_api = nullptr;
			return;
		}
		ML::ModDesc d{};
		d.size = sizeof(d);
		d.modId = "Hearthhub";
		d.displayName = "Hearthhub";
		d.modVersion = 0;
		d.minHostVersion = ML::PackVersion(1, 5, 0);
		d.callbackThread = ML::CallbackThread::GameThread;
		d.onEvent = &OnEvent;
		d.onLog = &OnLog;
		d.user = nullptr;
		d.sessionName = nullptr;
		if (const auto r = g_api->RegisterMod(&d, &g_mod); r != ML::Result::Ok) {
			spdlog::warn("Magelight UI {}: Hearthhub couldn't register (result {}; it needs 1.5.0 or newer): the ImGui launcher", g_api->hostVersion,
				static_cast<int>(r));
			g_api = nullptr;
			return;
		}
		ML::ViewDesc vd{};
		vd.size = sizeof(vd);
		vd.name = "launcher";
		vd.htmlPath = page.c_str();
		vd.anchor = ML::Anchor::TopLeft;
		vd.fullscreen = true;
		vd.clickThrough = false;
		vd.startVisible = false;
		vd.layer = ML::Layer::Panel;
		vd.uiScale = 0.0f;
		vd.onDomReady = nullptr;
		if (g_api->CreateViewEx(g_mod, &vd, &g_view) != ML::Result::Ok || !g_view) {
			spdlog::warn("Magelight UI: the launcher page wasn't made ({}): the ImGui launcher", g_api->GetLastErrorMessage(g_mod));
			g_view = 0;
			return;
		}
		g_api->RegisterJSListenerEx(g_view, "ui", &OnUi, nullptr);
		if (Host(3111)) {
			g_api->SetViewPrepaint(g_view, true);
		}
		// Hearthsworn's cursor: the one the game shows (a cursor mod's, read from its Interface\cursormenu.swf), else the
		// drawing of the vanilla one the page ships (img/cursor.png); the I-beam stays over text
		if (Host(3100) && g_api->QueryCapability("cursor") == 1) {
			GameCursor::Found gc;
			const bool        own = GameCursor::Read(gc);
			ML::CursorDesc    cd{};
			cd.size = sizeof(cd);
			cd.hotspotX = own ? gc.hotX : 1.0f;
			cd.hotspotY = own ? gc.hotY : 1.0f;
			cd.height = own ? gc.height : 58.0f;
			cd.pressShrink = true;
			for (const auto state : { ML::kCursorArrow, ML::kCursorPointer }) {
				cd.state = state;
				cd.imagePath = !own ? "img/cursor.png" : state == ML::kCursorPointer ? gc.pointer.c_str() : gc.arrow.c_str();
				if (const auto r = g_api->SetViewCursor(g_view, &cd); r != ML::Result::Ok) {
					spdlog::info("Launcher page: the cursor wasn't set ({}): Magelight's arrow", g_api->GetLastErrorMessage(g_mod));
					break;
				}
			}
		}
		// a controller types keys on the page: the d-pad and stick the arrows, A Enter, B Escape (back, or close)
		if (Host(10600) && g_api->SetViewGamepad && g_api->QueryCapability("gamepad") == 1) {
			ML::GamepadConfig pad{};
			pad.size = sizeof(pad);
			pad.enabled = true;
			pad.style = ML::kGamepadStyleKeys;
			pad.allowCursor = true;
			if (const auto r = g_api->SetViewGamepad(g_view, &pad); r != ML::Result::Ok) {
				spdlog::info("Launcher page: no gamepad ({})", g_api->GetLastErrorMessage(g_mod));
			}
		}
		std::thread(Loop).detach();
		spdlog::info("Magelight UI {}: the launcher is its page (Dear Diary look)", g_api->hostVersion);
	}

	bool Available() { return g_api && g_view && !g_dead; }
	bool IsOpen() { return g_open || g_wantOpen; }

	void Open()
	{
		if (!Available() || IsOpen()) {
			return;
		}
		{
			std::lock_guard lk(g_pickMtx);
			g_pick.clear();
			g_pickReady = false;
		}
		std::uint32_t flags = ML::kUIModeFlagPause;
		if (Host(10100)) {
			flags |= ML::kUIModeFlagReclaim;
		}
		g_wantOpen = true;
		if (const auto r = g_api->RequestUIMode(g_view, flags); r != ML::Result::Ok) {
			g_wantOpen = false;
			spdlog::info("Launcher page: UI mode refused ({}: {})", static_cast<int>(r), g_api->GetLastErrorMessage(g_mod));
		}
	}

	void Close()
	{
		if (!g_api || !g_mod || !IsOpen()) {
			return;
		}
		if (!g_open && Host(10100) && g_api->CancelUIModeRequest(g_mod) == ML::Result::Ok) {
			g_wantOpen = false;
			return;
		}
		g_api->ReleaseUIMode(g_mod);
	}
}
