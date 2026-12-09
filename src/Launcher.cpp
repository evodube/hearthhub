// Hearthhub - one key for all of evodube's menus in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Launcher.h"

#include "Config.h"
#include "Registry.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>

namespace Launcher
{
	namespace
	{
		// ================================================================ what the input thread hands the launcher
		enum class Cmd
		{
			Up,
			Down,
			Select,  // open the row (or its mod's page)
			Back,    // back to the mods, or close on the first page
			Close,
			Digit,   // 1-9
			Move,    // the mouse moved (x, y: by how much)
			Click,   // left button down
			Wheel    // y: +1 up, -1 down
		};
		struct Msg
		{
			Cmd   cmd;
			float x = 0.0f, y = 0.0f;
			int   n = 0;
		};
		std::mutex       g_msgMtx;
		std::vector<Msg> g_msgs;

		void Push(Msg a_m)
		{
			std::lock_guard lk(g_msgMtx);
			if (g_msgs.size() < 256) {
				g_msgs.push_back(a_m);
			}
		}

		std::atomic<bool>          g_open{ false };
		std::atomic<std::uint32_t> g_openSerial{ 0 };   // bumped on every open: the render side starts the page afresh
		std::atomic<bool>          g_lastPad{ false };  // the last input came from a controller (the hints at the bottom)
		std::atomic<bool>          g_inputDisabled{ false };
		std::atomic<bool>          g_gameLoaded{ false };
		std::atomic<std::uint32_t> g_padHeld{ 0 };  // controller buttons held
		std::atomic<std::uint32_t> g_padDrop{ 0 };  // buttons kept from the game until let go (the combo's last one)
		std::atomic<bool>          g_dropKey{ false };  // the launcher key's events are kept from the game
		std::atomic<std::int64_t>  g_openPending{ 0 };  // SKSE Menu Framework's "open it": when (ms), 0 = no
		std::atomic<std::int64_t>  g_hookInputAt{ 0 };
		int                        g_stickLatch = 0;    // the left stick's last step (-1 down, +1 up, 0 centred)

		std::int64_t NowMs()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		}

		// ================================================================ when the launcher may open
		bool TextEntry()
		{
			auto* cm = RE::ControlMap::GetSingleton();
			return cm && cm->GetRuntimeData().textEntryCount > 0;
		}

		// Why not now ("" = it can open)
		const char* Blocked()
		{
			auto* ui = RE::UI::GetSingleton();
			if (!ui || !g_gameLoaded) {
				return "no game loaded";
			}
			if (ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
				return "main menu or loading";
			}
			if (ui->GameIsPaused()) {
				return "the game is paused (a menu is open)";
			}
			if (ui->IsMenuOpen(RE::Console::MENU_NAME) || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) {
				return "the console or a conversation is open";
			}
			if (TextEntry()) {
				return "text is being typed";
			}
			for (const auto& menu : ui->menuStack) {
				if (menu && !menu->AlwaysOpen() && (menu->PausesGame() || menu->UsesCursor() || menu->Modal())) {
					return "another menu has the cursor";
				}
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->Get3D()) {
				return "the player isn't in the world yet";
			}
			return "";
		}

		// ================================================================ open / close (main thread)
		void ApplyOpen(bool a_open)
		{
			if (g_open == a_open) {
				return;
			}
			g_open = a_open;
			if (a_open) {
				++g_openSerial;
				std::lock_guard lk(g_msgMtx);
				g_msgs.clear();
			}
			g_stickLatch = 0;
			using UEFlag = RE::ControlMap::UEFlag;
			constexpr auto blocked = static_cast<UEFlag>(
				static_cast<std::uint32_t>(UEFlag::kMovement) | static_cast<std::uint32_t>(UEFlag::kLooking) |
				static_cast<std::uint32_t>(UEFlag::kActivate) | static_cast<std::uint32_t>(UEFlag::kMenu) |
				static_cast<std::uint32_t>(UEFlag::kFighting) | static_cast<std::uint32_t>(UEFlag::kJumping) |
				static_cast<std::uint32_t>(UEFlag::kSneaking) | static_cast<std::uint32_t>(UEFlag::kWheelZoom) |
				static_cast<std::uint32_t>(UEFlag::kPOVSwitch));
			if (auto* cm = RE::ControlMap::GetSingleton()) {
				cm->ToggleControls(blocked, !a_open, false);
			}
			spdlog::info("Launcher {}", a_open ? "opened" : "closed");
		}

		void Outermost();

		void TryOpen(const char* a_how)
		{
			if (const char* why = Blocked(); *why) {
				spdlog::info("{}: the launcher can't open now ({})", a_how, why);
				return;
			}
			if (Registry::Count() == 0) {
				spdlog::info("{}: no mod has joined Hearthhub (the launcher opens empty, with a note)", a_how);
			}
			Outermost();
			ApplyOpen(true);
		}

		// The launcher key or the controller combo (main thread, inside the input dispatch)
		void OnHubKey(const char* a_how)
		{
			static std::int64_t s_last = 0;  // a key handed on twice by another plugin is one press
			const auto          now = NowMs();
			if (now - s_last < 200) {
				return;
			}
			s_last = now;
			if (g_open) {
				Push({ Cmd::Close });
				return;
			}
			// one of the mods' menus is up (and still lets us see keys): the key closes it, as its own key did
			if (Registry::AnyOpen()) {
				Registry::CloseOpen();
				return;
			}
			TryOpen(a_how);
		}

		// ================================================================ input (main thread)
		std::uint32_t PadMask()
		{
			static std::string   s_text = "\x01";
			static std::uint32_t s_mask = 0;
			const auto&          want = Config::Get().padHotkey;
			if (want != s_text) {
				s_text = want;
				s_mask = Config::ParsePad(want);
			}
			return s_mask;
		}

		void HandleKey(std::uint32_t a_code)
		{
			const int hub = Config::Get().hotkey;
			if (static_cast<int>(a_code) == hub || a_code == 0x01 || a_code == 0x0F) {  // the key, Esc, Tab
				Push({ Cmd::Close });
				return;
			}
			int activate = -1;
			if (auto* cm = RE::ControlMap::GetSingleton()) {
				activate = static_cast<int>(cm->GetMappedKey("Activate"sv, RE::INPUT_DEVICE::kKeyboard));
			}
			switch (a_code) {
			case 0xC8:  // Up
			case 0x11:  // W
			case 0x48:  // Num 8
				Push({ Cmd::Up });
				return;
			case 0xD0:  // Down
			case 0x1F:  // S
			case 0x50:  // Num 2
				Push({ Cmd::Down });
				return;
			case 0x1C:  // Enter
			case 0x9C:  // Num Enter
			case 0x39:  // Space
			case 0xCD:  // Right
			case 0x20:  // D
				Push({ Cmd::Select });
				return;
			case 0x0E:  // Backspace
			case 0xCB:  // Left
			case 0x1E:  // A
				Push({ Cmd::Back });
				return;
			default:
				break;
			}
			if (a_code >= 0x02 && a_code <= 0x0A) {  // 1-9
				Push({ Cmd::Digit, 0.0f, 0.0f, static_cast<int>(a_code) - 1 });
			} else if (static_cast<int>(a_code) == activate) {
				Push({ Cmd::Select });
			}
		}

		void HandleInput(RE::InputEvent* const* a_event)
		{
			// a pause menu or a loading screen came up over it: it goes
			if (g_open) {
				auto* ui = RE::UI::GetSingleton();
				if (!ui || ui->GameIsPaused() || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME) || ui->IsMenuOpen(RE::MainMenu::MENU_NAME)) {
					ApplyOpen(false);
				}
			}
			if (const auto at = g_openPending.load(); at) {
				if (NowMs() - at > 60000) {
					g_openPending = 0;
				} else if (!g_open && !*Blocked()) {
					g_openPending = 0;
					TryOpen("Settings page");
				}
			}
			g_dropKey = false;
			if (!a_event) {
				return;
			}
			const int  hub = Config::Get().hotkey;
			const bool log = Config::Get().logInput;
			for (auto* e = *a_event; e; e = e->next) {
				const auto type = e->GetEventType();
				if (type == RE::INPUT_EVENT_TYPE::kMouseMove) {
					if (g_open) {
						auto* mm = static_cast<RE::MouseMoveEvent*>(e);
						Push({ Cmd::Move, static_cast<float>(mm->mouseInputX), static_cast<float>(mm->mouseInputY) });
						g_lastPad = false;
					}
					continue;
				}
				if (type == RE::INPUT_EVENT_TYPE::kThumbstick) {
					auto* ts = static_cast<RE::ThumbstickEvent*>(e);
					if (g_open && ts->IsLeft()) {
						const int step = ts->yValue > 0.6f ? 1 : ts->yValue < -0.6f ? -1 : 0;
						if (step != 0 && step != g_stickLatch) {
							Push({ step > 0 ? Cmd::Up : Cmd::Down });
							g_lastPad = true;
						}
						if (std::abs(ts->yValue) < 0.3f || step != 0) {
							g_stickLatch = step;
						}
					}
					continue;
				}
				auto* btn = e->AsButtonEvent();
				if (!btn) {
					continue;
				}
				const auto code = btn->GetIDCode();
				const bool down = btn->IsDown();
				const bool up = btn->IsUp();
				const auto dev = e->GetDevice();
				if (dev == RE::INPUT_DEVICE::kKeyboard && hub > 0 && static_cast<int>(code) == hub && !TextEntry()) {
					g_dropKey = true;  // the launcher's key is the launcher's: the game doesn't get it
				}
				if (!down && !up) {
					continue;
				}
				if (log) {
					spdlog::info("[input] device {} code 0x{:X} {}", static_cast<int>(dev), code, down ? "down" : "up");
				}
				if (dev == RE::INPUT_DEVICE::kGamepad) {
					const auto bit = Config::PadBit(code);
					if (down) {
						g_padHeld |= bit;
					} else {
						g_padHeld &= ~bit;
					}
				}

				if (!g_open) {
					if (!down) {
						continue;
					}
					if (dev == RE::INPUT_DEVICE::kKeyboard && hub > 0 && static_cast<int>(code) == hub && !TextEntry()) {
						g_lastPad = false;
						OnHubKey("Launcher key");
					} else if (dev == RE::INPUT_DEVICE::kGamepad) {
						// the controller combo: all its buttons held, this the last of them pressed; that press (and its
						// release) is kept from the game, so it doesn't open the favourites or the like
						const std::uint32_t want = PadMask(), bit = Config::PadBit(code);
						if (want && (want & bit) && (g_padHeld.load() & want) == want) {
							g_padDrop |= bit;
							g_lastPad = true;
							OnHubKey("Controller combo");
						}
					}
					continue;
				}

				// the launcher is open: every key and button is its own
				if (dev == RE::INPUT_DEVICE::kKeyboard) {
					if (down) {
						g_lastPad = false;
						HandleKey(code);
					}
				} else if (dev == RE::INPUT_DEVICE::kMouse) {
					using MouseKey = RE::BSWin32MouseDevice::Key;
					if (!down) {
						continue;
					}
					g_lastPad = false;
					if (code == MouseKey::kWheelUp) {
						Push({ Cmd::Wheel, 0.0f, 1.0f });
					} else if (code == MouseKey::kWheelDown) {
						Push({ Cmd::Wheel, 0.0f, -1.0f });
					} else if (code == MouseKey::kLeftButton) {
						Push({ Cmd::Click });
					} else if (code == MouseKey::kRightButton) {
						Push({ Cmd::Back });
					}
				} else if (dev == RE::INPUT_DEVICE::kGamepad && down) {
					using Pad = RE::BSWin32GamepadDevice::Key;
					g_lastPad = true;
					switch (code) {
					case Pad::kUp: Push({ Cmd::Up }); break;
					case Pad::kDown: Push({ Cmd::Down }); break;
					case Pad::kA:
					case Pad::kRight: Push({ Cmd::Select }); break;
					case Pad::kB:
					case Pad::kLeft: Push({ Cmd::Back }); break;
					case Pad::kStart:
					case Pad::kBack: Push({ Cmd::Close }); break;
					default: break;
					}
				}
			}
		}

		void SafeHandleInput(RE::InputEvent* const* a_event)
		{
			__try {
				HandleInput(a_event);
			} __except (SehFilter(GetExceptionInformation(), "HandleInput")) {
				g_inputDisabled = true;
			}
		}

		// ================================================================ the input hook
		// The SendEvent call in the game's input polling (SE 67315, AE 68617), as Hearthsworn, Hearthquill and Skyrim Songs
		// hook it. Whoever hooks last is called first, so on every open the hook is checked and, if a plugin wrapped it
		// since, wrapped again so the launcher sees keys before them (Hearthquill does the same); an older copy of us
		// further down the chain just passes events on.
		using DispatchFn = void (*)(RE::BSTEventSource<RE::InputEvent*>*, RE::InputEvent* const*);
		DispatchFn              g_dispatch = nullptr;
		std::uintptr_t          g_hookAt = 0, g_hookDest = 0;
		std::vector<DispatchFn> g_inner;  // what each later copy of the hook calls next, newest last
		thread_local int        t_depth = 0;

		std::uintptr_t CallDest(std::uintptr_t a_at) { return a_at + 5 + *reinterpret_cast<const std::int32_t*>(a_at + 1); }

		// Passes the frame's events on without the ones the game mustn't see (the launcher's key, the combo's last button)
		void PassFiltered(DispatchFn a_next, RE::BSTEventSource<RE::InputEvent*>* a_src, RE::InputEvent* const* a_ev)
		{
			const int           hub = Config::Get().hotkey;
			const std::uint32_t drop = g_padDrop.load();
			std::array<std::pair<RE::InputEvent*, RE::InputEvent*>, 64> saved{};
			std::size_t     n = 0;
			RE::InputEvent* head = nullptr;
			RE::InputEvent** tail = &head;
			std::uint32_t   released = 0;
			for (auto* e = *a_ev; e && n < saved.size();) {
				auto* next = e->next;
				saved[n++] = { e, next };
				bool keep = true;
				if (auto* btn = e->AsButtonEvent()) {
					if (e->GetDevice() == RE::INPUT_DEVICE::kKeyboard && hub > 0 && static_cast<int>(btn->GetIDCode()) == hub) {
						keep = false;
					} else if (e->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
						const auto bit = Config::PadBit(btn->GetIDCode());
						if (drop & bit) {
							keep = false;
							if (btn->IsUp()) {
								released |= bit;
							}
						}
					}
				}
				if (keep) {
					*tail = e;
					tail = &e->next;
				}
				e = next;
			}
			*tail = nullptr;
			RE::InputEvent* list[1] = { head };
			a_next(a_src, list);
			for (std::size_t i = 0; i < n; ++i) {
				saved[i].first->next = saved[i].second;
			}
			g_padDrop &= ~released;
		}

		void Core(DispatchFn a_next, RE::BSTEventSource<RE::InputEvent*>* a_src, RE::InputEvent* const* a_ev)
		{
			static auto* s_mgr = static_cast<RE::BSTEventSource<RE::InputEvent*>*>(RE::BSInputDeviceManager::GetSingleton());
			if (a_src != s_mgr) {
				a_next(a_src, a_ev);
				return;
			}
			++t_depth;
			if (a_ev && *a_ev && g_hookInputAt.exchange(NowMs()) == 0) {
				spdlog::info("Input hook: events arriving");
			}
			if (!g_inputDisabled) {
				SafeHandleInput(a_ev);
			}
			if (g_open) {  // the game (and other mods' hotkeys) get nothing while the launcher is up
				static RE::InputEvent* s_none[1] = { nullptr };
				s_none[0] = nullptr;
				a_next(a_src, s_none);
			} else if (a_ev && *a_ev && (g_dropKey || g_padDrop.load())) {
				PassFiltered(a_next, a_src, a_ev);
			} else {
				a_next(a_src, a_ev);
			}
			--t_depth;
		}

		void DispatchHook(RE::BSTEventSource<RE::InputEvent*>* a_src, RE::InputEvent* const* a_ev)
		{
			if (t_depth > 0 || !g_inner.empty()) {
				g_dispatch(a_src, a_ev);
				return;
			}
			Core(g_dispatch, a_src, a_ev);
		}

		template <int N>
		void DispatchN(RE::BSTEventSource<RE::InputEvent*>* a_src, RE::InputEvent* const* a_ev)
		{
			const DispatchFn next = g_inner[N];
			if (t_depth > 0 || static_cast<std::size_t>(N) + 1 != g_inner.size()) {
				next(a_src, a_ev);
				return;
			}
			Core(next, a_src, a_ev);
		}

		constexpr DispatchFn kEntries[8] = { &DispatchN<0>, &DispatchN<1>, &DispatchN<2>, &DispatchN<3>, &DispatchN<4>, &DispatchN<5>,
			&DispatchN<6>, &DispatchN<7> };

		void Outermost()
		{
			if (!g_hookAt || CallDest(g_hookAt) == g_hookDest || g_inner.size() >= 8) {
				return;
			}
			const auto n = g_inner.size();
			g_inner.push_back(nullptr);
			g_inner[n] = reinterpret_cast<DispatchFn>(SKSE::GetTrampoline().write_call<5>(g_hookAt, kEntries[n]));
			g_hookDest = CallDest(g_hookAt);
			spdlog::info("Input hook: another plugin had wrapped it since; wrapped again (copy {}) so the launcher sees keys first", n + 1);
		}

		bool InstallDispatchHook()
		{
			REL::Relocation<std::uintptr_t> target{ RELOCATION_ID(67315, 68617), 0x7B };
			if (*reinterpret_cast<const std::uint8_t*>(target.address()) != 0xE8) {
				spdlog::error("Input hook: no call where expected ({:X})", target.address());
				return false;
			}
			g_inner.reserve(8);
			g_dispatch = reinterpret_cast<DispatchFn>(SKSE::GetTrampoline().write_call<5>(target.address(), &DispatchHook));
			g_hookAt = target.address();
			g_hookDest = CallDest(g_hookAt);
			return g_dispatch != nullptr;
		}

		bool SafeInstallDispatchHook()
		{
			__try {
				return InstallDispatchHook();
			} __except (SehFilter(GetExceptionInformation(), "InstallDispatchHook")) {
				return false;
			}
		}

		// If the hook can't go in: the keys read from an event sink (the launcher works, but can't keep keys from the game)
		class InputSink final : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				if (!g_inputDisabled && NowMs() - g_hookInputAt.load() > 500) {
					SafeHandleInput(a_event);
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		// ================================================================ the look
		constexpr ImU32 kGold = IM_COL32(230, 190, 105, 255);
		constexpr ImU32 kInk = IM_COL32(242, 236, 222, 255);
		constexpr ImU32 kDim = IM_COL32(176, 164, 142, 255);
		constexpr ImU32 kFaint = IM_COL32(120, 108, 88, 255);

		ImU32 Alpha(ImU32 a_c, float a_a)
		{
			const auto a = static_cast<ImU32>(std::clamp(((a_c >> IM_COL32_A_SHIFT) & 0xFF) * a_a, 0.0f, 255.0f));
			return (a_c & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
		}

		ImU32 Rgb(std::uint32_t a_rgb, int a_a = 255)
		{
			return a_rgb ? IM_COL32((a_rgb >> 16) & 0xFF, (a_rgb >> 8) & 0xFF, a_rgb & 0xFF, a_a) : Alpha(kGold, a_a / 255.0f);
		}

		struct Fonts
		{
			ImFont* title = nullptr;   // Cinzel
			ImFont* mono = nullptr;    // Cinzel, the medallions' letters
			ImFont* name = nullptr;    // Inter SemiBold
			ImFont* text = nullptr;    // Inter
			float   k = 0.0f;          // the scale they were made for
		} g_f;

		// ================================================================ render-side state
		bool                 g_imguiReady = false, g_imguiFailed = false;
		IDXGISwapChain*      g_sc = nullptr;
		ID3D11Device*        g_dev = nullptr;
		ID3D11DeviceContext* g_ctx = nullptr;
		float                g_screenW = 1920.0f, g_screenH = 1080.0f;
		std::chrono::steady_clock::time_point g_lastFrame{};

		std::uint32_t                 g_seenSerial = 0;
		std::vector<Registry::Mod>    g_mods;     // the launcher's rows, taken as it opens
		int                           g_page = -1;  // -1: the mods; else that mod's entries
		int                           g_sel = 0, g_top = 0;
		int                           g_backSel = 0;  // the mods page's row, for Back
		float                         g_mx = 0.0f, g_my = 0.0f;
		bool                          g_mouseMoved = false;
		float                         g_anim = 0.0f;   // 0 -> 1 as it opens
		float                         g_selY = -1.0f;  // the highlight, gliding to the row
		bool                          g_done = false;  // picked or closed: the close is on its way

		constexpr int kMaxRows = 8;

		int RowCount() { return g_page < 0 ? static_cast<int>(g_mods.size()) : static_cast<int>(g_mods[g_page].entries.size()); }

		void Close()
		{
			if (g_done) {
				return;
			}
			g_done = true;
			SKSE::GetTaskInterface()->AddTask([] { ApplyOpen(false); });
		}

		void Pick(const Registry::Entry& a_e)
		{
			if (g_done) {
				return;
			}
			g_done = true;
			Config::SetLast(a_e.id);
			const std::string id = a_e.id;
			// closed first (controls back), then the mod's menu opens: it sees the game as it was before the launcher
			SKSE::GetTaskInterface()->AddTask([id] {
				ApplyOpen(false);
				Registry::Open(id);
			});
		}

		void Select(int a_row)
		{
			if (a_row < 0 || a_row >= RowCount()) {
				return;
			}
			if (g_page < 0) {
				auto& mod = g_mods[a_row];
				if (mod.entries.size() == 1) {
					Pick(mod.entries.front());
				} else {
					g_backSel = a_row;
					g_page = a_row;
					g_sel = 0;
					g_top = 0;
					g_selY = -1.0f;
				}
			} else {
				Pick(g_mods[g_page].entries[a_row]);
			}
		}

		void Back()
		{
			if (g_page >= 0) {
				g_page = -1;
				g_sel = g_backSel;
				g_top = 0;
				g_selY = -1.0f;
			} else {
				Close();
			}
		}

		void Reset()
		{
			g_mods = Registry::Launcher();
			g_page = -1;
			g_sel = 0;
			g_top = 0;
			g_done = false;
			g_anim = 0.0f;
			g_selY = -1.0f;
			g_mx = g_screenW * 0.5f;
			g_my = g_screenH * 0.5f;
			g_mouseMoved = false;
			// on the entry picked last (its mod's row; its own page if the mod has several)
			if (Config::Get().rememberLast) {
				const auto last = Config::Last();
				for (int m = 0; m < static_cast<int>(g_mods.size()); ++m) {
					const auto& es = g_mods[m].entries;
					for (int i = 0; i < static_cast<int>(es.size()); ++i) {
						if (es[i].id == last) {
							g_sel = m;
							if (es.size() > 1) {
								g_backSel = m;
								g_page = m;
								g_sel = i;
							}
						}
					}
				}
			}
		}

		// ---------------------------------------------------------------- fonts
		const ImWchar* Ranges()
		{
			static const ImWchar r[] = { 0x0020, 0x017F, 0x2010, 0x2027, 0x2039, 0x203A, 0x2190, 0x2193, 0 };
			return r;
		}

		std::string FontPath(const char* a_file) { return "Data\\SKSE\\Plugins\\Hearthhub\\Fonts\\"s + a_file; }

		ImFont* AddFont(const char* a_file, float a_size)
		{
			auto&      io = ImGui::GetIO();
			const auto path = FontPath(a_file);
			std::error_code ec;
			if (std::filesystem::exists(path, ec)) {
				ImFontConfig fc;
				fc.OversampleH = 2;
				fc.OversampleV = 2;
				if (auto* f = io.Fonts->AddFontFromFileTTF(path.c_str(), a_size, &fc, Ranges())) {
					return f;
				}
			}
			static bool s_said = false;
			if (!s_said) {
				s_said = true;
				spdlog::warn("Font {} missing: using ImGui's own (reinstall Hearthhub to get its fonts back)", path);
			}
			ImFontConfig fc;
			fc.SizePixels = a_size;
			return io.Fonts->AddFontDefault(&fc);
		}

		void BuildFonts(float a_k)
		{
			auto& io = ImGui::GetIO();
			io.Fonts->Clear();
			g_f.title = AddFont("Cinzel-SemiBold.ttf", std::round(28.0f * a_k));
			g_f.mono = AddFont("Cinzel-SemiBold.ttf", std::round(21.0f * a_k));
			g_f.name = AddFont("Inter-SemiBold.ttf", std::round(19.0f * a_k));
			g_f.text = AddFont("Inter-Regular.ttf", std::round(14.5f * a_k));
			g_f.k = a_k;
		}

		bool InitImGui()
		{
			IMGUI_CHECKVERSION();
			ImGui::CreateContext();
			auto& io = ImGui::GetIO();
			io.IniFilename = nullptr;
			io.LogFilename = nullptr;
			io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
			BuildFonts(std::max(0.5f, g_screenH / 1080.0f) * Config::Get().uiScale);
			return ImGui_ImplDX11_Init(g_dev, g_ctx);
		}

		// ---------------------------------------------------------------- drawing helpers
		ImVec2 Size(ImFont* a_f, const char* a_t) { return a_f->CalcTextSizeA(a_f->FontSize, FLT_MAX, 0.0f, a_t); }

		void Text(ImDrawList* a_dl, ImFont* a_f, ImVec2 a_p, ImU32 a_c, const char* a_t)
		{
			a_dl->AddText(a_f, a_f->FontSize, ImVec2(std::round(a_p.x), std::round(a_p.y)), a_c, a_t);
		}

		// a string cut to fit, with an ellipsis
		std::string Fit(ImFont* a_f, const std::string& a_s, float a_w)
		{
			if (Size(a_f, a_s.c_str()).x <= a_w) {
				return a_s;
			}
			std::string s = a_s;
			while (!s.empty() && Size(a_f, (s + "...").c_str()).x > a_w) {
				s.pop_back();
			}
			return s + "...";
		}

		void Diamond(ImDrawList* a_dl, ImVec2 a_c, float a_r, ImU32 a_col)
		{
			a_dl->AddQuadFilled(ImVec2(a_c.x, a_c.y - a_r), ImVec2(a_c.x + a_r, a_c.y), ImVec2(a_c.x, a_c.y + a_r), ImVec2(a_c.x - a_r, a_c.y), a_col);
		}

		// a gold rule fading out at both ends, a diamond in its middle
		void Rule(ImDrawList* a_dl, float a_x0, float a_x1, float a_y, float a_k, float a_a)
		{
			const float mid = (a_x0 + a_x1) * 0.5f;
			const ImU32 c = Alpha(kGold, 0.55f * a_a), clear = Alpha(kGold, 0.0f);
			a_dl->AddRectFilledMultiColor(ImVec2(a_x0, a_y), ImVec2(mid - 8 * a_k, a_y + 1 * a_k), clear, c, c, clear);
			a_dl->AddRectFilledMultiColor(ImVec2(mid + 8 * a_k, a_y), ImVec2(a_x1, a_y + 1 * a_k), c, clear, clear, c);
			Diamond(a_dl, ImVec2(mid, a_y + 0.5f * a_k), 3.5f * a_k, Alpha(kGold, 0.85f * a_a));
		}

		// a medallion: a dark coin with a ring in the mod's colour and its first letter
		void Medallion(ImDrawList* a_dl, ImVec2 a_c, float a_r, std::uint32_t a_accent, const std::string& a_name, bool a_lit, float a_a)
		{
			a_dl->AddCircleFilled(a_c, a_r, Alpha(IM_COL32(30, 25, 19, 255), a_a), 40);
			a_dl->AddCircle(a_c, a_r, Rgb(a_accent, static_cast<int>((a_lit ? 255 : 170) * a_a)), 40, 1.6f * g_f.k);
			a_dl->AddCircle(a_c, a_r - 3.5f * g_f.k, Rgb(a_accent, static_cast<int>(60 * a_a)), 40, 1.0f * g_f.k);
			char letter[2] = { a_name.empty() ? '?' : static_cast<char>(std::toupper(static_cast<unsigned char>(a_name[0]))), 0 };
			const auto sz = Size(g_f.mono, letter);
			Text(a_dl, g_f.mono, ImVec2(a_c.x - sz.x * 0.5f, a_c.y - sz.y * 0.52f), Rgb(a_accent, static_cast<int>(255 * a_a)), letter);
		}

		// ---------------------------------------------------------------- one frame of the launcher
		void Frame(float a_dt)
		{
			// what the input thread sent
			std::vector<Msg> msgs;
			{
				std::lock_guard lk(g_msgMtx);
				msgs.swap(g_msgs);
			}
			for (const auto& m : msgs) {
				if (g_done) {
					break;
				}
				const int rows = RowCount();
				switch (m.cmd) {
				case Cmd::Up:
				case Cmd::Down:
				case Cmd::Wheel:
					if (rows > 0) {
						const bool upward = m.cmd == Cmd::Up || (m.cmd == Cmd::Wheel && m.y > 0.0f);
						g_sel = (g_sel + (upward ? rows - 1 : 1)) % rows;
						g_mouseMoved = false;
					}
					break;
				case Cmd::Select: Select(g_sel); break;
				case Cmd::Back: Back(); break;
				case Cmd::Close: Close(); break;
				case Cmd::Digit:
					if (const int row = g_top + m.n - 1; row < rows) {
						g_sel = row;
						Select(row);
					}
					break;
				case Cmd::Move:
					g_mx = std::clamp(g_mx + m.x, 0.0f, g_screenW - 1.0f);
					g_my = std::clamp(g_my + m.y, 0.0f, g_screenH - 1.0f);
					g_mouseMoved = true;
					break;
				case Cmd::Click: g_mouseMoved = true; break;  // (handled below, once the rows are laid out)
				}
			}
			const bool clicked = std::any_of(msgs.begin(), msgs.end(), [](const Msg& m) { return m.cmd == Cmd::Click; });

			g_anim = std::min(1.0f, g_anim + a_dt / 0.14f);
			const float a = 1.0f - (1.0f - g_anim) * (1.0f - g_anim);  // ease out
			const float k = g_f.k;
			auto*       dl = ImGui::GetForegroundDrawList();
			const bool  pad = g_lastPad;

			// the room behind it dims a little
			dl->AddRectFilled(ImVec2(0, 0), ImVec2(g_screenW, g_screenH), IM_COL32(0, 0, 0, static_cast<int>(95 * a)));

			// ---- the panel
			const int   shown = std::min(std::max(RowCount(), 1), kMaxRows);
			const float rowH = 66.0f * k, headH = 92.0f * k, footH = 46.0f * k, pad16 = 16.0f * k;
			const float w = 500.0f * k;
			const float h = headH + shown * rowH + footH + 8.0f * k;
			const float x0 = std::round((g_screenW - w) * 0.5f);
			const float y0 = std::round((g_screenH - h) * 0.46f + (1.0f - a) * 14.0f * k);
			const ImVec2 p0(x0, y0), p1(x0 + w, y0 + h);
			// a soft shadow, the dark panel, a double gold edge and corner diamonds
			for (int i = 1; i <= 4; ++i) {
				const float s = i * 5.0f * k;
				dl->AddRectFilled(ImVec2(p0.x - s, p0.y - s + 6 * k), ImVec2(p1.x + s, p1.y + s + 6 * k), IM_COL32(0, 0, 0, static_cast<int>(26 * a)), 10 * k + s);
			}
			dl->AddRectFilledMultiColor(p0, p1, Alpha(IM_COL32(28, 23, 18, 246), a), Alpha(IM_COL32(28, 23, 18, 246), a),
				Alpha(IM_COL32(14, 12, 10, 248), a), Alpha(IM_COL32(14, 12, 10, 248), a));
			dl->AddRect(p0, p1, Alpha(kGold, 0.55f * a), 0.0f, 0, 1.2f * k);
			dl->AddRect(ImVec2(p0.x + 4 * k, p0.y + 4 * k), ImVec2(p1.x - 4 * k, p1.y - 4 * k), Alpha(kGold, 0.16f * a), 0.0f, 0, 1.0f * k);
			for (const ImVec2 c : { p0, ImVec2(p1.x, p0.y), ImVec2(p0.x, p1.y), p1 }) {
				Diamond(dl, c, 5.0f * k, Alpha(kGold, 0.9f * a));
			}

			// ---- the heading: Hearthhub, or the mod whose entries these are
			const std::string title = g_page < 0 ? "HEARTHHUB" : g_mods[g_page].name;
			{
				std::string up = title;
				for (auto& c : up) {
					c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
				}
				up = Fit(g_f.title, up, w - 2 * 60.0f * k);
				const auto ts = Size(g_f.title, up.c_str());
				Text(dl, g_f.title, ImVec2(x0 + (w - ts.x) * 0.5f, y0 + 22.0f * k), Alpha(kGold, a), up.c_str());
				const char* sub = g_page < 0 ? (g_mods.empty() ? "No mods have joined yet" : "Choose a mod") : "Choose";
				const auto  ss = Size(g_f.text, sub);
				Text(dl, g_f.text, ImVec2(x0 + (w - ss.x) * 0.5f, y0 + 22.0f * k + ts.y + 2.0f * k), Alpha(kDim, a), sub);
				Rule(dl, x0 + 40 * k, x0 + w - 40 * k, y0 + headH - 8.0f * k, k, a);
				if (g_page >= 0) {  // a way back, top left
					const char* back = pad ? "B  Back" : "\xE2\x80\xB9  Back";
					const ImVec2 bp(x0 + 18 * k, y0 + 16 * k);
					const auto   bs = Size(g_f.text, back);
					const bool   hot = g_mx >= bp.x - 6 * k && g_mx <= bp.x + bs.x + 6 * k && g_my >= bp.y - 4 * k && g_my <= bp.y + bs.y + 4 * k;
					Text(dl, g_f.text, bp, Alpha(hot ? kGold : kFaint, a), back);
					if (hot && clicked && !g_done) {
						Back();
						return;
					}
				}
			}

			// ---- the rows
			const float ry0 = y0 + headH + 4.0f * k;
			if (RowCount() == 0) {
				const char* l1 = "Mods that support Hearthhub show up here:";
				const char* l2 = "Hearthsworn, Hearthquill, Hearthframe, Hearthshop,";
				const char* l3 = "Hearthsong and Skyrim Songs, in their latest versions.";
				float       y = ry0 + (rowH - 3 * 20.0f * k) * 0.5f;
				for (const char* l : { l1, l2, l3 }) {
					const auto s = Size(g_f.text, l);
					Text(dl, g_f.text, ImVec2(x0 + (w - s.x) * 0.5f, y), Alpha(kDim, a), l);
					y += 20.0f * k;
				}
			} else {
				g_sel = std::clamp(g_sel, 0, RowCount() - 1);
				if (g_sel < g_top) {
					g_top = g_sel;
				} else if (g_sel >= g_top + kMaxRows) {
					g_top = g_sel - kMaxRows + 1;
				}
				// the mouse over a row picks it out (only when it moved: the keys aren't fought)
				const int last = std::min(RowCount(), g_top + kMaxRows);
				int       hover = -1;
				for (int i = g_top; i < last; ++i) {
					const float ry = ry0 + (i - g_top) * rowH;
					if (g_mx >= x0 + 8 * k && g_mx <= x0 + w - 8 * k && g_my >= ry && g_my < ry + rowH) {
						hover = i;
					}
				}
				if (hover >= 0 && g_mouseMoved) {
					g_sel = hover;
				}
				if (clicked && hover >= 0 && !g_done) {
					g_sel = hover;
					Select(hover);
					if (!g_done) {
						return;  // into a mod's page: drawn next frame
					}
				}

				// the highlight glides to the chosen row
				const float target = ry0 + (g_sel - g_top) * rowH;
				g_selY = g_selY < 0.0f ? target : g_selY + (target - g_selY) * std::min(1.0f, a_dt * 18.0f);
				{
					const ImVec2 h0(x0 + 10 * k, g_selY + 3 * k), h1(x0 + w - 10 * k, g_selY + rowH - 3 * k);
					dl->AddRectFilledMultiColor(h0, h1, Alpha(kGold, 0.20f * a), Alpha(kGold, 0.03f * a), Alpha(kGold, 0.03f * a), Alpha(kGold, 0.20f * a));
					dl->AddRectFilled(h0, ImVec2(h0.x + 3 * k, h1.y), Alpha(kGold, 0.95f * a));
				}

				for (int i = g_top; i < last; ++i) {
					const float ry = ry0 + (i - g_top) * rowH;
					const bool  lit = i == g_sel;
					std::string name, desc, letterOf;
					std::uint32_t accent = 0;
					bool          more = false;
					if (g_page < 0) {
						const auto& mod = g_mods[i];
						name = mod.name;
						letterOf = mod.name;
						accent = mod.accent;
						if (mod.entries.size() == 1) {
							const auto& e = mod.entries.front();
							desc = e.label != mod.name ? (e.description.empty() ? e.label : e.label + " \xE2\x80\x94 " + e.description) : e.description;
						} else {
							more = true;
							for (const auto& e : mod.entries) {
								desc += (desc.empty() ? "" : ", ") + e.label;
							}
						}
					} else {
						const auto& e = g_mods[g_page].entries[i];
						name = e.label;
						letterOf = e.label;
						accent = e.accent ? e.accent : g_mods[g_page].accent;
						desc = e.description;
					}
					const float mr = 21.0f * k;
					Medallion(dl, ImVec2(x0 + pad16 + 12 * k + mr, ry + rowH * 0.5f), mr, accent, letterOf, lit, a);
					const float tx = x0 + pad16 + 12 * k + 2 * mr + 16 * k;
					const float tw = x0 + w - tx - 56 * k;
					const auto  ns = Size(g_f.name, name.c_str());
					const float ty = desc.empty() ? ry + (rowH - ns.y) * 0.5f : ry + rowH * 0.5f - ns.y + 1 * k;
					Text(dl, g_f.name, ImVec2(tx, ty), Alpha(lit ? kInk : IM_COL32(214, 206, 190, 255), a), Fit(g_f.name, name, tw).c_str());
					if (!desc.empty()) {
						Text(dl, g_f.text, ImVec2(tx, ty + ns.y + 3 * k), Alpha(lit ? kDim : kFaint, a), Fit(g_f.text, desc, tw).c_str());
					}
					// on the right: the row's number key, and an arrow where it leads to more
					if (const int num = i - g_top + 1; num <= 9 && !pad) {
						const std::string n = std::to_string(num);
						const auto        s = Size(g_f.text, n.c_str());
						const ImVec2      c(x0 + w - 30 * k, ry + rowH * 0.5f);
						dl->AddRect(ImVec2(c.x - 10 * k, c.y - 10 * k), ImVec2(c.x + 10 * k, c.y + 10 * k), Alpha(lit ? kGold : kFaint, 0.7f * a), 3 * k, 0, 1.0f * k);
						Text(dl, g_f.text, ImVec2(c.x - s.x * 0.5f, c.y - s.y * 0.5f), Alpha(lit ? kGold : kFaint, a), n.c_str());
					}
					if (more) {
						const char* arr = "\xE2\x80\xBA";
						Text(dl, g_f.name, ImVec2(x0 + w - (pad ? 30 : 52) * k, ry + (rowH - ns.y) * 0.5f), Alpha(lit ? kGold : kFaint, a), arr);
					}
					if (i + 1 < last) {
						dl->AddRectFilled(ImVec2(tx, ry + rowH - 0.5f * k), ImVec2(x0 + w - 24 * k, ry + rowH + 0.5f * k), Alpha(kGold, 0.07f * a));
					}
				}
				// more rows than fit: small arrows
				const float cx = x0 + w * 0.5f;
				if (g_top > 0) {
					const float ty = ry0 - 5 * k;
					dl->AddTriangleFilled(ImVec2(cx - 5 * k, ty + 2 * k), ImVec2(cx + 5 * k, ty + 2 * k), ImVec2(cx, ty - 3 * k), Alpha(kDim, a));
				}
				if (last < RowCount()) {
					const float ty = ry0 + shown * rowH + 3 * k;
					dl->AddTriangleFilled(ImVec2(cx - 5 * k, ty - 2 * k), ImVec2(cx + 5 * k, ty - 2 * k), ImVec2(cx, ty + 3 * k), Alpha(kDim, a));
				}
			}

			// ---- the hints along the bottom
			{
				const float fy = y0 + h - footH;
				dl->AddRectFilled(ImVec2(x0 + 24 * k, fy), ImVec2(x0 + w - 24 * k, fy + 1 * k), Alpha(kGold, 0.10f * a));
				std::string hint;
				if (pad) {
					hint = g_page < 0 ? "D-pad  Choose      A  Open      B  Close" : "D-pad  Choose      A  Open      B  Back";
				} else {
					const std::string key = Config::KeyName(Config::Get().hotkey);
					hint = g_page < 0 ? "\xE2\x86\x91\xE2\x86\x93  Choose      Enter  Open      Esc / " + key + "  Close" :
					                    "\xE2\x86\x91\xE2\x86\x93  Choose      Enter  Open      Backspace  Back";
				}
				const auto s = Size(g_f.text, hint.c_str());
				Text(dl, g_f.text, ImVec2(x0 + (w - s.x) * 0.5f, fy + (footH - s.y) * 0.5f), Alpha(kFaint, a), hint.c_str());
			}
		}

		// ---------------------------------------------------------------- Present
		void Render(IDXGISwapChain* a_sc)
		{
			if (!g_imguiReady && !g_imguiFailed) {
				if (!InitImGui() || !ImGui_ImplDX11_CreateDeviceObjects()) {
					g_imguiFailed = true;
					spdlog::error("ImGui failed to initialise: the launcher can't be drawn");
					return;
				}
				g_imguiReady = true;
			}
			if (g_imguiFailed) {
				return;
			}
			ID3D11Texture2D* back = nullptr;
			if (FAILED(a_sc->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) || !back) {
				return;
			}
			D3D11_TEXTURE2D_DESC bd{};
			back->GetDesc(&bd);
			g_screenW = static_cast<float>(bd.Width);
			g_screenH = static_cast<float>(bd.Height);

			// the scale (screen height, and the size setting): the fonts are rebuilt for it
			const float k = std::max(0.5f, g_screenH / 1080.0f) * Config::Get().uiScale;
			if (std::abs(k - g_f.k) > 0.001f) {
				BuildFonts(k);
				ImGui_ImplDX11_InvalidateDeviceObjects();
			}

			auto&       io = ImGui::GetIO();
			const auto  now = std::chrono::steady_clock::now();
			const float dt = g_lastFrame.time_since_epoch().count() ? std::chrono::duration<float>(now - g_lastFrame).count() : 1.0f / 60.0f;
			g_lastFrame = now;
			io.DisplaySize = ImVec2(g_screenW, g_screenH);
			io.DeltaTime = std::clamp(dt, 1.0f / 1000.0f, 0.5f);

			if (const auto serial = g_openSerial.load(); serial != g_seenSerial) {
				g_seenSerial = serial;
				Reset();
			}
			io.MouseDrawCursor = !g_lastPad;
			io.AddMousePosEvent(g_lastPad ? -FLT_MAX : g_mx, g_lastPad ? -FLT_MAX : g_my);

			ImGui_ImplDX11_NewFrame();
			ImGui::NewFrame();
			Frame(io.DeltaTime);
			io.AddMousePosEvent(g_lastPad ? -FLT_MAX : g_mx, g_lastPad ? -FLT_MAX : g_my);  // (the cursor where it is now)
			ImGui::Render();

			// An upscaler (DLSS/FSR through the game's dynamic resolution) has the frame drawn into the top-left part of
			// the buffer and stretches it afterwards: drawn at full size, the launcher came out enlarged and cut off.
			// Laid out at full size, then shrunk by the same scale, the stretch brings it back (as Skyrim Songs does).
			{
				float rx = 1.0f, ry = 1.0f;
				if (auto* state = RE::BSGraphics::State::GetSingleton()) {
					rx = state->GetRuntimeData().dynamicResolutionWidthRatio;
					ry = state->GetRuntimeData().dynamicResolutionHeightRatio;
				}
				if (rx >= 0.25f && rx <= 1.0f && ry >= 0.25f && ry <= 1.0f && (rx < 0.995f || ry < 0.995f)) {
					auto* dd = ImGui::GetDrawData();
					for (int i = 0; i < dd->CmdListsCount; ++i) {
						for (auto& v : dd->CmdLists[i]->VtxBuffer) {
							v.pos.x *= rx;
							v.pos.y *= ry;
						}
					}
					dd->ScaleClipRects(ImVec2(rx, ry));
				}
			}

			// a "typeless" back buffer (upscalers and frame generation use them) needs the format named for a view
			D3D11_RENDER_TARGET_VIEW_DESC  rd{};
			D3D11_RENDER_TARGET_VIEW_DESC* prd = nullptr;
			{
				DXGI_FORMAT typed = DXGI_FORMAT_UNKNOWN;
				switch (bd.Format) {
				case DXGI_FORMAT_R8G8B8A8_TYPELESS: typed = DXGI_FORMAT_R8G8B8A8_UNORM; break;
				case DXGI_FORMAT_B8G8R8A8_TYPELESS: typed = DXGI_FORMAT_B8G8R8A8_UNORM; break;
				case DXGI_FORMAT_R10G10B10A2_TYPELESS: typed = DXGI_FORMAT_R10G10B10A2_UNORM; break;
				case DXGI_FORMAT_R16G16B16A16_TYPELESS: typed = DXGI_FORMAT_R16G16B16A16_FLOAT; break;
				default: break;
				}
				if (typed != DXGI_FORMAT_UNKNOWN) {
					rd.Format = typed;
					rd.ViewDimension = bd.SampleDesc.Count > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
					prd = &rd;
				}
			}
			ID3D11RenderTargetView* rtv = nullptr;
			const HRESULT           hr = g_dev->CreateRenderTargetView(back, prd, &rtv);
			back->Release();
			if (FAILED(hr) || !rtv) {
				static bool s_said = false;
				if (!s_said) {
					s_said = true;
					spdlog::warn("Can't draw on the back buffer (format {}, error {:08X})", static_cast<int>(bd.Format), static_cast<std::uint32_t>(hr));
				}
				return;
			}
			// draw, then put back what was bound: whatever presents after us (ENB, an upscaler) gets the state it left
			ID3D11RenderTargetView* oldRtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
			ID3D11DepthStencilView* oldDsv = nullptr;
			g_ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oldRtv, &oldDsv);
			UINT           nvp = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
			D3D11_VIEWPORT oldVp[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
			g_ctx->RSGetViewports(&nvp, oldVp);
			g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
			ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
			rtv->Release();
			g_ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oldRtv, oldDsv);
			g_ctx->RSSetViewports(nvp, oldVp);
			for (auto* v : oldRtv) {
				if (v) {
					v->Release();
				}
			}
			if (oldDsv) {
				oldDsv->Release();
			}
		}
	}

	// ==================================================================== public
	void OnPresent(IDXGISwapChain* a_sc)
	{
		if (a_sc != g_sc) {
			// the first swap chain, or a new one (an upscaler or frame generation can put its own in place of the
			// game's): follow the one presenting on the game's window
			static HWND          s_window = nullptr;
			DXGI_SWAP_CHAIN_DESC desc{};
			if (FAILED(a_sc->GetDesc(&desc)) || !desc.OutputWindow || (s_window && desc.OutputWindow != s_window)) {
				return;
			}
			ID3D11Device* scDev = nullptr;
			if (FAILED(a_sc->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&scDev))) || !scDev) {
				return;
			}
			// draw with the game's own device and context (with ENB, the swap chain's device is ENB's wrapper, and
			// drawing on that goes past ENB, which then covers it)
			ID3D11Device*        dev = scDev;
			ID3D11DeviceContext* gameCtx = nullptr;
			if (auto* renderer = RE::BSGraphics::Renderer::GetSingleton()) {
				auto& rdata = renderer->GetRuntimeData();
				if (rdata.forwarder && rdata.context) {
					dev = reinterpret_cast<ID3D11Device*>(rdata.forwarder);
					gameCtx = reinterpret_cast<ID3D11DeviceContext*>(rdata.context);
					dev->AddRef();
					scDev->Release();
				}
			}
			if (!g_sc) {
				g_dev = dev;
				if (gameCtx) {
					g_ctx = gameCtx;
					g_ctx->AddRef();
				} else {
					g_dev->GetImmediateContext(&g_ctx);
				}
				spdlog::info("Attached to the game's swap chain ({}x{}, format {})", desc.BufferDesc.Width, desc.BufferDesc.Height, static_cast<int>(desc.BufferDesc.Format));
			} else if (dev != g_dev) {
				spdlog::info("The swap chain changed to another device: moving there");
				if (g_imguiReady) {
					ImGui_ImplDX11_Shutdown();
				}
				if (g_ctx) {
					g_ctx->Release();
				}
				g_dev->Release();
				g_dev = dev;
				if (gameCtx) {
					g_ctx = gameCtx;
					g_ctx->AddRef();
				} else {
					g_dev->GetImmediateContext(&g_ctx);
				}
				if (g_imguiReady && (!ImGui_ImplDX11_Init(g_dev, g_ctx) || !ImGui_ImplDX11_CreateDeviceObjects())) {
					g_imguiFailed = true;
					spdlog::error("ImGui failed to move to the new device");
				}
			} else {
				dev->Release();
			}
			s_window = desc.OutputWindow;
			g_sc = a_sc;
			g_screenW = static_cast<float>(desc.BufferDesc.Width);
			g_screenH = static_cast<float>(desc.BufferDesc.Height);
		}
		if (!g_open) {
			return;
		}
		Render(a_sc);
	}

	bool InstallInput()
	{
		const bool hooked = SafeInstallDispatchHook();
		if (hooked) {
			spdlog::info("Input hook installed: the launcher has the keys while it's up");
		} else {
			spdlog::warn("Input hook not installed: reading keys from an event sink (they also reach the game)");
		}
		static InputSink sink;
		if (auto* mgr = RE::BSInputDeviceManager::GetSingleton()) {
			mgr->AddEventSink(&sink);
			return true;
		}
		return hooked;
	}

	void OnGameLoaded()
	{
		g_gameLoaded = true;
		ApplyOpen(false);
		g_padHeld = 0;
		g_padDrop = 0;
	}

	bool IsOpen() { return g_open; }

	void OpenWhenPlaying() { g_openPending = NowMs(); }

	int SehFilter(EXCEPTION_POINTERS* a_info, const char* a_where)
	{
		const auto* rec = a_info ? a_info->ExceptionRecord : nullptr;
		const auto  addr = rec ? reinterpret_cast<std::uintptr_t>(rec->ExceptionAddress) : 0;
		HMODULE     mod = nullptr;
		char        modPath[MAX_PATH]{};
		if (addr && ::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
						reinterpret_cast<LPCSTR>(addr), &mod)) {
			::GetModuleFileNameA(mod, modPath, MAX_PATH);
		}
		const auto offset = mod ? addr - reinterpret_cast<std::uintptr_t>(mod) : addr;
		spdlog::critical("CRASH CAUGHT in {}: exception 0x{:08X} at {}+0x{:X} - this part is now switched off so the game keeps running", a_where,
			rec ? static_cast<std::uint32_t>(rec->ExceptionCode) : 0u, std::filesystem::path(modPath).filename().string(), offset);
		return EXCEPTION_EXECUTE_HANDLER;
	}
}
