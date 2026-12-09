// Hearthhub - one key for all of evodube's menus in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Registry.h"

#include "Config.h"

namespace Registry
{
	namespace
	{
		struct Slot
		{
			Entry info;
			void* ctx = nullptr;
			bool (*open)(void*) = nullptr;
			void (*close)(void*) = nullptr;
			bool (*isOpen)(void*) = nullptr;
			void (*setNative)(void*, bool) = nullptr;
		};

		std::mutex        g_mtx;
		std::vector<Slot> g_slots;

		std::string S(const char* a_s) { return a_s ? std::string(a_s) : std::string(); }

		std::string Lower(std::string a_s)
		{
			for (auto& c : a_s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_s;
		}

		void SortLocked()
		{
			std::stable_sort(g_slots.begin(), g_slots.end(), [](const Slot& a, const Slot& b) {
				const auto ma = Lower(a.info.modName), mb = Lower(b.info.modName);
				if (ma != mb) {
					return ma < mb;
				}
				return a.info.order < b.info.order;
			});
		}

		// Calls a mod back, outside our lock (it may call us), and survives a mod that crashes in it.
		template <class F>
		bool Guarded(const char* a_what, const std::string& a_id, F&& a_f)
		{
			__try {
				a_f();
				return true;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				spdlog::error("{} crashed in {}'s callback - it's left alone from now on", a_what, a_id);
				return false;
			}
		}

		void TellNative(const std::string& a_id, void* a_ctx, void (*a_fn)(void*, bool), bool a_on)
		{
			if (!a_fn) {
				return;
			}
			if (!Guarded("SetNativeKeyEnabled", a_id, [&] { a_fn(a_ctx, a_on); })) {
				std::lock_guard lk(g_mtx);
				for (auto& s : g_slots) {
					if (s.info.id == a_id) {
						s.setNative = nullptr;
					}
				}
			}
		}

		// ---------------------------------------------------------------- the interface handed to mods
		bool RegisterEntry(const HearthhubAPI::EntryV1* a_e)
		{
			if (!a_e || a_e->size < offsetof(HearthhubAPI::EntryV1, SetNativeKeyEnabled) + sizeof(void*) || !a_e->id || !*a_e->id ||
				!a_e->modName || !*a_e->modName || !a_e->Open) {
				spdlog::warn("A mod tried to join with an incomplete entry (id {})", a_e && a_e->id ? a_e->id : "none");
				return false;
			}
			Slot s;
			s.info.id = a_e->id;
			s.info.modName = a_e->modName;
			s.info.label = a_e->label && *a_e->label ? a_e->label : a_e->modName;
			s.info.description = S(a_e->description);
			s.info.nativeKey = S(a_e->nativeKey);
			s.info.order = a_e->order;
			s.info.flags = a_e->flags;
			s.info.accent = a_e->accent & 0xFFFFFF;
			s.info.managed = Config::Managed(s.info.id);
			s.ctx = a_e->context;
			s.open = a_e->Open;
			s.close = a_e->Close;
			s.isOpen = a_e->IsOpen;
			s.setNative = a_e->SetNativeKeyEnabled;
			const std::string id = s.info.id;
			const bool        managed = s.info.managed;
			auto* const       ctx = s.ctx;
			auto* const       setNative = s.setNative;
			{
				std::lock_guard lk(g_mtx);
				const auto      it = std::find_if(g_slots.begin(), g_slots.end(), [&](const Slot& o) { return o.info.id == id; });
				if (it != g_slots.end()) {
					*it = std::move(s);
				} else {
					g_slots.push_back(std::move(s));
				}
				SortLocked();
			}
			spdlog::info("Joined: {} ({}){}", id, managed ? "in the launcher, its own key off" : "not in the launcher, its own key on",
				setNative ? "" : " - it can't switch its own key off");
			TellNative(id, ctx, setNative, !managed);
			return true;
		}

		bool IsManaged(const char* a_id)
		{
			if (!a_id) {
				return false;
			}
			std::lock_guard lk(g_mtx);
			for (const auto& s : g_slots) {
				if (s.info.id == a_id) {
					return s.info.managed;
				}
			}
			return false;
		}

		void SetNativeKey(const char* a_id, const char* a_key)
		{
			if (!a_id) {
				return;
			}
			std::lock_guard lk(g_mtx);
			for (auto& s : g_slots) {
				if (s.info.id == a_id) {
					s.info.nativeKey = S(a_key);
				}
			}
		}

		const HearthhubAPI::InterfaceV1 g_interface{ HearthhubAPI::kInterfaceVersion, &RegisterEntry, &IsManaged, &SetNativeKey };
	}

	const HearthhubAPI::InterfaceV1* Interface() { return &g_interface; }

	std::vector<Entry> All()
	{
		std::lock_guard    lk(g_mtx);
		std::vector<Entry> out;
		out.reserve(g_slots.size());
		for (const auto& s : g_slots) {
			out.push_back(s.info);
		}
		return out;
	}

	std::vector<Mod> Launcher()
	{
		std::vector<Mod> out;
		for (auto& e : All()) {
			if (!e.managed) {
				continue;
			}
			if (out.empty() || out.back().name != e.modName) {
				out.push_back({ e.modName, e.accent, {} });
			}
			out.back().entries.push_back(std::move(e));
		}
		return out;
	}

	std::size_t Count()
	{
		std::lock_guard lk(g_mtx);
		return g_slots.size();
	}

	void SetManaged(const std::string& a_id, bool a_on)
	{
		void* ctx = nullptr;
		void (*setNative)(void*, bool) = nullptr;
		{
			std::lock_guard lk(g_mtx);
			for (auto& s : g_slots) {
				if (s.info.id == a_id) {
					if (s.info.managed == a_on) {
						return;
					}
					s.info.managed = a_on;
					ctx = s.ctx;
					setNative = s.setNative;
				}
			}
		}
		Config::SetManaged(a_id, a_on);
		spdlog::info("{}: {}", a_id, a_on ? "in the launcher, its own key off" : "out of the launcher, its own key on again");
		TellNative(a_id, ctx, setNative, !a_on);
	}

	bool Open(const std::string& a_id)
	{
		Slot copy;
		{
			std::lock_guard lk(g_mtx);
			const auto      it = std::find_if(g_slots.begin(), g_slots.end(), [&](const Slot& s) { return s.info.id == a_id; });
			if (it == g_slots.end() || !it->open) {
				return false;
			}
			copy = *it;
		}
		bool ok = false;
		if (!Guarded("Open", a_id, [&] { ok = copy.open(copy.ctx); })) {
			std::lock_guard lk(g_mtx);
			for (auto& s : g_slots) {
				if (s.info.id == a_id) {
					s.open = nullptr;
				}
			}
		}
		spdlog::info("Picked {}: {}", a_id, ok ? "opened" : "it can't open right now");
		if (!ok) {
			const auto msg = fmt::format("{}: can't open that right now.", copy.info.modName);
			RE::SendHUDMessage::ShowHUDMessage(msg.c_str());
		}
		return ok;
	}

	bool AnyOpen()
	{
		std::vector<Slot> slots;
		{
			std::lock_guard lk(g_mtx);
			slots = g_slots;
		}
		for (const auto& s : slots) {
			bool open = false;
			if (s.info.managed && s.isOpen && Guarded("IsOpen", s.info.id, [&] { open = s.isOpen(s.ctx); }) && open) {
				return true;
			}
		}
		return false;
	}

	void CloseOpen()
	{
		std::vector<Slot> slots;
		{
			std::lock_guard lk(g_mtx);
			slots = g_slots;
		}
		for (const auto& s : slots) {
			bool open = false;
			if (s.info.managed && s.isOpen && s.close && Guarded("IsOpen", s.info.id, [&] { open = s.isOpen(s.ctx); }) && open) {
				spdlog::info("Launcher key: closing {}", s.info.id);
				Guarded("Close", s.info.id, [&] { s.close(s.ctx); });
			}
		}
	}
}

// What a mod looks up (HearthhubAPI::Get): GetProcAddress(GetModuleHandle("Hearthhub.dll"), "Hearthhub_GetInterface").
extern "C" __declspec(dllexport) const HearthhubAPI::InterfaceV1* Hearthhub_GetInterface(std::uint32_t a_version)
{
	return a_version >= 1 && a_version <= HearthhubAPI::kInterfaceVersion ? Registry::Interface() : nullptr;
}
