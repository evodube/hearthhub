// Hearthhub - one key for all of evodube's menus in Skyrim Special Edition.
// Copyright (C) 2026 evodube
//
// This program is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License as published by the Free Software Foundation, either version 3 of the
// License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without
// even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
// General Public License for more details.
//
// You should have received a copy of the GNU General Public License along with this program (LICENSE.txt).
// If not, see <https://www.gnu.org/licenses/>.

#include "Config.h"
#include "Launcher.h"
#include "Menu.h"
#include "Registry.h"
#include "WebUi.h"

// One DLL for every version: CommonLibSSE-NG built for SE and AE, every game address from Address Library by ID, and the
// plugin declared version-independent, so it loads on 1.5.97, every 1.6 release and 1.7, Steam and GOG.
namespace
{
	void SetupLog()
	{
		auto path = SKSE::log::log_directory();
		if (!path) {
			return;
		}
		*path /= "Hearthhub.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("global log", std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);
		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%H:%M:%S.%e] [%l] %v");
	}

	// ------------------------------------------------------------------ Present hook (as in Skyrim Songs)
	using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
	// each swap chain class's own Present (an upscaler's swap chain is another class from the game's)
	std::mutex                  g_presentMtx;
	std::map<void**, PresentFn> g_originals;
	PresentFn                   g_originalPresent = nullptr;
	std::atomic<bool>           g_presentDisabled{ false };
	std::atomic<std::int64_t>   g_presentAt{ 0 };

	std::int64_t NowMs()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}

	void SafeOnPresent(IDXGISwapChain* a_sc)
	{
		__try {
			Launcher::OnPresent(a_sc);
		} __except (Launcher::SehFilter(GetExceptionInformation(), "OnPresent")) {
			g_presentDisabled = true;
		}
	}

	// Drawn in Present when it's reached (the last moment before the frame is shown, after ENB and upscalers have
	// composited theirs), else at the game's end of frame (Community Shaders takes Present over).
	HRESULT STDMETHODCALLTYPE HookedPresent(IDXGISwapChain* a_sc, UINT a_sync, UINT a_flags)
	{
		if (g_presentAt.exchange(NowMs()) == 0) {
			spdlog::info("Present hook running: the launcher is drawn there");
		}
		if (!g_presentDisabled) {
			SafeOnPresent(a_sc);
		}
		PresentFn orig = g_originalPresent;
		{
			std::lock_guard lk(g_presentMtx);
			if (auto it = g_originals.find(*reinterpret_cast<void***>(a_sc)); it != g_originals.end()) {
				orig = it->second;
			}
		}
		return orig(a_sc, a_sync, a_flags);
	}

	bool PatchPresentSlot(IDXGISwapChain* a_sc)
	{
		auto**          vtable = *reinterpret_cast<void***>(a_sc);
		std::lock_guard lk(g_presentMtx);
		if (vtable[8] == reinterpret_cast<void*>(&HookedPresent) || g_originals.contains(vtable)) {
			return true;  // hooked already (maybe with another mod's hook in front of ours: the chain is left as it is)
		}
		DWORD old = 0;
		if (!::VirtualProtect(&vtable[8], sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) {
			spdlog::error("VirtualProtect failed ({})", ::GetLastError());
			return false;
		}
		g_originals[vtable] = reinterpret_cast<PresentFn>(vtable[8]);
		if (!g_originalPresent) {
			g_originalPresent = reinterpret_cast<PresentFn>(vtable[8]);
		}
		vtable[8] = reinterpret_cast<void*>(&HookedPresent);
		::VirtualProtect(&vtable[8], sizeof(void*), old, &old);
		return true;
	}

	bool SafePatch(IDXGISwapChain* a_sc)
	{
		__try {
			return PatchPresentSlot(a_sc);
		} __except (Launcher::SehFilter(GetExceptionInformation(), "PatchPresent")) {
			return false;
		}
	}

	IDXGISwapChain* GameSwapChain()
	{
		auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
		return renderer ? reinterpret_cast<IDXGISwapChain*>(renderer->GetRuntimeData().renderWindows[0].swapChain) : nullptr;
	}

	// ------------------------------------------------------------------ the game's end of frame (BSGraphics::Renderer::End)
	using EndFn = void (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t);
	EndFn             g_originalEnd = nullptr;
	std::atomic<bool> g_framesSeen{ false };

	void OnFrame()
	{
		if (!g_framesSeen.exchange(true)) {
			spdlog::info("Frame hook running");
		}
		// a swap chain put in place of the game's (an upscaler, frame generation): hook its Present too
		static IDXGISwapChain* s_last = nullptr;
		if (auto* sc = GameSwapChain(); sc && sc != s_last) {
			if (s_last) {
				spdlog::info("The game's swap chain was replaced; hooking the new one");
			}
			s_last = sc;
			SafePatch(sc);
		}
		// drawn here only while Present isn't being reached
		if (!g_presentDisabled && NowMs() - g_presentAt.load() > 250) {
			if (auto* sc = GameSwapChain()) {
				SafeOnPresent(sc);
			}
		}
	}

	void HookedEnd(std::uintptr_t a1, std::uintptr_t a2, std::uintptr_t a3, std::uintptr_t a4)
	{
		g_originalEnd(a1, a2, a3, a4);
		OnFrame();
	}

	bool SafeInstallFrameHook()
	{
		__try {
			REL::Relocation<std::uintptr_t> target{ RELOCATION_ID(75461, 77246), 0x9 };
			if (*reinterpret_cast<const std::uint8_t*>(target.address()) != 0xE8) {
				return false;
			}
			g_originalEnd = reinterpret_cast<EndFn>(SKSE::GetTrampoline().write_call<5>(target.address(), &HookedEnd));
			return g_originalEnd != nullptr;
		} __except (Launcher::SehFilter(GetExceptionInformation(), "InstallFrameHook")) {
			return false;
		}
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kPostLoad:
			spdlog::info("Every plugin is loaded: mods join Hearthhub now");
			break;
		case SKSE::MessagingInterface::kDataLoaded:
			{
				Menu::Register();
				WebUi::Startup();  // the launcher's page in Magelight UI, if it's installed
				const bool input = Launcher::InstallInput();
				const bool frame = SafeInstallFrameHook();
				auto*      sc = GameSwapChain();
				const bool present = sc && SafePatch(sc);
				spdlog::info("Hooks: input {}, end of frame {}, Present {}", input ? "in" : "FAILED", frame ? "in" : "FAILED", present ? "in" : "FAILED");
				const auto all = Registry::All();
				spdlog::info("{} entr{} joined:", all.size(), all.size() == 1 ? "y" : "ies");
				for (const auto& e : all) {
					spdlog::info("  {} - {} ({})", e.modName, e.label, e.managed ? "in the launcher" : "not in it");
				}
			}
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			Launcher::OnGameLoaded();
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	SetupLog();
	spdlog::info("Hearthhub {} loaded (game {})", SKSE::PluginDeclaration::GetSingleton()->GetVersion().string("."sv),
		REL::Module::get().version().string("."sv));
	SKSE::AllocTrampoline(256);  // the end-of-frame and input hooks, and up to 8 re-wraps of the input hook
	Config::Load();
	if (!SKSE::GetMessagingInterface()->RegisterListener(OnMessage)) {
		spdlog::error("Could not register with the SKSE messaging interface");
		return false;
	}
	return true;
}
