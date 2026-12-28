#pragma once

#include "HUD/ScaleformHUD.h"

struct WindowState;

namespace HUD
{
	enum class ItemKind : std::uint8_t
	{
		kPluginWindow = 0,
		kBaseHud      = 1
	};

	struct ItemRef
	{
		ItemKind    kind = ItemKind::kPluginWindow;
		std::string key;  // "Plugin|WindowId" for plugin windows, element id for base HUD

		bool operator==(const ItemRef& a_rhs) const noexcept
		{
			return kind == a_rhs.kind && key == a_rhs.key;
		}
	};

	// Live screen-space descriptor of an editable plugin widget collected each frame under frameLock
	struct EditableWindowView
	{
		std::string  key;
		std::string  pluginName;
		std::string  windowId;
		std::string  label;
		WindowState* state       = nullptr;
		ImVec2       defaultPos{ -1.0f, -1.0f };
		ImVec2       bodyMin{ 0.0f, 0.0f };
		ImVec2       bodyMax{ 0.0f, 0.0f };
		bool         open        = false;
		bool         scalable    = false;
		bool         rotatable   = false;
		bool         anchorRight = false;
		bool         autoResize  = false;
	};

	// Unified HUD Studio controller providing snapping, multi-select, alignment, size matching, Base HUD editing, Undo/Redo, and Presets.
	// Runs exclusively on the render thread under ImGui::Renderer::frameLock (never calls Scaleform directly).
	class HudStudio : public REX::Singleton<HudStudio>
	{
	public:
		// Called once per frame at the top of FUCKMan::Draw() before plugin windows draw
		void BeginFrame(bool a_menuOpen, bool a_editMode, bool a_keepHudVisible, const std::vector<EditableWindowView>& a_windows);

		// Called by FUCK-Windows.cpp inside UpdateEditableWindow() for each kEditable plugin widget
		void OnPluginWindowClick(const std::string& a_key, bool a_shiftHeld);
		void OnPluginWindowDragStart(const std::string& a_key);
		void OnPluginWindowDragDelta(const std::string& a_key, const ImVec2& a_rawDelta, bool a_shiftHeld, bool a_altHeld);
		void OnPluginWindowDragEnd();
		void OnPluginWindowTransformStart();
		void OnPluginWindowRightClick(const std::string& a_key);

		bool IsPluginWindowSelected(const std::string& a_key) const;
		bool IsPluginWindowPrimary(const std::string& a_key) const;
		bool IsGroupDragging() const { return _isGroupDragging; }

		// Called before DrawPluginWindows() so grid and Base HUD canvas sit cleanly behind plugin widgets
		void DrawCanvasBackground(bool a_editMode, float a_uiScale);

		// Called after DrawPluginWindows() so toolbar, inspector, marquee, snap guides, and context menu sit on top
		void DrawOverlay(bool a_editMode, float a_uiScale);

		// Called on menu close, exiting HUD Edit Mode, or pre-load
		void ClearInteractions();
		void OnPreLoadGame();

		bool IsPreviewHidden() const { return _previewHidden; }
		bool IsEditingBaseHud() const { return _editBaseHud; }

	private:
		struct SnapGuide
		{
			bool        vertical = true;
			float       coord    = 0.0f;
			float       spanMin  = 0.0f;
			float       spanMax  = 0.0f;
			std::string badge;
		};

		struct ItemBounds
		{
			ItemRef     ref;
			std::string label;
			ImVec2      min{ 0.0f, 0.0f };
			ImVec2      max{ 0.0f, 0.0f };
			bool        locked = false;
		};

		struct PluginLayoutSnap
		{
			ImVec2 pos{ -1.0f, -1.0f };
			bool   hasLoadedPos = false;
			float  scale        = 1.0f;
			float  rotation     = 0.0f;
			float  opacity      = 1.0f;
			bool   locked       = false;
		};

		struct UndoEntry
		{
			StringMap<PluginLayoutSnap> plugins;
			StringMap<BaseHudOverride>  baseHud;
		};

		struct BaseHudInteraction
		{
			FUCK::EditorResizeState resize;
			float                   resizeStartScaleX = 1.0f;
			float                   resizeStartScaleY = 1.0f;
			FUCK::EditorRotateState rotate;
			float                   rotateStart       = 0.0f;
		};

		// Item lookup & selection
		const EditableWindowView*     FindPluginView(std::string_view a_key) const;
		const BaseHudElementSnapshot* FindBaseSnap(std::string_view a_id) const;
		bool                          GetItemRect(const ItemRef& a_ref, ImVec2& a_min, ImVec2& a_max) const;
		bool                          IsItemLocked(const ItemRef& a_ref) const;
		bool                          IsBaseParentMoving(std::string_view a_parentId) const;
		bool                          IsItemControlledBySelectedParent(const ItemRef& a_ref) const;
		std::string                   GetItemLabel(const ItemRef& a_ref) const;

		bool IsSelected(const ItemRef& a_ref) const;
		void SelectSingle(const ItemRef& a_ref);
		void ToggleSelection(const ItemRef& a_ref);
		void ClearSelection();

		// Core transforms
		bool ComputeUnlockedSelectionBounds(ImVec2& a_outMin, ImVec2& a_outMax) const;
		void BeginGroupDrag(const ItemRef& a_ref);
		void MoveItemByDelta(const ItemRef& a_ref, float a_dx, float a_dy);
		void MoveSelectionByDelta(float a_dx, float a_dy);
		void ApplyAxisAndSnap(const ImVec2& a_rawDelta, bool a_shiftHeld, bool a_altHeld, const ImVec2& a_groupMin, float& a_outDx, float& a_outDy);
		void ResetItem(const ItemRef& a_ref);

		// Studio operations (all push Undo first)
		enum class AlignOp
		{
			kLeft,
			kCenterH,
			kRight,
			kTop,
			kCenterV,
			kBottom,
			kAboveGap,
			kBelowGap,
			kLeftOfGap,
			kRightOfGap
		};

		enum class MatchOp
		{
			kScale,
			kWidth,
			kHeight
		};

		void AlignSelection(AlignOp a_op);
		void AlignSelectionToTarget(const ItemRef& a_target, AlignOp a_op, bool a_pushUndo = true);
		void AlignSelectionToScreen(AlignOp a_op);
		void MatchSelectionToTarget(const ItemRef& a_target, MatchOp a_op);
		void PackSelection(bool a_horizontal);
		void FitRowToReference(const ItemRef& a_reference, bool a_placeAbove);

		// Undo / Redo
		UndoEntry CaptureUndoEntry() const;
		void      ApplyUndoEntry(const UndoEntry& a_entry);
		void      BeginPendingUndo();
		void      CommitPendingUndo();
		void      PushUndo();
		bool      CanUndo() const { return !_undoStack.empty(); }
		bool      CanRedo() const { return !_redoStack.empty(); }
		void      Undo();
		void      Redo();

		// Presets
		void RefreshPresets();
		bool SavePreset(std::string_view a_name);
		bool LoadPreset(std::string_view a_name);
		bool DeletePreset(std::string_view a_name);

		// Rendering sub-layers
		void DrawGridOverlay(float a_uiScale);
		void DrawBaseHudCanvas(float a_uiScale);
		void DrawMarqueeSelection();
		void DrawSnapGuides(float a_uiScale);
		void DrawContextMenu(float a_uiScale);
		void DrawToolbar(float a_uiScale);
		void DrawInspector(float a_uiScale);
		void HandleKeyboardShortcuts(bool a_editMode, float a_uiScale);

		// Per-frame cached items (rebuilt in BeginFrame under frameLock)
		std::vector<EditableWindowView>     _pluginViews;
		std::vector<BaseHudElementSnapshot> _baseSnaps;
		std::vector<SnapGuide>              _activeGuides;

		// Selection & drag state
		std::vector<ItemRef> _selection;
		bool                 _isGroupDragging = false;
		std::string          _draggingPluginKey;
		ImVec2               _dragAccum{ 0.0f, 0.0f };
		ImVec2               _dragStartMin{ 0.0f, 0.0f };
		ImVec2               _dragStartMax{ 0.0f, 0.0f };
		ItemRef              _contextTarget;
		bool                 _openContextPopup = false;

		// Base HUD element drag/resize/rotate state
		StringMap<BaseHudInteraction> _baseInteractions;
		std::string                   _draggingBaseId;
		bool                          _linkBaseScale = true;

		// Marquee selection
		bool   _marqueeActive = false;
		ImVec2 _marqueeStart{ 0.0f, 0.0f };
		ImVec2 _marqueeEnd{ 0.0f, 0.0f };

		// Studio settings
		bool  _snapEnabled     = true;
		int   _gridStep        = 0;     // 0=Off, 4, 8, 16
		float _snapGap         = 8.0f;  // spacing gap in 1080p-scaled px
		bool  _editBaseHud     = true;
		bool  _previewHidden   = false;
		bool  _showInspector   = true;
		bool  _toolbarPosInit  = false;
		bool  _inspectorPosInit = false;

		// Undo / Redo stacks
		static constexpr std::size_t kMaxUndo = 32;
		std::vector<UndoEntry>       _undoStack;
		std::vector<UndoEntry>       _redoStack;
		bool                         _hasPendingUndo = false;
		UndoEntry                    _pendingUndo;
		double                       _lastNudgeTime = -10.0;

		// Presets UI state
		bool                     _presetsLoaded = false;
		std::vector<std::string> _presetNames;
		int                      _selectedPreset = -1;
		char                     _presetNameBuf[64]{};
	};
}
