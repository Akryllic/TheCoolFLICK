#include "HUD/HudStudio.h"

#include "FUCK-Man.h"
#include "FUCK-Windows.h"

#include "ImGui/Util.h"
#include "ImGui/Widgets.h"

#include "API/IconsFontAwesome6.h"

namespace
{
	ImU32 StudioAccentColor(float a_alpha = 1.0f)
	{
		ImVec4 col = ImGui::GetStyleColorVec4(ImGuiCol_SliderGrabActive);
		if (col.w < 0.2f)
			col = ImGui::GetStyleColorVec4(ImGuiCol_Border);
		col.w = a_alpha;
		return ImGui::ColorConvertFloat4ToU32(col);
	}

	bool RectsOverlap(const ImVec2& a_min1, const ImVec2& a_max1, const ImVec2& a_min2, const ImVec2& a_max2)
	{
		return a_min1.x <= a_max2.x && a_max1.x >= a_min2.x && a_min1.y <= a_max2.y && a_max1.y >= a_min2.y;
	}
}

namespace HUD
{
	void HudStudio::DrawGridOverlay(float a_uiScale)
	{
		if (_gridStep <= 0)
			return;
		const auto  disp = ImGui::GetIO().DisplaySize;
		const float step = static_cast<float>(_gridStep) * a_uiScale;
		if (step < 3.0f)
			return;

		auto*       dl        = ImGui::GetBackgroundDrawList();
		const ImU32 minorCol  = IM_COL32(255, 255, 255, 16);
		const ImU32 majorCol  = IM_COL32(255, 255, 255, 34);
		const ImU32 centerCol = StudioAccentColor(0.28f);

		int idx = 0;
		for (float x = 0.0f; x <= disp.x; x += step, ++idx)
			dl->AddLine({ x, 0.0f }, { x, disp.y }, (idx % 4 == 0) ? majorCol : minorCol, 1.0f);
		idx = 0;
		for (float y = 0.0f; y <= disp.y; y += step, ++idx)
			dl->AddLine({ 0.0f, y }, { disp.x, y }, (idx % 4 == 0) ? majorCol : minorCol, 1.0f);
		dl->AddLine({ disp.x * 0.5f, 0.0f }, { disp.x * 0.5f, disp.y }, centerCol, 1.0f);
		dl->AddLine({ 0.0f, disp.y * 0.5f }, { disp.x, disp.y * 0.5f }, centerCol, 1.0f);
	}

	void HudStudio::DrawBaseHudCanvas(float a_uiScale)
	{
		if (!_editBaseHud || _baseSnaps.empty())
			return;

		const auto disp = ImGui::GetIO().DisplaySize;
		ImGui::SetNextWindowPos({ 0.0f, 0.0f });
		ImGui::SetNextWindowSize(disp);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0.0f, 0.0f });
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

		constexpr ImGuiWindowFlags kCanvasFlags =
			ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
			ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
			ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;

		if (ImGui::Begin("##FUCK_BaseHudCanvas", nullptr, kCanvasFlags)) {
			ImGui::PushFont(nullptr, std::max(13.0f, 18.0f * a_uiScale));
			const auto& io            = ImGui::GetIO();
			const float outline       = kEditOutline * a_uiScale;
			auto*       dl            = ImGui::GetWindowDrawList();
			const bool  canvasHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_None) &&
			                            !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
			bool anyHandleClaimed     = false;

			auto isShownOnCanvas = [&](const BaseHudElementSnapshot& a_snap) -> bool {
				if (!a_snap.present)
					return false;
				const float w = a_snap.screenMax.x - a_snap.screenMin.x;
				const float h = a_snap.screenMax.y - a_snap.screenMin.y;
				if (w < 2.0f || h < 2.0f)
					return false;
				const ItemRef ref{ ItemKind::kBaseHud, a_snap.id };
				return a_snap.activelyVisible || _previewHidden || IsSelected(ref) || a_snap.state.IsModified();
			};

			// 3-tier hit priority: selected corner/rotate handle circle (2) > smallest body box (1) > rotate-stem reach corridor (0)
			std::string bestHoverId;
			int         bestTier      = -1;
			float       bestHoverArea = FLT_MAX;
			if (canvasHovered) {
				const float handlePad = FUCK::Scale(6.0f);
				const float rotDist   = FUCK::Scale(24.0f);
				for (const auto& snap : _baseSnaps) {
					if (!isShownOnCanvas(snap))
						continue;
					const ImVec2 oMin{ snap.screenMin.x - outline, snap.screenMin.y - outline };
					const ImVec2 oMax{ snap.screenMax.x + outline, snap.screenMax.y + outline };
					const float  cx      = (oMin.x + oMax.x) * 0.5f;
					const bool   inBox   = io.MousePos.x >= oMin.x - handlePad && io.MousePos.x <= oMax.x + handlePad &&
					                       io.MousePos.y >= oMin.y - handlePad && io.MousePos.y <= oMax.y + handlePad;
					const float  rotDx   = io.MousePos.x - cx;
					const float  rotDy   = io.MousePos.y - (oMin.y - rotDist);
					const bool   onRot   = (rotDx * rotDx + rotDy * rotDy) <= (handlePad * handlePad);
					const bool   inStem  = std::abs(rotDx) <= FUCK::Scale(10.0f) &&
					                       io.MousePos.y >= oMin.y - rotDist - handlePad && io.MousePos.y <= oMin.y;
					if (!inBox && !onRot && !inStem)
						continue;

					const bool isSel     = IsSelected({ ItemKind::kBaseHud, snap.id });
					const bool onCorner  = (std::abs(io.MousePos.x - oMin.x) <= handlePad || std::abs(io.MousePos.x - oMax.x) <= handlePad) &&
					                       (std::abs(io.MousePos.y - oMin.y) <= handlePad || std::abs(io.MousePos.y - oMax.y) <= handlePad);
					const bool selHandle = isSel && !snap.state.locked && (onCorner || onRot);
					const int  tier      = selHandle ? 2 : (inBox ? 1 : 0);
					const float area     = (oMax.x - oMin.x) * (oMax.y - oMin.y);
					if (tier > bestTier || (tier == bestTier && area < bestHoverArea)) {
						bestTier      = tier;
						bestHoverArea = area;
						bestHoverId   = snap.id;
					}
				}
			}

			for (const auto& snap : _baseSnaps) {
				if (!isShownOnCanvas(snap))
					continue;

				const ItemRef ref{ ItemKind::kBaseHud, snap.id };
				const bool    selected = IsSelected(ref);
				const bool    locked   = snap.state.locked;
				auto&         inter    = _baseInteractions[snap.id];

				const ImVec2 outMin{ snap.screenMin.x - outline, snap.screenMin.y - outline };
				const ImVec2 outMax{ snap.screenMax.x + outline, snap.screenMax.y + outline };
				const ImVec2 center{ (outMin.x + outMax.x) * 0.5f, (outMin.y + outMax.y) * 0.5f };

				ImGui::PushID(snap.id.c_str());

				const bool handleActive = inter.resize.IsActive() || inter.rotate.active;
				const bool isTopHit     = (bestHoverId == snap.id);
				const bool boxHovered   = canvasHovered && isTopHit;

				// Only the smallest-area top-hit candidate submits ##BaseHit so overlapping selected items never deadlock hover
				bool hovered = false;
				if (isTopHit) {
					ImGui::SetCursorScreenPos(outMin);
					ImGui::SetNextItemAllowOverlap();
					ImGui::InvisibleButton("##BaseHit", { std::max(8.0f, outMax.x - outMin.x), std::max(8.0f, outMax.y - outMin.y) });
					hovered = ImGui::IsItemHovered();
				}

				const bool draggingThis = (_draggingBaseId == snap.id);
				const bool busy         = draggingThis || handleActive;

				// Keep unselected base HUD elements visually quiet (thin parchment hairline, zero center crosshairs)
				if (selected || busy || boxHovered) {
					const auto boundsState = (selected || busy) ? FUCK::EditorBoundsState::kSelected : FUCK::EditorBoundsState::kHovered;
					FUCK::DrawEditorBounds(outMin, outMax, boundsState, selected ? 2.0f : 1.25f, false, nullptr, 0.0f);
				} else {
					ImVec4 borderCol = ImGui::GetStyleColorVec4(ImGuiCol_Border);
					borderCol.w      = snap.activelyVisible ? 0.32f : 0.18f;
					dl->AddRect(outMin, outMax, ImGui::ColorConvertFloat4ToU32(borderCol), 0.0f, 0, 1.0f);
				}

				if (!locked && (selected || boxHovered || handleActive)) {
					const bool canHitHandle = canvasHovered && !anyHandleClaimed && (selected || boxHovered);
					ImVec2     newMin, newMax;
					auto       res = FUCK::EditorResizeHandles(outMin, outMax, inter.resize, newMin, newMax, canHitHandle, _linkBaseScale, { 16.0f, 12.0f }, { 10000.0f, 10000.0f }, 0.0f);
					if (res == FUCK::EditorHandleResult::kStarted) {
						SelectSingle(ref);
						PushUndo();
						inter.resizeStartScaleX = snap.state.hasScale ? snap.state.scaleX : 1.0f;
						inter.resizeStartScaleY = snap.state.hasScale ? snap.state.scaleY : 1.0f;
						_draggingBaseId.clear();
						anyHandleClaimed = true;
					}
					if (inter.resize.IsActive()) {
						const float sx = inter.resizeStartScaleX * inter.resize.scale.x;
						const float sy = inter.resizeStartScaleY * (_linkBaseScale ? inter.resize.scale.x : inter.resize.scale.y);
						ScaleformHUD::GetSingleton()->SetScale(snap.id, sx, sy);
					}
					if (inter.resize.hovered || inter.resize.IsActive())
						anyHandleClaimed = true;

					auto rotRes = FUCK::EditorRotateHandle(outMin, outMax, center, inter.rotate, canHitHandle && !anyHandleClaimed, 15.0f, 0.0f);
					if (rotRes == FUCK::EditorHandleResult::kStarted) {
						SelectSingle(ref);
						PushUndo();
						inter.rotateStart = snap.state.hasRotation ? snap.state.rotation : 0.0f;
						_draggingBaseId.clear();
						anyHandleClaimed = true;
					}
					if (inter.rotate.active) {
						ScaleformHUD::GetSingleton()->SetRotation(snap.id, inter.rotateStart + inter.rotate.angle);
					}
					if (inter.rotate.hovered || inter.rotate.active)
						anyHandleClaimed = true;
				}

				const bool onHandle = inter.resize.hovered || inter.rotate.hovered || inter.resize.IsActive() || inter.rotate.active;
				if (hovered && !onHandle && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
					if (io.KeyShift) {
						ToggleSelection(ref);
					} else if (!selected) {
						SelectSingle(ref);
					}
					if (!locked && !io.KeyShift) {
						_draggingBaseId = snap.id;
					}
				}

				if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
					if (!selected)
						SelectSingle(ref);
					_contextTarget    = ref;
					_openContextPopup = true;
				}

				if (boxHovered || selected) {
					const std::string tag = locked ? std::format("{} {}", ICON_FA_LOCK, snap.label) : snap.label;
					const ImVec2      tsz = ImGui::CalcTextSize(tag.c_str());
					const ImVec2      tMin{ outMin.x, outMin.y - tsz.y - 4.0f * a_uiScale };
					const ImVec2      tMax{ tMin.x + tsz.x + 8.0f * a_uiScale, outMin.y - 1.0f };
					dl->AddRectFilled(tMin, tMax, IM_COL32(14, 16, 20, 215), 2.0f);
					dl->AddText({ tMin.x + 4.0f * a_uiScale, tMin.y + 1.0f },
						selected ? StudioAccentColor(1.0f) : IM_COL32(230, 234, 240, 235), tag.c_str());
				}

				ImGui::PopID();
			}

			if (!_draggingBaseId.empty()) {
				if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
					const bool startedNow = !_isGroupDragging && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f);
					if (startedNow)
						BeginGroupDrag({ ItemKind::kBaseHud, _draggingBaseId });

					if (_isGroupDragging) {
						ImVec2 gMin, gMax;
						if (ComputeUnlockedSelectionBounds(gMin, gMax)) {
							const ImVec2 delta = startedNow ? ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0f) : io.MouseDelta;
							float        dx    = 0.0f;
							float        dy    = 0.0f;
							ApplyAxisAndSnap(delta, io.KeyShift, io.KeyAlt, gMin, dx, dy);
							MoveSelectionByDelta(dx, dy);
						}
					}
				} else {
					const bool wasDragging = _isGroupDragging;
					_draggingBaseId.clear();
					_isGroupDragging = false;
					_dragAccum       = { 0.0f, 0.0f };
					if (wasDragging) {
						ScaleformHUD::GetSingleton()->SaveLayout();
						FUCKMan::GetSingleton()->SaveWorkspace();
					}
				}
			}
			ImGui::PopFont();
		}
		ImGui::End();
		ImGui::PopStyleVar(2);
	}

	void HudStudio::DrawMarqueeSelection()
	{
		const auto& io = ImGui::GetIO();

		const bool canStart =
			!_marqueeActive && !_isGroupDragging && _draggingBaseId.empty() &&
			!ImGui::IsAnyItemHovered() && !ImGui::IsAnyItemActive() &&
			!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);

		auto*      hoveredWin      = GImGui ? GImGui->HoveredWindow : nullptr;
		const bool onEmptyOrCanvas = !hoveredWin || std::string_view(hoveredWin->Name) == "##FUCK_BaseHudCanvas";

		if (canStart && onEmptyOrCanvas && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
			_marqueeActive = true;
			_marqueeStart  = io.MousePos;
			_marqueeEnd    = io.MousePos;
			if (!io.KeyShift)
				ClearSelection();
		}

		if (!_marqueeActive)
			return;

		_marqueeEnd = io.MousePos;
		const ImVec2 rMin{ std::min(_marqueeStart.x, _marqueeEnd.x), std::min(_marqueeStart.y, _marqueeEnd.y) };
		const ImVec2 rMax{ std::max(_marqueeStart.x, _marqueeEnd.x), std::max(_marqueeStart.y, _marqueeEnd.y) };

		auto* dl = ImGui::GetForegroundDrawList();
		dl->AddRectFilled(rMin, rMax, StudioAccentColor(0.14f));
		dl->AddRect(rMin, rMax, StudioAccentColor(0.85f), 0.0f, 0, 1.0f);

		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
			_marqueeActive = false;
			if ((rMax.x - rMin.x) > 4.0f || (rMax.y - rMin.y) > 4.0f) {
				if (!io.KeyShift)
					ClearSelection();
				for (const auto& v : _pluginViews) {
					if (RectsOverlap(rMin, rMax, v.bodyMin, v.bodyMax)) {
						const ItemRef ref{ ItemKind::kPluginWindow, v.key };
						if (!IsSelected(ref))
							_selection.push_back(ref);
					}
				}
				if (_editBaseHud) {
					for (const auto& s : _baseSnaps) {
						const bool shown = s.present && (s.activelyVisible || _previewHidden || s.state.IsModified());
						if (shown && RectsOverlap(rMin, rMax, s.screenMin, s.screenMax)) {
							const ItemRef ref{ ItemKind::kBaseHud, s.id };
							if (!IsSelected(ref))
								_selection.push_back(ref);
						}
					}
				}
			}
		}
	}

	void HudStudio::DrawSnapGuides(float a_uiScale)
	{
		if (_activeGuides.empty())
			return;
		ImGui::PushFont(nullptr, std::max(13.0f, 18.0f * a_uiScale));
		auto*       dl  = ImGui::GetForegroundDrawList();
		const ImU32 col = StudioAccentColor(0.92f);

		for (const auto& g : _activeGuides) {
			if (g.vertical)
				dl->AddLine({ g.coord, g.spanMin }, { g.coord, g.spanMax }, col, 1.0f);
			else
				dl->AddLine({ g.spanMin, g.coord }, { g.spanMax, g.coord }, col, 1.0f);

			if (!g.badge.empty()) {
				const ImVec2 sz = ImGui::CalcTextSize(g.badge.c_str());
				const ImVec2 pt = g.vertical ?
				                      ImVec2{ g.coord + 5.0f * a_uiScale, (g.spanMin + g.spanMax - sz.y) * 0.5f } :
				                      ImVec2{ (g.spanMin + g.spanMax - sz.x) * 0.5f, g.coord - sz.y - 4.0f * a_uiScale };
				dl->AddRectFilled({ pt.x - 3.0f, pt.y - 1.0f }, { pt.x + sz.x + 3.0f, pt.y + sz.y + 1.0f }, IM_COL32(14, 16, 20, 220), 2.0f);
				dl->AddText(pt, col, g.badge.c_str());
			}
		}
		ImGui::PopFont();
	}

	void HudStudio::DrawContextMenu(float a_uiScale)
	{
		if (_openContextPopup) {
			ImGui::OpenPopup("##FUCK_HudStudioCtx");
			_openContextPopup = false;
		}

		ImGui::PushFont(nullptr, std::max(13.0f, 18.0f * a_uiScale));
		if (!ImGui::BeginPopup("##FUCK_HudStudioCtx")) {
			ImGui::PopFont();
			return;
		}

		const std::string header = _selection.size() > 1 ?
		                               std::format("{} Selected", _selection.size()) :
		                               GetItemLabel(_contextTarget);
		ImGui::TextDisabled("%s", header.c_str());
		ImGui::Separator();

		const bool locked = IsItemLocked(_contextTarget);
		if (ImGui::MenuItem(locked ? ICON_FA_LOCK_OPEN "  Unlock" : ICON_FA_LOCK "  Lock Position")) {
			PushUndo();
			for (const auto& ref : _selection) {
				if (ref.kind == ItemKind::kPluginWindow) {
					if (const auto* v = FindPluginView(ref.key); v && v->state) {
						v->state->locked = !locked;
						FUCKMan::GetSingleton()->SaveWorkspace();
					}
				} else {
					ScaleformHUD::GetSingleton()->SetLocked(ref.key, !locked);
				}
			}
		}

		if (_selection.size() >= 2) {
			if (ImGui::BeginMenu(ICON_FA_ALIGN_LEFT "  Align Selected")) {
				if (ImGui::MenuItem("Align Left"))     AlignSelection(AlignOp::kLeft);
				if (ImGui::MenuItem("Align Center H")) AlignSelection(AlignOp::kCenterH);
				if (ImGui::MenuItem("Align Right"))    AlignSelection(AlignOp::kRight);
				ImGui::Separator();
				if (ImGui::MenuItem("Align Top"))      AlignSelection(AlignOp::kTop);
				if (ImGui::MenuItem("Align Center V")) AlignSelection(AlignOp::kCenterV);
				if (ImGui::MenuItem("Align Bottom"))   AlignSelection(AlignOp::kBottom);
				ImGui::EndMenu();
			}
			if (ImGui::BeginMenu(ICON_FA_EXPAND "  Match to Primary")) {
				if (ImGui::MenuItem("Match Width"))  MatchSelectionToTarget(_selection.front(), MatchOp::kWidth);
				if (ImGui::MenuItem("Match Height")) MatchSelectionToTarget(_selection.front(), MatchOp::kHeight);
				if (ImGui::MenuItem("Match Scale"))  MatchSelectionToTarget(_selection.front(), MatchOp::kScale);
				ImGui::EndMenu();
			}
			if (ImGui::MenuItem(std::format("Pack Row ({} px gap)", static_cast<int>(std::round(_snapGap))).c_str()))
				PackSelection(true);
			if (ImGui::MenuItem(std::format("Pack Column ({} px gap)", static_cast<int>(std::round(_snapGap))).c_str()))
				PackSelection(false);
		}

		auto drawRefMenu = [&](const char* a_menuLabel, auto&& a_onPick) {
			if (!ImGui::BeginMenu(a_menuLabel))
				return;
			bool any = false;
			for (const auto& s : _baseSnaps) {
				if (!s.present)
					continue;
				const ItemRef ref{ ItemKind::kBaseHud, s.id };
				if (IsSelected(ref))
					continue;
				any = true;
				ImGui::PushID(s.id.c_str());
				if (ImGui::MenuItem(s.label.c_str()))
					a_onPick(ref);
				ImGui::PopID();
			}
			if (any && !_pluginViews.empty())
				ImGui::Separator();
			for (const auto& v : _pluginViews) {
				const ItemRef ref{ ItemKind::kPluginWindow, v.key };
				if (IsSelected(ref))
					continue;
				any = true;
				ImGui::PushID(v.key.c_str());
				if (ImGui::MenuItem(v.label.c_str()))
					a_onPick(ref);
				ImGui::PopID();
			}
			if (!any)
				ImGui::TextDisabled("No other HUD elements");
			ImGui::EndMenu();
		};

		if (ImGui::BeginMenu("Align to Element...")) {
			drawRefMenu("Flush Left",   [this](const ItemRef& r) { AlignSelectionToTarget(r, AlignOp::kLeft); });
			drawRefMenu("Flush Right",  [this](const ItemRef& r) { AlignSelectionToTarget(r, AlignOp::kRight); });
			drawRefMenu("Flush Top",    [this](const ItemRef& r) { AlignSelectionToTarget(r, AlignOp::kTop); });
			drawRefMenu("Flush Bottom", [this](const ItemRef& r) { AlignSelectionToTarget(r, AlignOp::kBottom); });
			drawRefMenu("Center H",     [this](const ItemRef& r) { AlignSelectionToTarget(r, AlignOp::kCenterH); });
			drawRefMenu("Center V",     [this](const ItemRef& r) { AlignSelectionToTarget(r, AlignOp::kCenterV); });
			ImGui::Separator();
			drawRefMenu("Place Above (+gap)", [this](const ItemRef& r) { AlignSelectionToTarget(r, AlignOp::kAboveGap); });
			drawRefMenu("Place Below (+gap)", [this](const ItemRef& r) { AlignSelectionToTarget(r, AlignOp::kBelowGap); });
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Match Size to...")) {
			drawRefMenu("Match Width to",  [this](const ItemRef& r) { MatchSelectionToTarget(r, MatchOp::kWidth); });
			drawRefMenu("Match Height to", [this](const ItemRef& r) { MatchSelectionToTarget(r, MatchOp::kHeight); });
			drawRefMenu("Match Scale to",  [this](const ItemRef& r) { MatchSelectionToTarget(r, MatchOp::kScale); });
			ImGui::Separator();
			drawRefMenu("Fit Row Width Above", [this](const ItemRef& r) { FitRowToReference(r, true); });
			drawRefMenu("Fit Row Width Below", [this](const ItemRef& r) { FitRowToReference(r, false); });
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Align to Screen")) {
			if (ImGui::MenuItem("Screen Center H")) AlignSelectionToScreen(AlignOp::kCenterH);
			if (ImGui::MenuItem("Screen Center V")) AlignSelectionToScreen(AlignOp::kCenterV);
			if (ImGui::MenuItem("Safe Left"))       AlignSelectionToScreen(AlignOp::kLeft);
			if (ImGui::MenuItem("Safe Right"))      AlignSelectionToScreen(AlignOp::kRight);
			if (ImGui::MenuItem("Safe Top"))        AlignSelectionToScreen(AlignOp::kTop);
			if (ImGui::MenuItem("Safe Bottom"))     AlignSelectionToScreen(AlignOp::kBottom);
			ImGui::EndMenu();
		}

		ImGui::Separator();
		if (ImGui::MenuItem(ICON_FA_ARROW_ROTATE_LEFT "  Reset Selected")) {
			PushUndo();
			for (const auto& ref : _selection)
				ResetItem(ref);
		}

		ImGui::EndPopup();
		ImGui::PopFont();
	}
}
