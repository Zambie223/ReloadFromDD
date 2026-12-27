#include "ReloadFromDDRootModules.h"

#include "Configuration/ModConfiguration.h"
#include "ReloadFromDDConstants.h"
#include "ReloadFromDDLocal.h"
#include "ReloadFromDDLog.h"
#include "ReloadFromDDRCO.h"
#include "ReloadFromDDSubsystem.h"

UReloadFromDDGameInstanceModule::UReloadFromDDGameInstanceModule()
{
	bRootModule = true;
	// The per-player channel each player's game sends its own switches through (SML registers it on the game mode).
	RemoteCallObjects.Add(UReloadFromDDRCO::StaticClass());
}

void UReloadFromDDGameInstanceModule::DispatchLifecycleEvent(const ELifecyclePhase Phase)
{
	// Configurations are registered during INITIALIZATION, so add ours during CONSTRUCTION.
	// Loaded here instead of in the constructor so the mod's content is guaranteed to be mounted.
	if (Phase == ELifecyclePhase::CONSTRUCTION)
	{
		const TSoftClassPtr<UModConfiguration> ConfigClass{FSoftObjectPath(RFDD::ConfigClassPath)};
		if (UClass* Loaded = ConfigClass.LoadSynchronous())
		{
			ModConfigurations.AddUnique(Loaded);
		}
		else
		{
			UE_LOG(LogReloadFromDD, Error, TEXT("Could not load the Mod Configuration %s; every category stays on (the default)"), RFDD::ConfigClassPath);
		}
	}
	Super::DispatchLifecycleEvent(Phase);
	// The configuration is registered during INITIALIZATION, so this machine's switches can be read from here on.
	if (Phase == ELifecyclePhase::POST_INITIALIZATION && !HasAnyFlags(RF_ClassDefaultObject) && !Local)
	{
		Local = NewObject<UReloadFromDDLocal>(this);
		Local->Start(GetGameInstance());
	}
}

UReloadFromDDGameWorldModule::UReloadFromDDGameWorldModule()
{
	bRootModule = true;
	ModSubsystems.Add(AReloadFromDDSubsystem::StaticClass());
}
