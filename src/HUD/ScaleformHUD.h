#pragma once

namespace HUD
{
	enum class VisibilityMode : int
	{
		kDefault       = 0,
		kAlwaysVisible = 1,
		kAlwaysHidden  = 2
	};

	struct BaseHudOverride
	{
		bool           hasPos      = false;
		float          offsetX     = 0.0f;  // delta from captured baseline _x in parent stage units
		float          offsetY     = 0.0f;  // delta from captured baseline _y in parent stage units
		bool           hasScale    = false;
		float          scaleX      = 1.0f;  // multiplier on captured baseline _xscale
		float          scaleY      = 1.0f;  // multiplier on captured baseline _yscale
		bool           hasRotation = false;
		float          rotation    = 0.0f;  // delta degrees from captured baseline _rotation
		bool           hasOpacity  = false;
		float          opacity     = 1.0f;  // 0..1 opacity multiplier or cap
		VisibilityMode visMode     = VisibilityMode::kDefault;
		bool           locked      = false;

		bool IsModified() const
		{
			return hasPos || hasScale || hasRotation || hasOpacity || visMode != VisibilityMode::kDefault || locked;
		}
	};

	struct BaseHudElementSnapshot
	{
		std::string     id;
		std::string     label;
		std::string     category;
		std::string     parentId;
		bool            present         = false;
		bool            hasLiveBounds   = false;
		bool            activelyVisible = false;
		bool            coreElement     = false;
		bool            fromTrueHud     = false;
		bool            fromModWidget   = false;
		ImVec2          screenMin{ 0.0f, 0.0f };
		ImVec2          screenMax{ 0.0f, 0.0f };
		float           stageX       = 0.0f;
		float           stageY       = 0.0f;
		float           baseX        = 0.0f;
		float           baseY        = 0.0f;
		float           baseScaleX   = 100.0f;
		float           baseScaleY   = 100.0f;
		float           baseRotation = 0.0f;
		float           parentScaleX = 1.0f;
		float           parentScaleY = 1.0f;
		float           visLeft      = 0.0f;
		float           visTop       = 0.0f;
		float           visWidth     = 1280.0f;
		float           visHeight    = 720.0f;
		BaseHudOverride state;
	};

	// Manages Skyrim's Scaleform HUDMenu elements safely from HUDMenu::AdvanceMovie (UI thread only).
	// The DX11 render thread never touches RE::GFxValue; it reads published snapshots and posts overrides under _lock.
	class ScaleformHUD : public REX::Singleton<ScaleformHUD>
	{
	public:
		static void Install();

		void LoadLayout();
		void SaveLayout();
		void FlushLayout(bool a_force = false);
		void OnPreLoadGame();

		// Driven from FUCKMan::Draw so AdvanceMovie stays on a single-atomic idle fast-path when inactive
		void SetUiActivity(bool a_menuOpen, bool a_editMode, bool a_keepHudVisible, bool a_previewHidden);
		bool IsPreviewHidden() const { return _previewHidden.load(std::memory_order_relaxed); }

		// Thread-safe snapshot copy for render-thread HUD Studio & magnetic snapping
		std::vector<BaseHudElementSnapshot> GetSnapshots() const;
		bool                                GetSnapshot(std::string_view a_id, BaseHudElementSnapshot& a_out) const;

		// Full override map access for Undo/Redo and HUD Presets
		StringMap<BaseHudOverride> GetAllOverrides() const;
		void                       ReplaceAllOverrides(const StringMap<BaseHudOverride>& a_overrides);

		// Element mutation helpers (called on render thread; applied on next HUDMenu::AdvanceMovie)
		void SetOverride(const std::string& a_id, const BaseHudOverride& a_override);
		void MoveByScreenDelta(const std::string& a_id, float a_dxScreen, float a_dyScreen);
		void SetScreenTopLeft(const std::string& a_id, float a_targetLeft, float a_targetTop);
		void SetScale(const std::string& a_id, float a_scaleX, float a_scaleY);
		void SetRotation(const std::string& a_id, float a_rotation);
		void SetOpacity(const std::string& a_id, float a_opacity);
		void SetVisibilityMode(const std::string& a_id, VisibilityMode a_mode);
		void SetLocked(const std::string& a_id, bool a_locked);
		void ResetElement(const std::string& a_id);
		void ResetAll();

		// Called exclusively from HUDMenu::AdvanceMovie on Skyrim's UI thread
		void OnAdvanceMovie(RE::HUDMenu* a_menu);

	private:
		struct ElementDef
		{
			const char* id;
			const char* label;
			const char* category;
			const char* path;
			const char* fallbackPath;
			const char* parentPath;
			const char* parentId;
			const char* boundsPath;
			const char* boundsFallbackPath;
			const char* trueHudPath;
			const char* trueHudParentPath;
			const char* trueHudBoundsPath;
			const char* trueHudBoundsFallbackPath;
			bool        coreElement;
			float       placeholderW;
			float       placeholderH;
		};

		struct Baseline
		{
			bool   captured          = false;
			bool   fromDefaultX      = false;
			bool   fromDefaultY      = false;
			bool   fromDefaultScaleX = false;
			bool   fromDefaultScaleY = false;
			double x                 = 0.0;
			double y                 = 0.0;
			double xScale            = 100.0;
			double yScale            = 100.0;
			double rotation          = 0.0;
			double alpha             = 100.0;
			double lastAppliedAlpha  = -1.0;
			bool   hasLastAppliedPos = false;
			double lastAppliedX      = 0.0;
			double lastAppliedY      = 0.0;
			bool   hasLastAppliedScl = false;
			double lastAppliedScaleX = 100.0;
			double lastAppliedScaleY = 100.0;
			bool   visible           = true;
			bool   visModified       = false;
			bool   alphaModified     = false;
			bool   holderVisible     = true;
			bool   holderVisModified = false;
		};

		struct PreviewBackup
		{
			bool   saved           = false;
			bool   visible         = true;
			double alpha           = 100.0;
			bool   hasHolderBackup = false;
			bool   holderVisible   = true;
		};

		struct ModWidgetTrack
		{
			const RE::GFxMovieView* movie  = nullptr;
			int                     settle = 0;
			int                     wait   = 0;
		};

		struct SkyUiTrack
		{
			int settle = 0;
			int wait   = 0;
		};

		struct SkyUiSlotCache
		{
			std::string holderPath;
			std::string widgetPath;
			std::string expectedStem;
			std::string label;
			bool        verifyUrl = true;
		};

		static const std::vector<ElementDef>& Catalog();
		static const ElementDef*              FindDef(std::string_view a_id);
		static bool                           IsValidElementId(std::string_view a_id);
		static bool                           IsModWidgetId(std::string_view a_id);

		static std::string FormatModWidgetLabel(std::string_view a_raw);
		static bool        IsModClipInitialized(const RE::GFxValue::DisplayInfo& a_info, bool a_parentVisible);
		static bool        HasRestoreId(const std::vector<std::string>& a_restores, std::string_view a_id);

		void WriteLayoutFileLocked();
		void SyncHasOverridesLocked();
		void RequestRestoreLocked(const std::string& a_id);
		void MarkMutationLocked(const std::string& a_id, const BaseHudOverride& a_ov);
		void RevertModClipToBaseline(const std::string& a_id, RE::GFxValue& a_clip, RE::GFxValue* a_holder, const Baseline& a_base);
		void ProcessModWidgetClip(std::string_view a_id, std::string_view a_label,
			RE::GFxValue& a_root, const RE::GRectF& a_vis, float a_visW, float a_visH,
			float a_screenW, float a_screenH, float a_parentScaleX, float a_parentScaleY,
			RE::GFxValue& a_clip, RE::GFxValue::DisplayInfo& a_liveInfo,
			RE::GFxValue* a_holderClip, bool a_parentVisible, bool a_suppressForceVisible, bool a_flickHidHud,
			bool a_walkAll, bool a_needSnapshot, bool a_previewHidden, bool a_leavingPreview,
			const std::vector<std::string>& a_restores, std::vector<BaseHudElementSnapshot>& a_outSnapshots);
		void ProcessModWidgets(RE::UI* a_ui, RE::GFxMovieView* a_hudMovie, RE::GFxValue& a_hudRoot, const RE::GRectF& a_hudVis, float a_hudVisW, float a_hudVisH,
			float a_screenW, float a_screenH, bool a_needSnapshot, bool a_previewHidden, bool a_leavingPreview, bool a_flickHidHud,
			const std::vector<std::string>& a_restores, std::vector<BaseHudElementSnapshot>& a_outSnapshots);
		void ProcessSkyUiWidgets(RE::GFxMovieView* a_hudMovie, RE::GFxValue& a_hudRoot, const RE::GRectF& a_hudVis, float a_hudVisW, float a_hudVisH,
			float a_screenW, float a_screenH, bool a_walkAll, bool a_needSnapshot, bool a_previewHidden, bool a_leavingPreview, bool a_suppressForceVisible, bool a_flickHidHud,
			const std::vector<std::string>& a_restores, std::vector<BaseHudElementSnapshot>& a_outSnapshots);
		void RestoreModWidgetsOnPreLoad(RE::UI* a_ui, RE::GFxMovieView* a_hudMovie);
		void RestoreSkyUiWidgetsOnPreLoad(RE::GFxMovieView* a_hudMovie);

		// Lock order: ImGui::Renderer::frameLock -> ScaleformHUD::_lock (pure leaf lock)
		mutable std::mutex _lock;

		StringMap<BaseHudOverride>            _overrides;
		std::vector<BaseHudElementSnapshot>   _snapshots;
		std::vector<std::string>              _pendingRestores;
		std::uint64_t                         _overrideGen = 0;
		bool                                  _layoutDirty = false;
		std::chrono::steady_clock::time_point _layoutDirtyAt{};

		std::atomic<bool>          _menuOpen{ false };
		std::atomic<bool>          _editMode{ false };
		std::atomic<bool>          _keepHudVisible{ false };
		std::atomic<bool>          _previewHidden{ false };
		std::atomic<bool>          _hasAnyOverride{ false };
		std::atomic<bool>          _hasModWidgetOverride{ false };
		std::atomic<bool>          _hasPendingRestore{ false };
		std::atomic<bool>          _hasDirtyLayout{ false };
		std::atomic<std::uint64_t> _publishedGen{ 0 };

		// UI-thread-only state touched exclusively inside OnAdvanceMovie / OnPreLoadGame
		const RE::GFxMovieView*    _lastMovie            = nullptr;
		const RE::GFxMovieView*    _lastTrueHudMovie     = nullptr;
		int                        _settleFrames         = 0;
		bool                       _wasPreviewing        = false;
		bool                       _trueHudForcedVisible = false;
		std::uint64_t              _uiOverrideGen        = 0;
		StringMap<BaseHudOverride> _uiOverrides;
		StringMap<Baseline>              _baselines;
		StringMap<bool>                  _baselineIsTrueHud;
		StringMap<PreviewBackup>         _previewBackups;
		StringMap<ModWidgetTrack>          _modWidgetTracks;
		StringMap<SkyUiTrack>              _skyUiSettle;
		StringMap<SkyUiSlotCache>          _skyUiSlots;
		int                                _skyUiRescanCooldown = 0;
		int                                _skyUiMissingScans   = 0;
	};
}
