#include "System/Freeze.h"

namespace Freeze
{
	void Manager::RefreshAtomicsLocked()
	{
		std::uint32_t physicsHolds = 0;
		for (const auto& [id, hold] : _frozen) {
			for (const auto& [plugin, holdsPhysics] : hold.plugins) {
				if (holdsPhysics)
					++physicsHolds;
			}
		}
		_hasFrozen.store(!_frozen.empty(), std::memory_order_relaxed);
		_physicsHoldCount.store(physicsHolds, std::memory_order_relaxed);
	}

	void Manager::SetFrozen(const char* a_pluginName, RE::Actor* a_actor, bool a_frozen, bool a_holdPhysics)
	{
		if (!a_actor)
			return;

		const std::string plugin = a_pluginName ? a_pluginName : "";
		const auto        handle = a_actor->GetHandle();
		const auto        id     = handle.native_handle();

		std::scoped_lock lock(_lock);
		if (a_frozen) {
			auto& hold = _frozen[id];
			if (hold.plugins.empty()) {
				hold.actor = handle;
				hold.saved = ApplyFreeze(a_actor);
			}
			hold.plugins[plugin] = a_holdPhysics;
			RefreshAtomicsLocked();
			return;
		}

		const auto it = _frozen.find(id);
		if (it == _frozen.end() || !it->second.plugins.erase(plugin))
			return;

		if (!it->second.plugins.empty()) {
			RefreshAtomicsLocked();
			return;
		}

		const SavedState saved = it->second.saved;
		_frozen.erase(it);
		RefreshAtomicsLocked();
		RestoreFreeze(a_actor, saved);
	}

	bool Manager::IsFrozen(RE::Actor* a_actor) const
	{
		if (!a_actor || !_hasFrozen.load(std::memory_order_relaxed))
			return false;
		std::scoped_lock lock(_lock);
		return _frozen.contains(a_actor->GetHandle().native_handle());
	}

	void Manager::OnFrame()
	{
		if (!_hasFrozen.load(std::memory_order_relaxed))
			return;

		std::scoped_lock lock(_lock);
		// Actors that have unloaded are dropped, as there's nothing left to hold
		const auto removed = erase_if(_frozen, [](const auto& a_entry) {
			const auto actor = a_entry.second.actor.get();
			if (!actor)
				return true;

			HoldEyes(actor.get());
			return false;
		});
		if (removed > 0)
			RefreshAtomicsLocked();
	}

	void Manager::ReleaseAll()
	{
		std::vector<std::pair<RE::ActorHandle, SavedState>> toRestore;
		{
			std::scoped_lock lock(_lock);
			if (_frozen.empty())
				return;
			toRestore.reserve(_frozen.size());
			for (const auto& [id, hold] : _frozen) {
				toRestore.emplace_back(hold.actor, hold.saved);
			}
			_frozen.clear();
			_hasFrozen.store(false, std::memory_order_relaxed);
			_physicsHoldCount.store(0, std::memory_order_relaxed);
		}
		for (const auto& [handle, saved] : toRestore) {
			if (const auto actor = handle.get()) {
				RestoreFreeze(actor.get(), saved);
			}
		}
	}

	// Stops the animation graph and AI and keeps the actor from being pushed, which holds them whether or not the game is paused
	Manager::SavedState Manager::ApplyFreeze(RE::Actor* a_actor)
	{
		SavedState saved{};
		auto&      runtime = a_actor->GetActorRuntimeData();

		saved.hadAI              = a_actor->IsAIEnabled();
		saved.hadAnimGraphUpdate = runtime.boolFlags.all(RE::Actor::BOOL_FLAGS::kShouldAnimGraphUpdate);

		if (const auto process = runtime.currentProcess) {
			process->ClearMuzzleFlashes();
		}

		runtime.boolFlags.reset(RE::Actor::BOOL_FLAGS::kShouldAnimGraphUpdate);

		if (const auto controller = a_actor->GetCharController()) {
			saved.hadController  = true;
			saved.hadNotPushable = controller->flags.all(RE::CHARACTER_FLAGS::kNotPushable);
			saved.hadRecordHits  = controller->flags.all(RE::CHARACTER_FLAGS::kRecordHits);
			saved.hadHitFlags    = controller->flags.all(RE::CHARACTER_FLAGS::kHitFlags);

			controller->flags.set(RE::CHARACTER_FLAGS::kNotPushable);
			controller->flags.reset(RE::CHARACTER_FLAGS::kRecordHits);
			controller->flags.reset(RE::CHARACTER_FLAGS::kHitFlags);
		}

		a_actor->EnableAI(false);
		a_actor->StopMoving(1.0f);
		HoldEyes(a_actor);
		return saved;
	}

	void Manager::RestoreFreeze(RE::Actor* a_actor, const SavedState& a_saved)
	{
		auto& runtime = a_actor->GetActorRuntimeData();

		if (a_saved.hadAnimGraphUpdate)
			runtime.boolFlags.set(RE::Actor::BOOL_FLAGS::kShouldAnimGraphUpdate);

		if (const auto controller = a_actor->GetCharController(); controller && a_saved.hadController) {
			if (!a_saved.hadNotPushable)
				controller->flags.reset(RE::CHARACTER_FLAGS::kNotPushable);
			if (a_saved.hadRecordHits)
				controller->flags.set(RE::CHARACTER_FLAGS::kRecordHits);
			if (a_saved.hadHitFlags)
				controller->flags.set(RE::CHARACTER_FLAGS::kHitFlags);
		}

		if (a_saved.hadAI)
			a_actor->EnableAI(true);

		// Zero timers so blinking and glancing pick up again straight away
		if (const auto animData = a_actor->GetFaceGenAnimationData()) {
			RE::BSSpinLockGuard guard(animData->lock);
			animData->eyesOffsetTimer   = 0.0f;
			animData->eyesBlinkingTimer = 0.0f;
		}
	}

	// Eyes open and looking ahead, with the blink and glance timers held off
	void Manager::HoldEyes(RE::Actor* a_actor)
	{
		const auto animData = a_actor->GetFaceGenAnimationData();
		if (!animData)
			return;

		RE::BSSpinLockGuard guard(animData->lock);
		animData->eyesHeadingOffset = 0.0f;
		animData->eyesPitchOffset   = 0.0f;
		animData->eyesOffsetTimer   = FLT_MAX;
		animData->eyesBlinkingTimer = FLT_MAX;
		animData->eyesBlinkingStage = RE::BSFaceGenAnimationData::EyesBlinkingStage::BlinkDelay;

		if (animData->modifierKeyFrame.values &&
			animData->modifierKeyFrame.count > RE::BSFaceGenKeyframeMultiple::Modifier::BlinkRight) {
			animData->modifierKeyFrame.values[RE::BSFaceGenKeyframeMultiple::Modifier::BlinkLeft]  = 0.0f;
			animData->modifierKeyFrame.values[RE::BSFaceGenKeyframeMultiple::Modifier::BlinkRight] = 0.0f;
		}
	}
}
