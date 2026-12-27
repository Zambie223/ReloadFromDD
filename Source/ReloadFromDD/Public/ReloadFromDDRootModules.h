#pragma once

#include "CoreMinimal.h"
#include "Module/GameInstanceModule.h"
#include "Module/GameWorldModule.h"
#include "ReloadFromDDRootModules.generated.h"

class UReloadFromDDLocal;

/**
 * Root game instance module (SML discovers native root modules as well as Blueprint ones).
 * Registers the Mod Configuration asset, which has to be a Blueprint because SML's config UI widgets come from
 * its Blueprint property classes, and the per-player remote call object. Owns this machine's UReloadFromDDLocal.
 */
UCLASS()
class RELOADFROMDD_API UReloadFromDDGameInstanceModule : public UGameInstanceModule
{
	GENERATED_BODY()

public:
	UReloadFromDDGameInstanceModule();

	virtual void DispatchLifecycleEvent(ELifecyclePhase Phase) override;
private:
	/** This machine's side of the mod; it stops itself when destroyed with the game instance. */
	UPROPERTY()
	TObjectPtr<UReloadFromDDLocal> Local;
};

/** Root game world module: spawns the settings subsystem in game worlds (never in the main menu). */
UCLASS()
class RELOADFROMDD_API UReloadFromDDGameWorldModule : public UGameWorldModule
{
	GENERATED_BODY()

public:
	UReloadFromDDGameWorldModule();
};
