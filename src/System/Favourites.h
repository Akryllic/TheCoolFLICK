#pragma once

#include "FUCK-Man.h"

namespace FUCK
{
	class FavouritesManager : public REX::Singleton<FavouritesManager>
	{
	public:
		void LoadFavourites(const std::string& a_pluginName);
		void SaveFavourites(const std::string& a_pluginName) const;

		Set<std::string> GetFavouritesCopy(const std::string& a_pluginName, const std::string& a_comboLabel);
		void             ForEachFavourite(const std::string& a_pluginName, const std::string& a_list, void (*a_callback)(const char*, void*), void* a_userdata);
		bool                    IsFavourited(const std::string& a_pluginName, const std::string& a_comboLabel, const std::string& a_edid);
		void                    ToggleFavourite(const std::string& a_pluginName, const std::string& a_comboLabel, const std::string& a_edid);
		void                    SetFavourite(const std::string& a_pluginName, const std::string& a_list, const std::string& a_name, bool a_favourite);

	private:
		std::string GetPath(const std::string& a_pluginName) const;
		void        LoadFavouritesLocked(const std::string& a_pluginName);
		void        SaveFavouritesLocked(const std::string& a_pluginName) const;

		mutable std::mutex                                 _lock;
		StableStringMap<StableStringMap<Set<std::string>>> _favourites;
		Set<std::string>                                   _loadedPlugins;
	};
}
