#pragma once

namespace Freeze
{
	// Holds actors still for plugins, e.g. to pose them.
	// Each actor stays frozen while any plugin holds it, so one plugin's release can't let go of another's
	class Manager final : public REX::Singleton<Manager>
	{
	public:
		// a_holdPhysics: FSMP and CBPC stay paused with the game while it's held, as they can't be held for one actor alone
		void SetFrozen(const char* a_pluginName, RE::Actor* a_actor, bool a_frozen, bool a_holdPhysics = true);
		bool IsFrozen(RE::Actor* a_actor) const;
		bool HoldsPhysics() const { return _physicsHoldCount.load(std::memory_order_relaxed) > 0; }

		// Keeps frozen faces' eyes open and still, as the game would otherwise go on blinking
		void OnFrame();

		// Lets everything go before a save loads, so no actor is left frozen by a plugin that didn't get to release it
		void ReleaseAll();

	private:
		struct SavedState
		{
			bool hadAI{ true };
			bool hadAnimGraphUpdate{ true };
			bool hadController{ false };
			bool hadNotPushable{ false };
			bool hadRecordHits{ true };
			bool hadHitFlags{ true };
		};

		struct Hold
		{
			RE::ActorHandle actor;
			SavedState      saved;
			StringMap<bool> plugins;  // the plugins holding it, and whether each holds physics, so it's let go once none is left
		};

		static SavedState ApplyFreeze(RE::Actor* a_actor);
		static void       RestoreFreeze(RE::Actor* a_actor, const SavedState& a_saved);
		static void       HoldEyes(RE::Actor* a_actor);
		void              RefreshAtomicsLocked();

		mutable std::mutex         _lock;
		Map<std::uint32_t, Hold>   _frozen;  // by the actor's handle
		std::atomic<bool>          _hasFrozen{ false };
		std::atomic<std::uint32_t> _physicsHoldCount{ 0 };
	};
}
