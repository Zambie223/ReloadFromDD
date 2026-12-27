#include "ReloadFromDDLocal.h"

#include "ReloadFromDDConstants.h"
#include "ReloadFromDDDevScript.h"
#include "ReloadFromDDHooks.h"
#include "ReloadFromDDHudSplit.h"
#include "ReloadFromDDLog.h"
#include "ReloadFromDDRCO.h"
#include "ReloadFromDDSubsystem.h"

#include "Configuration/ConfigManager.h"
#include "Configuration/Properties/ConfigPropertyBool.h"
#include "Configuration/Properties/ConfigPropertySection.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "FGCentralStorageSubsystem.h"
#include "FGCharacterPlayer.h"
#include "FGHUD.h"
#include "FGPlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Resources/FGItemDescriptor.h"
#include "UI/FGGameUI.h"

namespace
{
	/** How often this machine checks its connection to the server, the depot binding and the low-stock warning. */
	constexpr float TickSeconds = 1.0f;

	/** A client resends its switches this often until the server confirms them. */
	constexpr double ResendSeconds = 5.0;

	/** No low-stock warning this soon after a world appears, while equipment and inventories settle. */
	constexpr double WarningGraceSeconds = 5.0;

	TWeakObjectPtr<UReloadFromDDLocal> GInstance;

	UConfigPropertyBool* FindBoolProperty(UConfigPropertySection* Section, const FString& Key, FString* OutCanonicalKey = nullptr)
	{
		if (!Section)
		{
			return nullptr;
		}
		for (const TPair<FString, TObjectPtr<UConfigProperty>>& Pair : Section->SectionProperties)
		{
			if (Pair.Key.Equals(Key, ESearchCase::IgnoreCase))
			{
				if (OutCanonicalKey)
				{
					*OutCanonicalKey = Pair.Key;
				}
				return Cast<UConfigPropertyBool>(Pair.Value);
			}
		}
		return nullptr;
	}

	/** Accepts true/false, on/off, yes/no and 1/0. */
	bool ParseSwitch(const FString& Text, bool& OutValue)
	{
		for (const TCHAR* Word : {TEXT("true"), TEXT("on"), TEXT("yes"), TEXT("1")})
		{
			if (Text.Equals(Word, ESearchCase::IgnoreCase))
			{
				OutValue = true;
				return true;
			}
		}
		for (const TCHAR* Word : {TEXT("false"), TEXT("off"), TEXT("no"), TEXT("0")})
		{
			if (Text.Equals(Word, ESearchCase::IgnoreCase))
			{
				OutValue = false;
				return true;
			}
		}
		return false;
	}

	FText ItemName(const UClass* Item)
	{
		const TSubclassOf<UFGItemDescriptor> Descriptor(const_cast<UClass*>(Item));
		const FText Name = Descriptor ? UFGItemDescriptor::GetItemName(Descriptor) : FText::GetEmpty();
		return Name.IsEmpty() ? FText::FromString(Item ? Item->GetName() : TEXT("?")) : Name;
	}
}

UReloadFromDDLocal* UReloadFromDDLocal::Get(const UObject* WorldContext)
{
	return GInstance.Get();
}

UConfigPropertySection* UReloadFromDDLocal::GetConfigRootSection(const UGameInstance* InGameInstance)
{
	const UConfigManager* ConfigManager = InGameInstance ? InGameInstance->GetSubsystem<UConfigManager>() : nullptr;
	if (!ConfigManager)
	{
		return nullptr;
	}
	FConfigId ConfigId;
	ConfigId.ModReference = RFDD::ModReference;
	return ConfigManager->GetConfigurationRootSection(ConfigId);
}

FString UReloadFromDDLocal::DescribeMask(const uint8 InMask)
{
	FString Text;
	for (uint8 Index = 0; Index < static_cast<uint8>(RFDD::ECategory::Count); ++Index)
	{
		const RFDD::ECategory Category = static_cast<RFDD::ECategory>(Index);
		Text += FString::Printf(TEXT("%s%s=%s"), Text.IsEmpty() ? TEXT("") : TEXT(", "), RFDD::CategoryKey(Category),
			(InMask & RFDD::CategoryBit(Category)) ? TEXT("on") : TEXT("off"));
	}
	return Text;
}

void UReloadFromDDLocal::Start(UGameInstance* InGameInstance)
{
	GameInstance = InGameInstance;
	GInstance = this;
	BindConfig(); // reads the switches once bound
	if (!BoundSection.IsValid())
	{
		ReadConfig(TEXT("startup")); // not registered (yet): every category on, and the tick keeps trying to bind
	}
	if (!TickHandle.IsValid())
	{
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UReloadFromDDLocal::Tick), TickSeconds);
	}
}

void UReloadFromDDLocal::Stop()
{
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
	UnbindConfig();
	UnbindDepot();
	if (GInstance.Get() == this)
	{
		GInstance.Reset();
	}
}

void UReloadFromDDLocal::BeginDestroy()
{
	Stop();
	Super::BeginDestroy();
}

void UReloadFromDDLocal::ReadConfig(const TCHAR* Reason)
{
	UConfigPropertySection* Root = GetConfigRootSection(GameInstance.Get());
	uint8 NewMask = RFDD::AllCategoriesMask;
	bool bNewWarning = true;
	bool bNewSplit = true;
	if (!Root)
	{
		UE_LOG(LogReloadFromDD, Warning, TEXT("Configuration '%s' is not registered; every category stays on (the default)"), RFDD::ModReference);
	}
	else
	{
		NewMask = 0;
		for (uint8 Index = 0; Index < static_cast<uint8>(RFDD::ECategory::Count); ++Index)
		{
			const RFDD::ECategory Category = static_cast<RFDD::ECategory>(Index);
			const UConfigPropertyBool* Switch = FindBoolProperty(Root, RFDD::CategoryKey(Category));
			if (!Switch)
			{
				UE_LOG(LogReloadFromDD, Warning, TEXT("Config key '%s' missing or not a switch; treating it as on"), RFDD::CategoryKey(Category));
			}
			if (!Switch || Switch->Value)
			{
				NewMask |= RFDD::CategoryBit(Category);
			}
		}
		const UConfigPropertyBool* Warning = FindBoolProperty(Root, RFDD::LowStockWarningKey);
		bNewWarning = !Warning || Warning->Value;
		const UConfigPropertyBool* Split = FindBoolProperty(Root, RFDD::DepotSplitHudKey);
		bNewSplit = !Split || Split->Value;
	}

	const bool bMaskChanged = NewMask != Mask;
	Mask = NewMask;
	bLowStockWarning = bNewWarning;
	bDepotSplitHud = bNewSplit;
	RFDD::SetLocalMask(Mask);
	UE_LOG(LogReloadFromDD, Log, TEXT("This player's settings (%s): %s; low-stock warning %s; HUD split %s"), Reason, *DescribeMask(Mask),
		bLowStockWarning ? TEXT("on") : TEXT("off"), bDepotSplitHud ? TEXT("on") : TEXT("off"));
	// Re-draws the HUD counters if the switch changed; a category change is picked up by the refresh below.
	RFDD::HudSplit::SetEnabled(bDepotSplitHud);
	if (bMaskChanged)
	{
		UWorld* World = GameInstance.IsValid() ? GameInstance->GetWorld() : nullptr;
		// Jetpacks cache which fuel types are available; recompute them with the new settings.
		FReloadFromDDHooks::RefreshJetpacks(World);
		RFDD::HudSplit::Refresh();
		WarnState.Reset();
		if (World)
		{
			SyncWithServer(World); // send at once rather than on the next tick
		}
	}
}

void UReloadFromDDLocal::BindConfig()
{
	UConfigPropertySection* Root = GetConfigRootSection(GameInstance.Get());
	if (!Root || BoundSection.Get() == Root)
	{
		return;
	}
	UnbindConfig();
	Root->OnPropertyValueChanged.AddUniqueDynamic(this, &UReloadFromDDLocal::OnConfigValueChanged);
	BoundSection = Root;
	ReadConfig(TEXT("configuration registered"));
}

void UReloadFromDDLocal::UnbindConfig()
{
	if (UConfigPropertySection* Section = BoundSection.Get())
	{
		Section->OnPropertyValueChanged.RemoveDynamic(this, &UReloadFromDDLocal::OnConfigValueChanged);
	}
	BoundSection.Reset();
}

void UReloadFromDDLocal::OnConfigValueChanged()
{
	ReadConfig(TEXT("Mod Options changed"));
}

bool UReloadFromDDLocal::Tick(float DeltaSeconds)
{
	BindConfig(); // no-op once bound; covers a configuration registered after startup
	UWorld* World = GameInstance.IsValid() ? GameInstance->GetWorld() : nullptr;
	if (World != CurrentWorld.Get())
	{
		CurrentWorld = World;
		WorldSeenAt = FPlatformTime::Seconds();
		WarnState.Reset();
		SentTo.Reset();
		AckedBy.Reset();
		PendingJetpackRefresh.Reset();
	}
	if (!World || !World->IsGameWorld())
	{
		return true;
	}
#if RELOADFROMDD_DEV_COMMANDS
	// Tests start once this machine's player exists (on a client, long before the world subsystem replicates).
	if (const APlayerController* Controller = GameInstance->GetFirstLocalPlayerController(World))
	{
		if (Cast<AFGCharacterPlayer>(Controller->GetPawn()))
		{
			RFDD::DevScript::OnGameWorldBegan(World);
		}
	}
#endif
	BindDepot(World);
	RunPendingJetpackRefreshes(World);
	SyncWithServer(World);
	CheckLowStock(World);
	// Catches splits that changed without a new total (items moved between the inventory and the depot).
	RFDD::HudSplit::Refresh();
	return true;
}

void UReloadFromDDLocal::BindDepot(UWorld* World)
{
	AFGCentralStorageSubsystem* Depot = AFGCentralStorageSubsystem::Get(World);
	if (BoundDepot.Get() == Depot)
	{
		return;
	}
	UnbindDepot();
	if (!Depot)
	{
		return; // clients receive the depot subsystem by replication; the next tick tries again
	}
	Depot->mOnCentralStorageItemAmountUpdatedDelegate.AddUniqueDynamic(this, &UReloadFromDDLocal::OnDepotItemAmountUpdated);
	BoundDepot = Depot;
	UE_LOG(LogReloadFromDD, Log, TEXT("Depot available on this machine %.0f s after the world appeared"), FPlatformTime::Seconds() - WorldSeenAt);
	// Jetpacks equipped before the depot existed on this machine still have inventory-only fuel availability.
	FReloadFromDDHooks::RefreshJetpacks(World);
}

void UReloadFromDDLocal::UnbindDepot()
{
	if (AFGCentralStorageSubsystem* Depot = BoundDepot.Get())
	{
		Depot->mOnCentralStorageItemAmountUpdatedDelegate.RemoveDynamic(this, &UReloadFromDDLocal::OnDepotItemAmountUpdated);
	}
	BoundDepot.Reset();
}

void UReloadFromDDLocal::OnDepotItemAmountUpdated(TSubclassOf<UFGItemDescriptor> ItemClass, int32 NewAmount)
{
	if (!ItemClass || !RFDD::IsEnabledForAnyone(RFDD::ECategory::JetpackFuel))
	{
		return;
	}
	FReloadFromDDHooks::RefreshJetpacks(CurrentWorld.Get(), ItemClass.Get());
	// On a client the stored amounts may not have replicated yet (the refresh above then counted the old amount):
	// refresh again from Tick once they match. Seen on a dedicated server: the jetpack's count stayed one too high.
	const AFGCentralStorageSubsystem* Depot = BoundDepot.Get();
	if (Depot && Depot->GetNumItemsFromCentralStorage(ItemClass) != NewAmount)
	{
		PendingJetpackRefresh.Add(ItemClass.Get(), {NewAmount, FPlatformTime::Seconds() + 10.0, FPlatformTime::Seconds()});
	}
}

void UReloadFromDDLocal::RunPendingJetpackRefreshes(UWorld* World)
{
	const AFGCentralStorageSubsystem* Depot = BoundDepot.Get();
	const double Now = FPlatformTime::Seconds();
	for (auto It = PendingJetpackRefresh.CreateIterator(); It; ++It)
	{
		const UClass* Item = It.Key().Get();
		if (!Item || !Depot)
		{
			It.RemoveCurrent();
			continue;
		}
		// Until: the announced amount can also be stale (several changes, the stored amounts already past it).
		const int32 Stored = Depot->GetNumItemsFromCentralStorage(const_cast<UClass*>(Item));
		if (Stored == It.Value().Amount || Now >= It.Value().Until)
		{
#if RELOADFROMDD_DEV_COMMANDS
			UE_LOG(LogReloadFromDD, Log, TEXT("[dev] Jetpack refresh for %s re-run %.2f s after the depot announced %d (stored now %d%s)"),
				*Item->GetName(), Now - It.Value().Since, It.Value().Amount, Stored, Stored == It.Value().Amount ? TEXT("") : TEXT(", gave up waiting"));
#endif
			FReloadFromDDHooks::RefreshJetpacks(World, Item);
			It.RemoveCurrent();
		}
	}
}

void UReloadFromDDLocal::SyncWithServer(UWorld* World)
{
	const ENetMode NetMode = World->GetNetMode();
	if (NetMode == NM_Standalone || NetMode == NM_DedicatedServer)
	{
		return; // single player needs nobody else to know; a dedicated server has no player of its own
	}
	APlayerController* Controller = GameInstance.IsValid() ? GameInstance->GetFirstLocalPlayerController(World) : nullptr;
	if (!Controller)
	{
		return;
	}
	if (NetMode == NM_ListenServer)
	{
		// The host's own switches already apply to the host; this only lets joined players predict the host.
		if (AReloadFromDDSubsystem* Subsystem = AReloadFromDDSubsystem::Get(World))
		{
			if (APlayerState* Player = Controller->PlayerState)
			{
				Subsystem->ServerSetPlayerSettings(Player, Mask);
			}
		}
		return;
	}

	// Client.
	if (AckedBy.Get() == Controller && AckedMask == Mask)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (SentTo.Get() == Controller && SentMask == Mask && Now - SentAt < ResendSeconds)
	{
		return;
	}
	AFGPlayerController* FGController = Cast<AFGPlayerController>(Controller);
	// The exported (non-template) lookup: the template version is inline and reads a member at a compiled offset.
	UReloadFromDDRCO* RCO = FGController ? Cast<UReloadFromDDRCO>(FGController->GetRemoteCallObjectOfClass(UReloadFromDDRCO::StaticClass())) : nullptr;
	if (!RCO)
	{
		return; // not replicated yet; the next tick tries again
	}
	UE_LOG(LogReloadFromDD, Log, TEXT("Sending this player's settings to the server: %s"), *DescribeMask(Mask));
	RCO->Server_SetPlayerSettings(Mask);
	SentTo = Controller;
	SentMask = Mask;
	SentAt = Now;
}

void UReloadFromDDLocal::OnServerAcknowledged(const APlayerController* Controller, const uint8 InMask)
{
	AckedBy = Controller;
	AckedMask = InMask;
}

void UReloadFromDDLocal::CheckLowStock(UWorld* World)
{
	if (!bLowStockWarning || World->GetNetMode() == NM_DedicatedServer || FPlatformTime::Seconds() - WorldSeenAt < WarningGraceSeconds)
	{
		WarnState.Reset();
		return;
	}
	APlayerController* Controller = GameInstance.IsValid() ? GameInstance->GetFirstLocalPlayerController(World) : nullptr;
	const AFGCharacterPlayer* Character = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
	if (!Character)
	{
		return; // in a vehicle, dead, or not spawned yet: keep the current state
	}
	TArray<RFDD::FStockLine> Lines;
	FReloadFromDDHooks::GetWatchedStock(Character, Lines);

	TMap<TWeakObjectPtr<const UClass>, uint8> NewState;
	for (const RFDD::FStockLine& Line : Lines)
	{
		const uint8 State = Line.Total <= 0 ? 2 : (Line.Total < Line.Threshold ? 1 : 0);
		const uint8 Previous = WarnState.FindRef(Line.Item);
		NewState.Add(Line.Item, State);
		if (State <= Previous)
		{
			continue;
		}
		const FText Name = ItemName(Line.Item);
		const FText Message = State == 2
			? FText::Format(NSLOCTEXT("ReloadFromDD", "OutOfStock", "Out of {0} (inventory and Dimensional Depot)"), Name)
			: FText::Format(NSLOCTEXT("ReloadFromDD", "LowStock", "Low on {0}: {1} left (inventory and Dimensional Depot)"), Name, FText::AsNumber(Line.Total));
		UE_LOG(LogReloadFromDD, Log, TEXT("Low-stock warning: %s"), *Message.ToString());
		const AFGHUD* HUD = Cast<AFGHUD>(Controller->GetHUD());
		if (UFGGameUI* GameUI = HUD ? HUD->GetGameUI() : nullptr)
		{
			GameUI->ShowTextNotification(Message);
		}
	}
	// Items no longer held or worn are forgotten, so picking one up again warns again if it's still low.
	WarnState = MoveTemp(NewState);
}

bool UReloadFromDDLocal::SetConfigValue(const UWorld* World, const FString& Key, const FString& ValueText, FString& OutMessage)
{
	if (World && World->GetNetMode() == NM_DedicatedServer)
	{
		OutMessage = TEXT("Refused: settings are per player. Each player sets them in their own Mods menu; a dedicated server has none.");
		return false;
	}
	bool bNewValue = false;
	if (!ParseSwitch(ValueText, bNewValue))
	{
		OutMessage = TEXT("Refused: the value must be true or false.");
		return false;
	}
	FString CanonicalKey;
	UConfigPropertyBool* Property = FindBoolProperty(GetConfigRootSection(GameInstance.Get()), Key, &CanonicalKey);
	if (!Property)
	{
		FString Keys;
		for (const TCHAR* Name : RFDD::CategoryKeys)
		{
			Keys += FString::Printf(TEXT("%s, "), Name);
		}
		Keys += FString::Printf(TEXT("%s, %s"), RFDD::LowStockWarningKey, RFDD::DepotSplitHudKey);
		OutMessage = FString::Printf(TEXT("Unknown key '%s', or the configuration is not registered. Keys: %s"), *Key, *Keys);
		return false;
	}
	Property->Value = bNewValue;
	// MarkDirty saves the file, refreshes SML's caches and fires OnPropertyValueChanged, which applies the value.
	Property->MarkDirty();
	OutMessage = FString::Printf(TEXT("%s set to %s for this player."), *CanonicalKey, bNewValue ? TEXT("true") : TEXT("false"));
	return true;
}

void UReloadFromDDLocal::DescribeStatus(const UWorld* World, TArray<FString>& OutLines) const
{
	if (World && World->GetNetMode() == NM_DedicatedServer)
	{
		OutLines.Add(TEXT("  This machine: dedicated server (no player of its own; its Mod Options are not used)"));
		return;
	}
	OutLines.Add(FString::Printf(TEXT("  This player: %s; low-stock warning %s; HUD split %s"), *DescribeMask(Mask),
		bLowStockWarning ? TEXT("on") : TEXT("off"), bDepotSplitHud ? TEXT("on") : TEXT("off")));
	if (World && World->GetNetMode() == NM_Client)
	{
		const bool bConfirmed = AckedBy.IsValid() && AckedMask == Mask;
		OutLines.Add(FString::Printf(TEXT("  Server has this player's settings: %s"), bConfirmed ? TEXT("yes") : TEXT("not yet")));
	}
	OutLines.Add(FString::Printf(TEXT("  Depot bound: %s"), BoundDepot.IsValid() ? TEXT("yes") : TEXT("no")));
}
