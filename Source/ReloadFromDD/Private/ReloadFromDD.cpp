#include "ReloadFromDD.h"
#include "ReloadFromDDHooks.h"
#include "ReloadFromDDLog.h"
#include "CoreGlobals.h"
#include "Misc/CoreDelegates.h"

DEFINE_LOG_CATEGORY(LogReloadFromDD);

void FReloadFromDDModule::StartupModule()
{
	// The hooks are process-wide, so they are installed once. Which categories act is decided per player:
	// each player's own Mod Options (UReloadFromDDLocal), sent to the server (AReloadFromDDSubsystem).
	// They are installed after engine init, not here. SML stacks a later registration from another module outside
	// the earlier one (it hooks the earlier mod's hook invoker), so the mod registered last runs first. Mods that
	// replace a vanilla consumer with their own C++ (Better Guns: CanReload and ActualReload) register at their
	// StartupModule. Registering after all of them puts this mod's scopes around their handlers, whatever order
	// the plugins happen to load in.
	if (GIsRunning)
	{
		FReloadFromDDHooks::Install();
	}
	else
	{
		PostEngineInitHandle = FCoreDelegates::OnPostEngineInit.AddStatic(&FReloadFromDDHooks::Install);
	}
}

void FReloadFromDDModule::ShutdownModule()
{
	FCoreDelegates::OnPostEngineInit.Remove(PostEngineInitHandle);
	FReloadFromDDHooks::Uninstall();
}

IMPLEMENT_MODULE(FReloadFromDDModule, ReloadFromDD)
