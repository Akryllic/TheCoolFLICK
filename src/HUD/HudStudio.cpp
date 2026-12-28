#include "HUD/HudStudio.h"

#include "FUCK-Man.h"
#include "FUCK-Windows.h"

#include "ImGui/Util.h"

namespace HUD
{
	void HudStudio::BeginFrame(bool a_menuOpen, bool a_editMode, bool a_keepHudVisible, const std::vector<EditableWindowView>& a_windows)
	{
		_pluginViews = a_windows;
		_activeGuides.clear();

		auto* sf = ScaleformHUD::GetSingleton();
		sf->SetUiActivity(a_menuOpen, a_editMode, a_keepHudVisible, _previewHidden);
		sf->FlushLayout(false);

		if (a_menuOpen || a_editMode) {
			_baseSnaps = sf->GetSnapshots();
		} else {
			_baseSnaps.clear();
		}

		// Drop stale selections whose window was unregistered or hidden
		std::erase_if(_selection, [&](const ItemRef& a_ref) {
			if (a_ref.kind == ItemKind::kPluginWindow)
				return FindPluginView(a_ref.key) == nullptr;
			return FindBaseSnap(a_ref.key) == nullptr;
		});

		// Reconcile orphaned drag state if the mouse released or a dragged widget closed mid-drag
		const bool mouseReleased = !ImGui::IsMouseDown(ImGuiMouseButton_Left);
		const bool baseGone      = !_draggingBaseId.empty() && FindBaseSnap(_draggingBaseId) == nullptr;
		const bool pluginGone    = !_draggingPluginKey.empty() && FindPluginView(_draggingPluginKey) == nullptr;
		if (mouseReleased || baseGone || pluginGone || (_isGroupDragging && _selection.empty())) {
			const bool wasDragging = _isGroupDragging;
			_isGroupDragging       = false;
			_draggingBaseId.clear();
			_draggingPluginKey.clear();
			_dragAccum = { 0.0f, 0.0f };
			if (wasDragging) {
				FUCKMan::GetSingleton()->SaveWorkspace();
				sf->SaveLayout();
			}
		}

		if (a_editMode && !_presetsLoaded) {
			RefreshPresets();
		}
	}

	void HudStudio::ClearInteractions()
	{
		_isGroupDragging = false;
		_draggingBaseId.clear();
		_draggingPluginKey.clear();
		_marqueeActive    = false;
		_openContextPopup = false;
		_hasPendingUndo   = false;
		_activeGuides.clear();
		for (auto& [id, inter] : _baseInteractions) {
			inter.resize = {};
			inter.rotate = {};
		}
		ScaleformHUD::GetSingleton()->FlushLayout(true);
	}

	void HudStudio::OnPreLoadGame()
	{
		ClearInteractions();
		_selection.clear();
		_pluginViews.clear();
		_baseSnaps.clear();
		_undoStack.clear();
		_redoStack.clear();
		_presetsLoaded = false;
	}

	const EditableWindowView* HudStudio::FindPluginView(std::string_view a_key) const
	{
		for (const auto& v : _pluginViews) {
			if (v.key == a_key)
				return &v;
		}
		return nullptr;
	}

	const BaseHudElementSnapshot* HudStudio::FindBaseSnap(std::string_view a_id) const
	{
		for (const auto& s : _baseSnaps) {
			if (s.id == a_id && s.present)
				return &s;
		}
		return nullptr;
	}

	bool HudStudio::GetItemRect(const ItemRef& a_ref, ImVec2& a_min, ImVec2& a_max) const
	{
		if (a_ref.kind == ItemKind::kPluginWindow) {
			if (const auto* v = FindPluginView(a_ref.key)) {
				a_min = v->bodyMin;
				a_max = v->bodyMax;
				return (a_max.x - a_min.x) > 1.0f && (a_max.y - a_min.y) > 1.0f;
			}
			return false;
		}
		if (const auto* s = FindBaseSnap(a_ref.key)) {
			a_min = s->screenMin;
			a_max = s->screenMax;
			return (a_max.x - a_min.x) > 1.0f && (a_max.y - a_min.y) > 1.0f;
		}
		return false;
	}

	bool HudStudio::IsItemLocked(const ItemRef& a_ref) const
	{
		if (a_ref.kind == ItemKind::kPluginWindow) {
			const auto* v = FindPluginView(a_ref.key);
			return v && v->state && v->state->locked;
		}
		const auto* s = FindBaseSnap(a_ref.key);
		return s && s->state.locked;
	}

	bool HudStudio::IsBaseParentMoving(std::string_view a_parentId) const
	{
		if (a_parentId.empty())
			return false;
		const ItemRef parentRef{ ItemKind::kBaseHud, std::string(a_parentId) };
		return IsSelected(parentRef) && !IsItemLocked(parentRef);
	}

	bool HudStudio::IsItemControlledBySelectedParent(const ItemRef& a_ref) const
	{
		if (a_ref.kind != ItemKind::kBaseHud)
			return false;
		const auto* s = FindBaseSnap(a_ref.key);
		return s && IsBaseParentMoving(s->parentId);
	}

	std::string HudStudio::GetItemLabel(const ItemRef& a_ref) const
	{
		if (a_ref.kind == ItemKind::kPluginWindow) {
			if (const auto* v = FindPluginView(a_ref.key))
				return v->label;
			return a_ref.key;
		}
		if (const auto* s = FindBaseSnap(a_ref.key))
			return s->label;
		return a_ref.key;
	}

	bool HudStudio::IsSelected(const ItemRef& a_ref) const
	{
		return std::ranges::find(_selection, a_ref) != _selection.end();
	}

	bool HudStudio::IsPluginWindowSelected(const std::string& a_key) const
	{
		return IsSelected({ ItemKind::kPluginWindow, a_key });
	}

	bool HudStudio::IsPluginWindowPrimary(const std::string& a_key) const
	{
		return !_selection.empty() && _selection.front().kind == ItemKind::kPluginWindow && _selection.front().key == a_key;
	}

	void HudStudio::SelectSingle(const ItemRef& a_ref)
	{
		_selection.clear();
		_selection.push_back(a_ref);
	}

	void HudStudio::ToggleSelection(const ItemRef& a_ref)
	{
		auto it = std::ranges::find(_selection, a_ref);
		if (it != _selection.end()) {
			_selection.erase(it);
		} else {
			_selection.push_back(a_ref);
		}
	}

	void HudStudio::ClearSelection()
	{
		_selection.clear();
	}

	void HudStudio::MoveItemByDelta(const ItemRef& a_ref, float a_dx, float a_dy)
	{
		if (std::abs(a_dx) < 1e-4f && std::abs(a_dy) < 1e-4f)
			return;
		if (IsItemLocked(a_ref))
			return;

		if (a_ref.kind == ItemKind::kPluginWindow) {
			for (auto& v : _pluginViews) {
				if (v.key == a_ref.key && v.state) {
					if (!v.state->hasLoadedPos) {
						v.state->pos = (v.defaultPos.x >= 0.0f && v.defaultPos.y >= 0.0f) ?
						                   v.defaultPos :
						                   ImVec2{ v.anchorRight ? v.bodyMax.x : v.bodyMin.x, v.bodyMin.y };
					}
					v.state->pos.x       += a_dx;
					v.state->pos.y       += a_dy;
					v.state->hasLoadedPos = true;
					v.bodyMin.x          += a_dx;
					v.bodyMax.x          += a_dx;
					v.bodyMin.y          += a_dy;
					v.bodyMax.y          += a_dy;
					FUCKMan::GetSingleton()->SaveWorkspace();
					break;
				}
			}
		} else {
			ScaleformHUD::GetSingleton()->MoveByScreenDelta(a_ref.key, a_dx, a_dy);
			for (auto& s : _baseSnaps) {
				if (s.id == a_ref.key || s.parentId == a_ref.key) {
					s.screenMin.x += a_dx;
					s.screenMax.x += a_dx;
					s.screenMin.y += a_dy;
					s.screenMax.y += a_dy;
				}
			}
		}
	}

	void HudStudio::MoveSelectionByDelta(float a_dx, float a_dy)
	{
		for (const auto& ref : _selection) {
			// Skip Scaleform child clips whose parent clip is also moving in this selection
			if (IsItemControlledBySelectedParent(ref))
				continue;
			MoveItemByDelta(ref, a_dx, a_dy);
		}
	}

	void HudStudio::ApplyAxisAndSnap(const ImVec2& a_rawDelta, bool a_shiftHeld, bool a_altHeld, const ImVec2& a_groupMin, float& a_outDx, float& a_outDy)
	{
		_dragAccum.x += a_rawDelta.x;
		_dragAccum.y += a_rawDelta.y;

		float targetDx = _dragAccum.x;
		float targetDy = _dragAccum.y;
		bool  lockX    = false;
		bool  lockY    = false;

		// Shift constrains motion strictly along whichever axis moved further since drag start
		if (a_shiftHeld) {
			if (std::abs(targetDx) >= std::abs(targetDy)) {
				targetDy = 0.0f;
				lockY    = true;
			} else {
				targetDx = 0.0f;
				lockX    = true;
			}
		}

		ImVec2      propMin{ _dragStartMin.x + targetDx, _dragStartMin.y + targetDy };
		ImVec2      propMax{ _dragStartMax.x + targetDx, _dragStartMax.y + targetDy };
		const float propW = propMax.x - propMin.x;
		const float propH = propMax.y - propMin.y;

		if (_snapEnabled && !a_altHeld) {
			const float resScale  = FUCK::GetResolutionScale();
			const float threshold = 6.0f * resScale;
			const float gapPx     = _snapGap * resScale;
			const auto  disp      = ImGui::GetIO().DisplaySize;

			float     bestAbsX = threshold + 1.0f;
			float     bestFixX = 0.0f;
			SnapGuide guideX{};
			bool      hasSnapX = false;

			float     bestAbsY = threshold + 1.0f;
			float     bestFixY = 0.0f;
			SnapGuide guideY{};
			bool      hasSnapY = false;

			const float propCx = propMin.x + propW * 0.5f;
			const float propCy = propMin.y + propH * 0.5f;

			auto trySnapX = [&](float a_srcVal, float a_dstVal, float a_spanMin, float a_spanMax, std::string a_badge) {
				if (lockX)
					return;
				const float d = a_dstVal - a_srcVal;
				if (std::abs(d) < bestAbsX) {
					bestAbsX = std::abs(d);
					bestFixX = d;
					guideX   = { true, a_dstVal, a_spanMin, a_spanMax, std::move(a_badge) };
					hasSnapX = true;
				}
			};
			auto trySnapY = [&](float a_srcVal, float a_dstVal, float a_spanMin, float a_spanMax, std::string a_badge) {
				if (lockY)
					return;
				const float d = a_dstVal - a_srcVal;
				if (std::abs(d) < bestAbsY) {
					bestAbsY = std::abs(d);
					bestFixY = d;
					guideY   = { false, a_dstVal, a_spanMin, a_spanMax, std::move(a_badge) };
					hasSnapY = true;
				}
			};

			// Screen center, edges, and 5% safe margins
			const float safeX = disp.x * 0.05f;
			const float safeY = disp.y * 0.05f;
			trySnapX(propCx, disp.x * 0.5f, 0.0f, disp.y, "Center");
			trySnapY(propCy, disp.y * 0.5f, 0.0f, disp.x, "Center");
			trySnapX(propMin.x, 0.0f, 0.0f, disp.y, "");
			trySnapX(propMax.x, disp.x, 0.0f, disp.y, "");
			trySnapY(propMin.y, 0.0f, 0.0f, disp.x, "");
			trySnapY(propMax.y, disp.y, 0.0f, disp.x, "");
			trySnapX(propMin.x, safeX, 0.0f, disp.y, "Safe");
			trySnapX(propMax.x, disp.x - safeX, 0.0f, disp.y, "Safe");
			trySnapY(propMin.y, safeY, 0.0f, disp.x, "Safe");
			trySnapY(propMax.y, disp.y - safeY, 0.0f, disp.x, "Safe");

			auto testRect = [&](const ImVec2& a_oMin, const ImVec2& a_oMax) {
				if ((a_oMax.x - a_oMin.x) <= 1.0f || (a_oMax.y - a_oMin.y) <= 1.0f)
					return;
				const float oCx = (a_oMin.x + a_oMax.x) * 0.5f;
				const float oCy = (a_oMin.y + a_oMax.y) * 0.5f;

				const float spanYMin = std::min(propMin.y, a_oMin.y);
				const float spanYMax = std::max(propMax.y, a_oMax.y);
				const float spanXMin = std::min(propMin.x, a_oMin.x);
				const float spanXMax = std::max(propMax.x, a_oMax.x);

				trySnapX(propMin.x, a_oMin.x, spanYMin, spanYMax, "");
				trySnapX(propMax.x, a_oMax.x, spanYMin, spanYMax, "");
				trySnapX(propMin.x, a_oMax.x, spanYMin, spanYMax, "0 px");
				trySnapX(propMax.x, a_oMin.x, spanYMin, spanYMax, "0 px");
				trySnapX(propCx, oCx, spanYMin, spanYMax, "");

				trySnapY(propMin.y, a_oMin.y, spanXMin, spanXMax, "");
				trySnapY(propMax.y, a_oMax.y, spanXMin, spanXMax, "");
				trySnapY(propMin.y, a_oMax.y, spanXMin, spanXMax, "0 px");
				trySnapY(propMax.y, a_oMin.y, spanXMin, spanXMax, "0 px");
				trySnapY(propCy, oCy, spanXMin, spanXMax, "");

				if (gapPx > 0.5f) {
					const std::string gapTag = std::format("{} px", static_cast<int>(std::round(_snapGap)));
					trySnapX(propMin.x, a_oMax.x + gapPx, spanYMin, spanYMax, gapTag);
					trySnapX(propMax.x, a_oMin.x - gapPx, spanYMin, spanYMax, gapTag);
					trySnapY(propMin.y, a_oMax.y + gapPx, spanXMin, spanXMax, gapTag);
					trySnapY(propMax.y, a_oMin.y - gapPx, spanXMin, spanXMax, gapTag);
				}
			};

			// Snap against all non-selected plugin editable windows
			for (const auto& v : _pluginViews) {
				if (IsSelected({ ItemKind::kPluginWindow, v.key }))
					continue;
				testRect(v.bodyMin, v.bodyMax);
			}

			// Snap against active Base HUD elements (or all when Show All is enabled)
			for (const auto& s : _baseSnaps) {
				if (!s.present || IsSelected({ ItemKind::kBaseHud, s.id }) || IsBaseParentMoving(s.parentId))
					continue;
				if (!s.activelyVisible && !_previewHidden && !s.state.IsModified())
					continue;
				testRect(s.screenMin, s.screenMax);
			}

			// Grid fallback when no edge/center/gap snap won
			if (_gridStep > 0) {
				const float step = static_cast<float>(_gridStep) * resScale;
				if (!hasSnapX && !lockX) {
					const float snappedX = std::round(propMin.x / step) * step;
					if (std::abs(snappedX - propMin.x) <= threshold) {
						bestFixX = snappedX - propMin.x;
						hasSnapX = true;
					}
				}
				if (!hasSnapY && !lockY) {
					const float snappedY = std::round(propMin.y / step) * step;
					if (std::abs(snappedY - propMin.y) <= threshold) {
						bestFixY = snappedY - propMin.y;
						hasSnapY = true;
					}
				}
			}

			if (hasSnapX) {
				propMin.x += bestFixX;
				if (!guideX.badge.empty() || guideX.spanMax > guideX.spanMin)
					_activeGuides.push_back(guideX);
			}
			if (hasSnapY) {
				propMin.y += bestFixY;
				if (!guideY.badge.empty() || guideY.spanMax > guideY.spanMin)
					_activeGuides.push_back(guideY);
			}
		}

		a_outDx = propMin.x - a_groupMin.x;
		a_outDy = propMin.y - a_groupMin.y;
	}

	void HudStudio::OnPluginWindowClick(const std::string& a_key, bool a_shiftHeld)
	{
		const ItemRef ref{ ItemKind::kPluginWindow, a_key };
		if (a_shiftHeld) {
			ToggleSelection(ref);
		} else if (!IsSelected(ref)) {
			SelectSingle(ref);
		}
	}

	bool HudStudio::ComputeUnlockedSelectionBounds(ImVec2& a_outMin, ImVec2& a_outMax) const
	{
		ImVec2 gMin{ FLT_MAX, FLT_MAX };
		ImVec2 gMax{ -FLT_MAX, -FLT_MAX };
		for (const auto& item : _selection) {
			if (IsItemLocked(item))
				continue;
			ImVec2 iMin, iMax;
			if (GetItemRect(item, iMin, iMax)) {
				gMin.x = std::min(gMin.x, iMin.x);
				gMin.y = std::min(gMin.y, iMin.y);
				gMax.x = std::max(gMax.x, iMax.x);
				gMax.y = std::max(gMax.y, iMax.y);
			}
		}
		if (gMin.x > gMax.x)
			return false;
		a_outMin = gMin;
		a_outMax = gMax;
		return true;
	}

	void HudStudio::BeginGroupDrag(const ItemRef& a_ref)
	{
		if (!IsSelected(a_ref))
			SelectSingle(a_ref);

		ImVec2 gMin, gMax;
		if (!ComputeUnlockedSelectionBounds(gMin, gMax))
			return;

		PushUndo();
		_isGroupDragging = true;
		_dragAccum       = { 0.0f, 0.0f };
		_dragStartMin    = gMin;
		_dragStartMax    = gMax;
	}

	void HudStudio::OnPluginWindowDragStart(const std::string& a_key)
	{
		BeginGroupDrag({ ItemKind::kPluginWindow, a_key });
		if (_isGroupDragging)
			_draggingPluginKey = a_key;
	}

	void HudStudio::OnPluginWindowDragDelta(const std::string& a_key, const ImVec2& a_rawDelta, bool a_shiftHeld, bool a_altHeld)
	{
		if (!_isGroupDragging)
			OnPluginWindowDragStart(a_key);
		if (!_isGroupDragging)
			return;

		ImVec2 gMin, gMax;
		if (!ComputeUnlockedSelectionBounds(gMin, gMax))
			return;

		float dx = 0.0f;
		float dy = 0.0f;
		ApplyAxisAndSnap(a_rawDelta, a_shiftHeld, a_altHeld, gMin, dx, dy);
		MoveSelectionByDelta(dx, dy);
	}

	void HudStudio::OnPluginWindowDragEnd()
	{
		_isGroupDragging = false;
		_draggingPluginKey.clear();
		_dragAccum = { 0.0f, 0.0f };
		FUCKMan::GetSingleton()->SaveWorkspace();
		ScaleformHUD::GetSingleton()->SaveLayout();
	}

	void HudStudio::OnPluginWindowTransformStart()
	{
		PushUndo();
	}

	void HudStudio::OnPluginWindowRightClick(const std::string& a_key)
	{
		const ItemRef ref{ ItemKind::kPluginWindow, a_key };
		if (!IsSelected(ref))
			SelectSingle(ref);
		_contextTarget    = ref;
		_openContextPopup = true;
	}

	HudStudio::UndoEntry HudStudio::CaptureUndoEntry() const
	{
		UndoEntry entry;
		for (const auto& v : _pluginViews) {
			if (!v.state)
				continue;
			PluginLayoutSnap snap;
			snap.pos          = v.state->pos;
			snap.hasLoadedPos = v.state->hasLoadedPos;
			snap.scale        = v.state->scale;
			snap.rotation     = v.state->rotation;
			snap.opacity      = v.state->opacity;
			snap.locked       = v.state->locked;
			entry.plugins.emplace(v.key, snap);
		}
		entry.baseHud = ScaleformHUD::GetSingleton()->GetAllOverrides();
		return entry;
	}

	void HudStudio::ApplyUndoEntry(const UndoEntry& a_entry)
	{
		for (const auto& [key, snap] : a_entry.plugins) {
			auto it = s_windowStates.find(key);
			if (it == s_windowStates.end())
				continue;
			auto& st        = it->second;
			st.pos          = snap.pos;
			st.hasLoadedPos = snap.hasLoadedPos;
			st.scale        = snap.scale;
			st.rotation     = snap.rotation;
			st.opacity      = snap.opacity;
			st.locked       = snap.locked;
			st.pinCorner    = -1;
		}
		FUCKMan::GetSingleton()->SaveWorkspace();
		ScaleformHUD::GetSingleton()->ReplaceAllOverrides(a_entry.baseHud);
	}

	void HudStudio::BeginPendingUndo()
	{
		_pendingUndo    = CaptureUndoEntry();
		_hasPendingUndo = true;
	}

	void HudStudio::CommitPendingUndo()
	{
		if (!_hasPendingUndo)
			return;
		_undoStack.push_back(std::move(_pendingUndo));
		if (_undoStack.size() > kMaxUndo)
			_undoStack.erase(_undoStack.begin());
		_redoStack.clear();
		_hasPendingUndo = false;
	}

	void HudStudio::PushUndo()
	{
		_undoStack.push_back(CaptureUndoEntry());
		if (_undoStack.size() > kMaxUndo)
			_undoStack.erase(_undoStack.begin());
		_redoStack.clear();
		_hasPendingUndo = false;
	}

	void HudStudio::Undo()
	{
		if (_undoStack.empty())
			return;
		_redoStack.push_back(CaptureUndoEntry());
		auto entry = std::move(_undoStack.back());
		_undoStack.pop_back();
		ApplyUndoEntry(entry);
	}

	void HudStudio::Redo()
	{
		if (_redoStack.empty())
			return;
		_undoStack.push_back(CaptureUndoEntry());
		auto entry = std::move(_redoStack.back());
		_redoStack.pop_back();
		ApplyUndoEntry(entry);
	}

	void HudStudio::HandleKeyboardShortcuts(bool a_editMode, float a_uiScale)
	{
		const auto& io = ImGui::GetIO();
		if (io.WantTextInput)
			return;

		// Undo / Redo (Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z)
		if (io.KeyCtrl) {
			if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
				if (io.KeyShift)
					Redo();
				else
					Undo();
				return;
			}
			if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
				Redo();
				return;
			}
		}

		// Pixel-exact nudging for selected items in HUD Edit Mode (Arrows or WASD, Shift = 10x)
		if (!a_editMode || _selection.empty() || io.KeyCtrl || io.KeyAlt)
			return;

		const float step = (io.KeyShift ? 10.0f : 1.0f) * a_uiScale;
		float       dx   = 0.0f;
		float       dy   = 0.0f;
		if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true) || ImGui::IsKeyPressed(ImGuiKey_A, true))
			dx -= step;
		if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, true) || ImGui::IsKeyPressed(ImGuiKey_D, true))
			dx += step;
		if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true) || ImGui::IsKeyPressed(ImGuiKey_W, true))
			dy -= step;
		if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true) || ImGui::IsKeyPressed(ImGuiKey_S, true))
			dy += step;

		if (dx != 0.0f || dy != 0.0f) {
			// Coalesce continuous key repeats into a single Undo snapshot
			const double now = ImGui::GetTime();
			if (now - _lastNudgeTime > 0.6)
				PushUndo();
			_lastNudgeTime = now;
			MoveSelectionByDelta(dx, dy);
		}
	}

	void HudStudio::DrawCanvasBackground(bool a_editMode, float a_uiScale)
	{
		if (a_editMode) {
			DrawGridOverlay(a_uiScale);
			DrawBaseHudCanvas(a_uiScale);
		}
	}

	void HudStudio::DrawOverlay(bool a_editMode, float a_uiScale)
	{
		if (a_editMode) {
			DrawMarqueeSelection();
			DrawToolbar(a_uiScale);
			DrawInspector(a_uiScale);
		}

		// Active snap guides and right-click context menu work in both HUD Edit Mode and standard menu
		DrawSnapGuides(a_uiScale);
		DrawContextMenu(a_uiScale);
		HandleKeyboardShortcuts(a_editMode, a_uiScale);
	}
}
