#include "HUD/HudStudio.h"

#include "FUCK-Man.h"
#include "FUCK-Windows.h"

#include "ImGui/Renderer.h"
#include "ImGui/Util.h"

#include "System/Settings.h"

namespace HUD::Detail
{
	struct PresetPluginWindow
	{
		float x        = -1.0f;
		float y        = -1.0f;
		bool  hasPos   = false;
		float scale    = 1.0f;
		float rotation = 0.0f;
		float opacity  = 1.0f;
		bool  locked   = false;
	};

	struct PresetBaseElement
	{
		bool  hasPos      = false;
		float offsetX     = 0.0f;
		float offsetY     = 0.0f;
		bool  hasScale    = false;
		float scaleX      = 1.0f;
		float scaleY      = 1.0f;
		bool  hasRotation = false;
		float rotation    = 0.0f;
		bool  hasOpacity  = false;
		float opacity     = 1.0f;
		int   visMode     = 0;
		bool  locked      = false;
	};

	struct HudPresetFile
	{
		int                           version = 1;
		StringMap<PresetPluginWindow> widgets;
		StringMap<PresetBaseElement>  baseHud;
	};
}

namespace
{
	using HUD::Detail::HudPresetFile;
	using HUD::Detail::PresetBaseElement;
	using HUD::Detail::PresetPluginWindow;

	bool IsReservedWindowsName(std::string_view a_name)
	{
		std::string upper;
		upper.reserve(a_name.size());
		for (char c : a_name)
			upper.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
		if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL")
			return true;
		if (upper.size() == 4 && (upper.starts_with("COM") || upper.starts_with("LPT")) && upper[3] >= '1' && upper[3] <= '9')
			return true;
		return false;
	}

	bool IsValidPresetStem(std::string_view a_name)
	{
		if (a_name.empty() || a_name == "." || a_name == "..")
			return false;
		if (a_name.find("..") != std::string_view::npos)
			return false;
		for (char c : a_name) {
			if (c == '/' || c == '\\' || c == ':' || c == '\0')
				return false;
		}
		return !IsReservedWindowsName(a_name);
	}

	std::string SanitisePresetFileName(std::string_view a_name)
	{
		std::string out;
		out.reserve(a_name.size());
		for (char c : a_name) {
			const bool ok = std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == ' ' || c == '(' || c == ')';
			out += ok ? c : '_';
		}
		while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
			out.pop_back();
		if (IsReservedWindowsName(out))
			out.insert(out.begin(), '_');
		return out;
	}
}

namespace HUD
{
	// Resets a single widget or base HUD element back to its default position, scale, rotation, and opacity.
	void HudStudio::ResetItem(const ItemRef& a_ref)
	{
		if (a_ref.kind == ItemKind::kPluginWindow) {
			for (auto& v : _pluginViews) {
				if (v.key == a_ref.key && v.state) {
					v.state->pos          = { -1.0f, -1.0f };
					v.state->hasLoadedPos = false;
					v.state->scale        = 1.0f;
					v.state->rotation     = 0.0f;
					v.state->opacity      = 1.0f;
					v.state->locked       = false;
					v.state->pinCorner    = -1;
					if (v.defaultPos.x >= 0.0f && v.defaultPos.y >= 0.0f) {
						const float w    = v.bodyMax.x - v.bodyMin.x;
						const float h    = v.bodyMax.y - v.bodyMin.y;
						const float left = v.anchorRight ? (v.defaultPos.x - w) : v.defaultPos.x;
						v.bodyMin        = { left, v.defaultPos.y };
						v.bodyMax        = { left + w, v.defaultPos.y + h };
					}
					FUCKMan::GetSingleton()->SaveWorkspace();
					break;
				}
			}
		} else {
			ScaleformHUD::GetSingleton()->ResetElement(a_ref.key);
		}
	}

	void HudStudio::AlignSelection(AlignOp a_op)
	{
		if (_selection.size() < 2) {
			AlignSelectionToScreen(a_op);
			return;
		}
		AlignSelectionToTarget(_selection.front(), a_op);
	}

	// Aligns every selected item against a stationary target element, skipping child clips whose parent moves with them.
	void HudStudio::AlignSelectionToTarget(const ItemRef& a_target, AlignOp a_op, bool a_pushUndo)
	{
		ImVec2 tMin, tMax;
		if (!GetItemRect(a_target, tMin, tMax))
			return;

		if (a_pushUndo)
			PushUndo();
		const float gapPx = _snapGap * FUCK::GetResolutionScale();
		const float tCx   = (tMin.x + tMax.x) * 0.5f;
		const float tCy   = (tMin.y + tMax.y) * 0.5f;

		for (const auto& ref : _selection) {
			if (ref == a_target || IsItemLocked(ref))
				continue;
			if (ref.kind == ItemKind::kBaseHud) {
				if (const auto* s = FindBaseSnap(ref.key); s && !s->parentId.empty()) {
					const ItemRef parentRef{ ItemKind::kBaseHud, s->parentId };
					if (parentRef != a_target && IsSelected(parentRef) && !IsItemLocked(parentRef))
						continue;
				}
			}
			ImVec2 iMin, iMax;
			if (!GetItemRect(ref, iMin, iMax))
				continue;

			const float iCx = (iMin.x + iMax.x) * 0.5f;
			const float iCy = (iMin.y + iMax.y) * 0.5f;
			float       dx  = 0.0f;
			float       dy  = 0.0f;

			switch (a_op) {
			case AlignOp::kLeft:       dx = tMin.x - iMin.x; break;
			case AlignOp::kCenterH:    dx = tCx - iCx; break;
			case AlignOp::kRight:      dx = tMax.x - iMax.x; break;
			case AlignOp::kTop:        dy = tMin.y - iMin.y; break;
			case AlignOp::kCenterV:    dy = tCy - iCy; break;
			case AlignOp::kBottom:     dy = tMax.y - iMax.y; break;
			case AlignOp::kAboveGap:   dy = (tMin.y - gapPx) - iMax.y; break;
			case AlignOp::kBelowGap:   dy = (tMax.y + gapPx) - iMin.y; break;
			case AlignOp::kLeftOfGap:  dx = (tMin.x - gapPx) - iMax.x; break;
			case AlignOp::kRightOfGap: dx = (tMax.x + gapPx) - iMin.x; break;
			}
			MoveItemByDelta(ref, dx, dy);
		}
	}

	void HudStudio::AlignSelectionToScreen(AlignOp a_op)
	{
		if (_selection.empty())
			return;

		PushUndo();
		const auto  disp  = ImGui::GetIO().DisplaySize;
		const float safeX = disp.x * 0.05f;
		const float safeY = disp.y * 0.05f;

		for (const auto& ref : _selection) {
			if (IsItemLocked(ref) || IsItemControlledBySelectedParent(ref))
				continue;
			ImVec2 iMin, iMax;
			if (!GetItemRect(ref, iMin, iMax))
				continue;
			const float iCx = (iMin.x + iMax.x) * 0.5f;
			const float iCy = (iMin.y + iMax.y) * 0.5f;
			float       dx  = 0.0f;
			float       dy  = 0.0f;

			switch (a_op) {
			case AlignOp::kLeft:    dx = safeX - iMin.x; break;
			case AlignOp::kCenterH: dx = (disp.x * 0.5f) - iCx; break;
			case AlignOp::kRight:   dx = (disp.x - safeX) - iMax.x; break;
			case AlignOp::kTop:     dy = safeY - iMin.y; break;
			case AlignOp::kCenterV: dy = (disp.y * 0.5f) - iCy; break;
			case AlignOp::kBottom:  dy = (disp.y - safeY) - iMax.y; break;
			default: break;
			}
			MoveItemByDelta(ref, dx, dy);
		}
	}

	// Matches width, height, or uniform scale of all selected items to the target element.
	void HudStudio::MatchSelectionToTarget(const ItemRef& a_target, MatchOp a_op)
	{
		ImVec2 tMin, tMax;
		if (!GetItemRect(a_target, tMin, tMax))
			return;

		const float refW = tMax.x - tMin.x;
		const float refH = tMax.y - tMin.y;
		if (refW < 2.0f || refH < 2.0f)
			return;

		float refScale = 1.0f;
		if (a_target.kind == ItemKind::kPluginWindow) {
			if (const auto* v = FindPluginView(a_target.key); v && v->state)
				refScale = v->state->scale;
		} else {
			if (const auto* s = FindBaseSnap(a_target.key))
				refScale = s->state.hasScale ? s->state.scaleX : 1.0f;
		}

		PushUndo();
		for (const auto& ref : _selection) {
			if (ref == a_target || IsItemLocked(ref))
				continue;
			ImVec2 iMin, iMax;
			if (!GetItemRect(ref, iMin, iMax))
				continue;
			const float curW = iMax.x - iMin.x;
			const float curH = iMax.y - iMin.y;
			if (curW < 2.0f || curH < 2.0f)
				continue;

			if (ref.kind == ItemKind::kPluginWindow) {
				const auto* v = FindPluginView(ref.key);
				if (!v || !v->state || !v->scalable)
					continue;
				float targetScale = v->state->scale;
				if (a_op == MatchOp::kScale)
					targetScale = refScale;
				else if (a_op == MatchOp::kWidth)
					targetScale = v->state->scale * (refW / curW);
				else if (a_op == MatchOp::kHeight)
					targetScale = v->state->scale * (refH / curH);

				v->state->scale = std::clamp(targetScale, kMinEditScale, kMaxEditScale);
				FUCKMan::GetSingleton()->SaveWorkspace();
			} else {
				const auto* s = FindBaseSnap(ref.key);
				if (!s)
					continue;
				const float curSx = s->state.hasScale ? s->state.scaleX : 1.0f;
				const float curSy = s->state.hasScale ? s->state.scaleY : 1.0f;
				float       newSx = curSx;
				float       newSy = curSy;

				if (a_op == MatchOp::kScale) {
					newSx = refScale;
					newSy = refScale;
				} else if (a_op == MatchOp::kWidth) {
					const float ratio = refW / curW;
					newSx             = curSx * ratio;
					if (_linkBaseScale)
						newSy = curSy * ratio;
				} else if (a_op == MatchOp::kHeight) {
					const float ratio = refH / curH;
					newSy             = curSy * ratio;
					if (_linkBaseScale)
						newSx = curSx * ratio;
				}
				ScaleformHUD::GetSingleton()->SetScale(ref.key, newSx, newSy);
			}
		}
	}

	void HudStudio::PackSelection(bool a_horizontal)
	{
		if (_selection.size() < 2)
			return;

		struct PackItem
		{
			ItemRef ref;
			ImVec2  min;
			ImVec2  max;
		};

		std::vector<PackItem> items;
		for (const auto& ref : _selection) {
			if (IsItemLocked(ref) || IsItemControlledBySelectedParent(ref))
				continue;
			ImVec2 mn, mx;
			if (GetItemRect(ref, mn, mx))
				items.push_back({ ref, mn, mx });
		}
		if (items.size() < 2)
			return;

		PushUndo();
		const float gapPx = _snapGap * FUCK::GetResolutionScale();

		if (a_horizontal) {
			std::ranges::sort(items, [](const PackItem& a, const PackItem& b) { return a.min.x < b.min.x; });
			float       cursorX = items.front().min.x;
			const float baseY   = items.front().max.y;  // align bottom edges along a crisp baseline
			for (const auto& it : items) {
				const float w = it.max.x - it.min.x;
				MoveItemByDelta(it.ref, cursorX - it.min.x, baseY - it.max.y);
				cursorX += w + gapPx;
			}
		} else {
			std::ranges::sort(items, [](const PackItem& a, const PackItem& b) { return a.min.y < b.min.y; });
			const float baseX   = items.front().min.x;
			float       cursorY = items.front().min.y;
			for (const auto& it : items) {
				const float h = it.max.y - it.min.y;
				MoveItemByDelta(it.ref, baseX - it.min.x, cursorY - it.min.y);
				cursorY += h + gapPx;
			}
		}
	}

	// Scales selected items proportionally and lays them out across the reference width with the configured gap.
	void HudStudio::FitRowToReference(const ItemRef& a_reference, bool a_placeAbove)
	{
		ImVec2 rMin, rMax;
		if (!GetItemRect(a_reference, rMin, rMax))
			return;
		const float refW = rMax.x - rMin.x;
		if (refW < 10.0f)
			return;

		struct RowItem
		{
			ItemRef ref;
			ImVec2  min;
			ImVec2  max;
		};

		std::vector<RowItem> items;
		float                totalW = 0.0f;
		for (const auto& ref : _selection) {
			if (ref == a_reference || IsItemLocked(ref))
				continue;
			if (ref.kind == ItemKind::kBaseHud) {
				if (const auto* s = FindBaseSnap(ref.key); s && !s->parentId.empty()) {
					const ItemRef parentRef{ ItemKind::kBaseHud, s->parentId };
					if (parentRef != a_reference && IsSelected(parentRef) && !IsItemLocked(parentRef))
						continue;
				}
			}
			ImVec2 mn, mx;
			if (GetItemRect(ref, mn, mx)) {
				const float w = mx.x - mn.x;
				if (w > 2.0f) {
					totalW += w;
					items.push_back({ ref, mn, mx });
				}
			}
		}
		if (items.empty() || totalW < 2.0f)
			return;

		const float gapPx  = _snapGap * FUCK::GetResolutionScale();
		const float gapsW  = gapPx * static_cast<float>(items.size() - 1);
		const float availW = refW - gapsW;
		if (availW < 10.0f)
			return;

		const float ratio = availW / totalW;
		std::ranges::sort(items, [](const RowItem& a, const RowItem& b) { return a.min.x < b.min.x; });

		PushUndo();
		float cursorX = rMin.x;
		for (const auto& it : items) {
			const float oldW     = it.max.x - it.min.x;
			const float oldH     = it.max.y - it.min.y;
			float       effRatio = ratio;

			if (it.ref.kind == ItemKind::kPluginWindow) {
				const auto* v = FindPluginView(it.ref.key);
				if (v && v->state && v->scalable) {
					const float prevScale = v->state->scale;
					const float nextScale = std::clamp(prevScale * ratio, kMinEditScale, kMaxEditScale);
					v->state->scale       = nextScale;
					effRatio              = nextScale / std::max(0.01f, prevScale);
				} else {
					effRatio = 1.0f;
				}
			} else {
				if (const auto* s = FindBaseSnap(it.ref.key)) {
					const float curSx  = s->state.hasScale ? s->state.scaleX : 1.0f;
					const float curSy  = s->state.hasScale ? s->state.scaleY : 1.0f;
					const float nextSx = std::clamp(curSx * ratio, 0.1f, 5.0f);
					const float nextSy = std::clamp(curSy * ratio, 0.1f, 5.0f);
					ScaleformHUD::GetSingleton()->SetScale(it.ref.key, nextSx, nextSy);
					effRatio = nextSx / std::max(0.01f, curSx);
				}
			}

			const float newW      = oldW * effRatio;
			const float newH      = oldH * effRatio;
			const float targetTop = a_placeAbove ? (rMin.y - gapPx - newH) : (rMax.y + gapPx);
			if (it.ref.kind == ItemKind::kPluginWindow) {
				if (const auto* v = FindPluginView(it.ref.key); v && v->state) {
					v->state->pos.x       = v->anchorRight ? (cursorX + newW) : cursorX;
					v->state->pos.y       = targetTop;
					v->state->hasLoadedPos = true;
				}
			} else {
				ScaleformHUD::GetSingleton()->SetScreenTopLeft(it.ref.key, cursorX, targetTop);
			}
			cursorX += newW + gapPx;
		}
		FUCKMan::GetSingleton()->SaveWorkspace();
		ScaleformHUD::GetSingleton()->SaveLayout();
	}

	void HudStudio::RefreshPresets()
	{
		_presetsLoaded = true;
		_presetNames.clear();

		const std::string dir = Settings::GetSingleton()->GetHudPresetsPath();
		std::error_code   ec;
		if (!fs::is_directory(dir, ec) || ec)
			return;

		for (const auto& entry : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
			if (ec)
				break;
			if (entry.is_regular_file(ec) && clib_util::string::tolower(entry.path().extension().string()) == ".json") {
				_presetNames.push_back(entry.path().stem().string());
			}
		}
		std::ranges::sort(_presetNames, [](const std::string& a, const std::string& b) {
			return std::ranges::lexicographical_compare(a, b, [](unsigned char x, unsigned char y) {
				return std::tolower(x) < std::tolower(y);
			});
		});
		if (_selectedPreset >= static_cast<int>(_presetNames.size()))
			_selectedPreset = -1;
	}

	// Writes both plugin widget layouts and base HUD overrides atomically to one JSON preset file.
	bool HudStudio::SavePreset(std::string_view a_name)
	{
		const std::string safe = SanitisePresetFileName(a_name);
		if (safe.empty())
			return false;

		float resScale = ImGui::Renderer::GetResolutionScale();
		if (resScale < 0.1f)
			resScale = 1.0f;

		HudPresetFile file;
		for (const auto& v : _pluginViews) {
			if (!v.state)
				continue;
			PresetPluginWindow pw;
			pw.hasPos   = v.state->hasLoadedPos;
			pw.x        = v.state->hasLoadedPos ? (v.state->pos.x / resScale) : -1.0f;
			pw.y        = v.state->hasLoadedPos ? (v.state->pos.y / resScale) : -1.0f;
			pw.scale    = v.state->scale;
			pw.rotation = v.state->rotation;
			pw.opacity  = v.state->opacity;
			pw.locked   = v.state->locked;
			file.widgets.emplace(v.key, pw);
		}
		for (const auto& [id, ov] : ScaleformHUD::GetSingleton()->GetAllOverrides()) {
			if (!ov.IsModified())
				continue;
			PresetBaseElement pe;
			pe.hasPos      = ov.hasPos;
			pe.offsetX     = ov.offsetX;
			pe.offsetY     = ov.offsetY;
			pe.hasScale    = ov.hasScale;
			pe.scaleX      = ov.scaleX;
			pe.scaleY      = ov.scaleY;
			pe.hasRotation = ov.hasRotation;
			pe.rotation    = ov.rotation;
			pe.hasOpacity  = ov.hasOpacity;
			pe.opacity     = ov.opacity;
			pe.visMode     = static_cast<int>(ov.visMode);
			pe.locked      = ov.locked;
			file.baseHud.emplace(id, pe);
		}

		const std::string dir = Settings::GetSingleton()->GetHudPresetsPath();
		std::error_code   ec;
		fs::create_directories(dir, ec);
		const std::string path    = (fs::path(dir) / (safe + ".json")).string();
		const std::string tmpPath = path + ".tmp";
		std::string       buffer;
		if (auto err = glz::write_file_json(file, tmpPath, buffer)) {
			logger::warn("FUCK HUD: failed to save preset {} ({})", path, glz::format_error(err, buffer));
			fs::remove(tmpPath, ec);
			return false;
		}
		if (!::MoveFileExW(fs::path(tmpPath).c_str(), fs::path(path).c_str(), MOVEFILE_REPLACE_EXISTING)) {
			logger::warn("FUCK HUD: failed to commit preset {} (error {})", path, ::GetLastError());
			fs::remove(tmpPath, ec);
			return false;
		}

		RefreshPresets();
		for (int i = 0; i < static_cast<int>(_presetNames.size()); ++i) {
			if (_presetNames[i] == safe) {
				_selectedPreset = i;
				break;
			}
		}
		return true;
	}

	bool HudStudio::LoadPreset(std::string_view a_name)
	{
		if (!IsValidPresetStem(a_name))
			return false;

		const std::string path = (fs::path(Settings::GetSingleton()->GetHudPresetsPath()) / (std::string(a_name) + ".json")).string();
		std::error_code   ec;
		if (!fs::exists(path, ec) || ec)
			return false;

		HudPresetFile file;
		std::string   buffer;
		if (auto err = glz::read_file_json<glz::opts{ .error_on_unknown_keys = false }>(file, path, buffer)) {
			logger::warn("FUCK HUD: failed to load preset {} ({})", path, glz::format_error(err, buffer));
			return false;
		}

		float resScale = ImGui::Renderer::GetResolutionScale();
		if (!std::isfinite(resScale) || resScale < 0.1f)
			resScale = 1.0f;

		PushUndo();

		for (const auto& [key, pw] : file.widgets) {
			auto&      st   = s_windowStates[key];
			const bool posOk = pw.hasPos && std::isfinite(pw.x) && std::isfinite(pw.y) && pw.x >= 0.0f && pw.y >= 0.0f;
			const float sx  = posOk ? (pw.x * resScale) : -1.0f;
			const float sy  = posOk ? (pw.y * resScale) : -1.0f;
			st.hasLoadedPos = posOk && std::isfinite(sx) && std::isfinite(sy);
			st.pos          = st.hasLoadedPos ? ImVec2{ sx, sy } : ImVec2{ -1.0f, -1.0f };
			st.scale        = std::isfinite(pw.scale) ? std::clamp(pw.scale, kMinEditScale, kMaxEditScale) : 1.0f;
			st.rotation     = std::isfinite(pw.rotation) ? std::remainder(pw.rotation, 360.0f) : 0.0f;
			st.opacity      = std::isfinite(pw.opacity) ? std::clamp(pw.opacity, 0.0f, 1.0f) : 1.0f;
			st.locked       = pw.locked;
			st.pinCorner    = -1;
		}
		FUCKMan::GetSingleton()->SaveWorkspace();

		StringMap<BaseHudOverride> nextBase;
		for (const auto& [id, pe] : file.baseHud) {
			BaseHudOverride ov;
			ov.hasPos      = pe.hasPos;
			ov.offsetX     = std::isfinite(pe.offsetX) ? pe.offsetX : 0.0f;
			ov.offsetY     = std::isfinite(pe.offsetY) ? pe.offsetY : 0.0f;
			ov.hasScale    = pe.hasScale;
			ov.scaleX      = std::isfinite(pe.scaleX) ? std::clamp(pe.scaleX, 0.1f, 5.0f) : 1.0f;
			ov.scaleY      = std::isfinite(pe.scaleY) ? std::clamp(pe.scaleY, 0.1f, 5.0f) : 1.0f;
			ov.hasRotation = pe.hasRotation;
			ov.rotation    = std::isfinite(pe.rotation) ? std::remainder(pe.rotation, 360.0f) : 0.0f;
			ov.hasOpacity  = pe.hasOpacity;
			ov.opacity     = std::isfinite(pe.opacity) ? std::clamp(pe.opacity, 0.0f, 1.0f) : 1.0f;
			ov.visMode     = static_cast<VisibilityMode>(std::clamp(pe.visMode, 0, 2));
			ov.locked      = pe.locked;
			if (ov.IsModified())
				nextBase.emplace(id, ov);
		}
		ScaleformHUD::GetSingleton()->ReplaceAllOverrides(nextBase);
		return true;
	}

	bool HudStudio::DeletePreset(std::string_view a_name)
	{
		if (!IsValidPresetStem(a_name))
			return false;

		const std::string path = (fs::path(Settings::GetSingleton()->GetHudPresetsPath()) / (std::string(a_name) + ".json")).string();
		std::error_code   ec;
		const bool        ok = fs::remove(path, ec) && !ec;
		RefreshPresets();
		return ok;
	}
}
