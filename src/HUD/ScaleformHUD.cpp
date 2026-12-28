#include "HUD/ScaleformHUD.h"

namespace
{
	RE::GFxMovieView* GetTrueHudMovie(RE::UI* a_ui)
	{
		if (!a_ui)
			return nullptr;
		// Intentionally leaked to avoid BSStringPool destruction ordering issues at process exit
		static const auto* kTrueHudName = new RE::BSFixedString("TrueHUD");
		const auto         it           = a_ui->menuMap.find(*kTrueHudName);
		if (it != a_ui->menuMap.end() && it->second.menu && it->second.menu->OnStack() && it->second.menu->uiMovie)
			return it->second.menu->uiMovie.get();
		return nullptr;
	}

	bool AnyBlockingGameMenuOpen(RE::UI* a_ui)
	{
		if (!a_ui)
			return false;
		// Inspect real Skyrim pausing menus rather than ui->numPausesGame so synthetic Hard Pause does not false-trigger
		for (const auto& m : a_ui->menuStack) {
			if (m && m->PausesGame())
				return true;
		}
		return a_ui->IsMenuOpen(RE::InventoryMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::MagicMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::MapMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::JournalMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::BarterMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::TweenMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::CraftingMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::StatsMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::LockpickingMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::BookMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::SleepWaitMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::GiftMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::MainMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME);
	}

	bool AnyTrueHudPartialMenuOpen(RE::UI* a_ui)
	{
		if (!a_ui)
			return false;
		return a_ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::CraftingMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::BarterMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::GiftMenu::MENU_NAME) ||
		       a_ui->IsMenuOpen(RE::InventoryMenu::MENU_NAME);
	}

	bool IsTrueHudPlayerWidgetReady(RE::GFxMovieView* a_movie)
	{
		if (!a_movie)
			return false;
		// Walk members step by step so Scaleform does not spam GFxLog errors while playerWidget is still initializing
		RE::GFxValue trueHud;
		if (!a_movie->GetVariable(&trueHud, "_root.TrueHUD") || !trueHud.IsObject())
			return false;
		RE::GFxValue pw;
		if (!trueHud.GetMember("playerWidget", &pw) || !pw.IsDisplayObject())
			return false;
		RE::GFxValue initVal;
		RE::GFxValue maxHpVal;
		return pw.GetMember("bInitialized", &initVal) && initVal.IsBool() && initVal.GetBool() &&
		       pw.GetMember("maxHealth", &maxHpVal) && maxHpVal.IsNumber() && maxHpVal.GetNumber() > 0.0;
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
		bool any    = false;
		bool anyMod = false;
		for (const auto& [id, ov] : _overrides) {
			if (ov.IsModified()) {
				any = true;
				if (IsModWidgetId(id))
					anyMod = true;
			}
		}
		_hasAnyOverride.store(any, std::memory_order_release);
		_hasModWidgetOverride.store(anyMod, std::memory_order_release);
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
		_keepHudVisible.store(false, std::memory_order_release);
		_previewHidden.store(false, std::memory_order_release);

		// Restore live HUDMenu and TrueHUD clips to captured baselines before clearing state because HUDMenu (kAlwaysOpen) can persist across in-game quickloads
		if (auto ui = RE::UI::GetSingleton()) {
			RE::GFxMovieView* hudMovie = nullptr;
			if (_lastMovie) {
				if (auto hud = ui->GetMenu<RE::HUDMenu>(); hud && hud->uiMovie && hud->uiMovie.get() == _lastMovie)
					hudMovie = hud->uiMovie.get();
			}
			RE::GFxMovieView* thMovie = nullptr;
			if (_lastTrueHudMovie) {
				if (auto* liveTh = GetTrueHudMovie(ui); liveTh == _lastTrueHudMovie)
					thMovie = liveTh;
			}
			if (hudMovie || thMovie) {
				for (const auto& [id, base] : _baselines) {
					if (!base.captured)
						continue;
					const auto* def = FindDef(id);
					if (!def)
						continue;
					const auto ovIt    = _uiOverrides.find(id);
					const bool hasOv   = (ovIt != _uiOverrides.end());
					const auto pIt     = _previewBackups.find(id);
					const bool hasPrev = (pIt != _previewBackups.end() && pIt->second.saved);
					if (!hasOv && !hasPrev)
						continue;

					const auto thIt      = _baselineIsTrueHud.find(id);
					const bool isTrueHud = (thIt != _baselineIsTrueHud.end() && thIt->second);
					auto*      targetMov = isTrueHud ? thMovie : hudMovie;
					if (!targetMov)
						continue;

					RE::GFxValue clip;
					const bool   ok = isTrueHud ? ResolveClip(targetMov, def->trueHudPath, nullptr, clip) :
					                              ResolveClip(targetMov, def->path, def->fallbackPath, clip);
					if (!ok)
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
			RestoreModWidgetsOnPreLoad(ui, hudMovie);
		}

		// Main-thread state reset so post-load HUDMenu settles and captures clean baselines before re-applying overrides
		_lastMovie            = nullptr;
		_lastTrueHudMovie     = nullptr;
		_settleFrames         = 0;
		_wasPreviewing        = false;
		_trueHudForcedVisible = false;
		_uiOverrideGen        = 0;
		_uiOverrides.clear();
		_baselines.clear();
		_baselineIsTrueHud.clear();
		_previewBackups.clear();
		_modWidgetTracks.clear();
		_skyUiSettle.clear();
		_skyUiSlots.clear();
		_skyUiRescanCooldown = 0;
		_skyUiMissingScans   = 0;

		std::scoped_lock lock(_lock);
		_snapshots.clear();
		_pendingRestores.clear();
		_hasPendingRestore.store(false, std::memory_order_release);
	}

	void ScaleformHUD::SetUiActivity(bool a_menuOpen, bool a_editMode, bool a_keepHudVisible, bool a_previewHidden)
	{
		_menuOpen.store(a_menuOpen, std::memory_order_relaxed);
		_editMode.store(a_editMode, std::memory_order_relaxed);
		_keepHudVisible.store(a_keepHudVisible, std::memory_order_relaxed);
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

	void ScaleformHUD::OnAdvanceMovie(RE::HUDMenu* a_menu)
	{
		if (!a_menu || !a_menu->uiMovie)
			return;

		auto* movie = a_menu->uiMovie.get();

		// Detect fresh HUDMenu construction (launch, save load, or mid-session HUD reload)
		if (movie != _lastMovie) {
			if (_lastMovie != nullptr)
				RestoreModWidgetsOnPreLoad(RE::UI::GetSingleton(), nullptr);
			_lastMovie           = movie;
			_settleFrames        = 0;
			_wasPreviewing       = false;
			_skyUiRescanCooldown = 0;
			_skyUiMissingScans   = 0;
			_baselines.clear();
			_baselineIsTrueHud.clear();
			_previewBackups.clear();
			_modWidgetTracks.clear();
			_skyUiSettle.clear();
			_skyUiSlots.clear();
		}

		if (_settleFrames < kBaselineSettleFrames) {
			++_settleFrames;
			return;
		}

		const bool menuOpen       = _menuOpen.load(std::memory_order_relaxed);
		const bool editMode       = _editMode.load(std::memory_order_relaxed);
		const bool keepHudVisible = _keepHudVisible.load(std::memory_order_relaxed);
		const bool previewHidden  = _previewHidden.load(std::memory_order_relaxed);
		const bool hasOverrides   = _hasAnyOverride.load(std::memory_order_acquire);
		const bool pendingRestore = _hasPendingRestore.load(std::memory_order_acquire);
		const bool needSnapshot   = menuOpen || editMode;

		// Single-atomic idle fast-path: zero Scaleform work during gameplay when no overrides are active
		if (!needSnapshot && !hasOverrides && !pendingRestore && !_wasPreviewing && !_trueHudForcedVisible)
			return;

		// Refresh UI-thread override cache only when a mutation or restore occurred (zero locks/allocs in steady gameplay)
		std::vector<std::string> restoresCopy;
		const std::uint64_t      pubGen = _publishedGen.load(std::memory_order_acquire);
		if (pubGen != _uiOverrideGen || pendingRestore) {
			_skyUiRescanCooldown = 0;
			_skyUiMissingScans   = 0;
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

		// Query TrueHUD only when UI is active, TrueHUD was forced/previewed, or a TrueHUD-capable meter is overridden/restored
		const bool hasTrueHudWork = needSnapshot || _trueHudForcedVisible || _wasPreviewing ||
		                            _uiOverrides.contains("Health") || _uiOverrides.contains("Magica") || _uiOverrides.contains("Stamina") ||
		                            (!restoresCopy.empty() && (std::ranges::find(restoresCopy, std::string_view("Health")) != restoresCopy.end() ||
		                                                          std::ranges::find(restoresCopy, std::string_view("Magica")) != restoresCopy.end() ||
		                                                          std::ranges::find(restoresCopy, std::string_view("Stamina")) != restoresCopy.end()));

		auto*             ui           = RE::UI::GetSingleton();
		RE::GFxMovieView* trueHudMovie = nullptr;
		RE::GFxValue      trueHudRoot;
		RE::GRectF        thVis{ 0.0f, 0.0f, 1280.0f, 720.0f };
		float             thVisW         = 1280.0f;
		float             thVisH         = 720.0f;
		bool              trueHudPwReady = false;
		if (ui && hasTrueHudWork) {
			if (auto* thMov = GetTrueHudMovie(ui)) {
				trueHudMovie = thMov;
				if (trueHudMovie != _lastTrueHudMovie) {
					_lastTrueHudMovie = trueHudMovie;
					for (auto it = _baselines.begin(); it != _baselines.end();) {
						const auto thIt = _baselineIsTrueHud.find(it->first);
						if (thIt != _baselineIsTrueHud.end() && thIt->second) {
							_baselineIsTrueHud.erase(thIt);
							_previewBackups.erase(it->first);
							it = _baselines.erase(it);
						} else {
							++it;
						}
					}
				}

				const bool wantTrueHudShown = (editMode || (menuOpen && keepHudVisible)) && !AnyBlockingGameMenuOpen(ui);
				if (wantTrueHudShown) {
					if (!_trueHudForcedVisible || !trueHudMovie->GetVisible()) {
						trueHudMovie->SetVisible(true);
						RE::GFxValue modeArg(2.0);
						trueHudMovie->Invoke("_root.TrueHUD.SetVisibilityMode", nullptr, &modeArg, 1);
						_trueHudForcedVisible = true;
					}
				} else if (_trueHudForcedVisible) {
					_trueHudForcedVisible = false;
					bool keepVisible      = AnyTrueHudPartialMenuOpen(ui);
					if (!keepVisible) {
						if (const auto* cm = RE::ControlMap::GetSingleton()) {
							const auto& stack = cm->GetRuntimeData().contextPriorityStack;
							if (!stack.empty()) {
								const auto top = stack.back();
								keepVisible    = (top == RE::UserEvents::INPUT_CONTEXT_ID::kGameplay ||
                                               top == RE::UserEvents::INPUT_CONTEXT_ID::kFavorites ||
                                               top == RE::UserEvents::INPUT_CONTEXT_ID::kConsole);
							}
						}
					}
					if (!keepVisible)
						trueHudMovie->SetVisible(false);
				}

				trueHudPwReady = IsTrueHudPlayerWidgetReady(trueHudMovie);
				if (needSnapshot) {
					if (trueHudMovie->GetVariable(&trueHudRoot, "_root") && trueHudRoot.IsDisplayObject()) {
						thVis  = trueHudMovie->GetVisibleFrameRect();
						thVisW = thVis.Width();
						thVisH = thVis.Height();
						if (thVisW < 1.0f || thVisH < 1.0f) {
							thVis.SetRect(0.0f, 0.0f, 1280.0f, 720.0f);
							thVisW = 1280.0f;
							thVisH = 720.0f;
						}
					} else {
						trueHudMovie   = nullptr;
						trueHudPwReady = false;
					}
				}
			} else {
				_lastTrueHudMovie     = nullptr;
				_trueHudForcedVisible = false;
			}
		}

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

			// Automatically switch Health/Magicka/Stamina to TrueHUD PlayerWidget when TrueHUD hides the vanilla meter
			bool              useTrueHud  = false;
			RE::GFxMovieView* activeMovie = movie;
			RE::GFxValue*     activeRoot  = &rootVal;
			RE::GRectF        activeVis   = vis;
			float             activeVisW  = visW;
			float             activeVisH  = visH;
			const char*       activeParent = def.parentPath;
			const char*       activeBounds = def.boundsPath;
			const char*       activeBoundsFb = def.boundsFallbackPath;

			RE::GFxValue clip;
			if (def.trueHudPath && trueHudMovie) {
				bool vanillaHidden = false;
				if (def.boundsPath) {
					RE::GFxValue              vMeter;
					RE::GFxValue::DisplayInfo vInfo;
					if (movie->GetVariable(&vMeter, def.boundsPath) && vMeter.IsDisplayObject() && vMeter.GetDisplayInfo(&vInfo))
						vanillaHidden = !vInfo.GetVisible();
				}
				if (vanillaHidden) {
					// Wait until TrueHUD_PlayerWidget finishes deferred init() and first updateData() before capturing/mutating
					if (!trueHudPwReady)
						continue;
					RE::GFxValue thClip;
					if (ResolveClip(trueHudMovie, def.trueHudPath, nullptr, thClip)) {
						useTrueHud     = true;
						clip           = thClip;
						activeMovie    = trueHudMovie;
						activeRoot     = &trueHudRoot;
						activeVis      = thVis;
						activeVisW     = thVisW;
						activeVisH     = thVisH;
						activeParent   = def.trueHudParentPath;
						activeBounds   = def.trueHudBoundsPath;
						activeBoundsFb = def.trueHudBoundsFallbackPath;
					}
				}
			}

			if (!useTrueHud && !ResolveClip(movie, def.path, def.fallbackPath, clip))
				continue;

			RE::GFxValue::DisplayInfo liveInfo;
			if (!clip.GetDisplayInfo(&liveInfo))
				continue;

			// Restore only fields we actually modified on the prior clip before switching baseline between HUDMenu and TrueHUD
			auto& base = _baselines[def.id];
			if (base.captured && _baselineIsTrueHud[def.id] != useTrueHud) {
				const auto pIt     = _previewBackups.find(def.id);
				const bool hasPrev = (pIt != _previewBackups.end() && pIt->second.saved);
				if (hasOv || hasPrev) {
					const bool        prevWasTh = _baselineIsTrueHud[def.id];
					RE::GFxMovieView* prevMovie = prevWasTh ? trueHudMovie : movie;
					RE::GFxValue      prevClip;
					const bool        prevOk = prevMovie && (prevWasTh ? ResolveClip(prevMovie, def.trueHudPath, nullptr, prevClip) :
					                                                     ResolveClip(prevMovie, def.path, def.fallbackPath, prevClip));
					if (prevOk) {
						RE::GFxValue::DisplayInfo revert;
						bool                      anyRevert = false;
						if (hasOv && ovIt->second.hasPos) {
							revert.SetPosition(base.x, base.y);
							anyRevert = true;
						}
						if (hasOv && ovIt->second.hasScale) {
							revert.SetScale(base.xScale, base.yScale);
							anyRevert = true;
						}
						if (hasOv && ovIt->second.hasRotation) {
							revert.SetRotation(base.rotation);
							anyRevert = true;
						}
						if (hasOv && (ovIt->second.hasOpacity || ovIt->second.visMode != VisibilityMode::kDefault)) {
							revert.SetVisible(base.visible);
							revert.SetAlpha(base.alpha);
							anyRevert = true;
						} else if (hasPrev) {
							revert.SetVisible(pIt->second.visible);
							revert.SetAlpha(pIt->second.alpha);
							anyRevert = true;
						}
						if (anyRevert)
							prevClip.SetDisplayInfo(revert);
					}
				}
				base = {};
				_previewBackups.erase(def.id);
			}
			if (!base.captured) {
				base.captured              = true;
				base.x                     = liveInfo.GetX();
				base.y                     = liveInfo.GetY();
				base.xScale                = std::abs(liveInfo.GetXScale()) > 0.01 ? liveInfo.GetXScale() : 100.0;
				base.yScale                = std::abs(liveInfo.GetYScale()) > 0.01 ? liveInfo.GetYScale() : 100.0;
				base.rotation              = liveInfo.GetRotation();
				base.alpha                 = liveInfo.GetAlpha();
				base.visible               = liveInfo.GetVisible();
				_baselineIsTrueHud[def.id] = useTrueHud;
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

			// Restore pre-preview visibility when exiting Show Hidden mode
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

			const bool prePreviewVisible = liveInfo.GetVisible() && liveInfo.GetAlpha() > 1.0;

			// Temporarily reveal only genuinely faded/hidden elements while Show All is on (avoids sticking live dynamic bars at 100%)
			if (previewHidden) {
				const bool   hasUserOp   = ov.hasOpacity && ov.visMode != VisibilityMode::kAlwaysHidden;
				const double targetAlpha = hasUserOp ? std::max(ov.opacity * 100.0, 20.0) :
				                           (ov.visMode == VisibilityMode::kAlwaysHidden ? 35.0 : 85.0);
				const double triggerMin  = hasUserOp ? (targetAlpha - 0.5) : 65.0;
				if (!liveInfo.GetVisible() || liveInfo.GetAlpha() < triggerMin) {
					auto& backup = _previewBackups[def.id];
					if (!backup.saved) {
						backup.saved   = true;
						backup.visible = liveInfo.GetVisible();
						backup.alpha   = liveInfo.GetAlpha();
					}
					RE::GFxValue::DisplayInfo showInfo;
					showInfo.SetVisible(true);
					showInfo.SetAlpha(targetAlpha);
					clip.SetDisplayInfo(showInfo);
					clip.GetDisplayInfo(&liveInfo);
				}
			}

			// Publish live screen bounding box for HUD Studio overlay & magnetic snapping
			if (needSnapshot) {
				const auto stageToScreen = [&](float a_sx, float a_sy) -> ImVec2 {
					return { ((a_sx - activeVis.left) / activeVisW) * screenW, ((a_sy - activeVis.top) / activeVisH) * screenH };
				};

				BaseHudElementSnapshot snap;
				snap.id           = def.id;
				snap.label        = def.label;
				snap.category     = def.category;
				snap.parentId     = def.parentId ? def.parentId : "";
				snap.present      = true;
				snap.coreElement  = def.coreElement;
				snap.fromTrueHud  = useTrueHud;
				snap.stageX       = static_cast<float>(liveInfo.GetX());
				snap.stageY       = static_cast<float>(liveInfo.GetY());
				snap.baseX        = static_cast<float>(base.x);
				snap.baseY        = static_cast<float>(base.y);
				snap.baseScaleX   = static_cast<float>(base.xScale);
				snap.baseScaleY   = static_cast<float>(base.yScale);
				snap.baseRotation = static_cast<float>(base.rotation);
				snap.visLeft      = activeVis.left;
				snap.visTop       = activeVis.top;
				snap.visWidth     = activeVisW;
				snap.visHeight    = activeVisH;
				snap.state        = ov;

				// Read parent scale so screen-pixel drags map 1:1 into nested clips (e.g. TrueHUD playerWidget or CompassShoutMeterHolder)
				if (activeParent) {
					RE::GFxValue              parentClip;
					RE::GFxValue::DisplayInfo parentInfo;
					if (activeMovie->GetVariable(&parentClip, activeParent) && parentClip.IsDisplayObject() && parentClip.GetDisplayInfo(&parentInfo)) {
						const float px = static_cast<float>(std::abs(parentInfo.GetXScale()) / 100.0);
						const float py = static_cast<float>(std::abs(parentInfo.GetYScale()) / 100.0);
						if (px > 0.05f)
							snap.parentScaleX = px;
						if (py > 0.05f)
							snap.parentScaleY = py;
					}
				}

				// Use tight mask/frame child clip for bounds when available (fall back to visible alternate such as FrameMount or CompassFrame)
				RE::GFxValue boundsClip       = clip;
				bool         boundsSubVisible = true;
				if (activeBounds) {
					RE::GFxValue              sub;
					RE::GFxValue::DisplayInfo bInfo;
					bool                      picked = false;
					if (ResolveClip(activeMovie, activeBounds, nullptr, sub) && sub.GetDisplayInfo(&bInfo)) {
						boundsClip       = sub;
						boundsSubVisible = bInfo.GetVisible();
						picked           = boundsSubVisible;
					}
					if (!picked && activeBoundsFb) {
						RE::GFxValue              fb;
						RE::GFxValue::DisplayInfo fbInfo;
						if (ResolveClip(activeMovie, activeBoundsFb, nullptr, fb) && fb.GetDisplayInfo(&fbInfo)) {
							if (fbInfo.GetVisible() || !picked) {
								boundsClip       = fb;
								boundsSubVisible = fbInfo.GetVisible();
							}
						}
					}
				}

				RE::GFxValue bounds;
				bool         gotBounds = false;
				if (boundsClip.Invoke("getBounds", &bounds, activeRoot, 1) && bounds.IsObject()) {
					RE::GFxValue vXMin, vXMax, vYMin, vYMax;
					if (bounds.GetMember("xMin", &vXMin) && bounds.GetMember("xMax", &vXMax) &&
						bounds.GetMember("yMin", &vYMin) && bounds.GetMember("yMax", &vYMax) &&
						vXMin.IsNumber() && vXMax.IsNumber() && vYMin.IsNumber() && vYMax.IsNumber()) {
						const float xMin = static_cast<float>(vXMin.GetNumber());
						const float xMax = static_cast<float>(vXMax.GetNumber());
						const float yMin = static_cast<float>(vYMin.GetNumber());
						const float yMax = static_cast<float>(vYMax.GetNumber());
						const float bw   = xMax - xMin;
						const float bh   = yMax - yMin;
						if (std::isfinite(xMin) && std::isfinite(xMax) && std::isfinite(yMin) && std::isfinite(yMax) &&
							bw > 2.0f && bh > 2.0f && bw < activeVisW * 1.1f && bh < activeVisH * 1.1f) {
							snap.screenMin     = stageToScreen(xMin, yMin);
							snap.screenMax     = stageToScreen(xMax, yMax);
							snap.hasLiveBounds = true;
							gotBounds          = true;
						}
					}
				}

				snap.activelyVisible = def.coreElement && prePreviewVisible && boundsSubVisible && snap.hasLiveBounds;

				if (!gotBounds) {
					// Fallback box around the clip's anchor for empty/transient clips (Subtitles, Notifications, etc.)
					float anchorStageX = snap.stageX;
					float anchorStageY = snap.stageY;
					if (activeParent && std::string_view(activeParent) != "_root.HUDMovieBaseInstance") {
						RE::GFxValue              parentClip;
						RE::GFxValue::DisplayInfo parentInfo;
						if (activeMovie->GetVariable(&parentClip, activeParent) && parentClip.IsDisplayObject() && parentClip.GetDisplayInfo(&parentInfo)) {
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

		// Discover and process third-party Scaleform HUD overlay menus (e.g. Tears of Kyne) and SkyUI WidgetContainer widgets
		bool hasModRestore = false;
		for (const auto& rId : restoresCopy) {
			if (IsModWidgetId(rId)) {
				hasModRestore = true;
				break;
			}
		}
		if (needSnapshot || _hasModWidgetOverride.load(std::memory_order_acquire) || hasModRestore || _wasPreviewing) {
			const bool flickHidHud = menuOpen && !editMode && !keepHudVisible;
			ProcessModWidgets(ui, movie, rootVal, vis, visW, visH, screenW, screenH, needSnapshot, previewHidden, leavingPreview, flickHidHud, restoresCopy, nextSnapshots);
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
