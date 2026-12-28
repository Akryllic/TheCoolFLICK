#include "HUD/ScaleformHUD.h"

namespace
{
	bool HasDroppedField(const HUD::BaseHudOverride& a_prev, const HUD::BaseHudOverride& a_next)
	{
		return (a_prev.hasPos && !a_next.hasPos) ||
		       (a_prev.hasScale && !a_next.hasScale) ||
		       (a_prev.hasRotation && !a_next.hasRotation) ||
		       (a_prev.hasOpacity && !a_next.hasOpacity) ||
		       (a_prev.visMode != HUD::VisibilityMode::kDefault && a_next.visMode == HUD::VisibilityMode::kDefault);
	}

	bool ResolveClip(RE::GFxMovieView* a_movie, const char* a_path, const char* a_fallback, RE::GFxValue& a_out)
	{
		if (!a_movie)
			return false;
		if (a_path && a_movie->GetVariable(&a_out, a_path) && a_out.IsDisplayObject())
			return true;
		if (a_fallback && a_movie->GetVariable(&a_out, a_fallback) && a_out.IsDisplayObject())
			return true;
		return false;
	}

	// Wait a few HUDMenu frames so SkyHUD/skin ActionScript finishes applying skyhud.txt before capturing baselines
	constexpr int kBaselineSettleFrames = 5;

	struct HUDAdvanceMovie
	{
		static void thunk(RE::HUDMenu* a_this, float a_interval, std::uint32_t a_currentTime)
		{
			func(a_this, a_interval, a_currentTime);
			if (a_this) {
				HUD::ScaleformHUD::GetSingleton()->OnAdvanceMovie(a_this);
			}
		}
		static inline REL::Relocation<decltype(thunk)> func;
		static inline constexpr std::size_t            idx{ 0x05 };
	};
}

namespace HUD
{
	void ScaleformHUD::Install()
	{
		static std::once_flag s_once;
		std::call_once(s_once, []() {
			if (!REL::Module::IsVR()) {
				stl::write_vfunc<RE::HUDMenu, HUDAdvanceMovie>();
				logger::info("Installed HUDMenu AdvanceMovie hook for HUD Studio");
			}
		});
	}

	void ScaleformHUD::SyncHasOverridesLocked()
	{
		bool any = false;
		for (const auto& [id, ov] : _overrides) {
			if (ov.IsModified()) {
				any = true;
				break;
			}
		}
		_hasAnyOverride.store(any, std::memory_order_release);
	}

	void ScaleformHUD::RequestRestoreLocked(const std::string& a_id)
	{
		if (std::ranges::find(_pendingRestores, a_id) == _pendingRestores.end())
			_pendingRestores.push_back(a_id);
		_hasPendingRestore.store(true, std::memory_order_release);
	}

	void ScaleformHUD::MarkMutationLocked(const std::string& a_id, const BaseHudOverride& a_ov)
	{
		for (auto& snap : _snapshots) {
			if (snap.id == a_id) {
				snap.state = a_ov;
				break;
			}
		}
		_publishedGen.store(++_overrideGen, std::memory_order_release);
		SyncHasOverridesLocked();
		_layoutDirty   = true;
		_layoutDirtyAt = std::chrono::steady_clock::now();
		_hasDirtyLayout.store(true, std::memory_order_release);
	}

	void ScaleformHUD::OnPreLoadGame()
	{
		FlushLayout(true);
		_menuOpen.store(false, std::memory_order_release);
		_editMode.store(false, std::memory_order_release);
		_previewHidden.store(false, std::memory_order_release);

		// Restore live HUDMenu clips to captured baselines before clearing state because HUDMenu (kAlwaysOpen) can persist across in-game quickloads
		if (_lastMovie) {
			if (auto ui = RE::UI::GetSingleton()) {
				if (auto hud = ui->GetMenu<RE::HUDMenu>(); hud && hud->uiMovie && hud->uiMovie.get() == _lastMovie) {
					auto* movie = hud->uiMovie.get();
					for (const auto& [id, base] : _baselines) {
						if (!base.captured)
							continue;
						const auto* def = FindDef(id);
						if (!def)
							continue;
						const auto ovIt = _uiOverrides.find(id);
						const bool hasOv = (ovIt != _uiOverrides.end());
						const auto pIt   = _previewBackups.find(id);
						const bool hasPrev = (pIt != _previewBackups.end() && pIt->second.saved);
						if (!hasOv && !hasPrev)
							continue;
						RE::GFxValue clip;
						if (!ResolveClip(movie, def->path, def->fallbackPath, clip))
							continue;
						RE::GFxValue::DisplayInfo info;
						if (hasOv && ovIt->second.hasPos)
							info.SetPosition(base.x, base.y);
						if (hasOv && ovIt->second.hasScale)
							info.SetScale(base.xScale, base.yScale);
						if (hasOv && ovIt->second.hasRotation)
							info.SetRotation(base.rotation);
						if (hasOv && (ovIt->second.hasOpacity || ovIt->second.visMode != VisibilityMode::kDefault)) {
							info.SetVisible(base.visible);
							info.SetAlpha(base.alpha);
						} else if (hasPrev) {
							info.SetVisible(pIt->second.visible);
							info.SetAlpha(pIt->second.alpha);
						}
						clip.SetDisplayInfo(info);
					}
				}
			}
		}

		// Main-thread state reset so post-load HUDMenu settles and captures clean baselines before re-applying overrides
		_lastMovie     = nullptr;
		_settleFrames  = 0;
		_wasPreviewing = false;
		_uiOverrideGen = 0;
		_uiOverrides.clear();
		_baselines.clear();
		_previewBackups.clear();

		std::scoped_lock lock(_lock);
		_snapshots.clear();
		_pendingRestores.clear();
		_hasPendingRestore.store(false, std::memory_order_release);
	}

	void ScaleformHUD::SetUiActivity(bool a_menuOpen, bool a_editMode, bool a_previewHidden)
	{
		_menuOpen.store(a_menuOpen, std::memory_order_relaxed);
		_editMode.store(a_editMode, std::memory_order_relaxed);
		_previewHidden.store(a_editMode && a_previewHidden, std::memory_order_relaxed);
	}

	std::vector<BaseHudElementSnapshot> ScaleformHUD::GetSnapshots() const
	{
		std::scoped_lock lock(_lock);
		return _snapshots;
	}

	bool ScaleformHUD::GetSnapshot(std::string_view a_id, BaseHudElementSnapshot& a_out) const
	{
		std::scoped_lock lock(_lock);
		for (const auto& snap : _snapshots) {
			if (snap.id == a_id) {
				a_out = snap;
				return true;
			}
		}
		return false;
	}

	StringMap<BaseHudOverride> ScaleformHUD::GetAllOverrides() const
	{
		std::scoped_lock lock(_lock);
		return _overrides;
	}

	void ScaleformHUD::ReplaceAllOverrides(const StringMap<BaseHudOverride>& a_overrides)
	{
		std::scoped_lock lock(_lock);
		for (const auto& [id, oldOv] : _overrides) {
			auto it = a_overrides.find(id);
			if (it == a_overrides.end() || !it->second.IsModified() || HasDroppedField(oldOv, it->second))
				RequestRestoreLocked(id);
		}
		_overrides.clear();
		for (const auto& [id, ov] : a_overrides) {
			if (FindDef(id) && ov.IsModified())
				_overrides.emplace(id, ov);
		}
		_publishedGen.store(++_overrideGen, std::memory_order_release);
		SyncHasOverridesLocked();
		_layoutDirty   = true;
		_layoutDirtyAt = std::chrono::steady_clock::now();
		_hasDirtyLayout.store(true, std::memory_order_release);
	}

	void ScaleformHUD::SetOverride(const std::string& a_id, const BaseHudOverride& a_override)
	{
		if (!FindDef(a_id))
			return;
		std::scoped_lock lock(_lock);
		if (!a_override.IsModified()) {
			_overrides.erase(a_id);
			RequestRestoreLocked(a_id);
		} else {
			if (auto prev = _overrides.find(a_id); prev != _overrides.end() && HasDroppedField(prev->second, a_override))
				RequestRestoreLocked(a_id);
			_overrides[a_id] = a_override;
		}
		_publishedGen.store(++_overrideGen, std::memory_order_release);
		SyncHasOverridesLocked();
		_layoutDirty   = true;
		_layoutDirtyAt = std::chrono::steady_clock::now();
		_hasDirtyLayout.store(true, std::memory_order_release);
	}

	void ScaleformHUD::MoveByScreenDelta(const std::string& a_id, float a_dxScreen, float a_dyScreen)
	{
		if (!FindDef(a_id) || (a_dxScreen == 0.0f && a_dyScreen == 0.0f))
			return;

		const auto  screenSize = RE::BSGraphics::Renderer::GetScreenSize();
		const float screenW    = std::max(1.0f, static_cast<float>(screenSize.width));
		const float screenH    = std::max(1.0f, static_cast<float>(screenSize.height));

		std::scoped_lock lock(_lock);
		auto&            ov = _overrides[a_id];
		if (ov.locked)
			return;

		float visW         = 1280.0f;
		float visH         = 720.0f;
		float parentScaleX = 1.0f;
		float parentScaleY = 1.0f;
		for (auto& snap : _snapshots) {
			if (snap.id == a_id) {
				visW         = std::max(1.0f, snap.visWidth);
				visH         = std::max(1.0f, snap.visHeight);
				parentScaleX = std::max(0.05f, snap.parentScaleX);
				parentScaleY = std::max(0.05f, snap.parentScaleY);
				snap.screenMin.x += a_dxScreen;
				snap.screenMax.x += a_dxScreen;
				snap.screenMin.y += a_dyScreen;
				snap.screenMax.y += a_dyScreen;
				break;
			}
		}

		ov.hasPos   = true;
		ov.offsetX += (a_dxScreen / screenW) * visW / parentScaleX;
		ov.offsetY += (a_dyScreen / screenH) * visH / parentScaleY;
		MarkMutationLocked(a_id, ov);
	}

	void ScaleformHUD::SetScreenTopLeft(const std::string& a_id, float a_targetLeft, float a_targetTop)
	{
		BaseHudElementSnapshot snap;
		if (!GetSnapshot(a_id, snap) || !snap.present)
			return;
		MoveByScreenDelta(a_id, a_targetLeft - snap.screenMin.x, a_targetTop - snap.screenMin.y);
	}

	void ScaleformHUD::SetScale(const std::string& a_id, float a_scaleX, float a_scaleY)
	{
		if (!FindDef(a_id))
			return;
		std::scoped_lock lock(_lock);
		auto&            ov = _overrides[a_id];
		if (ov.locked)
			return;
		ov.hasScale = true;
		ov.scaleX   = std::clamp(a_scaleX, 0.1f, 5.0f);
		ov.scaleY   = std::clamp(a_scaleY, 0.1f, 5.0f);
		MarkMutationLocked(a_id, ov);
	}

	void ScaleformHUD::SetRotation(const std::string& a_id, float a_rotation)
	{
		if (!FindDef(a_id))
			return;
		std::scoped_lock lock(_lock);
		auto&            ov = _overrides[a_id];
		if (ov.locked)
			return;
		ov.hasRotation = true;
		ov.rotation    = std::remainder(a_rotation, 360.0f);
		MarkMutationLocked(a_id, ov);
	}

	void ScaleformHUD::SetOpacity(const std::string& a_id, float a_opacity)
	{
		if (!FindDef(a_id))
			return;
		std::scoped_lock lock(_lock);
		auto&            ov = _overrides[a_id];
		ov.hasOpacity       = true;
		ov.opacity          = std::clamp(a_opacity, 0.0f, 1.0f);
		MarkMutationLocked(a_id, ov);
	}

	void ScaleformHUD::SetVisibilityMode(const std::string& a_id, VisibilityMode a_mode)
	{
		if (!FindDef(a_id))
			return;
		std::scoped_lock lock(_lock);
		auto&            ov = _overrides[a_id];
		if (ov.visMode != VisibilityMode::kDefault && a_mode == VisibilityMode::kDefault)
			RequestRestoreLocked(a_id);
		ov.visMode      = a_mode;
		const auto copy = ov;
		if (!ov.IsModified())
			_overrides.erase(a_id);
		MarkMutationLocked(a_id, copy);
	}

	void ScaleformHUD::SetLocked(const std::string& a_id, bool a_locked)
	{
		if (!FindDef(a_id))
			return;
		std::scoped_lock lock(_lock);
		auto&            ov = _overrides[a_id];
		ov.locked           = a_locked;
		const auto copy     = ov;
		if (!ov.IsModified())
			_overrides.erase(a_id);
		MarkMutationLocked(a_id, copy);
	}

	void ScaleformHUD::ResetElement(const std::string& a_id)
	{
		if (!FindDef(a_id))
			return;
		std::scoped_lock lock(_lock);
		_overrides.erase(a_id);
		RequestRestoreLocked(a_id);
		MarkMutationLocked(a_id, BaseHudOverride{});
	}

	void ScaleformHUD::ResetAll()
	{
		std::scoped_lock lock(_lock);
		for (const auto& [id, ov] : _overrides)
			RequestRestoreLocked(id);
		_overrides.clear();
		for (auto& snap : _snapshots)
			snap.state = {};
		_publishedGen.store(++_overrideGen, std::memory_order_release);
		SyncHasOverridesLocked();
		_layoutDirty   = true;
		_layoutDirtyAt = std::chrono::steady_clock::now();
		_hasDirtyLayout.store(true, std::memory_order_release);
	}

	void ScaleformHUD::OnAdvanceMovie(RE::HUDMenu* a_menu)
	{
		if (!a_menu || !a_menu->uiMovie)
			return;

		auto* movie = a_menu->uiMovie.get();

		// Detect fresh HUDMenu construction (launch, save load, or menu reload)
		if (movie != _lastMovie) {
			_lastMovie     = movie;
			_settleFrames  = 0;
			_wasPreviewing = false;
			_baselines.clear();
			_previewBackups.clear();
		}

		if (_settleFrames < kBaselineSettleFrames) {
			++_settleFrames;
			return;
		}

		const bool menuOpen       = _menuOpen.load(std::memory_order_relaxed);
		const bool editMode       = _editMode.load(std::memory_order_relaxed);
		const bool previewHidden  = _previewHidden.load(std::memory_order_relaxed);
		const bool hasOverrides   = _hasAnyOverride.load(std::memory_order_acquire);
		const bool pendingRestore = _hasPendingRestore.load(std::memory_order_acquire);
		const bool needSnapshot   = menuOpen || editMode;

		// Single-atomic idle fast-path: zero Scaleform work during gameplay when no overrides are active
		if (!needSnapshot && !hasOverrides && !pendingRestore && !_wasPreviewing)
			return;

		// Refresh UI-thread override cache only when a mutation or restore occurred (zero locks/allocs in steady gameplay)
		std::vector<std::string> restoresCopy;
		const std::uint64_t      pubGen = _publishedGen.load(std::memory_order_acquire);
		if (pubGen != _uiOverrideGen || pendingRestore) {
			std::scoped_lock lock(_lock);
			if (_overrideGen != _uiOverrideGen) {
				_uiOverrides   = _overrides;
				_uiOverrideGen = _overrideGen;
			}
			if (pendingRestore) {
				restoresCopy.swap(_pendingRestores);
				_hasPendingRestore.store(false, std::memory_order_release);
			}
		}
		const std::uint64_t genAtStart = _uiOverrideGen;

		RE::GFxValue rootVal;
		if (!movie->GetVariable(&rootVal, "_root") || !rootVal.IsDisplayObject())
			return;

		RE::GRectF vis  = movie->GetVisibleFrameRect();
		float      visW = vis.Width();
		float      visH = vis.Height();
		if (visW < 1.0f || visH < 1.0f) {
			vis.SetRect(0.0f, 0.0f, 1280.0f, 720.0f);
			visW = 1280.0f;
			visH = 720.0f;
		}

		const auto  screenSize = RE::BSGraphics::Renderer::GetScreenSize();
		const float screenW    = std::max(1.0f, static_cast<float>(screenSize.width));
		const float screenH    = std::max(1.0f, static_cast<float>(screenSize.height));

		const auto stageToScreen = [&](float a_sx, float a_sy) -> ImVec2 {
			return { ((a_sx - vis.left) / visW) * screenW, ((a_sy - vis.top) / visH) * screenH };
		};

		const bool leavingPreview = _wasPreviewing && !previewHidden;
		const bool walkAllClips   = needSnapshot || previewHidden || leavingPreview;

		std::vector<BaseHudElementSnapshot> nextSnapshots;
		if (needSnapshot)
			nextSnapshots.reserve(Catalog().size());

		for (const auto& def : Catalog()) {
			const auto ovIt       = _uiOverrides.find(def.id);
			const bool hasOv      = (ovIt != _uiOverrides.end());
			const bool hasRestore = !restoresCopy.empty() &&
			                        std::ranges::find(restoresCopy, std::string_view(def.id)) != restoresCopy.end();
			if (!walkAllClips && !hasOv && !hasRestore)
				continue;

			RE::GFxValue clip;
			const bool   present = ResolveClip(movie, def.path, def.fallbackPath, clip);
			if (!present) {
				continue;
			}

			RE::GFxValue::DisplayInfo liveInfo;
			if (!clip.GetDisplayInfo(&liveInfo))
				continue;

			// Capture post-SkyHUD baseline once per HUDMenu lifetime before applying overrides
			auto& base = _baselines[def.id];
			if (!base.captured) {
				base.captured = true;
				base.x        = liveInfo.GetX();
				base.y        = liveInfo.GetY();
				base.xScale   = std::abs(liveInfo.GetXScale()) > 0.01 ? liveInfo.GetXScale() : 100.0;
				base.yScale   = std::abs(liveInfo.GetYScale()) > 0.01 ? liveInfo.GetYScale() : 100.0;
				base.rotation = liveInfo.GetRotation();
				base.alpha    = liveInfo.GetAlpha();
				base.visible  = liveInfo.GetVisible();
			}

			const BaseHudOverride ov = hasOv ? ovIt->second : BaseHudOverride{};

			// Restore baseline once when an element was reset or dropped a modified field
			if (hasRestore) {
				RE::GFxValue::DisplayInfo restoreInfo;
				if (!ov.hasPos)
					restoreInfo.SetPosition(base.x, base.y);
				if (!ov.hasScale)
					restoreInfo.SetScale(base.xScale, base.yScale);
				if (!ov.hasRotation)
					restoreInfo.SetRotation(base.rotation);
				if (ov.visMode == VisibilityMode::kDefault) {
					restoreInfo.SetVisible(base.visible);
					restoreInfo.SetAlpha(ov.hasOpacity ? std::min(base.alpha, ov.opacity * 100.0) : base.alpha);
				}
				base.lastAppliedAlpha = -1.0;
				if (auto pIt = _previewBackups.find(def.id); pIt != _previewBackups.end())
					pIt->second.saved = false;
				clip.SetDisplayInfo(restoreInfo);
				clip.GetDisplayInfo(&liveInfo);
			}

			// Restore pre-preview visibility when exiting Preview Hidden mode
			if (leavingPreview) {
				if (auto pIt = _previewBackups.find(def.id); pIt != _previewBackups.end() && pIt->second.saved) {
					if (ov.visMode == VisibilityMode::kDefault) {
						RE::GFxValue::DisplayInfo restorePrev;
						restorePrev.SetVisible(pIt->second.visible);
						restorePrev.SetAlpha(pIt->second.alpha);
						clip.SetDisplayInfo(restorePrev);
						clip.GetDisplayInfo(&liveInfo);
					}
					pIt->second.saved = false;
				}
			}

			// Apply active user overrides (strictly opt-in per field so untouched elements stay SkyHUD/TrueHUD-native)
			if (ov.IsModified()) {
				RE::GFxValue::DisplayInfo apply;
				bool                      anyWrite = false;
				if (ov.hasPos) {
					apply.SetPosition(base.x + ov.offsetX, base.y + ov.offsetY);
					anyWrite = true;
				}
				if (ov.hasScale) {
					apply.SetScale(base.xScale * ov.scaleX, base.yScale * ov.scaleY);
					anyWrite = true;
				}
				if (ov.hasRotation) {
					apply.SetRotation(base.rotation + ov.rotation);
					anyWrite = true;
				}
				if (ov.visMode == VisibilityMode::kAlwaysHidden && !previewHidden) {
					apply.SetVisible(false);
					apply.SetAlpha(0.0);
					base.lastAppliedAlpha = -1.0;
					anyWrite              = true;
				} else if (ov.visMode == VisibilityMode::kAlwaysVisible) {
					apply.SetVisible(true);
					apply.SetAlpha(ov.hasOpacity ? (ov.opacity * 100.0) : 100.0);
					base.lastAppliedAlpha = -1.0;
					anyWrite              = true;
				} else if (ov.hasOpacity) {
					const double cap  = ov.opacity * 100.0;
					const double curA = liveInfo.GetAlpha();
					if (curA > cap + 0.05) {
						apply.SetAlpha(cap);
						base.lastAppliedAlpha = cap;
						anyWrite              = true;
					} else if (base.lastAppliedAlpha >= 0.0 && std::abs(curA - base.lastAppliedAlpha) < 0.75 && cap > base.lastAppliedAlpha + 0.05) {
						const double targetA = (base.alpha > 1.0) ? std::min(cap, base.alpha) : cap;
						apply.SetAlpha(targetA);
						base.lastAppliedAlpha = targetA;
						anyWrite              = true;
					} else if (base.lastAppliedAlpha >= 0.0 && curA < base.lastAppliedAlpha - 1.0) {
						base.lastAppliedAlpha = -1.0;
					}
				} else {
					base.lastAppliedAlpha = -1.0;
				}
				if (anyWrite) {
					clip.SetDisplayInfo(apply);
					clip.GetDisplayInfo(&liveInfo);
				}
			}

			// Temporarily reveal faded/hidden elements while Preview Hidden is toggled on in HUD Edit Mode
			if (previewHidden) {
				auto& backup = _previewBackups[def.id];
				if (!backup.saved) {
					backup.saved   = true;
					backup.visible = liveInfo.GetVisible();
					backup.alpha   = liveInfo.GetAlpha();
				}
				if (ov.hasOpacity && ov.visMode != VisibilityMode::kAlwaysHidden) {
					// Respect user opacity overrides while keeping zero-opacity items dimly visible for editing
					const double previewFloor = std::max(ov.opacity * 100.0, 20.0);
					if (!liveInfo.GetVisible() || liveInfo.GetAlpha() < previewFloor - 0.5) {
						RE::GFxValue::DisplayInfo showInfo;
						showInfo.SetVisible(true);
						showInfo.SetAlpha(previewFloor);
						clip.SetDisplayInfo(showInfo);
						clip.GetDisplayInfo(&liveInfo);
					}
				} else if (!liveInfo.GetVisible() || liveInfo.GetAlpha() < 65.0) {
					RE::GFxValue::DisplayInfo showInfo;
					showInfo.SetVisible(true);
					showInfo.SetAlpha(ov.visMode == VisibilityMode::kAlwaysHidden ? 35.0 : 85.0);
					clip.SetDisplayInfo(showInfo);
					clip.GetDisplayInfo(&liveInfo);
				}
			}

			// Publish live screen bounding box for HUD Studio overlay & magnetic snapping
			if (needSnapshot) {
				BaseHudElementSnapshot snap;
				snap.id           = def.id;
				snap.label        = def.label;
				snap.category     = def.category;
				snap.parentId     = def.parentId ? def.parentId : "";
				snap.present      = true;
				snap.stageX       = static_cast<float>(liveInfo.GetX());
				snap.stageY       = static_cast<float>(liveInfo.GetY());
				snap.baseX        = static_cast<float>(base.x);
				snap.baseY        = static_cast<float>(base.y);
				snap.baseScaleX   = static_cast<float>(base.xScale);
				snap.baseScaleY   = static_cast<float>(base.yScale);
				snap.baseRotation = static_cast<float>(base.rotation);
				snap.visLeft      = vis.left;
				snap.visTop       = vis.top;
				snap.visWidth     = visW;
				snap.visHeight    = visH;
				snap.state        = ov;

				// Read parent scale so screen-pixel drags map 1:1 into nested clips (e.g. Shout inside CompassShoutMeterHolder)
				if (def.parentPath) {
					RE::GFxValue              parentClip;
					RE::GFxValue::DisplayInfo parentInfo;
					if (movie->GetVariable(&parentClip, def.parentPath) && parentClip.IsDisplayObject() && parentClip.GetDisplayInfo(&parentInfo)) {
						const float px = static_cast<float>(std::abs(parentInfo.GetXScale()) / 100.0);
						const float py = static_cast<float>(std::abs(parentInfo.GetYScale()) / 100.0);
						if (px > 0.05f)
							snap.parentScaleX = px;
						if (py > 0.05f)
							snap.parentScaleY = py;
					}
				}

				RE::GFxValue bounds;
				bool         gotBounds = false;
				if (clip.Invoke("getBounds", &bounds, &rootVal, 1) && bounds.IsObject()) {
					RE::GFxValue vXMin, vXMax, vYMin, vYMax;
					if (bounds.GetMember("xMin", &vXMin) && bounds.GetMember("xMax", &vXMax) &&
						bounds.GetMember("yMin", &vYMin) && bounds.GetMember("yMax", &vYMax) &&
						vXMin.IsNumber() && vXMax.IsNumber() && vYMin.IsNumber() && vYMax.IsNumber()) {
						const float xMin = static_cast<float>(vXMin.GetNumber());
						const float xMax = static_cast<float>(vXMax.GetNumber());
						const float yMin = static_cast<float>(vYMin.GetNumber());
						const float yMax = static_cast<float>(vYMax.GetNumber());
						if (std::isfinite(xMin) && std::isfinite(xMax) && std::isfinite(yMin) && std::isfinite(yMax) &&
							(xMax - xMin) > 2.0f && (yMax - yMin) > 2.0f &&
							(xMax - xMin) < visW * 1.5f && (yMax - yMin) < visH * 1.5f) {
							snap.screenMin     = stageToScreen(xMin, yMin);
							snap.screenMax     = stageToScreen(xMax, yMax);
							snap.hasLiveBounds = true;
							gotBounds          = true;
						}
					}
				}

				if (!gotBounds) {
					// Fallback box around the clip's anchor for empty/transient clips (Subtitles, Notifications, etc.)
					float anchorStageX = snap.stageX;
					float anchorStageY = snap.stageY;
					if (def.parentPath && std::string_view(def.parentPath) != "_root.HUDMovieBaseInstance") {
						RE::GFxValue              parentClip;
						RE::GFxValue::DisplayInfo parentInfo;
						if (movie->GetVariable(&parentClip, def.parentPath) && parentClip.IsDisplayObject() && parentClip.GetDisplayInfo(&parentInfo)) {
							anchorStageX = static_cast<float>(parentInfo.GetX()) + snap.stageX * snap.parentScaleX;
							anchorStageY = static_cast<float>(parentInfo.GetY()) + snap.stageY * snap.parentScaleY;
						}
					}
					const float sx = std::max(0.2f, static_cast<float>(std::abs(liveInfo.GetXScale()) / 100.0)) * snap.parentScaleX;
					const float sy = std::max(0.2f, static_cast<float>(std::abs(liveInfo.GetYScale()) / 100.0)) * snap.parentScaleY;
					const float hw = def.placeholderW * sx * 0.5f;
					const float hh = def.placeholderH * sy * 0.5f;
					snap.screenMin = stageToScreen(anchorStageX - hw, anchorStageY - hh);
					snap.screenMax = stageToScreen(anchorStageX + hw, anchorStageY + hh);
				}

				nextSnapshots.push_back(std::move(snap));
			}
		}

		_wasPreviewing = previewHidden;

		if (needSnapshot) {
			std::scoped_lock lock(_lock);
			if (_overrideGen == genAtStart || _snapshots.empty()) {
				_snapshots = std::move(nextSnapshots);
			}
		}
	}
}
