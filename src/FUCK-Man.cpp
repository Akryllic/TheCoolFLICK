#include "FUCK-Host.h"
#include "FUCK-Man.h"
#include "FUCK-Windows.h"

#include "Camera/Manager.h"

#include "HUD/HudStudio.h"
#include "HUD/ScaleformHUD.h"

#include "ImGui/Audio.h"
#include "ImGui/IconsFonts.h"
#include "ImGui/Renderer.h"
#include "ImGui/Styles.h"
#include "ImGui/Util.h"
#include "ImGui/Widgets.h"

#include "System/Hotkeys.h"
#include "System/Input.h"
#include "System/Settings.h"
#include "System/Utils.h"

#include "API/IconsFontAwesome6.h"

// Auto-Close list for Game Menus
static constexpr std::array<std::string_view, 18> s_closeOnOpen = {
	RE::ContainerMenu::MENU_NAME.data(),   RE::JournalMenu::MENU_NAME.data(),
	RE::InventoryMenu::MENU_NAME.data(),   RE::MapMenu::MENU_NAME.data(),
	RE::DialogueMenu::MENU_NAME.data(),    RE::MagicMenu::MENU_NAME.data(),
	RE::StatsMenu::MENU_NAME.data(),       RE::TweenMenu::MENU_NAME.data(),
	RE::FavoritesMenu::MENU_NAME.data(),   RE::MainMenu::MENU_NAME.data(),
	RE::TrainingMenu::MENU_NAME.data(),    RE::MessageBoxMenu::MENU_NAME.data(),
	RE::SleepWaitMenu::MENU_NAME.data(),   RE::TutorialMenu::MENU_NAME.data(),
	RE::LoadingMenu::MENU_NAME.data(),     RE::LockpickingMenu::MENU_NAME.data(),
	RE::BookMenu::MENU_NAME.data(),        RE::RaceSexMenu::MENU_NAME.data()
};

namespace
{
	using Config = FUCKMan::FUCKConfig;

	// FUCK's settings and their INI keys. Only values that differ from the shipped settings.ini are written to the user's INI
	const FUCK::INI::Fields<Config> kSettingsFields{ "Settings", {
		{ "iGlobalPauseType",       &Config::globalPauseType       },
		{ "iInjectSystemMenu",      &Config::injectSystemMenu      },
		{ "fUserScale",             &Config::userScale             },
		{ "bSidebarOnRight",        &Config::sidebarOnRight        },
		{ "bReplaceHelpMenu",       &Config::replaceHelpMenu       },
		{ "bInjectSettingsSubmenu", &Config::injectSettingsSubmenu },
		{ "bShowSidebarFilter",     &Config::showSidebarFilter     },
		{ "bShowSidebarFavourites", &Config::showSidebarFavourites },
		{ "bGroupFavourites",       &Config::groupFavourites       },
		{ "bKeepHudVisible",        &Config::keepHudVisible        },
		{ "bHudEditPause",          &Config::hudEditPause          },
		{ "sSystemMenuName",        &Config::customSystemMenuName  },
	} };
}

FUCKMan::FUCKMan()
{
	FUCK::GetInterface() = FUCK::Host::CreateInterface();

	Settings::Core.LoadDefaults([this](CSimpleIniA& ini) {
		this->LoadSettings(ini);
		this->_def = this->_cfg;
	});

	RegisterWindow(&_themeEditorWindow);
}

// ==================================================
// Registration & Callbacks
// ==================================================

void FUCKMan::RegisterTool(FUCK::ITool* a_tool)
{
	if (!a_tool || !a_tool->Name() || !a_tool->PluginName()) {
		logger::info("FUCK: Attempted to register a Tool with a null Name or PluginName.");
		return;
	}
	logger::info("FUCK: Registering Tool '{}' for plugin '{}'", a_tool->Name(), a_tool->PluginName());
	std::lock_guard lock(_pendingLock);
	_pendingCommands.push_back({ PendingCommand::Type::kAddTool, a_tool, nullptr });
	_hasPendingCommands.store(true, std::memory_order_release);
}

void FUCKMan::RegisterWindow(FUCK::IWindow* a_window)
{
	if (!a_window || !a_window->Id() || !a_window->PluginName()) {
		logger::info("FUCK: Attempted to register a Window with a null Id or PluginName.");
		return;
	}
	logger::info("FUCK: Registering Window '{}' for plugin '{}'", a_window->Id(), a_window->PluginName());
	std::lock_guard lock(_pendingLock);
	_pendingCommands.push_back({ PendingCommand::Type::kAddWindow, nullptr, a_window });
	_hasPendingCommands.store(true, std::memory_order_release);
}

void FUCKMan::UnregisterWindow(FUCK::IWindow* a_window)
{
	if (!a_window)
		return;

	// Acquire frameLock FIRST (matching frameLock -> _pendingLock / _snapshotLock order)
	// so FlushPendingRegistrations() cannot interleave and re-add a_window to _windowSnapshot
	std::scoped_lock frameGuard(ImGui::Renderer::frameLock);

	{
		std::lock_guard lock(_pendingLock);
		std::erase_if(_pendingCommands, [a_window](const PendingCommand& a_cmd) {
			return a_cmd.window == a_window;
		});
	}

	auto it = std::find_if(_windows.begin(), _windows.end(), [a_window](const WindowEntry& a_entry) {
		return a_entry.window == a_window && !a_entry.removed;
	});
	if (it != _windows.end()) {
		// Keep persisted layout geometry while dropping live state, using cached key (no virtual call)
		if (it->state) {
			WindowState kept;
			kept.pos             = it->state->pos;
			kept.size            = it->state->size;
			kept.hasLoadedPos    = it->state->hasLoadedPos;
			kept.isCollapsed     = it->state->isCollapsed;
			kept.preCollapseSize = it->state->preCollapseSize;
			kept.scale           = it->state->scale;
			kept.rotation        = it->state->rotation;
			kept.opacity         = it->state->opacity;
			kept.locked          = it->state->locked;
			*it->state           = kept;
		}
		EraseWindowFadeState(it->key);

		if (_windowIterDepth > 0) {
			it->removed = true;
			it->window  = nullptr;
		} else {
			_windows.erase(it);
		}
	}

	// Remove from _windowSnapshot while still under frameLock so EnumerateHUDWidgets() never sees a freed pointer
	{
		std::lock_guard lock(_snapshotLock);
		std::erase(_windowSnapshot, a_window);
	}
}

// Queued with registrations, so it's safe from any thread and the rebuild includes tools registered alongside it
void FUCKMan::RefreshTools()
{
	std::lock_guard lock(_pendingLock);
	_pendingCommands.push_back({ PendingCommand::Type::kRefreshTools, nullptr, nullptr });
	_hasPendingCommands.store(true, std::memory_order_release);
}

void FUCKMan::CompactRemovedWindows()
{
	if (_windowIterDepth > 0)
		return;
	std::erase_if(_windows, [](const WindowEntry& a_entry) {
		return a_entry.removed || !a_entry.window;
	});
}

void FUCKMan::FlushPendingRegistrations()
{
	// Never mutate or reallocate _windows / _tools while an outer loop is iterating either vector
	if (_windowIterDepth > 0 || _toolIterDepth > 0)
		return;

	CompactRemovedWindows();

	if (!_hasPendingCommands.load(std::memory_order_acquire))
		return;

	std::vector<PendingCommand> commands;
	{
		std::lock_guard lock(_pendingLock);
		if (_pendingCommands.empty()) {
			_hasPendingCommands.store(false, std::memory_order_relaxed);
			return;
		}
		commands = std::move(_pendingCommands);
		_pendingCommands.clear();
		_hasPendingCommands.store(false, std::memory_order_relaxed);
	}

	bool windowsChanged = false;
	for (auto& cmd : commands) {
		switch (cmd.type) {
		case PendingCommand::Type::kAddTool:
			{
				auto* tool = cmd.tool;
				if (std::find(_tools.begin(), _tools.end(), tool) != _tools.end())
					break;
				auto it = std::find_if(_tools.begin(), _tools.end(), [&](FUCK::ITool* existing) {
					return existing && (strcmp(existing->Name(), tool->Name()) == 0) && (strcmp(existing->PluginName(), tool->PluginName()) == 0);
				});
				if (it == _tools.end()) {
					_tools.push_back(tool);
					MarkLayoutDirty();
				}
				break;
			}
		case PendingCommand::Type::kAddWindow:
			{
				auto* win = cmd.window;
				auto  dup = std::find_if(_windows.begin(), _windows.end(), [&](const WindowEntry& existing) {
                    return !existing.removed && existing.window &&
                           (existing.window == win ||
                            (existing.id == win->Id() && existing.pluginName == win->PluginName()));
                });
				if (dup == _windows.end()) {
					WindowEntry entry;
					entry.window     = win;
					entry.pluginName = win->PluginName();
					entry.id         = win->Id();
					entry.key        = std::format("{}|{}", entry.pluginName, entry.id);
					entry.fadeName   = std::format("###{}", entry.key);
					entry.state      = &s_windowStates[entry.key];
					_windows.push_back(std::move(entry));
					windowsChanged = true;
				}
				break;
			}
		case PendingCommand::Type::kRemoveWindow:
			break;
		case PendingCommand::Type::kRefreshTools:
			// The layout reads each tool's name, group and visibility when it's rebuilt
			MarkLayoutDirty();
			break;
		}
	}

	if (windowsChanged) {
		std::lock_guard lock(_snapshotLock);
		_windowSnapshot.clear();
		_windowSnapshot.reserve(_windows.size());
		for (const auto& entry : _windows) {
			if (!entry.removed && entry.window)
				_windowSnapshot.push_back(entry.window);
		}
	}
}

// ==================================================
// HUD Widgets
// ==================================================

void FUCKMan::EnumerateHUDWidgets(void* a_userdata, void (*a_callback)(const char*, const char*, const char*, void*))
{
	if (!a_callback)
		return;

	struct HudWidgetInfo
	{
		std::string pluginName;
		std::string id;
		std::string title;
	};

	// Snapshot owned strings while holding _snapshotLock so UnregisterWindow() cannot return
	// and allow the plugin to destroy the IWindow before its virtual methods finish.
	std::vector<HudWidgetInfo> widgets;
	{
		std::lock_guard lock(_snapshotLock);
		widgets.reserve(_windowSnapshot.size());
		for (auto* win : _windowSnapshot) {
			if (win && (win->GetFlags() & FUCK::WindowFlags::kHideWithHUD)) {
				const char* plugin = win->PluginName();
				const char* id     = win->Id();
				const char* title  = win->Title();
				widgets.push_back({
					plugin ? plugin : "",
					id ? id : "",
					title ? title : ""
				});
			}
		}
	}

	for (const auto& w : widgets) {
		a_callback(w.pluginName.c_str(), w.id.c_str(), w.title.c_str(), a_userdata);
	}
}

void FUCKMan::SetWindowAlphaOverride(const char* a_pluginName, const char* a_windowId, float a_alpha)
{
	if (!a_pluginName || !a_windowId || !std::isfinite(a_alpha))
		return;

	std::string     key = std::format("{}|{}", a_pluginName, a_windowId);
	std::lock_guard lock(_alphaLock);
	if (a_alpha < 0.0f)
		_alphaOverrides.erase(key);
	else
		_alphaOverrides[key] = std::min(a_alpha, 1.0f);
	_hasAlphaOverrides.store(!_alphaOverrides.empty(), std::memory_order_release);
}

float FUCKMan::GetHUDWidgetAlpha(const std::string& a_key, FUCK::WindowFlags a_flags) const
{
	// Only HUD widgets take it, and an editable one stays fully shown while the FUCK menu is open, so it can be placed
	if (!(a_flags & FUCK::WindowFlags::kHideWithHUD))
		return 1.0f;
	if (_isOpen.load(std::memory_order_relaxed) && (a_flags & FUCK::WindowFlags::kEditable))
		return 1.0f;
	if (!_hasAlphaOverrides.load(std::memory_order_acquire))
		return 1.0f;

	std::lock_guard lock(_alphaLock);
	auto            it = _alphaOverrides.find(a_key);
	return it != _alphaOverrides.end() ? it->second : 1.0f;
}

// ==================================================
// Engine State Synchronization
// ==================================================

FUCKMan::FrameUIContext FUCKMan::QueryFrameUIContext() const
{
	FrameUIContext ctx;
	ctx.gameHUDHidden     = _isGameHUDHidden.load(std::memory_order_acquire);
	ctx.hasAlphaOverrides = _hasAlphaOverrides.load(std::memory_order_acquire);

	if (auto ui = RE::UI::GetSingleton()) {
		if (!REL::Module::IsVR())
			ctx.menusHidden = !ui->IsShowingMenus();

		// Fast path: during normal gameplay only HUDMenu sits on the stack
		const auto stackSize = ui->menuStack.size();
		if (stackSize > 0 && !(stackSize == 1 && ui->IsMenuOpen(RE::HUDMenu::MENU_NAME))) {
			// Heap-allocated so BSFixedString destructors never touch BSStringPool during DLL_PROCESS_DETACH
			static const auto* kCloseOnOpenFixed = []() {
				auto* arr = new std::array<RE::BSFixedString, s_closeOnOpen.size()>();
				for (std::size_t i = 0; i < s_closeOnOpen.size(); ++i)
					(*arr)[i] = s_closeOnOpen[i];
				return arr;
			}();
			for (const auto& m : *kCloseOnOpenFixed) {
				if (const auto it = ui->menuMap.find(m); it != ui->menuMap.end() && it->second.menu && it->second.menu->OnStack()) {
					ctx.closeOnOpenMenuOpen = true;
					break;
				}
			}
		}
	}

	if (auto camera = RE::PlayerCamera::GetSingleton(); camera && camera->currentState) {
		const auto activeID   = camera->currentState->id;
		// VR inserts kVR before kThirdPerson, shifting kBleedout; kVATS/kAutoVanity are unshifted
		const auto bleedoutID = REL::Module::IsVR() ? RE::CameraState::kVRBleedout : RE::CameraState::kBleedout;
		if (activeID == RE::CameraState::kVATS ||
			activeID == bleedoutID             ||
			activeID == RE::CameraState::kAutoVanity) {
			ctx.cameraSuppressed = true;
		}
	}

	return ctx;
}

bool FUCKMan::IsWindowSuppressed(const WindowEntry& a_entry, const FrameUIContext& a_ctx) const
{
	if (a_entry.removed || !a_entry.window || !a_entry.window->IsOpen())
		return true;

	const FUCK::WindowFlags userFlags = a_entry.window->GetFlags();

	// Check 'tm' console command. Flat only: see the same VR gate in
	// Draw()'s main workspace menu render pass.
	if (a_ctx.menusHidden && !(userFlags & FUCK::WindowFlags::kRenderDuringTM))
		return true;

	// Check game menu and camera states.
	if ((userFlags & FUCK::WindowFlags::kCloseOnGameMenu) && (a_ctx.closeOnOpenMenuOpen || a_ctx.cameraSuppressed))
		return true;

	// Hide while the game hides its HUD, or while a HUD manager has faded it right out.
	// An editable window stays while the FUCK menu is open, so it can still be placed
	if ((userFlags & FUCK::WindowFlags::kHideWithHUD) && !(_isOpen.load(std::memory_order_relaxed) && (userFlags & FUCK::WindowFlags::kEditable))) {
		if (a_ctx.gameHUDHidden)
			return true;
		if (a_ctx.hasAlphaOverrides && GetHUDWidgetAlpha(a_entry.key, userFlags) <= 0.001f)
			return true;
	}

	return false;
}

// The vanilla HUD's modes in which it shows as normal. The same set SkyUI widgets show in by default
static bool IsGameplayHUDMode(std::string_view a_mode)
{
	return a_mode == "All"         ||
	       a_mode == "StealthMode" ||
	       a_mode == "Favor"       ||
	       a_mode == "Swimming"    ||
	       a_mode == "HorseMode"   ||
	       a_mode == "WarHorseMode";
}

// Whether the game has hidden its HUD. Reads Scaleform, so call it on the UI thread only
static bool ReadGameHUDHidden(bool a_skipOwnPush)
{
	auto* ui = RE::UI::GetSingleton();
	if (!ui)
		return false;

	// No HUD at all, or the game has hidden its movie outright
	auto hud = ui->GetMenu<RE::HUDMenu>();
	if (!hud || !hud->uiMovie || !hud->uiMovie->GetVisible())
		return true;

	// The intro cart ride and scenes don't open menus, they switch the HUD's mode ("CartMode", "MovementDisabled", ...).
	// The last entry is the current one
	RE::GFxValue modes;
	if (!hud->uiMovie->GetVariable(&modes, "_root.HUDMovieBaseInstance.HUDModes") || !modes.IsArray())
		return false;  // Can't tell, so hide nothing

	bool skip = a_skipOwnPush;
	for (std::uint32_t i = modes.GetArraySize(); i-- > 0;) {
		RE::GFxValue entry;
		if (!modes.GetElement(i, &entry) || !entry.IsString())
			return false;

		const std::string_view mode = entry.GetString();

		// FUCK's own push, hiding the HUD under its menu. The mode beneath it is the game's
		if (skip && mode == "WorldMapMode") {
			skip = false;
			continue;
		}

		static std::string s_lastMode;
		if (s_lastMode != mode) {
			s_lastMode = mode;
			logger::debug("FUCK: HUD mode {}", s_lastMode);
		}

		return !IsGameplayHUDMode(mode);
	}

	return false;
}

void FUCKMan::RefreshGameHUDState()
{
	// Skip Scaleform UI task work when no kHideWithHUD window is open and nobody queried IsGameHUDHidden()
	bool needRead = _hudStateRequested.exchange(false, std::memory_order_relaxed);
	if (!needRead) {
		for (const auto& entry : _windows) {
			if (!entry.removed && entry.window && entry.window->IsOpen() &&
				(entry.window->GetFlags() & FUCK::WindowFlags::kHideWithHUD)) {
				needRead = true;
				break;
			}
		}
	}
	if (!needRead)
		return;

	// One reading in flight at a time, so the result is at most a frame old
	if (_hudReadQueued.exchange(true, std::memory_order_acq_rel))
		return;

	auto* tasks = SKSE::GetTaskInterface();
	if (!tasks) {
		_hudReadQueued.store(false, std::memory_order_release);
		return;
	}

	// FUCK pushes WorldMapMode itself while its menu or a kHideHUD window is open (flat only). Read past it
	bool skipOwnPush = false;
	{
		std::lock_guard lock(_gameStateLock);
		skipOwnPush = _isHudHidden && !REL::Module::IsVR();
	}

	tasks->AddUITask([this, skipOwnPush]() {
		_isGameHUDHidden.store(ReadGameHUDHidden(skipOwnPush), std::memory_order_release);
		_hudReadQueued.store(false, std::memory_order_release);
	});
}

void FUCKMan::PublishImGuiCaptureState()
{
	if (!ImGui::GetCurrentContext())
		return;
	const auto& io = ImGui::GetIO();
	_captureSnapshot.wantCaptureKeyboard.store(io.WantCaptureKeyboard, std::memory_order_relaxed);
	_captureSnapshot.wantCaptureMouse.store(io.WantCaptureMouse, std::memory_order_relaxed);
	_captureSnapshot.wantTextInput.store(io.WantTextInput, std::memory_order_relaxed);
	_captureSnapshot.mouseDownLeft.store(ImGui::IsMouseDown(ImGuiMouseButton_Left), std::memory_order_relaxed);
	_captureSnapshot.mousePosX.store(io.MousePos.x, std::memory_order_relaxed);
	_captureSnapshot.mousePosY.store(io.MousePos.y, std::memory_order_relaxed);
	_captureSnapshot.valid.store(true, std::memory_order_release);
}

void FUCKMan::GetCachedImGuiCapture(bool& a_kbd, bool& a_mouse, bool& a_text) const
{
	if (!_captureSnapshot.valid.load(std::memory_order_acquire)) {
		a_kbd = a_mouse = a_text = false;
		return;
	}
	a_kbd   = _captureSnapshot.wantCaptureKeyboard.load(std::memory_order_relaxed);
	a_mouse = _captureSnapshot.wantCaptureMouse.load(std::memory_order_relaxed);
	a_text  = _captureSnapshot.wantTextInput.load(std::memory_order_relaxed);
}

void FUCKMan::ApplyGameStateOnMainThread()
{
	std::lock_guard lock(_gameStateLock);
	const auto      desired = _desiredGameState;

	// Soft Pause
	if (desired.soft != _isGameSoftPaused) {
		if (auto main = RE::Main::GetSingleton())
			main->GetRuntimeData().freezeTime = desired.soft;
		_isGameSoftPaused = desired.soft;
	}

	// Hard Pause
	if (desired.hard != _isGameHardPaused) {
		if (auto ui = RE::UI::GetSingleton()) {
			if (desired.hard) {
				ui->numPausesGame++;
			} else if (ui->numPausesGame > 0) {
				ui->numPausesGame--;
			}
		}
		_isGameHardPaused = desired.hard;
	}

	// Blur
	if (desired.blur != _isGameBlurred) {
		if (auto bm = RE::UIBlurManager::GetSingleton()) {
			desired.blur ? bm->IncrementBlurCount() : bm->DecrementBlurCount();
		}
		_isGameBlurred = desired.blur;
	}

	// RaceMenu's movie handles sculpt mouse releases and schedules the slider reload after loading a preset.
	// Input stays filtered while the movie advances. Scaleform calls stay strictly on the UI/main thread.
	if (auto ui = RE::UI::GetSingleton()) {
		if (desired.blockInput) {
			for (auto& [name, entry] : ui->menuMap) {
				if (entry.menu && entry.menu->OnStack() && entry.menu->uiMovie) {
					if (name == RE::CursorMenu::MENU_NAME ||
						name == RE::Console::MENU_NAME ||
						name == RE::LoadingMenu::MENU_NAME ||
						name == RE::HUDMenu::MENU_NAME ||
						name == RE::FaderMenu::MENU_NAME) {
						continue;
					}
					const std::string_view nameView(name.c_str());
					if (name == RE::RaceSexMenu::MENU_NAME) {
						RE::GFxValue timer;
						const auto   pendingReload = [&](const char* path) {
                            return entry.menu->uiMovie->GetVariable(&timer, path) && timer.IsNumber();
                        };
						if (desired.cameraOnly || pendingReload("_root.RaceSexMenuBaseInstance.RaceSexPanelsInstance._reloadInterval") ||
							pendingReload("root1.Menu_mc._reloadInterval")) {
							if (auto it = _pausedMenus.find(nameView); it != _pausedMenus.end()) {
								_pausedMenus.erase(it);
								entry.menu->uiMovie->SetPause(false);
							}
							continue;
						}
					}
					auto* movie = entry.menu->uiMovie.get();
					auto  it    = _pausedMenus.find(nameView);
					if (it == _pausedMenus.end() || it->second != movie) {
						movie->SetPause(true);
						if (it == _pausedMenus.end())
							_pausedMenus.emplace(std::string(nameView), movie);
						else
							it->second = movie;
					}
				}
			}
		} else if (!_pausedMenus.empty()) {
			for (const auto& [name, pausedMovie] : _pausedMenus) {
				auto menu = ui->GetMenu(name);
				if (menu && menu->uiMovie) {
					menu->uiMovie->SetPause(false);
				}
			}
			_pausedMenus.clear();
		}
	}
}

void FUCKMan::UpdateGameState(const FrameUIContext* a_ctx)
{
	bool apiSoft   = _apiSoftPause.load(std::memory_order_relaxed);
	bool apiHard   = _apiHardPause.load(std::memory_order_relaxed);
	bool apiVanity = _isVanityBlocked.load(std::memory_order_relaxed);
	if (_hasApiOverrides.load(std::memory_order_acquire)) {
		std::lock_guard lock(_apiOverrideLock);
		apiSoft   = apiSoft || !_apiSoftPausers.empty();
		apiHard   = apiHard || !_apiHardPausers.empty();
		apiVanity = apiVanity || !_apiVanityBlockers.empty();
	}

	DesiredGameState target;
	target.soft   = apiSoft || MANAGER(Camera)->IsPausing();
	target.hard   = apiHard;
	target.vanity = apiVanity || MANAGER(Camera)->BlocksVanity();

	const bool menuOpen    = _isOpen.load(std::memory_order_acquire);
	const bool hudEditMode = _hudEditMode.load(std::memory_order_acquire);

	// Main menu state.
	if (menuOpen) {
		target.vanity  = true;
		target.hideHUD = !(_cfg.keepHudVisible || hudEditMode);
		if (hudEditMode) {
			if (_cfg.hudEditPause)
				target.soft = true;
		} else {
			if (_cfg.globalPauseType == PauseType::kSoft)
				target.soft = true;
			if (_cfg.globalPauseType == PauseType::kHard)
				target.hard = true;
		}
	}

	const FrameUIContext localCtx = a_ctx ? *a_ctx : QueryFrameUIContext();

	// Window overrides (skip if suppressed by game state).
	{
		std::scoped_lock frameGuard(ImGui::Renderer::frameLock);
		++_windowIterDepth;
		for (const auto& entry : _windows) {
			if (!IsWindowSuppressed(entry, localCtx)) {
				const FUCK::WindowFlags f = entry.window->GetFlags();

				if (f & FUCK::WindowFlags::kPauseSoft)
					target.soft = true;
				if (f & FUCK::WindowFlags::kPauseHard)
					target.hard = true;
				if (f & FUCK::WindowFlags::kBlurBackground)
					target.blur = true;
				if (f & FUCK::WindowFlags::kBlockVanity)
					target.vanity = true;
				if (f & FUCK::WindowFlags::kHideHUD)
					target.hideHUD = true;
			}
		}
		--_windowIterDepth;
	}

	// By the keyboard, as a paused movie wouldn't act on the keys a kPassKeyboardToGame window lets through.
	target.blockInput = IsKeyboardBlocked();
	target.cameraOnly = target.blockInput && MANAGER(Camera)->IsBlockingInput() && !IsBlocked(false, false, &localCtx);

	// Vanity timer reset is a single float write
	if (target.vanity) {
		if (auto cam = RE::PlayerCamera::GetSingleton())
			cam->GetRuntimeData2().idleTimer = 0.0f;
	}

	bool needsMainThreadSync = false;
	{
		std::lock_guard lock(_gameStateLock);
		_desiredGameState = target;

		// HUD mode pushes go through Skyrim's thread-safe UIMessageQueue
		if (target.hideHUD != _isHudHidden) {
			if (!REL::Module::IsVR()) {
				target.hideHUD ? RE::SendHUDMessage::PushHUDMode("WorldMapMode") : RE::SendHUDMessage::PopHUDMode("WorldMapMode");
			}
			_isHudHidden = target.hideHUD;
		}

		needsMainThreadSync =
			(target.soft != _isGameSoftPaused) ||
			(target.hard != _isGameHardPaused) ||
			(target.blur != _isGameBlurred) ||
			target.blockInput ||
			!_pausedMenus.empty();
	}

	if (!needsMainThreadSync)
		return;

	const auto mainTid = _mainThreadId.load(std::memory_order_relaxed);
	if (mainTid == 0 || ::GetCurrentThreadId() == mainTid) {
		ApplyGameStateOnMainThread();
	} else if (!_gameStateSyncQueued.exchange(true, std::memory_order_acq_rel)) {
		if (auto* tasks = SKSE::GetTaskInterface()) {
			tasks->AddUITask([this]() {
				_gameStateSyncQueued.store(false, std::memory_order_release);
				ApplyGameStateOnMainThread();
			});
		} else {
			_gameStateSyncQueued.store(false, std::memory_order_release);
		}
	}
}

void FUCKMan::OnPreLoadGame()
{
	// Close the menu and clear applied engine pause/blur/HUD counters before Skyrim resets its UI state on load
	{
		std::scoped_lock frameGuard(ImGui::Renderer::frameLock);
		_hudEditMode.store(false, std::memory_order_release);
		HUD::HudStudio::GetSingleton()->OnPreLoadGame();
		HUD::ScaleformHUD::GetSingleton()->SetUiActivity(false, false, false, false);
		if (_isOpen.exchange(false, std::memory_order_acq_rel)) {
			FUCK::AbortBinding();
			if (_activeTool)
				_activeTool->OnClose();
			ClearEditableInteractions();
			FlushWorkspace(true);
		}
		_overConsole.store(false, std::memory_order_relaxed);
		_forceCursor.store(false, std::memory_order_relaxed);
		_anyWindowWasOpen.store(false, std::memory_order_relaxed);
		for (auto& entry : _windows) {
			if (entry.state)
				entry.state->wasOpen = false;
		}
	}

	{
		std::lock_guard lock(_gameStateLock);
		if (_isGameHardPaused) {
			if (auto ui = RE::UI::GetSingleton(); ui && ui->numPausesGame > 0)
				ui->numPausesGame--;
			_isGameHardPaused = false;
		}
		if (_isGameSoftPaused) {
			if (auto main = RE::Main::GetSingleton())
				main->GetRuntimeData().freezeTime = false;
			_isGameSoftPaused = false;
		}
		if (_isGameBlurred) {
			if (auto bm = RE::UIBlurManager::GetSingleton())
				bm->DecrementBlurCount();
			_isGameBlurred = false;
		}
		if (_isHudHidden) {
			if (!REL::Module::IsVR())
				RE::SendHUDMessage::PopHUDMode("WorldMapMode");
			_isHudHidden = false;
		}
		_pausedMenus.clear();
		_desiredGameState = {};
	}
}

// ==================================================
// Input Processing
// ==================================================

bool FUCKMan::ProcessAsyncInput(const RE::InputEvent* const* a_event)
{
	FlushPendingRegistrations();
	bool consumed   = false;
	bool wasBinding = MANAGER(Input)->IsBinding();

	// Active Tool Input (Priority)
	if (_activeTool && _activeTool->OnAsyncInput(a_event)) {
		consumed = true;
	}

	const bool           menuOpen = _isOpen.load(std::memory_order_acquire);
	const FrameUIContext ctx      = QueryFrameUIContext();

	// Make sure we skip the global Escape-to-Close override if rebinding
	if (!consumed && !wasBinding && (menuOpen || IsBlocked(true, false, &ctx))) {
		// ESC / Close Logic (Priority over Global Hotkeys)
		if (MANAGER(Input)->IsInputReleased(a_event, Hotkeys::Manager::EscapeKey())) {
			bool handled = false;

			// A. Close Child Windows with kCloseOnEsc flag
			++_windowIterDepth;
			for (const auto& entry : _windows) {
				if (!IsWindowSuppressed(entry, ctx) && (entry.window->GetFlags() & FUCK::WindowFlags::kCloseOnEsc)) {
					entry.window->SetOpen(false);
					handled = true;
				}
			}
			--_windowIterDepth;

			// B. Exit HUD Edit Mode back to main menu before closing the menu completely
			if (!handled && _hudEditMode.load(std::memory_order_acquire)) {
				SetHudEditMode(false);
				handled = true;
			}

			// C. Close Main Menu
			if (!handled && _isOpen.load(std::memory_order_acquire)) {
				Close();
				handled = true;
			}

			if (handled) {
				consumed = true;
			}
		}
	}

	if (!consumed) {
		// Framework Global Hotkeys
		if (MANAGER(Hotkeys)->ProcessInput(a_event)) {
			consumed = true;
		}
	}

	if (!consumed) {
		// Background Tool Input
		++_toolIterDepth;
		for (auto* tool : _tools) {
			if (tool != _activeTool && tool->OnAsyncInput(a_event)) {
				consumed = true;
				break;
			}
		}
		--_toolIterDepth;
	}

	if (!consumed) {
		// Window input (skip suppressed windows).
		++_windowIterDepth;
		for (const auto& entry : _windows) {
			if (!IsWindowSuppressed(entry, ctx) && entry.window->OnAsyncInput(a_event)) {
				consumed = true;
				break;
			}
		}
		--_windowIterDepth;
	}

	CompactRemovedWindows();
	UpdateGameState(&ctx);

	return consumed;
}

// ==================================================
// Settings & State Management
// ==================================================

void FUCKMan::ResetSettings()
{
	_cfg = _def;
	ApplyDefaultWindow();

	auto hotkeys = MANAGER(Hotkeys);
	hotkeys->GetToggleHotkey().Clear();

	Settings::Core.LoadKeybindsDefaults([](CSimpleIniA& ini) {
		MANAGER(Hotkeys)->LoadHotKeys(ini);
	});

	SetCurrentFont(_cfg.currentFont);

	if (_isOpen) {
		ClampWindowToScreen(_cfg.windowPos, _cfg.windowSize);
		_pendingWindowRestore = true;
		ImGui::Styles::GetSingleton()->RefreshStyle();
	}

	_lastSavedPos  = _cfg.windowPos;
	_lastSavedSize = _cfg.windowSize;

	Save();
	SaveWorkspace();
	SaveKeybinds();

	Settings::GetSingleton()->Save(FileType::kStyle, [](CSimpleIniA& ini) {
		ini.Delete("Style", "sFont", true);
	});
}

void FUCKMan::LoadSettings(const CSimpleIniA& a_ini)
{
	kSettingsFields.Load(a_ini, _cfg, _def);
	// Honor legacy boolean bInjectSystemMenu when iInjectSystemMenu is absent in shipped settings.ini
	if (!a_ini.GetValue("Settings", "iInjectSystemMenu", nullptr) && a_ini.GetValue("Settings", "bInjectSystemMenu", nullptr)) {
		_cfg.injectSystemMenu = a_ini.GetBoolValue("Settings", "bInjectSystemMenu", false) ?
		                            InjectSystemMenuType::kYes :
		                            InjectSystemMenuType::kNo;
	}
	_cfg.userScale = std::clamp(_cfg.userScale, 0.5f, 2.0f);
}

void FUCKMan::SaveSettings(CSimpleIniA& a_ini)
{
	kSettingsFields.Save(a_ini, _cfg, _def);
	// Prune the retired boolean key so restoring default iInjectSystemMenu cannot resurrect an old user override on next load
	a_ini.Delete("Settings", "bInjectSystemMenu", true);
}

void FUCKMan::Save()
{
	Settings::Core.Save([this](CSimpleIniA& ini) { SaveSettings(ini); });
}

void FUCKMan::SaveKeybinds()
{
	Settings::Core.SaveKeybinds([](CSimpleIniA& ini) { MANAGER(Hotkeys)->SaveHotKeys(ini); });
}

void FUCKMan::SetVanityBlocked(bool blocked) { _isVanityBlocked.store(blocked, std::memory_order_relaxed); }
void FUCKMan::SetManualHardPause(bool paused) { _apiHardPause.store(paused, std::memory_order_relaxed); }
void FUCKMan::SetManualSoftPause(bool paused) { _apiSoftPause.store(paused, std::memory_order_relaxed); }

namespace
{
	void SetAsk(Set<std::string>& a_plugins, const char* a_plugin, bool a_on)
	{
		if (!a_plugin)
			return;
		if (a_on)
			a_plugins.emplace(a_plugin);
		else
			a_plugins.erase(a_plugin);
	}
}

void FUCKMan::SetVanityBlockedBy(const char* plugin, bool blocked)
{
	std::lock_guard lock(_apiOverrideLock);
	SetAsk(_apiVanityBlockers, plugin, blocked);
	_hasApiOverrides.store(!_apiVanityBlockers.empty() || !_apiHardPausers.empty() || !_apiSoftPausers.empty(), std::memory_order_release);
}
void FUCKMan::SetHardPauseBy(const char* plugin, bool paused)
{
	std::lock_guard lock(_apiOverrideLock);
	SetAsk(_apiHardPausers, plugin, paused);
	_hasApiOverrides.store(!_apiVanityBlockers.empty() || !_apiHardPausers.empty() || !_apiSoftPausers.empty(), std::memory_order_release);
}
void FUCKMan::SetSoftPauseBy(const char* plugin, bool paused)
{
	std::lock_guard lock(_apiOverrideLock);
	SetAsk(_apiSoftPausers, plugin, paused);
	_hasApiOverrides.store(!_apiVanityBlockers.empty() || !_apiHardPausers.empty() || !_apiSoftPausers.empty(), std::memory_order_release);
}
void FUCKMan::SetForceCursor(bool force) { _forceCursor.store(force, std::memory_order_relaxed); }
void FUCKMan::SuspendRendering(bool suspend) { _suspendRendering.store(suspend, std::memory_order_relaxed); }

void FUCKMan::SetCurrentFont(const std::string& a_font)
{
	_cfg.currentFont = a_font;
	IconFont::Manager::GetSingleton()->SetFontName(a_font);
}

// ==================================================
// Accessors & Queries
// ==================================================

bool FUCKMan::ShouldRender() const
{
	if (_suspendRendering.load(std::memory_order_relaxed))
		return false;

	// Keep rendering if the main menu is open.
	if (_isOpen.load(std::memory_order_acquire))
		return true;

	// Keep render loop active for open windows to maintain ImGui context across load screens.
	for (const auto& entry : _windows) {
		if (!entry.removed && entry.window && entry.window->IsOpen())
			return true;
	}

	return false;
}

bool FUCKMan::ShouldRenderExclusive() const
{
	if (_suspendRendering.load(std::memory_order_relaxed))
		return false;

	if (_isOpen.load(std::memory_order_acquire))
		return true;

	for (const auto& entry : _windows) {
		if (!entry.removed && entry.window && entry.window->IsOpen() && !(entry.window->GetFlags() & FUCK::WindowFlags::kPassInputToGame))
			return true;
	}

	return false;
}

bool FUCKMan::ShouldRenderPassthrough() const
{
	// Independent of _isOpen: these live on their own always-on HUD panel in
	// VR, so they render whether or not the main menu happens to be open too.
	if (_suspendRendering.load(std::memory_order_relaxed))
		return false;

	for (const auto& entry : _windows) {
		if (!entry.removed && entry.window && entry.window->IsOpen() && (entry.window->GetFlags() & FUCK::WindowFlags::kPassInputToGame))
			return true;
	}

	return false;
}

bool FUCKMan::IsPluginWindowOpen(const char* pluginName, const char* windowId) const
{
	if (!pluginName || !windowId)
		return false;
	std::scoped_lock frameGuard(ImGui::Renderer::frameLock);
	for (const auto& entry : _windows) {
		if (!entry.removed && entry.window && entry.pluginName == pluginName && entry.id == windowId)
			return entry.window->IsOpen();
	}
	return false;
}

bool FUCKMan::IsInputBlocked(bool a_includeCamera) const
{
	return IsBlocked(a_includeCamera, false);
}

bool FUCKMan::IsKeyboardBlocked() const
{
	const bool wantText = _captureSnapshot.valid.load(std::memory_order_acquire) ?
	                          _captureSnapshot.wantTextInput.load(std::memory_order_relaxed) :
	                          (ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput);
	return (wantText && IsInputBlocked()) || IsBlocked(true, true);
}

bool FUCKMan::IsBlocked(bool a_includeCamera, bool a_keyboard, const FrameUIContext* a_ctx) const
{
	if (_isOpen.load(std::memory_order_acquire) || (a_includeCamera && MANAGER(Camera)->IsBlockingInput()))
		return true;

	std::scoped_lock frameGuard(ImGui::Renderer::frameLock);
	if (_windows.empty())
		return false;

	const FrameUIContext localCtx = a_ctx ? *a_ctx : QueryFrameUIContext();

	ImVec2 mouse{ 0.0f, 0.0f };
	bool   mouseDownLeft = false;
	if (_captureSnapshot.valid.load(std::memory_order_acquire)) {
		mouse         = { _captureSnapshot.mousePosX.load(std::memory_order_relaxed), _captureSnapshot.mousePosY.load(std::memory_order_relaxed) };
		mouseDownLeft = _captureSnapshot.mouseDownLeft.load(std::memory_order_relaxed);
	} else if (ImGui::GetCurrentContext()) {
		mouse         = ImGui::GetMousePos();
		mouseDownLeft = ImGui::IsMouseDown(ImGuiMouseButton_Left);
	}

	for (const auto& entry : _windows) {
		if (IsWindowSuppressed(entry, localCtx)) {
			continue;
		}

		const auto flags = entry.window->GetFlags();
		if (a_keyboard && (flags & FUCK::WindowFlags::kPassKeyboardToGame)) {
			continue;
		}

		if (const auto* winState = entry.state) {
			// Protect active interactions (dragging window or using widgets)
			if (winState->isFocused && mouseDownLeft) {
				return true;
			}

			// Protect Host Chrome
			if (winState->chromePos.x != -1.0f) {
				if (mouse.x >= winState->chromePos.x && mouse.x <= winState->chromePos.x + winState->chromeSize.x &&
					mouse.y >= winState->chromePos.y && mouse.y <= winState->chromePos.y + winState->chromeSize.y) {
					return true;
				}
			}
		}

		// Trust the plugin's requested flags for the content area
		if (!(flags & FUCK::WindowFlags::kPassInputToGame)) {
			return true;
		}
	}
	return false;
}

bool FUCKMan::IsCursorForced() const
{
	return _forceCursor.load(std::memory_order_relaxed);
}

bool FUCKMan::HasWindowWithFlag(FUCK::WindowFlags a_flag) const
{
	std::scoped_lock frameGuard(ImGui::Renderer::frameLock);
	for (const auto& entry : _windows) {
		// Deliberately skips IsWindowSuppressed. Used internally to check intended window behaviors.
		if (!entry.removed && entry.window && entry.window->IsOpen() && (entry.window->GetFlags() & a_flag)) {
			return true;
		}
	}
	return false;
}

// ==================================================
// Open / Close Logic
// ==================================================

void FUCKMan::Open()
{
	std::scoped_lock frameGuard(ImGui::Renderer::frameLock);
	if (_isOpen.load(std::memory_order_acquire))
		return;

	if (auto* tool = _requestedTool.exchange(nullptr))
		_activeTool = _revealedTool = tool;

	_isOpen.store(true, std::memory_order_release);

	if (auto ui = RE::UI::GetSingleton())
		_overConsole.store(ui->IsMenuOpen(RE::Console::MENU_NAME), std::memory_order_release);

	_isCollapsed = false;

	_forceCursor.store(false, std::memory_order_relaxed);

	if (ImGui::GetCurrentContext())
		ImGui::ClearNavState();

	ImGui::Styles::GetSingleton()->OnStyleRefresh();

	if (_activeTool)
		_activeTool->OnOpen();

	_pendingWindowRestore = true;

	ImGui::PlayAudio(ImGui::Audio::kOk);
}

void FUCKMan::Close()
{
	std::scoped_lock frameGuard(ImGui::Renderer::frameLock);
	FUCK::AbortBinding();

	if (!_isOpen.exchange(false, std::memory_order_acq_rel))
		return;

	_hudEditMode.store(false, std::memory_order_release);
	ClearEditableInteractions();
	HUD::HudStudio::GetSingleton()->ClearInteractions();
	HUD::ScaleformHUD::GetSingleton()->SetUiActivity(false, false, false, false);
	HUD::ScaleformHUD::GetSingleton()->FlushLayout(true);

	if (_activeTool)
		_activeTool->OnClose();

	_forceCursor.store(false, std::memory_order_relaxed);

	if (!IsInputBlocked()) {
		MANAGER(Input)->ClearState();
	}

	UpdateGameState();

	if (ImGui::GetCurrentContext())
		ImGui::ClearNavState();
	ImGui::PlayAudio(ImGui::Audio::kCancel);

	// Anything still waiting is written now, rather than half a second from now
	FlushWorkspace(true);
}

void FUCKMan::Toggle()
{
	std::scoped_lock frameGuard(ImGui::Renderer::frameLock);
	_isOpen.load(std::memory_order_acquire) ? Close() : Open();
}

void FUCKMan::SetHudEditMode(bool a_active)
{
	std::scoped_lock frameGuard(ImGui::Renderer::frameLock);
	if (a_active) {
		if (!_isOpen.load(std::memory_order_acquire))
			Open();
		_hudEditMode.store(true, std::memory_order_release);
		ImGui::PlayAudio(ImGui::Audio::kOk);
	} else {
		if (!_hudEditMode.exchange(false, std::memory_order_acq_rel))
			return;
		ClearEditableInteractions();
		HUD::HudStudio::GetSingleton()->ClearInteractions();
		FlushWorkspace(true);
		HUD::ScaleformHUD::GetSingleton()->FlushLayout(true);
		ImGui::PlayAudio(ImGui::Audio::kCancel);
	}
	UpdateGameState();
}

void FUCKMan::ToggleHudEditMode()
{
	SetHudEditMode(!_hudEditMode.load(std::memory_order_acquire));
}

void FUCKMan::SetHudEditPause(bool a_pause)
{
	_cfg.hudEditPause = a_pause;
	Save();
	UpdateGameState();
}

bool FUCKMan::OpenTool(const char* a_pluginName, const char* a_toolName)
{
	if (!a_pluginName || !a_toolName)
		return false;

	std::scoped_lock frameGuard(ImGui::Renderer::frameLock);
	FlushPendingRegistrations();

	auto it = std::find_if(_tools.begin(), _tools.end(), [&](FUCK::ITool* tool) {
		return strcmp(tool->PluginName(), a_pluginName) == 0 && strcmp(tool->Name(), a_toolName) == 0;
	});
	if (it == _tools.end() || !(*it)->ShowInSidebar())
		return false;

	_requestedTool = *it;
	Open();
	return true;
}

void FUCKMan::SelectTool(FUCK::ITool* a_tool)
{
	if (_activeTool == a_tool)
		return;

	if (_activeTool) {
		FUCK::AbortBinding();
		_activeTool->OnClose();
	}
	ImGui::PlayAudio(ImGui::Audio::kOk);
	_activeTool = a_tool;
	_activeTool->OnOpen();
}

// Vanilla DirectionHandler repeat timings. Some weird interactions have led to keys spamming. A lot of logging and testing of input code
// has led seemingly to the conclusion that the DirectionHandler is being zeroed out by some other code, and this is a workaround to restore it when it's caught.
namespace DirectionRepeat
{
	static constexpr std::ptrdiff_t kDelayOffset    = 0x14;
	static constexpr std::ptrdiff_t kIntervalOffset = 0x18;

	static float s_delay    = 0.0f;
	static float s_interval = 0.0f;

	static RE::MenuEventHandler* GetHandler()
	{
		// Layout only verified on flat.
		if (REL::Module::IsVR())
			return nullptr;

		auto mc = RE::MenuControls::GetSingleton();
		if (!mc)
			return nullptr;

		const auto vtbl = RE::VTABLE_DirectionHandler[0].address();
		for (auto* h : mc->handlers) {
			if (h && *reinterpret_cast<const std::uintptr_t*>(h) == vtbl)
				return h;
		}
		return nullptr;
	}

	static void Sync()
	{
		auto handler = GetHandler();
		if (!handler)
			return;

		auto  base     = reinterpret_cast<std::uint8_t*>(handler);
		auto& delay    = *reinterpret_cast<float*>(base + kDelayOffset);
		auto& interval = *reinterpret_cast<float*>(base + kIntervalOffset);

		if (delay > 0.0f && interval > 0.0f) {
			s_delay    = delay;
			s_interval = interval;
		} else if (s_delay > 0.0f && s_interval > 0.0f) {
			delay    = s_delay;
			interval = s_interval;
			logger::info("FUCK: Restored menu direction repeat ({}, {})", s_delay, s_interval);
		}
	}
}

EventResult FUCKMan::ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*)
{
	if (!a_event)
		return EventResult::kContinue;

	DirectionRepeat::Sync();

	DispatchMenuEvent(a_event->menuName.c_str(), a_event->opening);

	// The console opened over the menu takes the input back, and one shut beneath it leaves nothing to sit over
	if (a_event->menuName == RE::Console::MENU_NAME)
		_overConsole = false;

	if (a_event->opening) {
		if (a_event->menuName == RE::MainMenu::MENU_NAME) {
			std::scoped_lock frameGuard(ImGui::Renderer::frameLock);
			ImGui::ClearFormCaches();
		}

		// Close automatically behind dominant fullscreen game menus
		if (std::ranges::find(s_closeOnOpen, a_event->menuName.data()) != s_closeOnOpen.end()) {
			if (_isOpen.load(std::memory_order_acquire) && a_event->menuName != RE::Console::MENU_NAME) {
				Close();
			}
		}
	}

	return RE::BSEventNotifyControl::kContinue;
}

// ==================================================
// CORE RENDER LOOP
// ==================================================

FUCKMan::LayoutMetrics FUCKMan::CalcLayoutMetrics() const
{
	auto iconArrow = MANAGER(IconFont)->GetStepperRight();

	LayoutMetrics m;
	m.uiScale = FUCK::GetResolutionScale();
	m.textH   = FUCK::GetTextLineHeight();

	const ImVec2& themePadding = ImGui::Styles::GetSingleton()->user.windowPadding;
	m.pad                      = { themePadding.x * m.uiScale, themePadding.y * m.uiScale };

	m.iconAspect = (iconArrow && iconArrow->imageSize.y > 0.0f) ? (iconArrow->imageSize.x / iconArrow->imageSize.y) : 1.0f;

	m.chromeIconBaseH = 20.0f * m.uiScale;

	m.headerPadding = 3.0f * m.uiScale;

	const float kChromeFontSize = 22.0f * 0.9f * m.uiScale;

	m.titleFontSize    = kChromeFontSize;
	m.titleH           = m.titleFontSize + (m.headerPadding * 4.0f);
	m.titleIconPadX    = 8.0f * m.uiScale;
	m.titleIconNudgeY  = 1.0f * m.uiScale;  // positive = down, negative = up
	m.titleTextOffsetY = (m.titleH - m.titleFontSize) * 0.5f + (1.0f * m.uiScale);

	m.sidebarWidth    = 250.0f * m.uiScale;
	m.sidebarItemH    = 30.0f * m.uiScale;
	m.sidebarFontSize = kChromeFontSize;
	m.sidebarIndent   = 15.0f * m.uiScale;

	return m;
}

// Content scale, respecting kIgnoreUserScale
void FUCKMan::PushContentScale(const LayoutMetrics& a_m, bool a_ignoreUserScale)
{
	_isIgnoringUserScale = a_ignoreUserScale;
	_activeScale         = a_ignoreUserScale ? 1.0f : _cfg.userScale;

	float targetFontSize = ImGui::GetStyle().FontSizeBase * _activeScale * a_m.uiScale;
	ImGui::PushFont(nullptr, targetFontSize);

	const auto& styleUser = ImGui::Styles::GetSingleton()->user;

	float spaceX = styleUser.itemSpacing.x * a_m.uiScale * _activeScale;
	float spaceY = 4.0f * a_m.uiScale * _activeScale;  // the Y setting spaces rows instead (AddRowSpacing), as in Styles::RefreshStyle

	float innerSpaceX = 4.0f * a_m.uiScale * _activeScale;
	float innerSpaceY = 4.0f * a_m.uiScale * _activeScale;

	float indentSpacing = styleUser.indentSpacing;

	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f * a_m.uiScale * _activeScale, 3.0f * a_m.uiScale * _activeScale));
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(spaceX, spaceY));
	ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(innerSpaceX, innerSpaceY));
	ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, indentSpacing * a_m.uiScale * _activeScale);
	ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 12.0f * a_m.uiScale);
	ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, 10.0f * a_m.uiScale);
}

void FUCKMan::PopContentScale()
{
	ImGui::PopFont();
	ImGui::PopStyleVar(6);
	_activeScale         = _cfg.userScale;
	_isIgnoringUserScale = false;
}

// ==================================================
// CORE RENDER LOOP
// ==================================================

bool FUCKMan::TakeScaleWheel(float a_wheel)
{
	if (!_isOpen || !_mainHovered || a_wheel == 0.0f || !Input::Manager::GetSingleton()->IsModifierPressed(FUCK::Modifier::kCtrl))
		return false;

	_scaleSteps += a_wheel > 0.0f ? 1 : -1;
	return true;
}

bool FUCKMan::TakeScaleKey(KEY a_key)
{
	const bool wantText = _captureSnapshot.valid.load(std::memory_order_acquire) ?
	                          _captureSnapshot.wantTextInput.load(std::memory_order_relaxed) :
	                          (ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput);
	if (!_isOpen.load(std::memory_order_acquire) || wantText || !Input::Manager::GetSingleton()->IsModifierPressed(FUCK::Modifier::kCtrl))
		return false;

	switch (a_key) {
	case KEY::kEquals:
	case KEY::kKP_Plus:
		++_scaleSteps;
		return true;
	case KEY::kMinus:
	case KEY::kKP_Subtract:
		--_scaleSteps;
		return true;
	case KEY::kNum0:
	case KEY::kKP_0:
		_scaleReset = true;
		return true;
	default:
		return false;
	}
}

void FUCKMan::Draw(bool a_passthroughOnly)
{
	FlushPendingRegistrations();

	if (_isOpen) {
		if (auto* tool = _requestedTool.exchange(nullptr)) {
			_isCollapsed  = false;
			_revealedTool = tool;
			SelectTool(tool);
		}
	}

	// A twentieth a step, as the UI Scale slider steps
	const bool reset = _scaleReset.exchange(false);
	if (const int steps = _scaleSteps.exchange(0); steps != 0 || reset) {
		constexpr float STEP = 0.05f;
		const float     from = reset ? _def.userScale : _cfg.userScale;
		_cfg.userScale       = std::clamp(std::round((from + steps * STEP) / STEP) * STEP, 0.5f, 2.0f);
		ImGui::Styles::GetSingleton()->RefreshStyle();
		Save();
	}

	if (!_workspaceLoaded) {
		LoadWorkspace();
		_workspaceLoaded = true;
	}

	// Writes the workspace once changes have settled
	FlushWorkspace();

	// Draw stops being called once nothing is shown, so whatever's still waiting is written as the last thing closes
	struct FlushWhenHidden
	{
		FUCKMan* manager;
		~FlushWhenHidden()
		{
			if (manager->_workspaceDirty && !manager->ShouldRender())
				manager->FlushWorkspace(true);
		}
	} flushWhenHidden{ this };

	if (auto ui = RE::UI::GetSingleton(); ui && ui->closingAllMenus) {
		if (_isOpen.load(std::memory_order_acquire)) {
			Close();
		}
		return;
	}

	const FrameUIContext ctx = QueryFrameUIContext();

	// The game's HUD state, for kHideWithHUD windows
	RefreshGameHUDState();

	UpdateGameState(&ctx);

	// Before any window is drawn, so it decides who gets the mouse this frame
	if (_isOpen.load(std::memory_order_acquire))
		ClaimEditHandleHover();

	// If the user hides menus via 'tm', the Skyrim Scaleform cursor becomes invisible.
	// We force ImGui to draw its own cursor so KBM users aren't clicking blind. Flatrim only.
	const bool menusHidden = ctx.menusHidden;

	if (menusHidden && IsBlocked(true, false, &ctx) && Input::Manager::GetSingleton()->IsInputKBM()) {
		ImGui::GetIO().MouseDrawCursor = true;
	} else {
		ImGui::GetIO().MouseDrawCursor = false;
	}

	// ImGui's tooltips sit past the mouse by an offset it scales with this, so they clear the game cursor. Only while the
	// cursor is what places them, as gamepad navigation anchors them to the item instead
	{
		const auto* input        = Input::Manager::GetSingleton();
		const bool  cursorPlaces = input->IsInputKBM() || input->IsCursorMovedByJoystick();

		ImGui::GetStyle().MouseCursorScale = cursorPlaces ? input->GetCursorScale() : 1.0f;
	}

	// Global mouse click detection for auto-closing flyout windows (tracked per pass so VR dual-pass sees the click)
	const bool        isAnyMouseDown = MANAGER(Input)->IsInputDown(Input::Keymap::kMBBase) || MANAGER(Input)->IsInputDown(Input::Keymap::kMBBase + 1);
	static bool       s_wasAnyMouseDown[2] = { false, false };
	const std::size_t passIdx              = a_passthroughOnly ? 1 : 0;
	const bool        globalMouseClick     = isAnyMouseDown && !s_wasAnyMouseDown[passIdx];
	s_wasAnyMouseDown[passIdx]             = isAnyMouseDown;

	const LayoutMetrics m = CalcLayoutMetrics();

	const bool menuOpen    = _isOpen.load(std::memory_order_acquire);
	const bool hudEditMode = menuOpen && _hudEditMode.load(std::memory_order_acquire);

	// Build frame snapshot of visible kEditable plugin windows for HUD Studio snapping, matching, and Inspector
	if (!a_passthroughOnly) {
		std::vector<HUD::EditableWindowView> editableViews;
		if (menuOpen) {
			for (const auto& entry : _windows) {
				if (entry.removed || !entry.window || !entry.state || IsWindowSuppressed(entry, ctx))
					continue;
				const auto uflags = entry.window->GetFlags();
				if (!(uflags & FUCK::WindowFlags::kEditable))
					continue;
				const bool anchorRight = (uflags & FUCK::WindowFlags::kAnchorRight) != 0;
				const auto& st         = *entry.state;
				const ImVec2 basePos   = st.hasLoadedPos ? st.pos : entry.window->GetDefaultPos();
				const ImVec2 bodySz    = (st.bodySize.x > 1.0f && st.bodySize.y > 1.0f) ? st.bodySize : entry.window->GetDefaultSize();
				const float  left      = anchorRight ? (basePos.x - bodySz.x) : basePos.x;

				HUD::EditableWindowView view;
				view.key         = entry.key;
				view.pluginName  = entry.pluginName;
				view.windowId    = entry.id;
				const char* rawT = entry.window->Title();
				view.label       = (rawT && rawT[0]) ? std::format("{} ({})", rawT, entry.pluginName) : std::format("{} ({})", entry.id, entry.pluginName);
				view.state       = entry.state;
				view.defaultPos  = entry.window->GetDefaultPos();
				view.bodyMin     = { left, basePos.y };
				view.bodyMax     = { left + bodySz.x, basePos.y + bodySz.y };
				view.open        = entry.window->IsOpen();
				view.scalable    = (uflags & FUCK::WindowFlags::kScalable) != 0;
				view.rotatable   = (uflags & FUCK::WindowFlags::kRotatable) != 0;
				view.anchorRight = anchorRight;
				view.autoResize  = (uflags & FUCK::WindowFlags::kAutoResize) != 0;
				editableViews.push_back(std::move(view));
			}
		}
		HUD::HudStudio::GetSingleton()->BeginFrame(menuOpen, hudEditMode, _cfg.keepHudVisible, editableViews);
	}

	// Belongs on the exclusive-focus panel only.
	if (!a_passthroughOnly && (_activeTool || ShouldRender()))
		DrawOverlays(m, ctx);

	if (!a_passthroughOnly && hudEditMode)
		HUD::HudStudio::GetSingleton()->DrawCanvasBackground(true, m.uiScale);

	DrawPluginWindows(m, ctx, a_passthroughOnly, globalMouseClick);

	if (a_passthroughOnly || !menuOpen)
		return;

	if (hudEditMode) {
		HUD::HudStudio::GetSingleton()->DrawOverlay(true, m.uiScale);
		return;
	}

	DrawMainWindow(m);
	HUD::HudStudio::GetSingleton()->DrawOverlay(false, m.uiScale);
}

// Fullscreen transparent layer for every tool's and window's RenderOverlay()
void FUCKMan::DrawOverlays(const LayoutMetrics& a_m, const FrameUIContext& a_ctx)
{
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->Pos);
	ImGui::SetNextWindowSize(ImGui::GetMainViewport()->Size);

	ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration |
	                         ImGuiWindowFlags_NoInputs |
	                         ImGuiWindowFlags_NoBackground |
	                         ImGuiWindowFlags_NoNav |
	                         ImGuiWindowFlags_NoBringToFrontOnFocus |
	                         ImGuiWindowFlags_NoFocusOnAppearing;

	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	if (ImGui::Begin("##ToolOverlayLayer", nullptr, flags)) {
		PushContentScale(a_m);

		if (!a_ctx.menusHidden) {
			if (_activeTool) {
				_currentRenderingPlugin = _activeTool->PluginName();
				_activeTool->RenderOverlay();
			}

			++_toolIterDepth;
			for (auto* tool : _tools) {
				if (tool != _activeTool) {
					_currentRenderingPlugin = tool->PluginName();
					tool->RenderOverlay();
				}
			}
			--_toolIterDepth;
		}

		++_windowIterDepth;
		for (const auto& entry : _windows) {
			// Skip overlays for suppressed windows.
			if (!IsWindowSuppressed(entry, a_ctx)) {
				_currentRenderingPlugin = entry.pluginName.c_str();
				entry.window->RenderOverlay();
			}
		}
		--_windowIterDepth;

		_currentRenderingPlugin = "";

		PopContentScale();
	}
	ImGui::End();
	ImGui::PopStyleVar();
}

void FUCKMan::DrawMainWindow(const LayoutMetrics& a_m)
{
	auto iconArrow   = MANAGER(IconFont)->GetStepperRight();
	auto chromeArrow = [&](bool pointsDown, float rowH) {
		return ImGui::CalcArrowIconParams(a_m.iconAspect, pointsDown, rowH, a_m.chromeIconBaseH);
	};

	const float collapsedH = a_m.titleH * 1.02f;

	// Still at its default, so a font loaded since (a style picked, or loaded after the game started) sizes it as the default would
	if (_windowIsDefault && MANAGER(IconFont)->GetTextWidthScale() != _defaultWidthScale) {
		ApplyDefaultWindow();
		_lastSavedPos         = _cfg.windowPos;
		_lastSavedSize        = _cfg.windowSize;
		_pendingWindowRestore = true;
	}

	if (_pendingWindowRestore) {
		ClampWindowToScreen(_cfg.windowPos, _cfg.windowSize);
		if (_windowIsDefault) {
			_lastSavedPos  = _cfg.windowPos;
			_lastSavedSize = _cfg.windowSize;
		}
		ImGui::SetNextWindowPos(_cfg.windowPos, ImGuiCond_Always);
		if (!_isCollapsed) {
			ImGui::SetNextWindowSize(_cfg.windowSize, ImGuiCond_Always);
		} else {
			ImGui::SetNextWindowSize(ImVec2(_cfg.windowSize.x, collapsedH), ImGuiCond_Always);
		}
		_pendingWindowRestore = false;
	} else {
		if (_isCollapsed) {
			ImGui::SetNextWindowSize(ImVec2(_cfg.windowSize.x, collapsedH));
		} else if (_wasCollapsed && !_isCollapsed) {
			ImGui::SetNextWindowSize(_cfg.windowSize);
		} else {
			ImGui::SetNextWindowSize(_cfg.windowSize, ImGuiCond_FirstUseEver);
		}
	}

	_wasCollapsed = _isCollapsed;

	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));

	std::string windowTitle = std::format("##{}", "$FUCK_Title"_T);
	bool        wantsOpen   = true;

	ImGuiWindowFlags winFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar;
	if (_isCollapsed)
		winFlags |= ImGuiWindowFlags_NoResize;

	// ImGui only rounds window corners outwards, so with inverted corners the background and border are drawn here
	const bool themedBg = ImGui::PushThemedWindowBg();
	const bool visible  = ImGui::Begin(windowTitle.c_str(), &wantsOpen, winFlags);
	ImGui::PopThemedWindowBg(themedBg);
	_mainHovered = visible && ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows);

	if (visible) {
		ImGui::ExtendWindowPastBorder();

		_cfg.windowPos = ImGui::GetWindowPos();
		if (!_isCollapsed) {
			_cfg.windowSize = ImGui::GetWindowSize();
		}

		// Auto-save settings on move/resize end (including dragging while collapsed)
		if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
			// Past a pixel, as ImGui's own rounding of a default window isn't the user moving it
			const auto moved = [](const ImVec2& a, const ImVec2& b) { return std::abs(a.x - b.x) > 1.0f || std::abs(a.y - b.y) > 1.0f; };
			if (moved(_cfg.windowPos, _lastSavedPos) || (!_isCollapsed && moved(_cfg.windowSize, _lastSavedSize))) {
				_lastSavedPos    = _cfg.windowPos;
				_lastSavedSize   = _cfg.windowSize;
				_windowIsDefault = false;
				SaveWorkspace();
			}
		}

		// -- Custom Title Bar (unscaled) --
		{
			ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
			ImGui::BeginGroup();

			float winWidth = ImGui::GetWindowSize().x;

			// Inverted corners cut into the ends of the title bar, so its icons move in clear of them
			const float cornerInset = themedBg ? ImGui::GetWindowCornerInset() : 0.0f;

			ImVec2 cursorScreen = ImGui::GetCursorScreenPos();
			cursorScreen.x += cornerInset;

			// 1. Collapse Icon
			if (iconArrow) {
				// Calculate exact physical dimensions of the arrow first
				bool pointsDown = !_isCollapsed;
				auto ap         = chromeArrow(pointsDown, a_m.titleH);

				float maxIconDim = std::max(ap.drawSize.x, ap.drawSize.y);
				float btnWidth   = (a_m.titleIconPadX * 2.0f) + maxIconDim;

				ImGui::SetCursorPos({ cornerInset, 0.0f });
				// Tightly wrap the invisible button around the graphic
				if (ImGui::InvisibleButton("##CollapseToggle", ImVec2(btnWidth, a_m.titleH))) {
					_isCollapsed = !_isCollapsed;
				}

				bool  isHovered = ImGui::IsItemHovered();
				ImU32 iconColor = isHovered ? ImGui::GetColorU32(ImGuiCol_Text) : ImGui::GetColorU32(ImGuiCol_TextDisabled);

				float iconOffsetX = (maxIconDim - ap.drawSize.x) * 0.5f;

				ImVec2 drawPos = cursorScreen;
				drawPos.x += a_m.titleIconPadX + iconOffsetX;
				drawPos.y += ap.offsetY + a_m.titleIconNudgeY;

				ImGui::DrawArrowIcon(ImGui::GetWindowDrawList(), drawPos, ap.drawSize, iconColor,
					pointsDown ? ImGui::IconDirection::kDown : ImGui::IconDirection::kRight);
			}

			// 2. HUD Studio Button (to the left of the Close button)
			float btnSize  = a_m.titleH;
			float xPos     = winWidth - btnSize - a_m.headerPadding - cornerInset;
			float hudBtnX  = xPos - btnSize - (4.0f * a_m.uiScale);

			ImGui::SetCursorPos({ hudBtnX, 0.0f });
			ImVec2 hudBtnCursor = ImGui::GetCursorScreenPos();
			if (ImGui::InvisibleButton("##HudStudioBtn", ImVec2(btnSize, btnSize))) {
				SetHudEditMode(true);
			}
			const bool hudBtnHovered = ImGui::IsItemHovered();
			FUCK::SetTooltip("$FUCK_HudStudio_EnterTT"_T);
			{
				const char* hudIcon    = ICON_FA_LAYER_GROUP;
				float       uiFontSize = ImGui::GetStyle().FontSizeBase * a_m.uiScale;
				ImGui::PushFont(nullptr, uiFontSize);
				ImVec2 textSize = ImGui::CalcTextSize(hudIcon);
				ImGui::PopFont();
				ImVec2 textPos = {
					hudBtnCursor.x + (btnSize - textSize.x) * 0.5f,
					hudBtnCursor.y + (btnSize - textSize.y) * 0.5f + (1.0f * a_m.uiScale)
				};
				ImU32 hudColor = hudBtnHovered ? ImGui::GetColorU32(ImGuiCol_Text) : ImGui::GetColorU32(ImGuiCol_TextDisabled);
				ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), uiFontSize, textPos, hudColor, hudIcon);
			}

			// 3. Close Button
			ImGui::SetCursorPos({ xPos, 0.0f });
			ImVec2 btnCursor = ImGui::GetCursorScreenPos();

			if (ImGui::InvisibleButton("##CloseBtn", ImVec2(btnSize, btnSize))) {
				wantsOpen = false;
			}

			{
				const char* xIcon      = ICON_FA_XMARK;
				float       uiFontSize = ImGui::GetStyle().FontSizeBase * a_m.uiScale;

				ImGui::PushFont(nullptr, uiFontSize);
				ImVec2 textSize = ImGui::CalcTextSize(xIcon);
				ImGui::PopFont();

				ImVec2 textPos = {
					btnCursor.x + (btnSize - textSize.x) * 0.5f,
					btnCursor.y + (btnSize - textSize.y) * 0.5f + (1.0f * a_m.uiScale)
				};

				ImU32 xColor = ImGui::IsItemHovered() ? ImGui::GetColorU32(ImGuiCol_Text) : ImGui::GetColorU32(ImGuiCol_TextDisabled);

				ImGui::GetWindowDrawList()->AddText(
					ImGui::GetFont(),
					uiFontSize,
					textPos,
					xColor,
					xIcon);
			}

			ImGui::EndGroup();
			ImGui::PopStyleVar();

			// Double Click Header
			if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered()) {
				ImVec2 mousePos = ImGui::GetMousePos();
				ImVec2 wP       = ImGui::GetWindowPos();
				if (mousePos.x >= wP.x && mousePos.x <= wP.x + winWidth &&
					mousePos.y >= wP.y && mousePos.y <= wP.y + a_m.titleH) {
					_isCollapsed = !_isCollapsed;
				}
			}
		}

		// -- Content --
		if (!_isCollapsed && !_wasCollapsed) {
			float contentY = a_m.titleH;
			ImGui::SetCursorPos({ 0, contentY });

			float availHeight = ImGui::GetContentRegionAvail().y;

			// -- Sidebar (unscaled), drawn in FUCK-Sidebar.cpp --
			ImGuiID sidebarPane = 0;
			ImGuiID contentPane = 0;

			auto renderSidebar = [&]() {
				sidebarPane = DrawSidebar({ a_m.uiScale, a_m.iconAspect, a_m.chromeIconBaseH, a_m.sidebarWidth,
				                            a_m.sidebarItemH, a_m.sidebarFontSize, a_m.sidebarIndent }, availHeight);
			};

			// -- Content (scaled) --
			auto renderContent = [&](float width) {
				ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, a_m.pad);
				// Padded even when the theme's border size is 0, as ImGui drops a child's padding when it has no border
				ImGui::BeginChildThemed("Content", ImVec2(width, availHeight), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
				contentPane = FUCK::BeginNavPane();
				{
					PushContentScale(a_m);
					if (_activeTool) {
						_currentRenderingPlugin = _activeTool->PluginName();
						_activeTool->Draw();
						_currentRenderingPlugin = "";
					} else {
						ImGui::CenteredText("$FUCK_NoToolSelected"_T, true);
					}

					PopContentScale();
				}
				ImGui::EndChild();
				ImGui::PopStyleVar();
			};

			if (_cfg.sidebarOnRight) {
				float contentWidth = ImGui::GetContentRegionAvail().x - a_m.sidebarWidth - ImGui::GetStyle().ItemSpacing.x;
				renderContent(contentWidth);
				ImGui::SameLine();
				renderSidebar();
			} else {
				renderSidebar();
				ImGui::SameLine();
				renderContent(0.0f);
			}
			if (_cfg.sidebarOnRight)
				FUCK::NavHandoff(contentPane, sidebarPane);
			else
				FUCK::NavHandoff(sidebarPane, contentPane);
		}
	}
	ImGui::End();
	ImGui::PopStyleVar();

	if (!wantsOpen)
		Close();
}
