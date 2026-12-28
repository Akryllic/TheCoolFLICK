#include "HUD/ScaleformHUD.h"

namespace
{
	constexpr int kModWidgetSettleFrames = 5;
	constexpr int kMaxModWidgetInitWait  = 120;

	bool IsAtDefaultStageOrigin(const RE::GFxValue::DisplayInfo& a_info)
	{
		return std::abs(a_info.GetX()) <= 0.5 &&
		       std::abs(a_info.GetY()) <= 0.5 &&
		       std::abs(a_info.GetXScale() - 100.0) <= 0.5 &&
		       std::abs(a_info.GetYScale() - 100.0) <= 0.5;
	}

	bool IsBuiltInMenuName(std::string_view a_name)
	{
		static const Set<std::string_view> kBuiltIn{
			"HUD Menu", "TrueHUD", "Cursor Menu", "Fader Menu", "Loading Menu",
			"Console", "Main Menu", "Mist Menu", "Top Menu", "Overlay Menu",
			"Overlay Interaction Menu", "TweenMenu", "FavoritesMenu", "Dialogue Menu",
			"BarterMenu", "Book Menu", "ContainerMenu", "Crafting Menu", "GiftMenu",
			"InventoryMenu", "Journal Menu", "LevelUp Menu", "Lockpicking Menu",
			"MagicMenu", "MapMenu", "MessageBoxMenu", "RaceSex Menu", "Sleep/Wait Menu",
			"StatsMenu", "Training Menu", "Tutorial Menu", "TitleSequence Menu",
			"Credits Menu", "Kinect Menu", "Mod Manager Menu", "SafeZoneMenu",
			"Creation Club Menu", "Marketplace Menu", "CustomMenu",
			"Console Native UI Menu", "Debug Text Menu"
		};
		return kBuiltIn.contains(a_name);
	}

	bool IsHudOverlayMenu(const RE::IMenu* a_menu)
	{
		if (!a_menu || !a_menu->OnStack() || !a_menu->uiMovie)
			return false;
		return !a_menu->PausesGame() && !a_menu->UsesCursor() && !a_menu->UsesMenuContext() &&
		       !a_menu->FreezeFrameBackground() && !a_menu->UsesBlurredBackground() && !a_menu->Modal();
	}

	// Interns menu names once on the UI thread (intentionally leaked to avoid BSStringPool teardown order issues).
	const RE::BSFixedString& GetInternedMenuName(std::string_view a_name)
	{
		static auto* s_cache = new StringMap<RE::BSFixedString>();
		if (auto it = s_cache->find(a_name); it != s_cache->end())
			return it->second;
		auto [it, _] = s_cache->emplace(std::string(a_name), RE::BSFixedString(a_name));
		return it->second;
	}

	// Returns true while a game menu or hidden HUD state should suppress VisibilityMode::kAlwaysVisible.
	bool ShouldSuppressForceVisible(RE::UI* a_ui, RE::GFxMovieView* a_hudMovie, bool a_needSnapshot, bool a_flickHidHud)
	{
		if (a_flickHidHud || !a_ui)
			return true;
		if (!a_needSnapshot && a_hudMovie && !a_hudMovie->GetVisible())
			return true;
		for (const auto& m : a_ui->menuStack) {
			if (m && m->PausesGame())
				return true;
		}
		// Pre-interned menu names avoid per-frame BSStringPool lookups inside UI::IsMenuOpen(string_view)
		static const auto* kSuppressMenus = new std::array<RE::BSFixedString, 22>{
			RE::BSFixedString(RE::BarterMenu::MENU_NAME),
			RE::BSFixedString(RE::BookMenu::MENU_NAME),
			RE::BSFixedString(RE::Console::MENU_NAME),
			RE::BSFixedString(RE::ContainerMenu::MENU_NAME),
			RE::BSFixedString(RE::CraftingMenu::MENU_NAME),
			RE::BSFixedString(RE::DialogueMenu::MENU_NAME),
			RE::BSFixedString(RE::FavoritesMenu::MENU_NAME),
			RE::BSFixedString(RE::GiftMenu::MENU_NAME),
			RE::BSFixedString(RE::InventoryMenu::MENU_NAME),
			RE::BSFixedString(RE::JournalMenu::MENU_NAME),
			RE::BSFixedString(RE::LoadingMenu::MENU_NAME),
			RE::BSFixedString(RE::LockpickingMenu::MENU_NAME),
			RE::BSFixedString(RE::MagicMenu::MENU_NAME),
			RE::BSFixedString(RE::MainMenu::MENU_NAME),
			RE::BSFixedString(RE::MapMenu::MENU_NAME),
			RE::BSFixedString(RE::MessageBoxMenu::MENU_NAME),
			RE::BSFixedString(RE::RaceSexMenu::MENU_NAME),
			RE::BSFixedString(RE::SleepWaitMenu::MENU_NAME),
			RE::BSFixedString(RE::StatsMenu::MENU_NAME),
			RE::BSFixedString(RE::TrainingMenu::MENU_NAME),
			RE::BSFixedString(RE::TutorialMenu::MENU_NAME),
			RE::BSFixedString(RE::TweenMenu::MENU_NAME)
		};
		for (const auto& name : *kSuppressMenus) {
			const auto it = a_ui->menuMap.find(name);
			if (it != a_ui->menuMap.end() && it->second.menu && it->second.menu->OnStack())
				return true;
		}
		return false;
	}

	// Builds "Menu:<name>" into a stack buffer to avoid per-frame heap allocations during discovery.
	std::string_view BuildMenuIdView(std::string_view a_menuName, char (&a_buf)[128])
	{
		if (a_menuName.empty() || a_menuName.size() > 96)
			return {};
		std::memcpy(a_buf, "Menu:", 5);
		std::memcpy(a_buf + 5, a_menuName.data(), a_menuName.size());
		return { a_buf, 5 + a_menuName.size() };
	}

	void ComputeVisRect(RE::GFxMovieView* a_movie, RE::GRectF& a_outVis, float& a_outW, float& a_outH)
	{
		a_outVis = a_movie->GetVisibleFrameRect();
		a_outW   = a_outVis.Width();
		a_outH   = a_outVis.Height();
		if (a_outW < 1.0f || a_outH < 1.0f) {
			a_outVis.SetRect(0.0f, 0.0f, 1280.0f, 720.0f);
			a_outW = 1280.0f;
			a_outH = 720.0f;
		}
	}
}

namespace HUD
{
	std::string ScaleformHUD::FormatModWidgetLabel(std::string_view a_raw)
	{
		if (a_raw == "TearsWidgetMenu")
			return "Thirst Widget";
		if (a_raw == "TearsColdWidgetMenu")
			return "Cold Widget";
		if (a_raw == "TearsHungerWidgetMenu")
			return "Hunger Widget";
		if (a_raw == "TearsExhaustionWidgetMenu")
			return "Exhaustion Widget";
		if (a_raw == "wa_bathstatus")
			return "Bathing Widget";
		if (a_raw == "activeeffects")
			return "Active Effects";

		std::string_view s = a_raw;
		if (s.size() > 4 && s.ends_with("Menu"))
			s.remove_suffix(4);

		std::string out;
		out.reserve(s.size() + 6);
		bool prevLower = false;
		bool prevSpace = true;
		for (char c : s) {
			if (c == '_' || c == '-') {
				if (!prevSpace) {
					out.push_back(' ');
					prevSpace = true;
				}
				prevLower = false;
				continue;
			}
			const bool isUpper = std::isupper(static_cast<unsigned char>(c)) != 0;
			const bool isLower = std::islower(static_cast<unsigned char>(c)) != 0;
			if (isUpper && prevLower && !prevSpace)
				out.push_back(' ');
			out.push_back(prevSpace ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c);
			prevLower = isLower;
			prevSpace = false;
		}
		return out.empty() ? std::string(a_raw) : out;
	}

	bool ScaleformHUD::IsModClipInitialized(const RE::GFxValue::DisplayInfo& a_info, bool a_parentVisible)
	{
		(void)a_parentVisible;
		// Flash clips start visible at (0, 0, 100%, 100%) before mod scripts apply real position and scale
		return !IsAtDefaultStageOrigin(a_info);
	}

	bool ScaleformHUD::HasRestoreId(const std::vector<std::string>& a_restores, std::string_view a_id)
	{
		for (const auto& r : a_restores) {
			if (r == a_id)
				return true;
		}
		return false;
	}

	void ScaleformHUD::RevertModClipToBaseline(const std::string& a_id, RE::GFxValue& a_clip, RE::GFxValue* a_holder, const Baseline& a_base)
	{
		const auto ovIt    = _uiOverrides.find(a_id);
		const bool hasOv   = (ovIt != _uiOverrides.end());
		const auto pIt     = _previewBackups.find(a_id);
		const bool hasPrev = (pIt != _previewBackups.end() && pIt->second.saved);
		const bool hasHold = (pIt != _previewBackups.end() && pIt->second.hasHolderBackup);
		if (!hasOv && !hasPrev && !hasHold && !a_base.visModified && !a_base.alphaModified && !a_base.holderVisModified)
			return;

		RE::GFxValue::DisplayInfo info;
		bool                      any = false;
		if (hasOv && ovIt->second.hasPos) {
			info.SetPosition(a_base.x, a_base.y);
			any = true;
		}
		if (hasOv && ovIt->second.hasScale) {
			info.SetScale(a_base.xScale, a_base.yScale);
			any = true;
		}
		if (hasOv && ovIt->second.hasRotation) {
			info.SetRotation(a_base.rotation);
			any = true;
		}
		if (a_base.visModified) {
			info.SetVisible(a_base.visible);
			info.SetAlpha(a_base.alpha);
			any = true;
		} else {
			if (hasPrev) {
				info.SetVisible(pIt->second.visible);
				info.SetAlpha(pIt->second.alpha);
				any = true;
			}
			if (a_base.alphaModified && (!hasPrev || pIt->second.visible)) {
				info.SetAlpha(a_base.alpha);
				any = true;
			}
		}
		if (any)
			a_clip.SetDisplayInfo(info);

		if (a_holder && (a_base.holderVisModified || hasHold)) {
			RE::GFxValue::DisplayInfo hInfo;
			hInfo.SetVisible(a_base.holderVisModified ? a_base.holderVisible : pIt->second.holderVisible);
			a_holder->SetDisplayInfo(hInfo);
		}
	}

	// Restores modified or previewed third-party Scaleform widget clips to baselines before clearing state on save load.
	void ScaleformHUD::RestoreModWidgetsOnPreLoad(RE::UI* a_ui, RE::GFxMovieView* a_hudMovie)
	{
		if (a_ui) {
			for (const auto& [id, base] : _baselines) {
				if (!base.captured || !id.starts_with("Menu:"))
					continue;
				const auto trkIt = _modWidgetTracks.find(id);
				if (trkIt == _modWidgetTracks.end() || !trkIt->second.movie)
					continue;
				const auto it = a_ui->menuMap.find(GetInternedMenuName(std::string_view(id).substr(5)));
				if (it != a_ui->menuMap.end() && it->second.menu && it->second.menu->OnStack() &&
					it->second.menu->uiMovie && it->second.menu->uiMovie.get() == trkIt->second.movie) {
					RE::GFxValue clip;
					if (it->second.menu->uiMovie->GetVariable(&clip, "_root.widget") && clip.IsDisplayObject())
						RevertModClipToBaseline(id, clip, nullptr, base);
				}
			}
		}
		RestoreSkyUiWidgetsOnPreLoad(a_hudMovie);
	}

	// Applies user overrides, restore, Show All preview, and bounds snapshotting to one resolved mod widget clip.
	void ScaleformHUD::ProcessModWidgetClip(std::string_view a_id, std::string_view a_label,
		RE::GFxValue& a_root, const RE::GRectF& a_vis, float a_visW, float a_visH,
		float a_screenW, float a_screenH, float a_parentScaleX, float a_parentScaleY,
		RE::GFxValue& a_clip, RE::GFxValue::DisplayInfo& a_liveInfo,
		RE::GFxValue* a_holderClip, bool a_parentVisible, bool a_suppressForceVisible, bool a_flickHidHud,
		bool a_walkAll, bool a_needSnapshot, bool a_previewHidden, bool a_leavingPreview,
		const std::vector<std::string>& a_restores, std::vector<BaseHudElementSnapshot>& a_outSnapshots)
	{
		const auto ovIt       = _uiOverrides.find(a_id);
		const bool hasOv      = (ovIt != _uiOverrides.end());
		const bool hasRestore = !a_restores.empty() && HasRestoreId(a_restores, a_id);
		if (!a_walkAll && !hasOv && !hasRestore)
			return;

		auto baseIt = _baselines.find(a_id);
		if (baseIt == _baselines.end())
			baseIt = _baselines.emplace(std::string(a_id), Baseline{}).first;
		auto& base = baseIt->second;

		bool holderLiveVis = a_parentVisible;
		if (a_holderClip) {
			RE::GFxValue::DisplayInfo hInfo;
			if (a_holderClip->GetDisplayInfo(&hInfo))
				holderLiveVis = hInfo.GetVisible();
		}

		const auto prevIt        = _previewBackups.find(a_id);
		const bool hasSavedPrev  = (prevIt != _previewBackups.end() && prevIt->second.saved);
		const bool hasHolderPrev = (prevIt != _previewBackups.end() && prevIt->second.hasHolderBackup);

		const BaseHudOverride ov = hasOv ? ovIt->second : BaseHudOverride{};

		if (!base.captured) {
			const bool atDefaultOrigin = IsAtDefaultStageOrigin(a_liveInfo);
			base.captured              = true;
			base.fromDefaultX          = atDefaultOrigin;
			base.fromDefaultY          = atDefaultOrigin;
			base.fromDefaultScaleX     = atDefaultOrigin;
			base.fromDefaultScaleY     = atDefaultOrigin;
			base.x                     = a_liveInfo.GetX();
			base.y                     = a_liveInfo.GetY();
			base.xScale                = std::abs(a_liveInfo.GetXScale()) > 0.01 ? a_liveInfo.GetXScale() : 100.0;
			base.yScale                = std::abs(a_liveInfo.GetYScale()) > 0.01 ? a_liveInfo.GetYScale() : 100.0;
			base.rotation              = a_liveInfo.GetRotation();
			base.visible               = a_liveInfo.GetVisible();
			base.alpha                 = (base.visible && a_liveInfo.GetAlpha() >= 25.0) ? a_liveInfo.GetAlpha() : 100.0;
			// Do not latch WorldMapMode's temporary holder hide as the natural SkyUI holder baseline
			base.holderVisible = a_flickHidHud ? true : holderLiveVis;
		} else {
			// Upgrade each default-origin axis independently if the owning mod finishes late post-load positioning or scaling across frames
			if (base.fromDefaultX) {
				const double lx = a_liveInfo.GetX();
				if (std::abs(lx) > 0.5 && (!base.hasLastAppliedPos || std::abs(lx - base.lastAppliedX) > 0.5)) {
					base.x            = lx;
					base.fromDefaultX = false;
				}
			}
			if (base.fromDefaultY) {
				const double ly = a_liveInfo.GetY();
				if (std::abs(ly) > 0.5 && (!base.hasLastAppliedPos || std::abs(ly - base.lastAppliedY) > 0.5)) {
					base.y            = ly;
					base.fromDefaultY = false;
				}
			}
			if (base.fromDefaultScaleX) {
				const double lsx = a_liveInfo.GetXScale();
				if (std::abs(lsx) > 0.01 && std::abs(lsx - 100.0) > 0.5 && (!base.hasLastAppliedScl || std::abs(lsx - base.lastAppliedScaleX) > 0.5)) {
					base.xScale            = lsx;
					base.fromDefaultScaleX = false;
				}
			}
			if (base.fromDefaultScaleY) {
				const double lsy = a_liveInfo.GetYScale();
				if (std::abs(lsy) > 0.01 && std::abs(lsy - 100.0) > 0.5 && (!base.hasLastAppliedScl || std::abs(lsy - base.lastAppliedScaleY) > 0.5)) {
					base.yScale            = lsy;
					base.fromDefaultScaleY = false;
				}
			}
			// Refresh unmodified baseline fields from live state so external MCM/F10 edits and auto-hide transitions stay in sync
			if (!ov.hasPos && !hasRestore) {
				base.x = a_liveInfo.GetX();
				base.y = a_liveInfo.GetY();
			}
			if (!ov.hasScale && !hasRestore) {
				if (std::abs(a_liveInfo.GetXScale()) > 0.01)
					base.xScale = a_liveInfo.GetXScale();
				if (std::abs(a_liveInfo.GetYScale()) > 0.01)
					base.yScale = a_liveInfo.GetYScale();
			}
			if (!ov.hasRotation && !hasRestore) {
				base.rotation = a_liveInfo.GetRotation();
			}
			if (!base.visModified && !hasSavedPrev && !a_flickHidHud && !a_suppressForceVisible) {
				base.visible = a_liveInfo.GetVisible();
				if (!base.alphaModified && base.visible && a_liveInfo.GetAlpha() >= 25.0)
					base.alpha = a_liveInfo.GetAlpha();
			}
			if (a_holderClip && !base.holderVisModified && !hasHolderPrev && !a_flickHidHud && !a_suppressForceVisible) {
				base.holderVisible = holderLiveVis;
			}
		}

		if (hasRestore) {
			RE::GFxValue::DisplayInfo restoreInfo;
			bool                      anyRestore        = false;
			bool                      restoredVis       = false;
			bool                      restoredHolderVis = false;
			bool                      dropVisiblePrev   = false;
			if (!ov.hasPos) {
				restoreInfo.SetPosition(base.x, base.y);
				base.hasLastAppliedPos = false;
				anyRestore             = true;
			}
			if (!ov.hasScale) {
				restoreInfo.SetScale(base.xScale, base.yScale);
				base.hasLastAppliedScl = false;
				anyRestore             = true;
			}
			if (!ov.hasRotation) {
				restoreInfo.SetRotation(base.rotation);
				anyRestore = true;
			}
			if (ov.visMode == VisibilityMode::kDefault) {
				if (base.visModified) {
					restoreInfo.SetVisible(base.visible);
					restoreInfo.SetAlpha(ov.hasOpacity ? std::min(base.alpha, ov.opacity * 100.0) : base.alpha);
					base.visModified = false;
					restoredVis      = true;
					anyRestore       = true;
				} else if (base.alphaModified && !ov.hasOpacity) {
					if (!a_previewHidden || !hasSavedPrev || prevIt->second.visible) {
						restoreInfo.SetAlpha(base.alpha);
						anyRestore      = true;
						dropVisiblePrev = hasSavedPrev && prevIt->second.visible;
					} else if (prevIt->second.alpha < base.alpha) {
						prevIt->second.alpha = base.alpha;
					}
				}
				if (!ov.hasOpacity)
					base.alphaModified = false;
				if (a_holderClip && base.holderVisModified) {
					RE::GFxValue::DisplayInfo hRestore;
					hRestore.SetVisible(base.holderVisible);
					a_holderClip->SetDisplayInfo(hRestore);
					holderLiveVis          = base.holderVisible;
					base.holderVisModified = false;
					restoredHolderVis      = true;
				}
			}
			base.lastAppliedAlpha = -1.0;
			// Only drop Show All backups when restore actually rewrote visibility or restored a visible clip's low opacity
			if (auto pIt = _previewBackups.find(a_id); pIt != _previewBackups.end()) {
				if (restoredVis || dropVisiblePrev)
					pIt->second.saved = false;
				if (restoredHolderVis)
					pIt->second.hasHolderBackup = false;
			}
			if (anyRestore) {
				a_clip.SetDisplayInfo(restoreInfo);
				a_clip.GetDisplayInfo(&a_liveInfo);
			}
		}

		if (a_leavingPreview) {
			if (auto pIt = _previewBackups.find(a_id); pIt != _previewBackups.end()) {
				if (pIt->second.saved) {
					if (ov.visMode == VisibilityMode::kDefault) {
						RE::GFxValue::DisplayInfo restorePrev;
						restorePrev.SetVisible(pIt->second.visible);
						restorePrev.SetAlpha(pIt->second.alpha);
						a_clip.SetDisplayInfo(restorePrev);
						a_clip.GetDisplayInfo(&a_liveInfo);
					}
					pIt->second.saved = false;
				}
				if (pIt->second.hasHolderBackup) {
					if (a_holderClip && ov.visMode == VisibilityMode::kDefault) {
						RE::GFxValue::DisplayInfo hPrev;
						hPrev.SetVisible(pIt->second.holderVisible);
						a_holderClip->SetDisplayInfo(hPrev);
						holderLiveVis = pIt->second.holderVisible;
					}
					pIt->second.hasHolderBackup = false;
				}
			}
		}

		if (ov.IsModified()) {
			RE::GFxValue::DisplayInfo apply;
			bool                      anyWrite = false;
			if (ov.hasPos) {
				const double tx = base.x + ov.offsetX;
				const double ty = base.y + ov.offsetY;
				base.hasLastAppliedPos = true;
				base.lastAppliedX      = tx;
				base.lastAppliedY      = ty;
				if (std::abs(a_liveInfo.GetX() - tx) > 0.01 || std::abs(a_liveInfo.GetY() - ty) > 0.01) {
					apply.SetPosition(tx, ty);
					anyWrite = true;
				}
			}
			if (ov.hasScale) {
				const double tsx = base.xScale * ov.scaleX;
				const double tsy = base.yScale * ov.scaleY;
				base.hasLastAppliedScl = true;
				base.lastAppliedScaleX = tsx;
				base.lastAppliedScaleY = tsy;
				if (std::abs(a_liveInfo.GetXScale() - tsx) > 0.01 || std::abs(a_liveInfo.GetYScale() - tsy) > 0.01) {
					apply.SetScale(tsx, tsy);
					anyWrite = true;
				}
			}
			if (ov.hasRotation) {
				const double trot = base.rotation + ov.rotation;
				if (std::abs(a_liveInfo.GetRotation() - trot) > 0.01) {
					apply.SetRotation(trot);
					anyWrite = true;
				}
			}
			if (ov.visMode == VisibilityMode::kAlwaysHidden && !a_previewHidden) {
				base.visModified   = true;
				base.alphaModified = true;
				if (a_liveInfo.GetVisible() || a_liveInfo.GetAlpha() > 0.05) {
					apply.SetVisible(false);
					apply.SetAlpha(0.0);
					anyWrite = true;
				}
				base.lastAppliedAlpha = -1.0;
			} else if (ov.visMode == VisibilityMode::kAlwaysVisible) {
				// Record ownership even when Show All already made the clip or holder visible so Reset and F9 always restore
				base.visModified   = true;
				base.alphaModified = true;
				if (a_holderClip)
					base.holderVisModified = true;

				if (!a_suppressForceVisible) {
					const double targetA = ov.hasOpacity ? (ov.opacity * 100.0) : 100.0;
					if (!a_liveInfo.GetVisible() || std::abs(a_liveInfo.GetAlpha() - targetA) > 0.05) {
						apply.SetVisible(true);
						apply.SetAlpha(targetA);
						anyWrite = true;
					}
					if (a_holderClip && !holderLiveVis) {
						RE::GFxValue::DisplayInfo hShow;
						hShow.SetVisible(true);
						a_holderClip->SetDisplayInfo(hShow);
						holderLiveVis = true;
					}
				} else {
					// Actively hide clips we forced visible so auto-hidden or HUD-mode widgets do not stamp over game menus
					if (a_liveInfo.GetVisible()) {
						apply.SetVisible(false);
						anyWrite = true;
					}
					if (a_holderClip && holderLiveVis) {
						RE::GFxValue::DisplayInfo hHide;
						hHide.SetVisible(false);
						a_holderClip->SetDisplayInfo(hHide);
						holderLiveVis = false;
					}
				}
				base.lastAppliedAlpha = -1.0;
			} else if (ov.hasOpacity) {
				const double cap  = ov.opacity * 100.0;
				const double curA = a_liveInfo.GetAlpha();
				if (curA > cap + 0.05) {
					apply.SetAlpha(cap);
					base.lastAppliedAlpha = cap;
					base.alphaModified    = true;
					anyWrite              = true;
				} else if (base.lastAppliedAlpha >= 0.0 && std::abs(curA - base.lastAppliedAlpha) < 0.75 && cap > base.lastAppliedAlpha + 0.05) {
					const double targetA = (base.alpha >= 25.0) ? std::min(cap, base.alpha) : cap;
					apply.SetAlpha(targetA);
					base.lastAppliedAlpha = targetA;
					base.alphaModified    = true;
					anyWrite              = true;
				} else if (base.lastAppliedAlpha >= 0.0 && curA < base.lastAppliedAlpha - 1.0) {
					base.lastAppliedAlpha = -1.0;
				}
			} else {
				base.lastAppliedAlpha = -1.0;
			}
			if (anyWrite) {
				a_clip.SetDisplayInfo(apply);
				if (a_needSnapshot || a_previewHidden)
					a_clip.GetDisplayInfo(&a_liveInfo);
			}
		}

		const bool effParentVis      = a_holderClip ? (a_parentVisible && holderLiveVis) : a_parentVisible;
		const bool prePreviewVisible = effParentVis && a_liveInfo.GetVisible() && a_liveInfo.GetAlpha() > 1.0;

		if (a_previewHidden) {
			if (a_holderClip && !holderLiveVis) {
				auto pIt = _previewBackups.find(a_id);
				if (pIt == _previewBackups.end())
					pIt = _previewBackups.emplace(std::string(a_id), PreviewBackup{}).first;
				if (!pIt->second.hasHolderBackup) {
					pIt->second.hasHolderBackup = true;
					pIt->second.holderVisible   = false;
				}
				RE::GFxValue::DisplayInfo hShow;
				hShow.SetVisible(true);
				a_holderClip->SetDisplayInfo(hShow);
				holderLiveVis = true;
			}

			const bool   hasUserOp   = ov.hasOpacity && ov.visMode != VisibilityMode::kAlwaysHidden;
			const double targetAlpha = hasUserOp ? std::max(ov.opacity * 100.0, 20.0) :
			                           (ov.visMode == VisibilityMode::kAlwaysHidden ? 35.0 : 85.0);
			const double triggerMin  = hasUserOp ? (targetAlpha - 0.5) : 65.0;
			if (!a_liveInfo.GetVisible() || a_liveInfo.GetAlpha() < triggerMin) {
				auto pIt = _previewBackups.find(a_id);
				if (pIt == _previewBackups.end())
					pIt = _previewBackups.emplace(std::string(a_id), PreviewBackup{}).first;
				auto& backup = pIt->second;
				if (!backup.saved) {
					backup.saved   = true;
					backup.visible = a_liveInfo.GetVisible();
					backup.alpha   = a_liveInfo.GetAlpha();
				}
				RE::GFxValue::DisplayInfo showInfo;
				showInfo.SetVisible(true);
				showInfo.SetAlpha(targetAlpha);
				a_clip.SetDisplayInfo(showInfo);
				a_clip.GetDisplayInfo(&a_liveInfo);
			}
		}

		if (!a_needSnapshot)
			return;

		BaseHudElementSnapshot snap;
		snap.id            = std::string(a_id);
		snap.label         = std::string(a_label);
		snap.category      = "Mod Widgets";
		snap.present       = true;
		snap.coreElement   = true;
		snap.fromModWidget = true;
		snap.stageX        = static_cast<float>(a_liveInfo.GetX());
		snap.stageY        = static_cast<float>(a_liveInfo.GetY());
		snap.baseX         = static_cast<float>(base.x);
		snap.baseY         = static_cast<float>(base.y);
		snap.baseScaleX    = static_cast<float>(base.xScale);
		snap.baseScaleY    = static_cast<float>(base.yScale);
		snap.baseRotation  = static_cast<float>(base.rotation);
		snap.parentScaleX  = a_parentScaleX;
		snap.parentScaleY  = a_parentScaleY;
		snap.visLeft       = a_vis.left;
		snap.visTop        = a_vis.top;
		snap.visWidth      = a_visW;
		snap.visHeight     = a_visH;
		snap.state         = ov;

		RE::GFxValue bounds;
		if (a_clip.Invoke("getBounds", &bounds, &a_root, 1) && bounds.IsObject()) {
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
					bw > 2.0f && bh > 2.0f && bw < a_visW * 0.9f && bh < a_visH * 0.9f) {
					snap.screenMin     = { ((xMin - a_vis.left) / a_visW) * a_screenW, ((yMin - a_vis.top) / a_visH) * a_screenH };
					snap.screenMax     = { ((xMax - a_vis.left) / a_visW) * a_screenW, ((yMax - a_vis.top) / a_visH) * a_screenH };
					snap.hasLiveBounds = true;
				}
			}
		}

		snap.activelyVisible = prePreviewVisible && snap.hasLiveBounds;
		if (!snap.hasLiveBounds) {
			const float sx = std::max(0.2f, static_cast<float>(std::abs(a_liveInfo.GetXScale()) / 100.0)) * a_parentScaleX;
			const float sy = std::max(0.2f, static_cast<float>(std::abs(a_liveInfo.GetYScale()) / 100.0)) * a_parentScaleY;
			const float hw = 24.0f * sx;
			const float hh = 24.0f * sy;
			snap.screenMin = { ((snap.stageX - hw - a_vis.left) / a_visW) * a_screenW, ((snap.stageY - hh - a_vis.top) / a_visH) * a_screenH };
			snap.screenMax = { ((snap.stageX + hw - a_vis.left) / a_visW) * a_screenW, ((snap.stageY + hh - a_vis.top) / a_visH) * a_screenH };
		}

		a_outSnapshots.push_back(std::move(snap));
	}

	// Discovers custom Scaleform HUD overlay menus on UI::menuMap and dispatches SkyUI WidgetContainer processing.
	void ScaleformHUD::ProcessModWidgets(RE::UI* a_ui, RE::GFxMovieView* a_hudMovie, RE::GFxValue& a_hudRoot,
		const RE::GRectF& a_hudVis, float a_hudVisW, float a_hudVisH, float a_screenW, float a_screenH,
		bool a_needSnapshot, bool a_previewHidden, bool a_leavingPreview, bool a_flickHidHud,
		const std::vector<std::string>& a_restores, std::vector<BaseHudElementSnapshot>& a_outSnapshots)
	{
		const bool walkAll = a_needSnapshot || a_previewHidden || a_leavingPreview;
		if (walkAll) {
			_skyUiRescanCooldown = 0;
			_skyUiMissingScans   = 0;
		}

		bool hasMenuWork      = false;
		bool hasSkyUiWork     = false;
		bool anyAlwaysVisible = false;
		for (const auto& [id, ov] : _uiOverrides) {
			if (!ov.IsModified())
				continue;
			if (id.starts_with("Menu:")) {
				hasMenuWork = true;
				if (ov.visMode == VisibilityMode::kAlwaysVisible)
					anyAlwaysVisible = true;
			} else if (id.starts_with("SkyUI:")) {
				hasSkyUiWork = true;
				if (ov.visMode == VisibilityMode::kAlwaysVisible)
					anyAlwaysVisible = true;
			}
		}
		if (!walkAll) {
			for (const auto& rId : a_restores) {
				if (rId.starts_with("Menu:"))
					hasMenuWork = true;
				else if (rId.starts_with("SkyUI:"))
					hasSkyUiWork = true;
			}
		}

		// Only probe blocking menus when at least one mod widget actually uses VisibilityMode::kAlwaysVisible
		const bool suppressForceVis = anyAlwaysVisible ? ShouldSuppressForceVisible(a_ui, a_hudMovie, a_needSnapshot, a_flickHidHud) : false;

		auto processMenuEntry = [&](std::string_view a_idView, std::string_view a_menuName, const RE::IMenu* a_menu) {
			if (!IsHudOverlayMenu(a_menu)) {
				if (auto trkIt = _modWidgetTracks.find(a_idView); trkIt != _modWidgetTracks.end()) {
					const std::string erasedId = trkIt->first;
					_modWidgetTracks.erase(trkIt);
					_baselines.erase(erasedId);
					_previewBackups.erase(erasedId);
				}
				return;
			}

			auto*        menuMovie = a_menu->uiMovie.get();
			RE::GFxValue clip;
			if (!menuMovie->GetVariable(&clip, "_root.widget") || !clip.IsDisplayObject())
				return;

			RE::GFxValue::DisplayInfo liveInfo;
			if (!clip.GetDisplayInfo(&liveInfo))
				return;

			RE::GFxValue rootVal;
			bool         parentVis = menuMovie->GetVisible();
			if (menuMovie->GetVariable(&rootVal, "_root") && rootVal.IsDisplayObject()) {
				RE::GFxValue::DisplayInfo rootInfo;
				if (rootVal.GetDisplayInfo(&rootInfo))
					parentVis = parentVis && rootInfo.GetVisible() && rootInfo.GetAlpha() > 1.0;
			} else if (a_needSnapshot) {
				return;
			}

			auto trkIt = _modWidgetTracks.find(a_idView);
			if (trkIt == _modWidgetTracks.end())
				trkIt = _modWidgetTracks.emplace(std::string(a_idView), ModWidgetTrack{}).first;
			auto& trk = trkIt->second;

			if (trk.movie != menuMovie) {
				trk.movie  = menuMovie;
				trk.settle = 0;
				trk.wait   = 0;
				_baselines.erase(trkIt->first);
				_previewBackups.erase(trkIt->first);
			}

			if (trk.settle < kModWidgetSettleFrames) {
				if (!IsModClipInitialized(liveInfo, parentVis) && trk.wait < kMaxModWidgetInitWait) {
					++trk.wait;
					return;
				}
				++trk.settle;
				return;
			}

			RE::GRectF vis{ 0.0f, 0.0f, 1280.0f, 720.0f };
			float      visW = 1280.0f;
			float      visH = 720.0f;
			if (a_needSnapshot)
				ComputeVisRect(menuMovie, vis, visW, visH);

			const std::string label = a_needSnapshot ? FormatModWidgetLabel(a_menuName) : std::string{};
			ProcessModWidgetClip(trkIt->first, label, rootVal, vis, visW, visH, a_screenW, a_screenH, 1.0f, 1.0f,
				clip, liveInfo, nullptr, parentVis, suppressForceVis, a_flickHidHud,
				walkAll, a_needSnapshot, a_previewHidden, a_leavingPreview, a_restores, a_outSnapshots);
		};

		if (a_ui && walkAll) {
			for (const auto& [menuNameFs, entry] : a_ui->menuMap) {
				const std::string_view menuName(menuNameFs.c_str());
				if (menuName.empty() || IsBuiltInMenuName(menuName))
					continue;
				char                   idBuf[128];
				const std::string_view idView = BuildMenuIdView(menuName, idBuf);
				if (idView.empty() || !IsModWidgetId(idView))
					continue;
				processMenuEntry(idView, menuName, entry.menu.get());
			}
		} else if (a_ui && hasMenuWork) {
			// Direct O(1) menuMap lookup for active overridden/restored Menu:* keys during steady gameplay
			auto lookupMenuKey = [&](const std::string& a_id) {
				const std::string_view menuName = std::string_view(a_id).substr(5);
				if (menuName.empty() || IsBuiltInMenuName(menuName))
					return;
				const auto it = a_ui->menuMap.find(GetInternedMenuName(menuName));
				processMenuEntry(a_id, menuName, (it != a_ui->menuMap.end()) ? it->second.menu.get() : nullptr);
			};

			for (const auto& [id, ov] : _uiOverrides) {
				if (ov.IsModified() && id.starts_with("Menu:"))
					lookupMenuKey(id);
			}
			for (const auto& rId : a_restores) {
				if (!rId.starts_with("Menu:"))
					continue;
				const auto ovIt = _uiOverrides.find(rId);
				if (ovIt != _uiOverrides.end() && ovIt->second.IsModified())
					continue;
				lookupMenuKey(rId);
			}
		}

		if (a_hudMovie && (walkAll || hasSkyUiWork)) {
			ProcessSkyUiWidgets(a_hudMovie, a_hudRoot, a_hudVis, a_hudVisW, a_hudVisH, a_screenW, a_screenH,
				walkAll, a_needSnapshot, a_previewHidden, a_leavingPreview, suppressForceVis, a_flickHidHud, a_restores, a_outSnapshots);
		}
	}
}
