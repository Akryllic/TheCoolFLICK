#include "HUD/ScaleformHUD.h"

#include "System/Settings.h"

namespace HUD::Detail
{
	struct BaseHudOverrideSave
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

	struct HudLayoutFile
	{
		int                            version = 1;
		StringMap<BaseHudOverrideSave> elements;
	};
}

namespace
{
	using HUD::Detail::BaseHudOverrideSave;
	using HUD::Detail::HudLayoutFile;

	BaseHudOverrideSave ToSave(const HUD::BaseHudOverride& a_ov)
	{
		return { a_ov.hasPos, a_ov.offsetX, a_ov.offsetY, a_ov.hasScale, a_ov.scaleX, a_ov.scaleY,
			a_ov.hasRotation, a_ov.rotation, a_ov.hasOpacity, a_ov.opacity, static_cast<int>(a_ov.visMode), a_ov.locked };
	}

	HUD::BaseHudOverride FromSave(const BaseHudOverrideSave& a_s)
	{
		return {
			a_s.hasPos,
			std::isfinite(a_s.offsetX) ? a_s.offsetX : 0.0f,
			std::isfinite(a_s.offsetY) ? a_s.offsetY : 0.0f,
			a_s.hasScale,
			std::isfinite(a_s.scaleX) ? std::clamp(a_s.scaleX, 0.1f, 5.0f) : 1.0f,
			std::isfinite(a_s.scaleY) ? std::clamp(a_s.scaleY, 0.1f, 5.0f) : 1.0f,
			a_s.hasRotation,
			std::isfinite(a_s.rotation) ? std::remainder(a_s.rotation, 360.0f) : 0.0f,
			a_s.hasOpacity,
			std::isfinite(a_s.opacity) ? std::clamp(a_s.opacity, 0.0f, 1.0f) : 1.0f,
			static_cast<HUD::VisibilityMode>(std::clamp(a_s.visMode, 0, 2)),
			a_s.locked
		};
	}

	bool HasDroppedField(const HUD::BaseHudOverride& a_prev, const HUD::BaseHudOverride& a_next)
	{
		return (a_prev.hasPos && !a_next.hasPos) ||
		       (a_prev.hasScale && !a_next.hasScale) ||
		       (a_prev.hasRotation && !a_next.hasRotation) ||
		       (a_prev.hasOpacity && !a_next.hasOpacity) ||
		       (a_prev.visMode != HUD::VisibilityMode::kDefault && a_next.visMode == HUD::VisibilityMode::kDefault);
	}
}

namespace HUD
{
	const std::vector<ScaleformHUD::ElementDef>& ScaleformHUD::Catalog()
	{
		// Exact _root.HUDMovieBaseInstance and TrueHUD clip names verified against stock Interface BSA, Vel'dun hudmenu.swf, and TrueHUD_Widgets.swf
		static const std::vector<ElementDef> kCatalog{
			{ "Health",       "Health Bar",        "Meters",  "_root.HUDMovieBaseInstance.Health",                                                         nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   "_root.HUDMovieBaseInstance.Health.HealthMeter_mc",                               nullptr,                                                                "_root.TrueHUD.playerWidget.Health",  "_root.TrueHUD.playerWidget", "_root.TrueHUD.playerWidget.Health.Frame",  nullptr,                                        true,  220.0f, 18.0f },
			{ "Magica",       "Magicka Bar",       "Meters",  "_root.HUDMovieBaseInstance.Magica",                                                         nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   "_root.HUDMovieBaseInstance.Magica.MagickaMeter_mc",                              nullptr,                                                                "_root.TrueHUD.playerWidget.Magicka", "_root.TrueHUD.playerWidget", "_root.TrueHUD.playerWidget.Magicka.Frame", nullptr,                                        true,  220.0f, 18.0f },
			{ "Stamina",      "Stamina Bar",       "Meters",  "_root.HUDMovieBaseInstance.Stamina",                                                        nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   "_root.HUDMovieBaseInstance.Stamina.StaminaMeter_mc",                             nullptr,                                                                "_root.TrueHUD.playerWidget.Stamina", "_root.TrueHUD.playerWidget", "_root.TrueHUD.playerWidget.Stamina.Frame", "_root.TrueHUD.playerWidget.Stamina.FrameMount", true,  220.0f, 18.0f },
			{ "Compass",      "Compass",           "Compass", "_root.HUDMovieBaseInstance.CompassShoutMeterHolder",                                        nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass.CompassMask_mc",      "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass.CompassFrame", nullptr, nullptr, nullptr, nullptr, true,  360.0f, 32.0f },
			{ "Shout",        "Shout Meter",       "Compass", "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.ShoutMeterInstance",                     nullptr,                                                                               "_root.HUDMovieBaseInstance.CompassShoutMeterHolder", "Compass", nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 220.0f, 16.0f },
			{ "SurvivalTemp", "Temperature Gauge", "Compass", "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass.CompassTemperatureHolderInstance", "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.CompassTemperatureHolderInstance", "_root.HUDMovieBaseInstance.CompassShoutMeterHolder", "Compass", nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 64.0f,  24.0f },
			{ "EnemyHealth",  "Enemy Health",      "Combat",  "_root.HUDMovieBaseInstance.EnemyHealth_mc",                                                 nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 240.0f, 24.0f },
			{ "Stealth",      "Stealth Meter",     "Combat",  "_root.HUDMovieBaseInstance.StealthMeterInstance",                                           nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 64.0f,  48.0f },
			{ "Crosshair",    "Crosshair",         "Combat",  "_root.HUDMovieBaseInstance.Crosshair",                                                      nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, true,  32.0f,  32.0f },
			{ "LeftCharge",   "Left Charge Meter", "Meters",  "_root.HUDMovieBaseInstance.BottomLeftLockInstance",                                         nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 140.0f, 16.0f },
			{ "RightCharge",  "Right Charge Meter","Meters",  "_root.HUDMovieBaseInstance.BottomRightLockInstance",                                        nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 140.0f, 16.0f },
			{ "AltCharge",    "Alt Charge Meter",  "Meters",  "_root.HUDMovieBaseInstance.ChargeMeterBaseAlt",                                             nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 160.0f, 18.0f },
			{ "Arrows",       "Arrow Counter",     "Combat",  "_root.HUDMovieBaseInstance.ArrowInfoInstance",                                              nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 120.0f, 26.0f },
			{ "Activate",     "Activate Prompt",   "Info",    "_root.HUDMovieBaseInstance.ActivateButton",                                                 "_root.HUDMovieBaseInstance.ActivateButton_tf",                                        "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 180.0f, 36.0f },
			{ "RolloverName", "Target Name",       "Info",    "_root.HUDMovieBaseInstance.RolloverName_mc",                                                nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 180.0f, 24.0f },
			{ "RolloverInfo", "Target Info",       "Info",    "_root.HUDMovieBaseInstance.RolloverInfo_mc",                                                nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 180.0f, 24.0f },
			{ "Subtitles",    "Subtitles",         "Info",    "_root.HUDMovieBaseInstance.SubtitleTextHolder",                                             nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 480.0f, 36.0f },
			{ "Messages",     "Notifications",     "Info",    "_root.HUDMovieBaseInstance.MessagesBlock",                                                  nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 320.0f, 48.0f },
			{ "Location",     "Location Banner",   "Info",    "_root.HUDMovieBaseInstance.LocationLockBase",                                               nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 280.0f, 40.0f },
			{ "Quest",        "Quest & Level-Up",  "Info",    "_root.HUDMovieBaseInstance.QuestUpdateBaseInstance",                                        nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, false, 340.0f, 64.0f },
			{ "Clock",        "Clock",             "Info",    "_root.HUDMovieBaseInstance.TimeDisplay",                                                    nullptr,                                                                               "_root.HUDMovieBaseInstance",                         nullptr,   nullptr,                                                                          nullptr,                                                                nullptr, nullptr, nullptr, nullptr, true,  120.0f, 26.0f },
		};
		return kCatalog;
	}

	const ScaleformHUD::ElementDef* ScaleformHUD::FindDef(std::string_view a_id)
	{
		for (const auto& def : Catalog()) {
			if (a_id == def.id)
				return &def;
		}
		return nullptr;
	}

	bool ScaleformHUD::IsModWidgetId(std::string_view a_id)
	{
		std::string_view suffix;
		if (a_id.starts_with("Menu:"))
			suffix = a_id.substr(5);
		else if (a_id.starts_with("SkyUI:"))
			suffix = a_id.substr(6);
		else
			return false;
		if (suffix.empty() || suffix.size() > 96)
			return false;
		for (unsigned char c : suffix) {
			if (c < 0x20 || c > 0x7E)
				return false;
		}
		return true;
	}

	bool ScaleformHUD::IsValidElementId(std::string_view a_id)
	{
		return FindDef(a_id) != nullptr || IsModWidgetId(a_id);
	}

	void ScaleformHUD::LoadLayout()
	{
		const std::string path = Settings::GetSingleton()->GetHudLayoutPath();
		std::error_code   ec;
		if (!fs::exists(path, ec) || ec)
			return;

		HudLayoutFile file;
		std::string   buffer;
		if (auto err = glz::read_file_json<glz::opts{ .error_on_unknown_keys = false }>(file, path, buffer)) {
			logger::warn("FUCK HUD: couldn't read {} ({})", path, glz::format_error(err, buffer));
			return;
		}

		std::scoped_lock lock(_lock);
		_overrides.clear();
		for (const auto& [id, saved] : file.elements) {
			if (!IsValidElementId(id))
				continue;
			auto ov = FromSave(saved);
			if (ov.IsModified())
				_overrides.emplace(id, ov);
		}
		_publishedGen.store(++_overrideGen, std::memory_order_release);
		SyncHasOverridesLocked();
	}

	void ScaleformHUD::SaveLayout()
	{
		std::scoped_lock lock(_lock);
		_layoutDirty   = true;
		_layoutDirtyAt = std::chrono::steady_clock::now();
		_hasDirtyLayout.store(true, std::memory_order_release);
	}

	void ScaleformHUD::FlushLayout(bool a_force)
	{
		if (!_hasDirtyLayout.load(std::memory_order_acquire))
			return;
		std::scoped_lock lock(_lock);
		if (!_layoutDirty) {
			_hasDirtyLayout.store(false, std::memory_order_release);
			return;
		}
		if (!a_force && std::chrono::steady_clock::now() - _layoutDirtyAt < std::chrono::milliseconds(500))
			return;
		_layoutDirty = false;
		_hasDirtyLayout.store(false, std::memory_order_release);
		WriteLayoutFileLocked();
	}

	void ScaleformHUD::WriteLayoutFileLocked()
	{
		const std::string path = Settings::GetSingleton()->GetHudLayoutPath();
		std::error_code   ec;

		HudLayoutFile file;
		for (const auto& [id, ov] : _overrides) {
			if (ov.IsModified())
				file.elements.emplace(id, ToSave(ov));
		}

		if (file.elements.empty()) {
			fs::remove(path, ec);
			return;
		}

		fs::create_directories(fs::path(path).parent_path(), ec);
		const std::string tmpPath = path + ".tmp";
		std::string       buffer;
		if (auto err = glz::write_file_json(file, tmpPath, buffer)) {
			logger::warn("FUCK HUD: failed to write {} ({})", path, glz::format_error(err, buffer));
			fs::remove(tmpPath, ec);
			return;
		}
		if (!::MoveFileExW(fs::path(tmpPath).c_str(), fs::path(path).c_str(), MOVEFILE_REPLACE_EXISTING)) {
			logger::warn("FUCK HUD: failed to commit {} (error {})", path, ::GetLastError());
			fs::remove(tmpPath, ec);
		}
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
			if (IsValidElementId(id) && ov.IsModified())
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
		if (!IsValidElementId(a_id))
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
		if (!IsValidElementId(a_id) || (a_dxScreen == 0.0f && a_dyScreen == 0.0f))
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
		if (!IsValidElementId(a_id))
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
		if (!IsValidElementId(a_id))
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
		if (!IsValidElementId(a_id))
			return;
		std::scoped_lock lock(_lock);
		auto&            ov = _overrides[a_id];
		ov.hasOpacity       = true;
		ov.opacity          = std::clamp(a_opacity, 0.0f, 1.0f);
		MarkMutationLocked(a_id, ov);
	}

	void ScaleformHUD::SetVisibilityMode(const std::string& a_id, VisibilityMode a_mode)
	{
		if (!IsValidElementId(a_id))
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
		if (!IsValidElementId(a_id))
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
		if (!IsValidElementId(a_id))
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
}
