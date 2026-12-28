#pragma once

// Keeps the item menus' 3D preview and item cards out of the way while any plugin asks, e.g. while the item's shown on the player instead
namespace ItemPreview
{
	// Installs chaining item-menu vtable hooks at kDataLoaded before item/magic menus open or Present scans VTABLE[6].
	// The non-chaining LoadInventoryItem branch stays lazy until a plugin requests preview hiding.
	void InstallMenuHooks();

	// Resets cached Scaleform menu pointers and transient card holds before a save loads
	void OnPreLoadGame();

	// Each plugin's ask is kept apart, so letting go only lets go of its own, and each is hidden in the menus any plugin asks for. Hiding
	// clears what's shown now, and once let go both come back with the next item loaded
	void SetHidden(const char* a_plugin, FUCK::ItemMenus a_preview, FUCK::ItemMenus a_card);
}
