#include "HUD/ScaleformHUD.h"

namespace
{
	constexpr int kSkyUiSettleFrames = 5;
	constexpr int kMaxSkyUiInitWait  = 60;

	std::string ExtractSwfStem(std::string_view a_url)
	{
		const std::size_t slash = a_url.find_last_of("/\\");
		std::string_view  file  = (slash != std::string_view::npos) ? a_url.substr(slash + 1) : a_url;
		const std::size_t dot   = file.rfind('.');
		if (dot != std::string_view::npos)
			file = file.substr(0, dot);

		std::string out;
		out.reserve(file.size());
		for (char c : file) {
			if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')
				out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
		}
		return out;
	}

	// Compares an AS2 _url stem against an expected lowercase stem without allocating.
	bool UrlMatchesStem(std::string_view a_url, std::string_view a_expectedStem)
	{
		if (a_expectedStem.empty())
			return false;
		const std::size_t slash = a_url.find_last_of("/\\");
		std::string_view  file  = (slash != std::string_view::npos) ? a_url.substr(slash + 1) : a_url;
		const std::size_t dot   = file.rfind('.');
		if (dot != std::string_view::npos)
			file = file.substr(0, dot);

		std::size_t idx = 0;
		for (char c : file) {
			if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-')
				continue;
			if (idx >= a_expectedStem.size())
				return false;
			if (static_cast<char>(std::tolower(static_cast<unsigned char>(c))) != a_expectedStem[idx])
				return false;
			++idx;
		}
		return idx == a_expectedStem.size();
	}

	bool VerifySkyUiClipStem(const RE::GFxValue& a_clip, const RE::GFxValue* a_holder, std::string_view a_expectedStem)
	{
		RE::GFxValue urlVal;
		if (a_clip.GetMember("_url", &urlVal) && urlVal.IsString() && urlVal.GetString()[0] != '\0')
			return UrlMatchesStem(urlVal.GetString(), a_expectedStem);
		if (a_holder && a_holder->GetMember("_url", &urlVal) && urlVal.IsString() && urlVal.GetString()[0] != '\0')
			return UrlMatchesStem(urlVal.GetString(), a_expectedStem);
		return false;
	}
}

namespace HUD
{
	// Restores verified SkyUI WidgetContainer clips and holders to baselines before clearing state on save load.
	void ScaleformHUD::RestoreSkyUiWidgetsOnPreLoad(RE::GFxMovieView* a_hudMovie)
	{
		if (!a_hudMovie)
			return;
		for (const auto& [id, base] : _baselines) {
			if (!base.captured || !id.starts_with("SkyUI:"))
				continue;
			const auto slotIt = _skyUiSlots.find(id);
			if (slotIt == _skyUiSlots.end())
				continue;
			RE::GFxValue clip;
			RE::GFxValue holder;
			const bool   hasHolder = a_hudMovie->GetVariable(&holder, slotIt->second.holderPath.c_str()) && holder.IsDisplayObject();
			if (a_hudMovie->GetVariable(&clip, slotIt->second.widgetPath.c_str()) && clip.IsDisplayObject() &&
				(!slotIt->second.verifyUrl || VerifySkyUiClipStem(clip, hasHolder ? &holder : nullptr, slotIt->second.expectedStem))) {
				RevertModClipToBaseline(id, clip, hasHolder ? &holder : nullptr, base);
			}
		}
	}

	// Discovers, verifies by _url stem, and transforms SkyUI WidgetContainer widgets inside HUDMenu.
	void ScaleformHUD::ProcessSkyUiWidgets(RE::GFxMovieView* a_hudMovie, RE::GFxValue& a_hudRoot,
		const RE::GRectF& a_hudVis, float a_hudVisW, float a_hudVisH, float a_screenW, float a_screenH,
		bool a_walkAll, bool a_needSnapshot, bool a_previewHidden, bool a_leavingPreview, bool a_suppressForceVisible, bool a_flickHidHud,
		const std::vector<std::string>& a_restores, std::vector<BaseHudElementSnapshot>& a_outSnapshots)
	{
		auto hasUncachedSkyUiKey = [&]() -> bool {
			for (const auto& [id, ov] : _uiOverrides) {
				if (ov.IsModified() && id.starts_with("SkyUI:") && !_skyUiSlots.contains(id))
					return true;
			}
			for (const auto& rId : a_restores) {
				if (rId.starts_with("SkyUI:") && !_skyUiSlots.contains(rId))
					return true;
			}
			return false;
		};

		// Steady gameplay fast path: always process every cached SkyUI override/restore independently of absent siblings
		bool anyMissing = false;
		if (!a_walkAll) {
			auto tryFastKey = [&](const std::string& a_id) -> bool {
				const auto slotIt = _skyUiSlots.find(a_id);
				if (slotIt == _skyUiSlots.end())
					return false;

				RE::GFxValue              clip;
				RE::GFxValue::DisplayInfo liveInfo;
				const bool                clipOk = a_hudMovie->GetVariable(&clip, slotIt->second.widgetPath.c_str()) &&
				                    clip.IsDisplayObject() && clip.GetDisplayInfo(&liveInfo);

				RE::GFxValue holder;
				bool         hasHolder    = false;
				auto         ensureHolder = [&]() -> RE::GFxValue* {
                    if (!hasHolder)
                        hasHolder = a_hudMovie->GetVariable(&holder, slotIt->second.holderPath.c_str()) && holder.IsDisplayObject();
                    return hasHolder ? &holder : nullptr;
				};

				bool stemOk = !slotIt->second.verifyUrl;
				if (clipOk && !stemOk) {
					stemOk = VerifySkyUiClipStem(clip, nullptr, slotIt->second.expectedStem);
					if (!stemOk)
						stemOk = VerifySkyUiClipStem(clip, ensureHolder(), slotIt->second.expectedStem);
				}
				if (!clipOk || !stemOk) {
					_skyUiSlots.erase(slotIt);
					_baselines.erase(a_id);
					_previewBackups.erase(a_id);
					_skyUiSettle.erase(a_id);
					return false;
				}

				// Settle cached widgets at full frame rate; wait for SkyUI UpdateWidgetModes to show _widgetHolder
				auto& skyTrk = _skyUiSettle[a_id];
				if (skyTrk.settle < kSkyUiSettleFrames) {
					bool holderVis = true;
					if (auto* hPtr = ensureHolder()) {
						RE::GFxValue::DisplayInfo hInfo;
						if (hPtr->GetDisplayInfo(&hInfo))
							holderVis = hInfo.GetVisible() && hInfo.GetAlpha() > 1.0;
					}
					if ((!holderVis || !IsModClipInitialized(liveInfo, holderVis)) && skyTrk.wait < kMaxSkyUiInitWait) {
						++skyTrk.wait;
						return true;
					}
					++skyTrk.settle;
					return true;
				}

				const auto    ovIt      = _uiOverrides.find(a_id);
				const bool    needHld   = (ovIt != _uiOverrides.end() && ovIt->second.visMode == VisibilityMode::kAlwaysVisible) ||
				                          HasRestoreId(a_restores, a_id);
				RE::GFxValue* holderPtr = needHld ? ensureHolder() : nullptr;
				ProcessModWidgetClip(slotIt->first, slotIt->second.label, a_hudRoot, a_hudVis, a_hudVisW, a_hudVisH,
					a_screenW, a_screenH, 1.0f, 1.0f, clip, liveInfo, holderPtr, true, a_suppressForceVisible, a_flickHidHud,
					false, false, false, false, a_restores, a_outSnapshots);
				return true;
			};

			for (const auto& [id, ov] : _uiOverrides) {
				if (ov.IsModified() && id.starts_with("SkyUI:") && !tryFastKey(id))
					anyMissing = true;
			}
			for (const auto& rId : a_restores) {
				if (!rId.starts_with("SkyUI:"))
					continue;
				const auto ovIt = _uiOverrides.find(rId);
				if (ovIt != _uiOverrides.end() && ovIt->second.IsModified())
					continue;
				if (!tryFastKey(rId))
					anyMissing = true;
			}
		}

		// Rate-limit fallback VisitMembers discovery scans when a saved SkyUI widget is absent or still loading
		bool needFullScan = a_walkAll || anyMissing;
		if (needFullScan && !a_walkAll) {
			if (_skyUiRescanCooldown > 0) {
				--_skyUiRescanCooldown;
				return;
			}
		}
		if (!needFullScan)
			return;

		RE::GFxValue container;
		if (a_hudMovie->GetVariable(&container, "_root.WidgetContainer") && container.IsDisplayObject()) {
			bool  containerVis = true;
			float containerSx  = 1.0f;
			float containerSy  = 1.0f;
			{
				RE::GFxValue::DisplayInfo cInfo;
				if (container.GetDisplayInfo(&cInfo)) {
					containerVis   = cInfo.GetVisible() && cInfo.GetAlpha() > 1.0;
					const float sx = static_cast<float>(std::abs(cInfo.GetXScale()) / 100.0);
					const float sy = static_cast<float>(std::abs(cInfo.GetYScale()) / 100.0);
					if (sx > 0.05f)
						containerSx = sx;
					if (sy > 0.05f)
						containerSy = sy;
				}
			}

			struct SkyUiSlot
			{
				std::string  slotName;
				std::string  stem;
				bool         fromUrl = false;
				RE::GFxValue holderClip;
				RE::GFxValue widgetClip;
				bool         holderVisible = true;
				float        holderScaleX  = 1.0f;
				float        holderScaleY  = 1.0f;
			};
			std::vector<SkyUiSlot> slots;
			container.VisitMembers([&](const char* a_name, const RE::GFxValue& a_val) {
				if (!a_name || !a_name[0] || !a_val.IsDisplayObject())
					return;
				RE::GFxValue wClip;
				if (!a_val.GetMember("widget", &wClip) || !wClip.IsDisplayObject())
					return;
				std::string  stem;
				RE::GFxValue urlVal;
				if (wClip.GetMember("_url", &urlVal) && urlVal.IsString())
					stem = ExtractSwfStem(urlVal.GetString());
				if (stem.empty() && a_val.GetMember("_url", &urlVal) && urlVal.IsString())
					stem = ExtractSwfStem(urlVal.GetString());
				const bool fromUrl = !stem.empty();
				if (stem.empty())
					stem = a_name;

				bool                      hVis = true;
				float                     hSx  = 1.0f;
				float                     hSy  = 1.0f;
				RE::GFxValue::DisplayInfo hInfo;
				if (a_val.GetDisplayInfo(&hInfo)) {
					hVis           = hInfo.GetVisible() && hInfo.GetAlpha() > 1.0;
					const float sx = static_cast<float>(std::abs(hInfo.GetXScale()) / 100.0);
					const float sy = static_cast<float>(std::abs(hInfo.GetYScale()) / 100.0);
					if (sx > 0.05f)
						hSx = sx;
					if (sy > 0.05f)
						hSy = sy;
				}
				slots.push_back({ a_name, std::move(stem), fromUrl, a_val, wClip, hVis, hSx, hSy });
			});

			StringMap<int> stemCounts;
			for (const auto& sl : slots)
				++stemCounts[sl.stem];

			std::vector<std::string> seenIds;
			if (a_walkAll)
				seenIds.reserve(slots.size());

			for (auto& sl : slots) {
				const bool        dup = (stemCounts[sl.stem] > 1);
				const std::string key = dup ? std::format("{}_{}", sl.stem, sl.slotName) : sl.stem;
				const std::string id  = std::format("SkyUI:{}", key);
				if (!IsModWidgetId(id))
					continue;
				if (a_walkAll)
					seenIds.push_back(id);
				if (!a_walkAll && !_uiOverrides.contains(id) && !HasRestoreId(a_restores, id))
					continue;

				RE::GFxValue::DisplayInfo liveInfo;
				if (!sl.widgetClip.GetDisplayInfo(&liveInfo))
					continue;

				const std::string nextWidgetPath = std::format("_root.WidgetContainer.{}.widget", sl.slotName);
				const bool        wasCachedSame  = [&]() {
                    const auto it = _skyUiSlots.find(id);
                    return it != _skyUiSlots.end() && it->second.widgetPath == nextWidgetPath && it->second.expectedStem == sl.stem;
                }();

				// Evict stale cache entries if this slot index switched owners or this widget moved slots
				for (auto it = _skyUiSlots.begin(); it != _skyUiSlots.end();) {
					if ((it->first != id && it->second.widgetPath == nextWidgetPath) ||
						(it->first == id && (it->second.widgetPath != nextWidgetPath || it->second.expectedStem != sl.stem))) {
						const std::string evictedId = it->first;
						it                          = _skyUiSlots.erase(it);
						_baselines.erase(evictedId);
						_previewBackups.erase(evictedId);
						_skyUiSettle.erase(evictedId);
					} else {
						++it;
					}
				}

				// Populate slot cache immediately on discovery so steady-gameplay settling runs at full frame rate via tryFastKey
				auto& cache = _skyUiSlots[id];
				if (!wasCachedSame) {
					cache.holderPath   = std::format("_root.WidgetContainer.{}", sl.slotName);
					cache.widgetPath   = nextWidgetPath;
					cache.expectedStem = sl.stem;
					cache.label        = dup ? std::format("{} ({})", FormatModWidgetLabel(sl.stem), sl.slotName) : FormatModWidgetLabel(sl.stem);
					cache.verifyUrl    = sl.fromUrl;
				}

				// Skip re-processing keys already handled by tryFastKey earlier on this same steady-gameplay frame
				if (!a_walkAll && wasCachedSame)
					continue;

				const bool  parentVis = containerVis && sl.holderVisible;
				const float pScaleX   = containerSx * sl.holderScaleX;
				const float pScaleY   = containerSy * sl.holderScaleY;

				auto& skyTrk = _skyUiSettle[id];
				if (skyTrk.settle < kSkyUiSettleFrames) {
					if ((!parentVis || !IsModClipInitialized(liveInfo, parentVis)) && skyTrk.wait < kMaxSkyUiInitWait) {
						++skyTrk.wait;
						continue;
					}
					++skyTrk.settle;
					continue;
				}

				ProcessModWidgetClip(id, cache.label, a_hudRoot, a_hudVis, a_hudVisW, a_hudVisH,
					a_screenW, a_screenH, pScaleX, pScaleY, sl.widgetClip, liveInfo, &sl.holderClip, containerVis, a_suppressForceVisible, a_flickHidHud,
					a_walkAll, a_needSnapshot, a_previewHidden, a_leavingPreview, a_restores, a_outSnapshots);
			}

			// Prune SkyUI widgets that were unloaded mid-session so re-enabling them settles fresh
			if (a_walkAll) {
				for (auto it = _skyUiSlots.begin(); it != _skyUiSlots.end();) {
					if (std::ranges::find(seenIds, it->first) == seenIds.end()) {
						const std::string goneId = it->first;
						it                       = _skyUiSlots.erase(it);
						_baselines.erase(goneId);
						_previewBackups.erase(goneId);
						_skyUiSettle.erase(goneId);
					} else {
						++it;
					}
				}
			}
		} else if (a_walkAll && !_skyUiSlots.empty()) {
			for (const auto& [goneId, _] : _skyUiSlots) {
				_baselines.erase(goneId);
				_previewBackups.erase(goneId);
				_skyUiSettle.erase(goneId);
			}
			_skyUiSlots.clear();
		}

		if (!a_walkAll) {
			if (hasUncachedSkyUiKey()) {
				++_skyUiMissingScans;
				_skyUiRescanCooldown = (_skyUiMissingScans < 10) ? 15 : 180;
			} else {
				_skyUiMissingScans   = 0;
				_skyUiRescanCooldown = 0;
			}
		}
	}
}
