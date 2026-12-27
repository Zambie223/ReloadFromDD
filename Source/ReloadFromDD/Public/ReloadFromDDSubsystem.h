#pragma once

#include "CoreMinimal.h"
#include "Subsystem/ModSubsystem.h"
#include "ReloadFromDDSubsystem.generated.h"

class APlayerState;

/** One player's switches, as that player's game sent them to the server. */
USTRUCT()
struct FReloadFromDDPlayerSettings
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<APlayerState> Player = nullptr;

	/** One bit per RFDD::ECategory. */
	UPROPERTY()
	uint8 Mask = 0;
};

/**
 * Holds every player's switches in this world. Settings are per player: each player's own Mod Options decide what
 * that player's equipment takes from the depot (UReloadFromDDLocal applies them to the local player at once).
 *
 * The server keeps the switches each player's game sent and replicates them, so every machine can also predict the
 * other players' equipment. A client receives this actor late on a big save; that only delays the prediction of
 * other players, never the client's own settings.
 */
UCLASS()
class RELOADFROMDD_API AReloadFromDDSubsystem : public AModSubsystem
{
	GENERATED_BODY()

public:
	AReloadFromDDSubsystem();

	/** Returns the subsystem in this world, or null (main menu, or on a client before replication). */
	static AReloadFromDDSubsystem* Get(UWorld* World);

	/** Server only: records one player's switches. */
	void ServerSetPlayerSettings(APlayerState* Player, uint8 Mask);

	/** Writes this machine's and every known player's settings to the output device and the log. */
	void DescribeStatus(FOutputDevice& Ar) const;

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	virtual void Init() override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	/** Copies PlayerSettings into the hooks' lookup table. */
	void RebuildLookup();
	/** Server: forgets players who have left. */
	void PruneLeftPlayers();

	UFUNCTION()
	void OnRep_PlayerSettings();

	UPROPERTY(ReplicatedUsing = OnRep_PlayerSettings)
	TArray<FReloadFromDDPlayerSettings> PlayerSettings;

	FTimerHandle PruneTimer;
};
