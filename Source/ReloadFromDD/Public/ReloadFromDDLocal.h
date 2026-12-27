#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "UObject/Object.h"
#include "ReloadFromDDLocal.generated.h"

class AFGCentralStorageSubsystem;
class APlayerController;
class UConfigPropertySection;
class UFGItemDescriptor;
class UGameInstance;

/**
 * This machine's side of Reload From DD, alive as long as the game instance (main menu and every world).
 *
 * - Reads this machine's Mod Options: the switches for this machine's own player, and the low-stock warning.
 *   They apply to the local player at once, without waiting for anything from the server.
 * - On a client, sends the switches to the server through the player's remote call object until the server confirms.
 *   On a listen host, hands its own switches to the world subsystem so joined players can predict the host.
 * - Refreshes equipped jetpacks when depot stock changes (the game only re-checks fuel on inventory changes).
 * - Shows the low-stock warning for the local player's equipment.
 *
 * Deliberately not a replicated actor: on a big save a client receives those 1-2 minutes after joining.
 */
UCLASS()
class RELOADFROMDD_API UReloadFromDDLocal : public UObject
{
	GENERATED_BODY()

public:
	/** The instance of this process's game instance, or null before the mod has initialised. */
	static UReloadFromDDLocal* Get(const UObject* WorldContext = nullptr);

	/** Returns this mod's live configuration root section, or null if the configuration is not registered. */
	static UConfigPropertySection* GetConfigRootSection(const UGameInstance* GameInstance);

	void Start(UGameInstance* InGameInstance);
	void Stop();
	virtual void BeginDestroy() override;

	/** Sets one of this machine's own switches, saves it and applies it. Refused on a dedicated server (no player). */
	bool SetConfigValue(const UWorld* World, const FString& Key, const FString& ValueText, FString& OutMessage);

	/** Called by the remote call object when the server confirms this player's switches. */
	void OnServerAcknowledged(const APlayerController* Controller, uint8 InMask);

	uint8 GetMask() const { return Mask; }
	bool IsLowStockWarningOn() const { return bLowStockWarning; }
	bool IsDepotSplitHudOn() const { return bDepotSplitHud; }

	void DescribeStatus(const UWorld* World, TArray<FString>& OutLines) const;

	/** "Ammo=on, JetpackFuel=off, ..." */
	static FString DescribeMask(uint8 InMask);

private:
	bool Tick(float DeltaSeconds);
	void ReadConfig(const TCHAR* Reason);
	void BindConfig();
	void UnbindConfig();
	void BindDepot(UWorld* World);
	void UnbindDepot();
	void SyncWithServer(UWorld* World);
	void CheckLowStock(UWorld* World);
	void RunPendingJetpackRefreshes(UWorld* World);

	UFUNCTION()
	void OnConfigValueChanged();

	UFUNCTION()
	void OnDepotItemAmountUpdated(TSubclassOf<UFGItemDescriptor> ItemClass, int32 NewAmount);

	TWeakObjectPtr<UGameInstance> GameInstance;
	FTSTicker::FDelegateHandle TickHandle;
	TWeakObjectPtr<UConfigPropertySection> BoundSection;
	TWeakObjectPtr<AFGCentralStorageSubsystem> BoundDepot;
	TWeakObjectPtr<UWorld> CurrentWorld;
	double WorldSeenAt = 0.0;

	/** This machine's own switches (one bit per category), the low-stock warning switch and the HUD split switch. */
	uint8 Mask = 0;
	bool bLowStockWarning = true;
	bool bDepotSplitHud = true;

	/** What was last sent to (or confirmed by) the server, and through which player controller. */
	TWeakObjectPtr<const APlayerController> SentTo;
	int32 SentMask = -1;
	double SentAt = 0.0;
	TWeakObjectPtr<const APlayerController> AckedBy;
	int32 AckedMask = -1;

	/**
	 * Jetpack refreshes waiting for the depot's stored amounts to replicate. On a client the depot announces a new
	 * amount with a remote call that can arrive before the stored amounts it reads from, so a refresh at the call
	 * still sees the old count. Per item: the announced amount and when to give up waiting and refresh anyway.
	 */
	struct FPendingJetpackRefresh
	{
		int32 Amount = 0;
		double Until = 0.0;
		double Since = 0.0;
	};
	TMap<TWeakObjectPtr<const UClass>, FPendingJetpackRefresh> PendingJetpackRefresh;

	/** Per watched item: 0 fine, 1 warned low, 2 warned empty. */
	TMap<TWeakObjectPtr<const UClass>, uint8> WarnState;
};
