#include "FUCK-Man.h"

#include "Papyrus.h"

namespace Papyrus
{
	constexpr std::string_view ScriptName = "FUCK_API";

	bool ToggleMenu(RE::StaticFunctionTag*)
	{
		if (auto* task = SKSE::GetTaskInterface()) {
			task->AddTask([]() { FUCKMan::GetSingleton()->Toggle(); });
			return true;
		}
		return false;
	}

	bool OpenMenu(RE::StaticFunctionTag*)
	{
		if (auto* task = SKSE::GetTaskInterface()) {
			task->AddTask([]() { FUCKMan::GetSingleton()->Open(); });
			return true;
		}
		return false;
	}

	bool CloseMenu(RE::StaticFunctionTag*)
	{
		if (auto* task = SKSE::GetTaskInterface()) {
			task->AddTask([]() { FUCKMan::GetSingleton()->Close(); });
			return true;
		}
		return false;
	}

	bool IsMenuOpen(RE::StaticFunctionTag*)
	{
		return FUCKMan::GetSingleton()->IsOpen();
	}

	bool Register(RE::BSScript::IVirtualMachine* a_vm)
	{
		if (!a_vm)
			return false;

		a_vm->RegisterFunction("ToggleMenu", ScriptName, ToggleMenu);
		a_vm->RegisterFunction("OpenMenu", ScriptName, OpenMenu);
		a_vm->RegisterFunction("CloseMenu", ScriptName, CloseMenu);
		a_vm->RegisterFunction("IsMenuOpen", ScriptName, IsMenuOpen);

		logger::info("Registered Papyrus Bindings for {}", ScriptName);
		return true;
	}
}
