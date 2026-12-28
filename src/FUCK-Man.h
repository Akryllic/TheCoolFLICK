#pragma once

#include "FUCK-Settings.h"
#include "FUCK-Sidebar.h"
#include "FUCK-Styles.h"

struct WindowState;

class FUCKMan :
	public REX::Singleton<FUCKMan>,
	public RE::BSTEventSink<RE::MenuOpenCloseEvent>
{
public:
	enum class PauseType : int
	{
		kNone = 0,
		kSoft = 1,
		kHard = 2
	};

	enum class JournalMenuType : int
	{
		kUnknown = 0,
		kSkyUIv5 = 1, // covers SkyUI v5 and Vanilla
		kSafe    = 2  // covers SkyUI v6
	};

	enum class InjectSystemMenuType : int
	{
		kYes            = 0,
		kControllerOnly = 1,
		kNo             = 2
	};

	struct FUCKConfig
	{
		ImVec2               windowPos{ 130.0f, 75.0f };
		ImVec2               windowSize{ 1120.0f, 880.0f };
		PauseType            globalPauseType{ PauseType::kNone };
		float                userScale{ 1.0f };
		bool                 sidebarOnRight{ false };
		InjectSystemMenuType injectSystemMenu{ InjectSystemMenuType::kControllerOnly };
		bool                 replaceHelpMenu{ false };
		bool                 injectSettingsSubmenu{ false };
		bool                 showSidebarFilter{ true };
		bool                 showSidebarFavourites{ true };
		bool                 groupFavourites{ true };
		bool                 keepHudVisible{ false };
		bool                 hudEditPause{ true };
		std::string          currentFont{ "Default" };
		std::string          customSystemMenuName{ "$FUCK_Title" };
	};

	struct ToolOverrideState
	{
		bool        isFavourited = false;
		bool        isHidden     = false;
		std::string customName   = "";
		std::string customGroup  = "";
		int         sortOrder    = 0;
	};

	// Keyed by the group's full path, so each nested level has its own
	struct GroupOverrideState
	{
		bool        isFavourited = false;
		std::string customName   = "";
		int         sortOrder    = 0;
	};

	// --- Sidebar (FUCK-Sidebar.cpp) ---
	std::string GetToolGroup(FUCK::ITool* a_tool);              // with the user's override, normalised
	std::string GetGroupDisplayName(const std::string& a_path);  // the user's name for it, or its last level

	const Sidebar::ToolLayout& GetToolLayout();  // rebuilds first, if anything changed
	void                       MarkLayoutDirty() { _layoutDirty = true; }
	void                       OnOverridesChanged() { MarkLayoutDirty(); SaveWorkspace(); }  // after any change to a tool's or group's overrides
	const std::string&         GetToolKey(FUCK::ITool* a_tool);
	const std::string&         GetToolLabel(FUCK::ITool* a_tool);
	int                        GetEntryOrder(const Sidebar::Entry& a_entry);  // its own order, or its baseline

	// Moves a tool into a group. a_index places it among everything at that level, groups and tools together,
	// counted without the tool itself (past the end = last). Only the orders that need to change are written
	void MoveTool(FUCK::ITool* a_tool, const std::string& a_group, std::size_t a_index);
	// Moves a group among everything at its level, the same way
	void MoveGroup(const std::string& a_path, std::size_t a_index);
	// Moves a group, and everything in it, into another group ("" for the top level), at a_index among what's there.
	// Its tools are given the new path, and its names, favourites and orders go with it. Returns false if it can't go there
	bool MoveGroupInto(const std::string& a_path, const std::string& a_parent, std::size_t a_index);
	// Whether a group can be moved into another: not into itself or anything in it, not where it already is,
	// and not so deep that something in it would pass the depth limit
	bool CanMoveGroupInto(const std::string& a_path, const std::string& a_parent);
	// Sets the group a tool goes in, stored relative to its own group (after any group moves). It takes its default place there.
	// Doesn't renumber the groups it leaves and joins, so for a move the user makes, use MoveTool, which does
	void SetToolGroup(FUCK::ITool* a_tool, const std::string& a_group);

	friend class SettingsTool;
	friend class ThemeEditorWindow;

	FUCKMan();

	// --- Tool & Window Registration ---
	void RegisterTool(FUCK::ITool* tool);
	void RegisterWindow(FUCK::IWindow* window);
	void UnregisterWindow(FUCK::IWindow* window);
	void RefreshTools();  // a plugin's tools changed their names, groups or visibility. Safe from any thread

	// --- Rendering & Input ---
	bool ShouldRender() const;
	// True when something needs the VR helper's exclusive-focus panel: the
	// main menu, or any open window that isn't kPassInputToGame.
	bool ShouldRenderExclusive() const;
	// True when any kPassInputToGame window is open. These render on their
	// own always-on VR HUD panel, independent of whether the main menu or
	// other windows are also open (see ShouldRenderExclusive).
	bool ShouldRenderPassthrough() const;
	// a_passthroughOnly draws just the open kPassInputToGame windows (used for
	// the VR HUD panel); the main menu, tool overlays, and other windows are
	// skipped since they belong on the exclusive-focus panel instead.
	void Draw(bool a_passthroughOnly = false);
	void DrawClosingWindows(ImDrawData* a_drawData);  // kFadeIn windows fading out, after Render()
	bool HasClosingWindows() const;
	void SyncClosedWindows();
	void ProcessPendingThemeRevert() { _themeEditorWindow.ProcessPendingRevert(); }
	bool ProcessAsyncInput(const RE::InputEvent* const* a_event);

	void SetMainThreadId(std::uint32_t a_id) { _mainThreadId.store(a_id, std::memory_order_relaxed); }
	bool IsOnMainThread() const
	{
		const auto id = _mainThreadId.load(std::memory_order_relaxed);
		return id != 0 && id == ::GetCurrentThreadId();
	}
	void PublishImGuiCaptureState();
	void GetCachedImGuiCapture(bool& a_kbd, bool& a_mouse, bool& a_text) const;
	void OnPreLoadGame();

	// --- State Queries ---
	bool IsInputBlocked(bool a_includeCamera = true) const;
	// As IsInputBlocked(), leaving out windows that are kPassKeyboardToGame.
	bool IsKeyboardBlocked() const;

	// Applies pause, HUD and blur requests now, for changes made while nothing FUCK draws may be open
	void RefreshGameState() { UpdateGameState(); }
	bool IsCursorForced() const;
	bool IsIgnoringUserScale() const { return _isIgnoringUserScale; }
	bool HasWindowWithFlag(FUCK::WindowFlags a_flag) const;
	bool IsOpen() const { return _isOpen.load(std::memory_order_acquire); }
	// Opened with the console already up, so the menu has the input until it shuts or the console is opened again over it
	bool IsOverConsole() const { return _isOpen.load(std::memory_order_acquire) && _overConsole.load(std::memory_order_acquire); }
	bool IsGameHUDHidden() const
	{
		_hudStateRequested.store(true, std::memory_order_relaxed);
		return _isGameHUDHidden.load(std::memory_order_acquire);
	}

	// HUD widgets (kHideWithHUD), for HUD managers. Safe from any thread
	void  EnumerateHUDWidgets(void* a_userdata, void (*a_callback)(const char*, const char*, const char*, void*));
	void  SetWindowAlphaOverride(const char* a_pluginName, const char* a_windowId, float a_alpha);  // < 0 clears it
	float GetHUDWidgetAlpha(const std::string& a_key, FUCK::WindowFlags a_flags) const;             // the override, or 1

	// --- Menu Controls ---
	void Open();
	void Close();
	void Toggle();
	bool OpenTool(const char* a_pluginName, const char* a_toolName);  // Opens on a tool, or changes to it if already open

	// --- HUD Studio Mode ---
	bool IsHudEditMode() const { return _hudEditMode.load(std::memory_order_acquire); }
	void SetHudEditMode(bool a_active);
	void ToggleHudEditMode();
	bool GetHudEditPause() const { return _cfg.hudEditPause; }
	void SetHudEditPause(bool a_pause);

	// --- Settings & State ---
	void LoadSettings(const CSimpleIniA& a_ini);
	void SaveSettings(CSimpleIniA& a_ini);
	void ResetSettings();

	void LoadWorkspace();
	void ApplyDefaultWindow();  // The main window's default place and size, for the screen and the font
	// Asks for the workspace to be written. The write waits until nothing has asked for half a second, or the menu
	// closes, so a burst of changes is one write. Files whose contents haven't changed aren't written at all
	void SaveWorkspace();
	void FlushWorkspace(bool a_force = false);

	void Save();
	void SaveKeybinds();

	float GetActiveScale() const { return _activeScale; }

	// kEditable windows: scale and rotation of the window being drawn
	float GetCurrentWindowScale() const;
	float GetCurrentWindowRotation() const;
	float GetUserScale() const { return _cfg.userScale; }

	// Ctrl + Scroll over the main window, and Ctrl with plus or minus while it's open, step the UI scale, and Ctrl + 0 puts it back. Taken
	// from the input thread, rather than reaching ImGui as a scroll or a key
	bool TakeScaleWheel(float a_wheel);
	bool TakeScaleKey(KEY a_key);
	void SetCurrentFont(const std::string& a_font);

	InjectSystemMenuType GetInjectSystemMenu() const { return _cfg.injectSystemMenu; }
	bool                 GetReplaceHelpMenu() const { return _cfg.replaceHelpMenu; }
	bool                 GetInjectSettingsSubmenu() const { return _cfg.injectSettingsSubmenu; }
	const char*          GetSystemMenuName() const { return _cfg.customSystemMenuName.c_str(); }
	JournalMenuType      GetJournalMenuType() const { return _journalMenuType; }
	void                 SetJournalMenuType(JournalMenuType type) { _journalMenuType = type; }

	// --- API Overrides ---
	void SetVanityBlocked(bool blocked);
	void SuspendRendering(bool suspend);
	void SetManualHardPause(bool paused);
	void SetManualSoftPause(bool paused);
	void SetVanityBlockedBy(const char* plugin, bool blocked);  // Counted per plugin (API v8+)
	void SetHardPauseBy(const char* plugin, bool paused);
	void SetSoftPauseBy(const char* plugin, bool paused);
	void SetForceCursor(bool force);

	// --- Menu Event Listeners ---
	void AddMenuListener(void* userdata, void (*callback)(const char*, bool, void*))
	{
		if (!callback)
			return;
		std::lock_guard lock(_listenerLock);
		_menuListeners.push_back({ userdata, callback });
	}

	void RemoveMenuListener(void* userdata)
	{
		std::lock_guard lock(_listenerLock);
		std::erase_if(_menuListeners, [userdata](const MenuListenerEntry& e) {
			return e.userdata == userdata;
		});
	}

	void DispatchMenuEvent(const char* menuName, bool opening)
	{
		std::vector<MenuListenerEntry> listenersCopy;
		{
			std::lock_guard lock(_listenerLock);
			if (_menuListeners.empty())
				return;
			listenersCopy = _menuListeners;
		}
		for (auto& e : listenersCopy) {
			e.callback(menuName, opening, e.userdata);
		}
	}

	using SettingsCallback = void (*)(const char*, const char*, bool, void*);

	void AddSettingsListener(void* userdata, SettingsCallback callback)
	{
		if (!callback)
			return;
		std::lock_guard lock(_listenerLock);
		_settingsListeners.push_back({ userdata, callback });
	}

	void RemoveSettingsListener(void* userdata)
	{
		std::lock_guard lock(_listenerLock);
		std::erase_if(_settingsListeners, [userdata](const SettingsListenerEntry& e) { return e.userdata == userdata; });
	}

	void DispatchSettingsSaved(const char* pluginName, const char* savedBy, bool keybinds)
	{
		std::vector<SettingsListenerEntry> listenersCopy;
		{
			std::lock_guard lock(_listenerLock);
			if (_settingsListeners.empty())
				return;
			listenersCopy = _settingsListeners;
		}
		for (auto& e : listenersCopy) {
			e.callback(pluginName, savedBy, keybinds, e.userdata);
		}
	}

	struct WindowListenerEntry
	{
		void* userdata;
		void (*callback)(const char*, const char*, bool, void*);
	};

	void AddWindowListener(void* userdata, void (*callback)(const char*, const char*, bool, void*))
	{
		if (!callback)
			return;
		std::lock_guard lock(_listenerLock);
		_windowListeners.push_back({ userdata, callback });
	}

	void RemoveWindowListener(void* userdata)
	{
		std::lock_guard lock(_listenerLock);
		std::erase_if(_windowListeners, [userdata](const WindowListenerEntry& e) {
			return e.userdata == userdata;
		});
	}

	void DispatchWindowEvent(const char* pluginName, const char* windowId, bool opening)
	{
		std::vector<WindowListenerEntry> listenersCopy;
		{
			std::lock_guard lock(_listenerLock);
			if (_windowListeners.empty())
				return;
			listenersCopy = _windowListeners;
		}
		for (auto& e : listenersCopy) {
			e.callback(pluginName, windowId, opening, e.userdata);
		}
	}

	bool IsPluginWindowOpen(const char* pluginName, const char* windowId) const;

	const char* GetCurrentRenderingPlugin() const { return _currentRenderingPlugin ? _currentRenderingPlugin : ""; }

protected:
	EventResult ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override;

private:
	// Sizes for the chrome and content, worked out at the top of each Draw()
	struct LayoutMetrics
	{
		float  uiScale;
		float  textH;
		ImVec2 pad;  // the theme's window padding, at resolution scale

		float iconAspect;
		float chromeIconBaseH;  // = 20.0f * uiScale  (userScale intentionally excluded for chrome)
		float headerPadding;

		// Titlebar
		float titleH;
		float titleFontSize;
		float titleIconPadX;
		float titleIconNudgeY;
		float titleTextOffsetY;

		// Sidebar
		float sidebarWidth;
		float sidebarItemH;
		float sidebarFontSize;
		float sidebarIndent;
	};

	struct WindowEntry
	{
		FUCK::IWindow* window = nullptr;
		std::string    pluginName;
		std::string    id;
		std::string    key;
		std::string    fadeName;
		std::string    cachedTitle;
		std::string    windowLabel;
		WindowState*   state   = nullptr;
		bool           removed = false;
	};

	struct FrameUIContext
	{
		bool menusHidden         = false;
		bool closeOnOpenMenuOpen = false;
		bool cameraSuppressed    = false;
		bool gameHUDHidden       = false;
		bool hasAlphaOverrides   = false;
	};

	struct DesiredGameState
	{
		bool soft       = false;
		bool hard       = false;
		bool blur       = false;
		bool hideHUD    = false;
		bool vanity     = false;
		bool blockInput = false;
		bool cameraOnly = false;
	};

	struct InputCaptureSnapshot
	{
		std::atomic<bool>  wantCaptureKeyboard{ false };
		std::atomic<bool>  wantCaptureMouse{ false };
		std::atomic<bool>  wantTextInput{ false };
		std::atomic<bool>  mouseDownLeft{ false };
		std::atomic<float> mousePosX{ 0.0f };
		std::atomic<float> mousePosY{ 0.0f };
		std::atomic<bool>  valid{ false };
	};

	LayoutMetrics  CalcLayoutMetrics() const;
	FrameUIContext QueryFrameUIContext() const;
	void           PushContentScale(const LayoutMetrics& a_m, bool a_ignoreUserScale = false);
	void           PopContentScale();
	void           DrawOverlays(const LayoutMetrics& a_m, const FrameUIContext& a_ctx);
	void           DrawMainWindow(const LayoutMetrics& a_m);

	void DrawPluginWindows(const LayoutMetrics& a_m, const FrameUIContext& a_ctx, bool a_passthroughOnly, bool a_globalMouseClick);
	void UpdateEditableWindow(const std::string& a_key, WindowState& a_state, const ImVec2& a_pos, const ImVec2& a_size, const ImVec2& a_margin, bool a_scalable, bool a_rotatable);
	void ResetEditableLayout(WindowState& a_state);
	bool DrawResetIcon(float a_rowHeight);

	struct PendingCommand
	{
		enum class Type
		{
			kAddTool,
			kAddWindow,
			kRemoveWindow,
			kRefreshTools
		} type;
		FUCK::ITool*   tool   = nullptr;
		FUCK::IWindow* window = nullptr;
	};

	std::mutex                  _pendingLock;
	std::atomic<bool>           _hasPendingCommands{ false };
	std::vector<PendingCommand> _pendingCommands;

	// From OpenTool(), taken as the menu opens or before its next frame, as the tool being drawn may be the one asking
	std::atomic<FUCK::ITool*> _requestedTool = nullptr;
	FUCK::ITool*              _revealedTool  = nullptr;  // The tool it opened on, for the sidebar to bring into view

	// A copy of _windows for EnumerateHUDWidgets(), which other threads call
	mutable std::mutex          _snapshotLock;
	std::vector<FUCK::IWindow*> _windowSnapshot;

	// HUD managers' alpha overrides, keyed "PluginName|WindowId"
	mutable std::mutex _alphaLock;
	std::atomic<bool>  _hasAlphaOverrides{ false };
	StringMap<float>   _alphaOverrides;

	void FlushPendingRegistrations();
	void CompactRemovedWindows();
	void WriteWorkspace();

	ImGuiID                 DrawSidebar(const SidebarMetrics& a_metrics, float a_height);
	void                    RebuildToolLayout();
	Sidebar::LevelBaselines ComputeLevelBaselines(const std::string& a_level, const std::vector<Sidebar::Entry>& a_entries);
	void                    RenumberLevel(const std::vector<Sidebar::Entry>& a_entries, const Sidebar::LevelBaselines& a_baselines);
	void                    SetEntryOrder(const Sidebar::Entry& a_entry, int a_order);
	void                    PlaceInLevel(const std::string& a_level, const Sidebar::Entry& a_entry, std::size_t a_index);
	void                    KeepShownOrder(const StringMap<std::vector<Sidebar::Entry>>& a_shown);
	std::string             GetNativeGroup(FUCK::ITool* a_tool);  // the tool's own group, after the user's group moves
	std::string             ApplyGroupMoves(const std::string& a_path) const;
	void                    UpdateGameState(const FrameUIContext* a_ctx = nullptr);
	void                    ApplyGameStateOnMainThread();
	bool                    IsWindowSuppressed(const WindowEntry& a_entry, const FrameUIContext& a_ctx) const;
	bool                    IsBlocked(bool a_includeCamera, bool a_keyboard, const FrameUIContext* a_ctx = nullptr) const;
	void                    RefreshGameHUDState();

	struct MenuListenerEntry
	{
		void* userdata;
		void (*callback)(const char*, bool, void*);
	};

	struct SettingsListenerEntry
	{
		void*            userdata;
		SettingsCallback callback;
	};

	mutable std::mutex                 _listenerLock;
	std::vector<MenuListenerEntry>     _menuListeners;
	std::vector<SettingsListenerEntry> _settingsListeners;
	std::vector<WindowListenerEntry>   _windowListeners;

	std::vector<FUCK::ITool*>    _tools;
	int                          _toolIterDepth   = 0;
	std::vector<WindowEntry>     _windows;
	int                          _windowIterDepth = 0;
	std::atomic<bool>            _anyWindowWasOpen{ false };
	StringMap<RE::GFxMovieView*> _pausedMenus;
	std::mutex                   _gameStateLock;
	DesiredGameState             _desiredGameState{};
	std::atomic<bool>            _gameStateSyncQueued{ false };
	std::atomic<std::uint32_t>   _mainThreadId{ 0 };
	InputCaptureSnapshot         _captureSnapshot;

	std::mutex _workspaceLock;

	StringMap<ToolOverrideState>  _toolOverrides;
	StringMap<GroupOverrideState> _groupOverrides;

	void SelectTool(FUCK::ITool* a_tool);

	FUCK::ITool*      _activeTool      = nullptr;
	std::atomic<bool> _isOpen{ false };
	std::atomic<bool> _hudEditMode{ false };
	std::atomic<bool> _overConsole{ false };
	bool              _workspaceLoaded = false;

	Sidebar::ToolLayout _layout;
	bool                _layoutDirty = true;

	std::vector<std::pair<std::string, std::string>> _movedGroups;

	StringMap<std::string> _groupMoves;

	bool                                  _workspaceDirty = false;
	std::chrono::steady_clock::time_point _workspaceDirtyAt{};

	JournalMenuType _journalMenuType{ JournalMenuType::kUnknown };

	bool              _isGameHardPaused = false;
	bool              _isGameSoftPaused = false;
	bool              _isGameBlurred    = false;
	bool              _isHudHidden      = false;
	std::atomic<bool> _isVanityBlocked{ false };

	std::atomic<bool>         _isGameHUDHidden{ false };
	std::atomic<bool>         _hudReadQueued{ false };
	mutable std::atomic<bool> _hudStateRequested{ false };

	mutable std::mutex _apiOverrideLock;
	std::atomic<bool>  _hasApiOverrides{ false };
	std::atomic<bool>  _apiHardPause{ false };
	std::atomic<bool>  _apiSoftPause{ false };
	Set<std::string>   _apiVanityBlockers;
	Set<std::string>   _apiHardPausers;
	Set<std::string>   _apiSoftPausers;
	std::atomic<bool>  _forceCursor{ false };
	std::atomic<bool>  _suspendRendering{ false };

	FUCKConfig _cfg;
	FUCKConfig _def;

	float _activeScale         = 1.0f;
	bool  _isIgnoringUserScale = false;

	bool  _pendingWindowRestore = false;
	bool  _windowIsDefault      = false;
	float _defaultWidthScale    = 0.0f;

	std::atomic<bool> _mainHovered{ false };
	std::atomic<int>  _scaleSteps{ 0 };
	std::atomic<bool> _scaleReset{ false };

	ImVec2 _lastSavedPos{ 0.0f, 0.0f };
	ImVec2 _lastSavedSize{ 0.0f, 0.0f };
	bool   _isCollapsed  = false;
	bool   _wasCollapsed = false;

	SettingsTool      _settingsTool;
	ThemeEditorWindow _themeEditorWindow;

	const char* _currentRenderingPlugin = "";
};
