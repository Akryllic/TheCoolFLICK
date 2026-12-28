#include "HUD/HudStudio.h"

#include "FUCK-Man.h"
#include "FUCK-Windows.h"

#include "ImGui/Styles.h"
#include "ImGui/Util.h"
#include "ImGui/Widgets.h"

#include "API/IconsFontAwesome6.h"

namespace HUD
{
	void HudStudio::DrawToolbar(float a_uiScale)
	{
		auto*      manager = FUCKMan::GetSingleton();
		const auto disp    = ImGui::GetIO().DisplaySize;

		if (!_toolbarPosInit) {
			ImGui::SetNextWindowPos({ disp.x * 0.5f, 16.0f * a_uiScale }, ImGuiCond_FirstUseEver, { 0.5f, 0.0f });
			_toolbarPosInit = true;
		}

		constexpr ImGuiWindowFlags kBarFlags =
			ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
			ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;

		ImGui::PushFont(nullptr, std::max(13.0f, 18.0f * a_uiScale));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 10.0f * a_uiScale, 6.0f * a_uiScale });
		const bool themedBg = ImGui::PushThemedWindowBg();
		const bool visible  = ImGui::Begin("##FUCK_HudStudioToolbar", nullptr, kBarFlags);
		ImGui::PopThemedWindowBg(themedBg);

		if (visible) {
			ImGui::ExtendWindowPastBorder();

			auto toggleBtn = [&](const char* a_label, bool a_active, const char* a_tt) -> bool {
				if (a_active) {
					ImVec4 border = ImGui::GetStyleColorVec4(ImGuiCol_Border);
					ImVec4 fill{ border.x * 0.28f, border.y * 0.28f, border.z * 0.28f, 0.92f };
					ImVec4 hov{ border.x * 0.36f, border.y * 0.36f, border.z * 0.36f, 0.96f };
					ImGui::PushStyleColor(ImGuiCol_Button, fill);
					ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hov);
					ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(border.x, border.y, border.z, 1.0f));
				}
				const bool clicked = ImGui::Button(a_label);
				if (a_active)
					ImGui::PopStyleColor(3);
				if (a_tt)
					FUCK::SetTooltip(a_tt);
				return clicked;
			};

			if (ImGui::Button(ICON_FA_XMARK " Exit HUD Studio"))
				manager->SetHudEditMode(false);
			FUCK::SetTooltip("Return to the F.U.C.K. menu (or press Escape).");

			ImGui::SameLine();
			if (toggleBtn(ICON_FA_MAGNET " Snap", _snapEnabled, "Snap edges, centers, and gaps to widgets, Base HUD, and screen. Hold Alt while dragging to bypass."))
				_snapEnabled = !_snapEnabled;

			ImGui::SameLine();
			const char* gridLabel = _gridStep == 0 ? ICON_FA_BORDER_ALL " Grid: Off" :
			                        _gridStep == 4 ? ICON_FA_BORDER_ALL " Grid: 4px" :
			                        _gridStep == 8 ? ICON_FA_BORDER_ALL " Grid: 8px" :
			                                         ICON_FA_BORDER_ALL " Grid: 16px";
			if (toggleBtn(gridLabel, _gridStep > 0, "Cycle snap grid overlay (Off / 4 / 8 / 16 px)."))
				_gridStep = (_gridStep == 0) ? 8 : (_gridStep == 8) ? 16 : (_gridStep == 16) ? 4 : 0;

			ImGui::SameLine();
			const float gapFieldW = ImGui::CalcTextSize("Gap 64px").x + ImGui::GetStyle().FramePadding.x * 2.0f + 12.0f * a_uiScale;
			ImGui::SetNextItemWidth(gapFieldW);
			ImGui::DragFloat("##StudioGap", &_snapGap, 0.5f, 0.0f, 64.0f, "Gap %.0fpx");
			FUCK::SetTooltip("Target spacing gap used for magnetic snapping, Pack Row/Column, and Fit Row Width.");

			ImGui::SameLine();
			if (toggleBtn(ICON_FA_LAYER_GROUP " Base HUD", _editBaseHud, "Enable interactive editing of Skyrim's base HUD and Scaleform mod widgets (Health, Compass, survival icons, etc.)."))
				_editBaseHud = !_editBaseHud;

			ImGui::SameLine();
			if (toggleBtn(_previewHidden ? ICON_FA_EYE " Show All" : ICON_FA_EYE_SLASH " Show All", _previewHidden, "Show inactive or transient Base HUD elements (Subtitles, Quest Banner, Notifications, Enemy Health, etc.)."))
				_previewHidden = !_previewHidden;

			ImGui::SameLine();
			const bool pauseEdit = manager->GetHudEditPause();
			if (toggleBtn(pauseEdit ? ICON_FA_PAUSE " Paused" : ICON_FA_PLAY " Live", pauseEdit, "Freeze game time while in HUD Studio."))
				manager->SetHudEditPause(!pauseEdit);

			ImGui::SameLine();
			ImGui::BeginDisabled(!CanUndo());
			if (ImGui::Button(ICON_FA_ROTATE_LEFT "##HudUndo"))
				Undo();
			FUCK::SetTooltip("Undo (Ctrl+Z)");
			ImGui::EndDisabled();

			ImGui::SameLine();
			ImGui::BeginDisabled(!CanRedo());
			if (ImGui::Button(ICON_FA_ROTATE_RIGHT "##HudRedo"))
				Redo();
			FUCK::SetTooltip("Redo (Ctrl+Y)");
			ImGui::EndDisabled();

			ImGui::SameLine();
			if (toggleBtn(ICON_FA_SLIDERS " Inspector", _showInspector, "Toggle the HUD Studio Inspector, Element List, and Presets panel."))
				_showInspector = !_showInspector;
		}
		ImGui::End();
		ImGui::PopStyleVar();
		ImGui::PopFont();
	}

	void HudStudio::DrawInspector(float a_uiScale)
	{
		if (!_showInspector)
			return;

		ImGui::PushFont(nullptr, std::max(13.0f, 18.0f * a_uiScale));
		const auto  disp   = ImGui::GetIO().DisplaySize;
		const float panelW = std::max(380.0f * a_uiScale, ImGui::GetFontSize() * 21.0f);
		const float panelH = std::min(disp.y * 0.72f, 680.0f * a_uiScale);

		if (!_inspectorPosInit) {
			ImGui::SetNextWindowPos({ disp.x - panelW - 20.0f * a_uiScale, 112.0f * a_uiScale }, ImGuiCond_FirstUseEver);
			ImGui::SetNextWindowSize({ panelW, panelH }, ImGuiCond_FirstUseEver);
			_inspectorPosInit = true;
		}

		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 10.0f * a_uiScale, 8.0f * a_uiScale });
		const bool themedBg = ImGui::PushThemedWindowBg();
		const bool visible  = ImGui::Begin("##FUCK_HudInspector", &_showInspector, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
		ImGui::PopThemedWindowBg(themedBg);

		if (visible) {
			ImGui::ExtendWindowPastBorder();

			// Custom themed header row matching F.U.C.K. window chrome (avoids invisible default title bar)
			ImGui::TextUnformatted(ICON_FA_SLIDERS "  HUD Studio");
			const float closeW = ImGui::CalcTextSize(ICON_FA_XMARK).x + ImGui::GetStyle().FramePadding.x * 2.0f;
			ImGui::SameLine(std::max(0.0f, ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - closeW));
			if (ImGui::SmallButton(ICON_FA_XMARK "##CloseInspector"))
				_showInspector = false;
			ImGui::SeparatorThick();
			ImGui::Spacing();

			if (ImGui::BeginTabBar("##HudStudioTabs")) {
				// Tab 1: Inspector
				if (ImGui::BeginTabItem("Inspector")) {
					if (_selection.empty()) {
						ImGui::TextWrapped("Click any HUD widget or Base HUD element to inspect and edit it.");
						ImGui::Spacing();
						ImGui::TextDisabled("Tips:\n- Drag to move (snaps to edges, centers, gaps)\n- Hold Alt to disable snap\n- Hold Shift to lock X/Y axis\n- Shift+Click or drag box to multi-select\n- Right-click any element to Align, Match Size, or Fit Row\n- Arrows/WASD nudge 1px (Shift = 10px)\n- Ctrl+Z / Ctrl+Y Undo & Redo");
					} else if (_selection.size() == 1) {
						const ItemRef& ref = _selection.front();
						ImVec2         iMin, iMax;
						const bool     hasRect = GetItemRect(ref, iMin, iMax);

						ImGui::TextUnformatted(GetItemLabel(ref).c_str());
						ImGui::SameLine();
						const char* kindTag = "[HUD Widget]";
						if (ref.kind == ItemKind::kBaseHud) {
							const auto* bs = FindBaseSnap(ref.key);
							kindTag        = (bs && bs->fromModWidget) ? "[Mod Widget]" :
							                 (bs && bs->fromTrueHud)   ? "[TrueHUD]" :
							                                             "[Base HUD]";
						}
						ImGui::TextDisabled("%s", kindTag);
						ImGui::Separator();
						ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.62f);

						if (ref.kind == ItemKind::kPluginWindow) {
							if (const auto* v = FindPluginView(ref.key); v && v->state) {
								auto& st = *v->state;
								bool  lk = st.locked;
								if (ImGui::Checkbox("Lock Position", &lk)) {
									PushUndo();
									st.locked = lk;
									FUCKMan::GetSingleton()->SaveWorkspace();
								}

								ImGui::BeginDisabled(st.locked);
								const float curX = hasRect ? iMin.x : st.pos.x;
								const float curY = hasRect ? iMin.y : st.pos.y;
								float       px   = curX;
								const bool  xChg = ImGui::DragFloat("X (px)", &px, 1.0f, -2000.0f, 8000.0f, "%.0f");
								if (ImGui::IsItemActivated())
									BeginPendingUndo();
								if (xChg) {
									CommitPendingUndo();
									MoveItemByDelta(ref, px - curX, 0.0f);
								}

								float      py   = curY;
								const bool yChg = ImGui::DragFloat("Y (px)", &py, 1.0f, -2000.0f, 8000.0f, "%.0f");
								if (ImGui::IsItemActivated())
									BeginPendingUndo();
								if (yChg) {
									CommitPendingUndo();
									MoveItemByDelta(ref, 0.0f, py - curY);
								}

								if (hasRect)
									ImGui::TextDisabled("Size: %.0f x %.0f px", iMax.x - iMin.x, iMax.y - iMin.y);

								if (v->scalable) {
									float      sc   = st.scale;
									const bool sChg = ImGui::SliderFloat("Scale", &sc, kMinEditScale, 3.0f, "%.2fx");
									if (ImGui::IsItemActivated())
										BeginPendingUndo();
									if (sChg) {
										CommitPendingUndo();
										st.scale = std::clamp(sc, kMinEditScale, kMaxEditScale);
										FUCKMan::GetSingleton()->SaveWorkspace();
									}
								}
								if (v->rotatable) {
									float      rt   = st.rotation;
									const bool rChg = ImGui::SliderFloat("Rotation", &rt, -180.0f, 180.0f, "%.1f deg");
									if (ImGui::IsItemActivated())
										BeginPendingUndo();
									if (rChg) {
										CommitPendingUndo();
										st.rotation = std::remainder(rt, 360.0f);
										FUCKMan::GetSingleton()->SaveWorkspace();
									}
								}
								ImGui::EndDisabled();

								float      opPct = st.opacity * 100.0f;
								const bool oChg  = ImGui::SliderFloat("Opacity", &opPct, 0.0f, 100.0f, "%.0f%%");
								if (ImGui::IsItemActivated())
									BeginPendingUndo();
								if (oChg) {
									CommitPendingUndo();
									st.opacity = std::clamp(opPct * 0.01f, 0.0f, 1.0f);
									FUCKMan::GetSingleton()->SaveWorkspace();
								}

								ImGui::Spacing();
								if (FindBaseSnap("Health")) {
									if (ImGui::Button("Match Health Width"))
										MatchSelectionToTarget({ ItemKind::kBaseHud, "Health" }, MatchOp::kWidth);
									ImGui::SameLine();
									if (ImGui::Button("Above Health")) {
										PushUndo();
										AlignSelectionToTarget({ ItemKind::kBaseHud, "Health" }, AlignOp::kLeft, false);
										AlignSelectionToTarget({ ItemKind::kBaseHud, "Health" }, AlignOp::kAboveGap, false);
									}
								}
							}
						} else {
							if (const auto* s = FindBaseSnap(ref.key)) {
								bool locked = s->state.locked;
								if (ImGui::Checkbox("Lock Element", &locked)) {
									PushUndo();
									ScaleformHUD::GetSingleton()->SetLocked(s->id, locked);
								}

								ImGui::BeginDisabled(locked);
								float      px   = s->screenMin.x;
								const bool xChg = ImGui::DragFloat("X (px)", &px, 1.0f, -2000.0f, 8000.0f, "%.0f");
								if (ImGui::IsItemActivated())
									BeginPendingUndo();
								if (xChg) {
									CommitPendingUndo();
									MoveItemByDelta(ref, px - s->screenMin.x, 0.0f);
								}

								float      py   = s->screenMin.y;
								const bool yChg = ImGui::DragFloat("Y (px)", &py, 1.0f, -2000.0f, 8000.0f, "%.0f");
								if (ImGui::IsItemActivated())
									BeginPendingUndo();
								if (yChg) {
									CommitPendingUndo();
									MoveItemByDelta(ref, 0.0f, py - s->screenMin.y);
								}

								ImGui::TextDisabled("Size: %.0f x %.0f px", s->screenMax.x - s->screenMin.x, s->screenMax.y - s->screenMin.y);

								ImGui::Checkbox("Link X/Y Scale", &_linkBaseScale);
								float sx = s->state.hasScale ? s->state.scaleX : 1.0f;
								float sy = s->state.hasScale ? s->state.scaleY : 1.0f;
								if (_linkBaseScale) {
									const bool sChg = ImGui::SliderFloat("Scale", &sx, 0.25f, 3.0f, "%.2fx");
									if (ImGui::IsItemActivated())
										BeginPendingUndo();
									if (sChg) {
										CommitPendingUndo();
										ScaleformHUD::GetSingleton()->SetScale(s->id, sx, sx);
									}
								} else {
									const bool sxChg = ImGui::SliderFloat("Scale X", &sx, 0.25f, 3.0f, "%.2fx");
									if (ImGui::IsItemActivated())
										BeginPendingUndo();
									if (sxChg) {
										CommitPendingUndo();
										ScaleformHUD::GetSingleton()->SetScale(s->id, sx, sy);
									}
									const bool syChg = ImGui::SliderFloat("Scale Y", &sy, 0.25f, 3.0f, "%.2fx");
									if (ImGui::IsItemActivated())
										BeginPendingUndo();
									if (syChg) {
										CommitPendingUndo();
										ScaleformHUD::GetSingleton()->SetScale(s->id, sx, sy);
									}
								}

								float      rot  = s->state.hasRotation ? s->state.rotation : 0.0f;
								const bool rChg = ImGui::SliderFloat("Rotation", &rot, -180.0f, 180.0f, "%.1f deg");
								if (ImGui::IsItemActivated())
									BeginPendingUndo();
								if (rChg) {
									CommitPendingUndo();
									ScaleformHUD::GetSingleton()->SetRotation(s->id, rot);
								}
								ImGui::EndDisabled();

								float      opPct = (s->state.hasOpacity ? s->state.opacity : 1.0f) * 100.0f;
								const bool oChg  = ImGui::SliderFloat("Opacity", &opPct, 0.0f, 100.0f, "%.0f%%");
								if (ImGui::IsItemActivated())
									BeginPendingUndo();
								if (oChg) {
									CommitPendingUndo();
									ScaleformHUD::GetSingleton()->SetOpacity(s->id, opPct * 0.01f);
								}

								const char* visModes[] = { "Default (Game)", "Always Visible", "Always Hidden" };
								int         vm         = static_cast<int>(s->state.visMode);
								if (ImGui::Combo("Visibility", &vm, visModes, IM_ARRAYSIZE(visModes))) {
									PushUndo();
									ScaleformHUD::GetSingleton()->SetVisibilityMode(s->id, static_cast<VisibilityMode>(vm));
								}
							}
						}

						ImGui::PopItemWidth();
						ImGui::Spacing();
						ImGui::Separator();
						if (ImGui::Button("Center H"))
							AlignSelectionToScreen(AlignOp::kCenterH);
						ImGui::SameLine();
						if (ImGui::Button("Center V"))
							AlignSelectionToScreen(AlignOp::kCenterV);
						ImGui::SameLine();
						if (ImGui::Button(ICON_FA_ARROW_ROTATE_LEFT " Reset")) {
							PushUndo();
							ResetItem(ref);
						}
					} else {
						ImGui::Text("%zu Elements Selected", _selection.size());
						ImGui::TextDisabled("Primary: %s", GetItemLabel(_selection.front()).c_str());
						ImGui::Separator();

						ImGui::TextDisabled("Align to Primary");
						if (ImGui::Button("Left"))     AlignSelection(AlignOp::kLeft);
						ImGui::SameLine();
						if (ImGui::Button("Center H")) AlignSelection(AlignOp::kCenterH);
						ImGui::SameLine();
						if (ImGui::Button("Right"))    AlignSelection(AlignOp::kRight);
						if (ImGui::Button("Top"))      AlignSelection(AlignOp::kTop);
						ImGui::SameLine();
						if (ImGui::Button("Center V")) AlignSelection(AlignOp::kCenterV);
						ImGui::SameLine();
						if (ImGui::Button("Bottom"))   AlignSelection(AlignOp::kBottom);

						ImGui::Spacing();
						ImGui::TextDisabled("Match Size to Primary");
						if (ImGui::Button("Match Width"))  MatchSelectionToTarget(_selection.front(), MatchOp::kWidth);
						ImGui::SameLine();
						if (ImGui::Button("Match Height")) MatchSelectionToTarget(_selection.front(), MatchOp::kHeight);
						ImGui::SameLine();
						if (ImGui::Button("Match Scale"))  MatchSelectionToTarget(_selection.front(), MatchOp::kScale);

						ImGui::Spacing();
						ImGui::TextDisabled("Pack & Fit");
						if (ImGui::Button("Pack Row"))    PackSelection(true);
						ImGui::SameLine();
						if (ImGui::Button("Pack Column")) PackSelection(false);
						if (FindBaseSnap("Health")) {
							if (ImGui::Button("Fit Row Width Above Health"))
								FitRowToReference({ ItemKind::kBaseHud, "Health" }, true);
							FUCK::SetTooltip("Scales selected widgets proportionally with the configured Gap so their combined width matches the Health Bar right above it.");
						}

						ImGui::Spacing();
						ImGui::Separator();
						if (ImGui::Button(ICON_FA_ARROW_ROTATE_LEFT " Reset Selected")) {
							PushUndo();
							for (const auto& ref : _selection)
								ResetItem(ref);
						}
					}
					ImGui::EndTabItem();
				}

				// Tab 2: Elements
				if (ImGui::BeginTabItem("Elements")) {
					if (ImGui::BeginChild("##HudElemList", { 0.0f, 0.0f })) {
						if (ImGui::CollapsingHeader("HUD Widgets", ImGuiTreeNodeFlags_DefaultOpen)) {
							if (_pluginViews.empty())
								ImGui::TextDisabled("No editable HUD widgets currently open.");
							for (const auto& v : _pluginViews) {
								const ItemRef ref{ ItemKind::kPluginWindow, v.key };
								const bool    sel = IsSelected(ref);
								const bool    mod = v.state && v.state->IsLayoutModified();
								const bool    lck = v.state && v.state->locked;

								ImGui::PushID(v.key.c_str());
								const std::string rowLabel = std::format("{}{}{}", lck ? ICON_FA_LOCK " " : "", v.label, mod ? " *" : "");
								if (ImGui::Selectable(rowLabel.c_str(), sel, ImGuiSelectableFlags_AllowOverlap)) {
									if (ImGui::GetIO().KeyShift)
										ToggleSelection(ref);
									else
										SelectSingle(ref);
								}
								if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
									if (!sel)
										SelectSingle(ref);
									_contextTarget    = ref;
									_openContextPopup = true;
								}
								ImGui::PopID();
							}
						}

						bool hasModWidgets = false;
						for (const auto& s : _baseSnaps) {
							if (s.present && s.fromModWidget) {
								hasModWidgets = true;
								break;
							}
						}
						if (hasModWidgets && ImGui::CollapsingHeader("Mod Widgets", ImGuiTreeNodeFlags_DefaultOpen)) {
							for (const auto& s : _baseSnaps) {
								if (!s.present || !s.fromModWidget)
									continue;
								const ItemRef ref{ ItemKind::kBaseHud, s.id };
								const bool    sel = IsSelected(ref);
								const bool    mod = s.state.IsModified();
								const bool    lck = s.state.locked;

								ImGui::PushID(s.id.c_str());
								const char* visIcon = s.state.visMode == VisibilityMode::kAlwaysHidden  ? ICON_FA_EYE_SLASH " " :
								                      s.state.visMode == VisibilityMode::kAlwaysVisible ? ICON_FA_EYE " " : "";
								const std::string rowLabel = std::format("{}{}{}{}", lck ? ICON_FA_LOCK " " : "", visIcon, s.label, mod ? " *" : "");
								if (ImGui::Selectable(rowLabel.c_str(), sel, ImGuiSelectableFlags_AllowOverlap)) {
									if (ImGui::GetIO().KeyShift)
										ToggleSelection(ref);
									else
										SelectSingle(ref);
								}
								if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
									if (!sel)
										SelectSingle(ref);
									_contextTarget    = ref;
									_openContextPopup = true;
								}
								ImGui::PopID();
							}
						}

						if (ImGui::CollapsingHeader("Base Game HUD", ImGuiTreeNodeFlags_DefaultOpen)) {
							if (_baseSnaps.empty())
								ImGui::TextDisabled("Load a save to edit the base game HUD.");
							std::string lastCat;
							for (const auto& s : _baseSnaps) {
								if (!s.present || s.fromModWidget)
									continue;
								if (s.category != lastCat) {
									lastCat = s.category;
									ImGui::Spacing();
									ImGui::TextDisabled("%s", lastCat.c_str());
								}
								const ItemRef ref{ ItemKind::kBaseHud, s.id };
								const bool    sel = IsSelected(ref);
								const bool    mod = s.state.IsModified();
								const bool    lck = s.state.locked;

								ImGui::PushID(s.id.c_str());
								const char* visIcon = s.state.visMode == VisibilityMode::kAlwaysHidden  ? ICON_FA_EYE_SLASH " " :
								                      s.state.visMode == VisibilityMode::kAlwaysVisible ? ICON_FA_EYE " " : "";
								const std::string rowLabel = std::format("{}{}{}{}", lck ? ICON_FA_LOCK " " : "", visIcon, s.label, mod ? " *" : "");
								if (ImGui::Selectable(rowLabel.c_str(), sel, ImGuiSelectableFlags_AllowOverlap)) {
									if (ImGui::GetIO().KeyShift)
										ToggleSelection(ref);
									else
										SelectSingle(ref);
								}
								if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
									if (!sel)
										SelectSingle(ref);
									_contextTarget    = ref;
									_openContextPopup = true;
								}
								ImGui::PopID();
							}
						}
					}
					ImGui::EndChild();
					ImGui::EndTabItem();
				}

				// Tab 3: Presets
				if (ImGui::BeginTabItem("Presets")) {
					ImGui::TextDisabled("Saves all HUD widgets and Base HUD overrides together.");
					ImGui::Spacing();

					const float saveBtnW = ImGui::CalcTextSize(ICON_FA_FLOPPY_DISK " Save").x + ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetStyle().ItemSpacing.x;
					ImGui::SetNextItemWidth(-saveBtnW);
					const bool enterSave = ImGui::InputTextWithHint("##HudPresetName", "Preset name...", _presetNameBuf, sizeof(_presetNameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
					ImGui::SameLine();
					if ((ImGui::Button(ICON_FA_FLOPPY_DISK " Save") || enterSave) && _presetNameBuf[0] != '\0') {
						if (SavePreset(_presetNameBuf))
							_presetNameBuf[0] = '\0';
					}

					ImGui::Spacing();
					if (_presetNames.empty()) {
						ImGui::TextDisabled("No saved HUD presets.");
					} else {
						for (int i = 0; i < static_cast<int>(_presetNames.size()); ++i) {
							ImGui::PushID(i);
							if (ImGui::Selectable(_presetNames[i].c_str(), _selectedPreset == i))
								_selectedPreset = i;
							ImGui::PopID();
						}

						ImGui::Spacing();
						ImGui::BeginDisabled(_selectedPreset < 0 || _selectedPreset >= static_cast<int>(_presetNames.size()));
						if (ImGui::Button("Load Preset"))
							LoadPreset(_presetNames[_selectedPreset]);
						ImGui::SameLine();
						if (ImGui::Button(ICON_FA_TRASH_CAN " Delete"))
							DeletePreset(_presetNames[_selectedPreset]);
						ImGui::EndDisabled();
					}

					ImGui::Spacing();
					ImGui::Separator();
					if (ImGui::Button("Reset All Base HUD")) {
						PushUndo();
						ScaleformHUD::GetSingleton()->ResetAll();
					}
					if (ImGui::Button("Reset All HUD Widgets")) {
						PushUndo();
						for (const auto& v : _pluginViews)
							ResetItem({ ItemKind::kPluginWindow, v.key });
					}

					ImGui::EndTabItem();
				}

				ImGui::EndTabBar();
			}
		}
		ImGui::End();
		ImGui::PopStyleVar();
		ImGui::PopFont();
	}
}
