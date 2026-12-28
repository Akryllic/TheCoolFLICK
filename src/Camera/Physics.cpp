#include "Camera/Physics.h"

#include "Camera/Manager.h"
#include "System/Freeze.h"

namespace Physics
{
	namespace
	{
		// Whether the camera session wants physics, and the game is paused so they'd otherwise stop. Not while a freeze holds them, as a
		// frozen actor's physics would carry on moving while they hold still
		bool IsWanted(RE::UI* a_ui, RE::Main* a_main)
		{
			return MANAGER(Camera)->RunsPhysics() && !MANAGER(Freeze)->HoldsPhysics() &&
			       (a_ui->GameIsPaused() || a_main->GetRuntimeData().freezeTime);
		}

		// ==================================================
		// FSMP
		// ==================================================

		// The call FSMP hooks to step its physics each frame (its MainHooks::UpdateHook1)
		std::uintptr_t CallSite()
		{
			static const REL::Relocation<std::uintptr_t> site{ REL::VariantID(35551, 36544, 0x5B6D70), REL::VariantOffset(0x11F, 0x160, 0x11F) };
			return site.address();
		}

		// Verify the patch site still begins with a 5-byte relative CALL (0xE8) before reading or replacing it
		bool IsRelativeCall(std::uintptr_t a_site)
		{
			return a_site != 0 && *reinterpret_cast<const std::uint8_t*>(a_site) == 0xE8;
		}

		// Where the call goes now, which changes with each hook on it
		std::uintptr_t CallTarget()
		{
			const auto site = CallSite();
			if (!IsRelativeCall(site))
				return 0;
			return site + 5 + *reinterpret_cast<const std::int32_t*>(site + 1);
		}

		// What FSMP reads to decide whether the game is paused, and the frame time it steps by, as the game had them, when it's stepped in
		// a paused session. And whether the player's weapon was sheathed, whenever a session shows them
		struct Saved
		{
			bool                unpaused   = false;
			std::uint32_t       pauses     = 0;
			bool                freezeTime = false;
			float               delta      = 0.0f;
			std::optional<bool> sheathed;
		};
		thread_local std::optional<Saved> g_saved;
		thread_local int                  g_outerDepth = 0;

		std::uintptr_t    g_innerTarget = 0;
		std::atomic<bool> g_fsmpActive{ false };  // both hooks are on, with FSMP's between them

		void RestoreSaved(RE::Main* a_main)
		{
			if (!g_saved)
				return;

			if (g_saved->unpaused) {
				if (auto ui = RE::UI::GetSingleton())
					ui->numPausesGame = g_saved->pauses;
				if (auto timer = RE::BSTimer::GetSingleton())
					timer->delta = g_saved->delta;
				if (a_main)
					a_main->GetRuntimeData().freezeTime = g_saved->freezeTime;
			}
			if (auto camera = RE::PlayerCamera::GetSingleton(); camera && g_saved->sheathed)
				camera->GetRuntimeData2().isWeapSheathed = *g_saved->sheathed;
			g_saved.reset();
		}

		struct Inner
		{
			static void thunk(RE::Main* a_main)
			{
				func(a_main);

				// Single atomic fast-path when FSMP integration is inactive or no camera session is active
				if (!g_fsmpActive.load(std::memory_order_relaxed) || !MANAGER(Camera)->HasActiveSession())
					return;
				if (g_outerDepth != 1 || g_saved.has_value())
					return;

				auto ui     = RE::UI::GetSingleton();
				auto timer  = RE::BSTimer::GetSingleton();
				auto camera = RE::PlayerCamera::GetSingleton();
				if (!a_main || !ui || !timer)
					return;

				const bool paused = IsWanted(ui, a_main);
				const bool shown  = camera && MANAGER(Camera)->IsSubject(RE::PlayerCharacter::GetSingleton());
				if (!paused && !shown)
					return;

				g_saved = Saved{};
				if (paused) {
					auto& runtime       = a_main->GetRuntimeData();
					g_saved->unpaused   = true;
					g_saved->pauses     = ui->numPausesGame;
					g_saved->freezeTime = runtime.freezeTime;
					g_saved->delta      = timer->delta;
					ui->numPausesGame   = 0;
					runtime.freezeTime  = false;
					// A paused game's frame time, so FSMP steps by the time that really passed
					timer->delta = timer->realTimeDelta;
				}

				// FSMP caps how fast the player's skeleton turns while the weapon is sheathed, so a dragged subject swung round late
				// and caught up after, paused or not (Skyrim Souls). Seen as drawn for its step, it follows the turn
				if (shown)
					g_saved->sheathed = std::exchange(camera->GetRuntimeData2().isWeapSheathed, false);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct Outer
		{
			static void thunk(RE::Main* a_main)
			{
				struct RestoreGuard
				{
					RE::Main* main;
					~RestoreGuard()
					{
						if (g_outerDepth == 1)
							RestoreSaved(main);
						--g_outerDepth;
					}
				};

				++g_outerDepth;
				RestoreGuard guard{ a_main };
				func(a_main);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// ==================================================
		// CBPC
		// ==================================================

		using MenuSource = RE::BSTEventSource<RE::MenuOpenCloseEvent>;
		using MenuSink   = RE::BSTEventSink<RE::MenuOpenCloseEvent>;

		std::uintptr_t             g_cbpcBase = 0;
		std::size_t                g_cbpcSize = 0;
		MenuSink*                  g_cbpcSink = nullptr;
		std::atomic<bool>          g_cbpcRunning{ false };  // CBPC has been told RaceMenu is open
		std::atomic<bool>          g_cbpcTaskQueued{ false };
		std::atomic<std::uint64_t> g_loadGen{ 0 };

		// CBPC's sink is the one whose code lives in its DLL. Runs on the main thread, never under frameLock.
		MenuSink* FindCbpcSink(MenuSource* a_source)
		{
			if (!a_source)
				return nullptr;
			if (g_cbpcSink)
				return g_cbpcSink;
			RE::BSSpinLockGuard locker(a_source->lock);
			for (auto sink : a_source->sinks) {
				const auto vtable = sink ? *reinterpret_cast<std::uintptr_t*>(sink) : 0;
				if (vtable >= g_cbpcBase && vtable < g_cbpcBase + g_cbpcSize) {
					g_cbpcSink = sink;
					return sink;
				}
			}
			return nullptr;
		}

		void SyncCbpcOnMainThread(std::uint64_t a_gen)
		{
			g_cbpcTaskQueued.store(false, std::memory_order_release);

			if (g_loadGen.load(std::memory_order_acquire) != a_gen)
				return;

			auto* ui   = RE::UI::GetSingleton();
			auto* main = RE::Main::GetSingleton();
			if (!g_cbpcBase || !ui || !main)
				return;

			// The real RaceMenu runs CBPC itself, and its own close will stop CBPC cleanly
			if (ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME)) {
				g_cbpcRunning.store(false, std::memory_order_relaxed);
				return;
			}

			const bool wanted  = IsWanted(ui, main);
			const bool running = g_cbpcRunning.load(std::memory_order_relaxed);
			if (wanted == running)
				return;

			auto* source = static_cast<MenuSource*>(ui);
			auto* sink   = FindCbpcSink(source);
			if (!sink)
				return;

			RE::MenuOpenCloseEvent event{};
			event.menuName = RE::RaceSexMenu::MENU_NAME;
			event.opening  = wanted;
			sink->ProcessEvent(&event, source);

			g_cbpcRunning.store(wanted, std::memory_order_relaxed);
		}
	}

	void OnPostLoad()
	{
		if (GetModuleHandleW(L"hdtSMP64.dll")) {
			const auto site = CallSite();
			if (IsRelativeCall(site)) {
				stl::write_thunk_call<Inner>(site);
				g_innerTarget = CallTarget();
			} else {
				logger::warn("FSMP frame call site does not start with 0xE8; skipping FSMP pause hook");
			}
		}

		if (const auto module = GetModuleHandleW(L"cbp.dll")) {
			const auto base = reinterpret_cast<std::uintptr_t>(module);
			const auto dos  = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
			if (dos && dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew > 0) {
				const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
				if (nt && nt->Signature == IMAGE_NT_SIGNATURE) {
					g_cbpcBase = base;
					g_cbpcSize = nt->OptionalHeader.SizeOfImage;
					logger::info("CBPC found, so its physics run in paused camera sessions that ask for them");
				}
			}
		}
	}

	void OnDataLoaded()
	{
		if (!g_innerTarget)
			return;

		const auto site = CallSite();
		if (!IsRelativeCall(site)) {
			logger::warn("FSMP frame call site changed to non-CALL instruction; skipping outer hook");
			return;
		}

		// Nothing hooked the call after the inner hook, so FSMP isn't between them and there's nothing to do
		if (CallTarget() == g_innerTarget) {
			logger::info("FSMP didn't hook its frame call after FUCK, so its physics stay paused with the game");
			return;
		}

		stl::write_thunk_call<Outer>(site);
		g_fsmpActive.store(true, std::memory_order_release);
		logger::info("FSMP found, so its physics run in paused camera sessions that ask for them");
	}

	void OnFrame()
	{
		if (!g_cbpcBase)
			return;

		// Idle fast-path: skip UI/Main lookups when CBPC is neither running nor requested
		const bool running = g_cbpcRunning.load(std::memory_order_relaxed);
		if (!running && !MANAGER(Camera)->RunsPhysics())
			return;

		auto* ui   = RE::UI::GetSingleton();
		auto* main = RE::Main::GetSingleton();
		if (!ui || !main)
			return;

		if (ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME)) {
			g_cbpcRunning.store(false, std::memory_order_relaxed);
			return;
		}

		const bool wanted = IsWanted(ui, main);
		if (wanted != running && !g_cbpcTaskQueued.exchange(true, std::memory_order_acq_rel)) {
			// Dispatch off the render thread so MenuOpenCloseEvent::lock is never acquired under frameLock
			const auto gen = g_loadGen.load(std::memory_order_acquire);
			if (auto* task = SKSE::GetTaskInterface()) {
				task->AddTask([gen]() { SyncCbpcOnMainThread(gen); });
			} else {
				g_cbpcTaskQueued.store(false, std::memory_order_release);
			}
		}
	}

	void OnPreLoadGame()
	{
		g_loadGen.fetch_add(1, std::memory_order_acq_rel);
		g_cbpcTaskQueued.store(false, std::memory_order_release);

		// Close CBPC's synthetic RaceMenu state before dropping the cached sink so CBPC
		// does not stay stuck in RaceMenu mode across the save load
		if (g_cbpcRunning.exchange(false, std::memory_order_acq_rel) && g_cbpcBase) {
			if (auto* ui = RE::UI::GetSingleton(); ui && !ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME)) {
				auto* source = static_cast<MenuSource*>(ui);
				if (auto* sink = FindCbpcSink(source)) {
					RE::MenuOpenCloseEvent event{};
					event.menuName = RE::RaceSexMenu::MENU_NAME;
					event.opening  = false;
					sink->ProcessEvent(&event, source);
				}
			}
		}

		g_cbpcSink = nullptr;
	}
}
