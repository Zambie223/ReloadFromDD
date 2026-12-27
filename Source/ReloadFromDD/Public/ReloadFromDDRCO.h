#pragma once

#include "CoreMinimal.h"
#include "FGRemoteCallObject.h"
#include "ReloadFromDDRCO.generated.h"

/**
 * Per-player channel (SML registers one on every player controller). A player's game sends that player's own switches
 * to the server, which applies them to that player only. It lives on the player controller, so it is usable as soon as
 * the player has joined, long before the world's replicated actors have all arrived on a big save.
 */
UCLASS(NotBlueprintable)
class RELOADFROMDD_API UReloadFromDDRCO : public UFGRemoteCallObject
{
	GENERATED_BODY()

public:
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** This player's switches, one bit per category. Bits this version doesn't know are ignored, not refused (a refused call disconnects). */
	UFUNCTION(Server, Reliable)
	void Server_SetPlayerSettings(uint8 Mask);

	/** The server's confirmation; the player's game resends until it gets one for its current switches. */
	UFUNCTION(Client, Reliable)
	void Client_PlayerSettingsApplied(uint8 Mask);

private:
	/** Remote call objects need a replicated property (the game's own RCOs carry one too). */
	UPROPERTY(Replicated)
	bool mForceNetField_UReloadFromDDRCO = false;
};
