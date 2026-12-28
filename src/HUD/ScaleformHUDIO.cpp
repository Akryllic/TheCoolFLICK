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
}

namespace HUD
{
	const std::vector<ScaleformHUD::ElementDef>& ScaleformHUD::Catalog()
	{
		// Exact _root.HUDMovieBaseInstance clip names verified against stock Interface BSA and SkyHUD/Vel'dun hudmenu.swf
		static const std::vector<ElementDef> kCatalog{
			{ "Health",        "Health Bar",          "Meters",  "_root.HUDMovieBaseInstance.Health",                                                 nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   220.0f, 18.0f },
			{ "Magica",        "Magicka Bar",         "Meters",  "_root.HUDMovieBaseInstance.Magica",                                                 nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   220.0f, 18.0f },
			{ "Stamina",       "Stamina Bar",         "Meters",  "_root.HUDMovieBaseInstance.Stamina",                                                nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   220.0f, 18.0f },
			{ "Compass",       "Compass",             "Compass", "_root.HUDMovieBaseInstance.CompassShoutMeterHolder",                                nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   360.0f, 32.0f },
			{ "Shout",         "Shout Meter",         "Compass", "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.ShoutMeterInstance",             nullptr,                                           "_root.HUDMovieBaseInstance.CompassShoutMeterHolder", "Compass", 220.0f, 16.0f },
			{ "SurvivalTemp",  "Temperature Gauge",   "Compass", "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.CompassTemperatureHolderInstance", nullptr,                                         "_root.HUDMovieBaseInstance.CompassShoutMeterHolder", "Compass", 64.0f,  24.0f },
			{ "EnemyHealth",   "Enemy Health",        "Combat",  "_root.HUDMovieBaseInstance.EnemyHealth_mc",                                         nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   240.0f, 24.0f },
			{ "Stealth",       "Stealth Meter",       "Combat",  "_root.HUDMovieBaseInstance.StealthMeterInstance",                                   nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   64.0f,  48.0f },
			{ "Crosshair",     "Crosshair",           "Combat",  "_root.HUDMovieBaseInstance.Crosshair",                                              nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   32.0f,  32.0f },
			{ "LeftCharge",    "Left Charge Meter",   "Meters",  "_root.HUDMovieBaseInstance.BottomLeftLockInstance",                                 nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   140.0f, 16.0f },
			{ "RightCharge",   "Right Charge Meter",  "Meters",  "_root.HUDMovieBaseInstance.BottomRightLockInstance",                                nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   140.0f, 16.0f },
			{ "AltCharge",     "Alt Charge Meter",    "Meters",  "_root.HUDMovieBaseInstance.ChargeMeterBaseAlt",                                     nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   160.0f, 18.0f },
			{ "Arrows",        "Arrow Counter",       "Combat",  "_root.HUDMovieBaseInstance.ArrowInfoInstance",                                      nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   120.0f, 26.0f },
			{ "Activate",      "Activate Prompt",     "Info",    "_root.HUDMovieBaseInstance.ActivateButton",                                         "_root.HUDMovieBaseInstance.ActivateButton_tf",    "_root.HUDMovieBaseInstance",                         nullptr,   180.0f, 36.0f },
			{ "RolloverName",  "Target Name",         "Info",    "_root.HUDMovieBaseInstance.RolloverName_mc",                                        nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   180.0f, 24.0f },
			{ "RolloverInfo",  "Target Info",         "Info",    "_root.HUDMovieBaseInstance.RolloverInfo_mc",                                        nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   180.0f, 24.0f },
			{ "Subtitles",     "Subtitles",           "Info",    "_root.HUDMovieBaseInstance.SubtitleTextHolder",                                     nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   480.0f, 36.0f },
			{ "Messages",      "Notifications",       "Info",    "_root.HUDMovieBaseInstance.MessagesBlock",                                          nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   320.0f, 48.0f },
			{ "Location",      "Location Banner",     "Info",    "_root.HUDMovieBaseInstance.LocationLockBase",                                       nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   280.0f, 40.0f },
			{ "Quest",         "Quest & Level-Up",    "Info",    "_root.HUDMovieBaseInstance.QuestUpdateBaseInstance",                                nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   340.0f, 64.0f },
			{ "Clock",         "Clock",               "Info",    "_root.HUDMovieBaseInstance.TimeDisplay",                                            nullptr,                                           "_root.HUDMovieBaseInstance",                         nullptr,   120.0f, 26.0f },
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
			if (!FindDef(id))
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
}
