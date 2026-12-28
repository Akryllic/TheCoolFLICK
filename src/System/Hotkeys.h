#pragma once

namespace IconFont
{
	struct IconTexture;
}

namespace Hotkeys
{
	class Manager : public REX::Singleton<Manager>
	{
	public:
		void LoadHotKeys(const CSimpleIniA& a_ini);
		void SaveHotKeys(CSimpleIniA& a_ini);
		bool ProcessInput(const RE::InputEvent* const* a_event);
		void Enable(bool a_enable) { enabled.store(a_enable, std::memory_order_release); }
		bool IsEnabled() const { return enabled.load(std::memory_order_acquire); }

		static std::uint32_t         EscapeKey();
		const IconFont::IconTexture* EscapeIcon() const;
		const IconFont::IconTexture* ToggleIcon() const;

		FUCK::ManagedHotkey& GetToggleHotkey() { return _toggleHotkey; }

		const FUCK::ManagedHotkey _defToggle{ .kKey = 65 };  // F7

	private:
		std::atomic<bool>   enabled{ false };
		FUCK::ManagedHotkey _toggleHotkey{ _defToggle };
	};
}
