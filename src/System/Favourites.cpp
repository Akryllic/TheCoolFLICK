#include "Favourites.h"
#include "Settings.h"

namespace FUCK
{
	std::string FavouritesManager::GetPath(const std::string& a_pluginName) const
	{
		std::string safeName = a_pluginName;
		std::ranges::replace(safeName, '/', '_');
		std::ranges::replace(safeName, '\\', '_');
		if (safeName.empty() || safeName == "." || safeName == ".." || safeName.find("..") != std::string::npos) {
			safeName = "_invalid";
		}
		return std::format(R"(Data\FUCKs\{}\favourites.json)", safeName);
	}

	void FavouritesManager::LoadFavouritesLocked(const std::string& a_pluginName)
	{
		if (_loadedPlugins.contains(a_pluginName))
			return;
		_loadedPlugins.insert(a_pluginName);

		std::string     path = GetPath(a_pluginName);
		std::error_code fsEc;
		if (!fs::exists(path, fsEc) || fsEc) {
			return;
		}

		StringMap<Set<std::string>> loaded;
		std::string                 buffer;
		if (auto ec = glz::read_file_json(loaded, path, buffer)) {
			logger::warn("FUCK: Failed to load favourites from {} ({})", path, glz::format_error(ec, buffer));
			return;
		}
		auto& target = _favourites[a_pluginName];
		for (auto& [label, edids] : loaded) {
			target.emplace(std::move(label), std::move(edids));
		}
	}

	void FavouritesManager::LoadFavourites(const std::string& a_pluginName)
	{
		std::scoped_lock lock(_lock);
		LoadFavouritesLocked(a_pluginName);
	}

	// Only combos that have favourites are written, and a plugin with none left has its file removed
	void FavouritesManager::SaveFavouritesLocked(const std::string& a_pluginName) const
	{
		std::string path = GetPath(a_pluginName);

		StringMap<Set<std::string>> toSave;
		if (auto it = _favourites.find(a_pluginName); it != _favourites.end()) {
			for (const auto& [label, edids] : it->second) {
				if (!edids.empty())
					toSave[label] = edids;
			}
		}

		std::error_code fsEc;
		if (toSave.empty()) {
			fs::remove(path, fsEc);
			return;
		}

		fs::create_directories(fs::path(path).parent_path(), fsEc);

		// Written beside it, then swapped in, so a crash part way leaves the last whole file rather than half of one
		const std::string temp = path + ".tmp";
		std::string       buffer;
		if (auto ec = glz::write_file_json(toSave, temp, buffer)) {
			logger::warn("FUCK: Failed to save favourites to {} ({})", path, glz::format_error(ec, buffer));
			fs::remove(temp, fsEc);
			return;
		}
		if (!::MoveFileExW(fs::path(temp).c_str(), fs::path(path).c_str(), MOVEFILE_REPLACE_EXISTING)) {
			logger::warn("FUCK: Failed to save favourites to {} (error {})", path, GetLastError());
			fs::remove(temp, fsEc);
		}
	}

	void FavouritesManager::SaveFavourites(const std::string& a_pluginName) const
	{
		std::scoped_lock lock(_lock);
		SaveFavouritesLocked(a_pluginName);
	}

	Set<std::string> FavouritesManager::GetFavouritesCopy(const std::string& a_pluginName, const std::string& a_comboLabel)
	{
		std::scoped_lock lock(_lock);
		LoadFavouritesLocked(a_pluginName);

		auto itPlugin = _favourites.find(a_pluginName);
		if (itPlugin == _favourites.end())
			return {};

		auto itCombo = itPlugin->second.find(a_comboLabel);
		return itCombo != itPlugin->second.end() ? itCombo->second : Set<std::string>{};
	}

	void FavouritesManager::ForEachFavourite(const std::string& a_pluginName, const std::string& a_list, void (*a_callback)(const char*, void*), void* a_userdata)
	{
		if (!a_callback)
			return;

		std::vector<std::string> snapshot;
		{
			std::scoped_lock lock(_lock);
			LoadFavouritesLocked(a_pluginName);
			if (auto itPlugin = _favourites.find(a_pluginName); itPlugin != _favourites.end()) {
				if (auto itCombo = itPlugin->second.find(a_list); itCombo != itPlugin->second.end()) {
					snapshot.assign(itCombo->second.begin(), itCombo->second.end());
				}
			}
		}

		for (const auto& name : snapshot)
			a_callback(name.c_str(), a_userdata);
	}

	bool FavouritesManager::IsFavourited(const std::string& a_pluginName, const std::string& a_comboLabel, const std::string& a_edid)
	{
		std::scoped_lock lock(_lock);
		LoadFavouritesLocked(a_pluginName);
		auto itPlugin = _favourites.find(a_pluginName);
		if (itPlugin != _favourites.end()) {
			auto itCombo = itPlugin->second.find(a_comboLabel);
			return itCombo != itPlugin->second.end() && itCombo->second.contains(a_edid);
		}
		return false;
	}

	void FavouritesManager::ToggleFavourite(const std::string& a_pluginName, const std::string& a_comboLabel, const std::string& a_edid)
	{
		std::scoped_lock lock(_lock);
		LoadFavouritesLocked(a_pluginName);
		auto& edids = _favourites[a_pluginName][a_comboLabel];

		if (!edids.emplace(a_edid).second) {
			edids.erase(a_edid);
		}

		SaveFavouritesLocked(a_pluginName);
	}

	// A plugin's own list (IsFavourite() and the rest in the API), saved only when it changes
	void FavouritesManager::SetFavourite(const std::string& a_pluginName, const std::string& a_list, const std::string& a_name, bool a_favourite)
	{
		std::scoped_lock lock(_lock);
		LoadFavouritesLocked(a_pluginName);
		auto&      names   = _favourites[a_pluginName][a_list];
		const bool changed = a_favourite ? names.emplace(a_name).second : names.erase(a_name) > 0;
		if (changed)
			SaveFavouritesLocked(a_pluginName);
	}
}
