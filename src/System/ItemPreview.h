#pragma once

// Keeps the item menus' 3D preview and item cards out of the way while any plugin asks, e.g. while the item's shown on the player instead
namespace ItemPreview
{
	// Installs item-preview hooks eagerly at startup so code and vtables are never patched mid-gameplay
	void Install();

	// Resets cached Scaleform menu pointers and transient card holds before a save loads
	void OnPreLoadGame();

	// Each plugin's ask is kept apart, so letting go only lets go of its own, and each is hidden in the menus any plugin asks for. Hiding
	// clears what's shown now, and once let go both come back with the next item loaded
	void SetHidden(const char* a_plugin, FUCK::ItemMenus a_preview, FUCK::ItemMenus a_card);
}
