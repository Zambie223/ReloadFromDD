// Console commands. RFDD.Status works anywhere (on a dedicated server from the Server Manager console, which the game
// restricts to administrators). RFDD.Set changes this machine's own player's switches, so a dedicated server refuses it.

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "ReloadFromDDConstants.h"
#include "ReloadFromDDHooks.h"
#include "ReloadFromDDLocal.h"
#include "ReloadFromDDSubsystem.h"

#if RELOADFROMDD_DEV_COMMANDS
#include "Equipment/FGEquipment.h"
#include "FGCentralStorageSubsystem.h"
#include "FGCharacterPlayer.h"
#include "FGDriveablePawn.h"
#include "FGInventoryComponent.h"
#include "FGInventoryComponentEquipment.h"
#include "FGPlayerState.h"
#include "GameFramework/PlayerController.h"
#include "Resources/FGItemDescriptor.h"
#include "UObject/UObjectIterator.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Toolkit/ScriptExprHelper.h"
#include "UObject/SoftObjectPath.h"
#endif

namespace
{
	FAutoConsoleCommandWithWorldArgsAndOutputDevice GStatusCommand(
		TEXT("RFDD.Status"),
		TEXT("Shows which consumables Reload From DD takes from the Dimensional Depot, for this player and every known player."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			if (const AReloadFromDDSubsystem* Subsystem = AReloadFromDDSubsystem::Get(World))
			{
				Subsystem->DescribeStatus(Ar);
				return;
			}
			// A client gets the world subsystem late on a big save; this player's own settings already apply.
			TArray<FString> Lines;
			Lines.Add(TEXT("Reload From DD status (other players' settings not received yet)"));
			FReloadFromDDHooks::DescribeStatus(Lines);
			if (const UReloadFromDDLocal* Local = UReloadFromDDLocal::Get())
			{
				Local->DescribeStatus(World, Lines);
			}
			for (const FString& Line : Lines)
			{
				Ar.Log(Line);
			}
		}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GSetCommand(
		TEXT("RFDD.Set"),
		TEXT("RFDD.Set <Ammo|JetpackFuel|ChainsawFuel|Filters|Healing|LowStockWarning|DepotSplitHud> <true|false> - changes and saves one of this player's own switches."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			if (Args.Num() != 2)
			{
				Ar.Log(TEXT("Usage: RFDD.Set <Ammo|JetpackFuel|ChainsawFuel|Filters|Healing|LowStockWarning|DepotSplitHud> <true|false>"));
				return;
			}
			UReloadFromDDLocal* Local = UReloadFromDDLocal::Get();
			if (!Local)
			{
				Ar.Log(TEXT("Reload From DD has not started yet."));
				return;
			}
			FString Message;
			Local->SetConfigValue(World, Args[0], Args[1], Message);
			Ar.Log(Message);
		}));

#if RELOADFROMDD_DEV_COMMANDS
	void LogLines(FOutputDevice& Ar, const TArray<FString>& Lines)
	{
		for (const FString& Line : Lines)
		{
			Ar.Log(Line);
			UE_LOG(LogTemp, Log, TEXT("[RFDD dev] %s"), *Line);
		}
	}

	/**
	 * Finds an item descriptor class by name, with or without the _C suffix, among loaded classes. A name with a '/' is
	 * a package path ("/Mod/Items/Desc_X", or the full "/Mod/Items/Desc_X.Desc_X_C") and is loaded if needed: other
	 * mods' items are often not loaded until something references them, and the asset registry cannot find them when a
	 * mod's pak mounts its AssetRegistry.bin elsewhere (Better Guns mounts under Mods/GameFeatures/).
	 */
	UClass* FindItemClass(const FString& Name)
	{
		if (Name.Contains(TEXT("/")))
		{
			FString Path = Name;
			if (!Path.Contains(TEXT(".")))
			{
				Path += TEXT(".") + FPaths::GetBaseFilename(Path) + TEXT("_C");
			}
			UClass* Loaded = FSoftClassPath(Path).TryLoadClass<UFGItemDescriptor>();
			UE_LOG(LogTemp, Log, TEXT("[RFDD dev] load %s -> %s"), *Path, Loaded ? TEXT("loaded") : TEXT("failed"));
			return Loaded && Loaded->IsChildOf(UFGItemDescriptor::StaticClass()) ? Loaded : nullptr;
		}
		const FString WithSuffix = Name.EndsWith(TEXT("_C")) ? Name : Name + TEXT("_C");
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (Class->IsChildOf(UFGItemDescriptor::StaticClass()) && !Class->HasAnyClassFlags(CLASS_NewerVersionExists)
				&& (Class->GetName().Equals(WithSuffix, ESearchCase::IgnoreCase) || Class->GetName().Equals(Name, ESearchCase::IgnoreCase)))
			{
				return Class;
			}
		}
		return nullptr;
	}

	/** Which player the dev commands act on, in player-controller order (0 = host or first player). Clients only have their own. */
	TAutoConsoleVariable<int32> CVarDevPlayer(
		TEXT("RFDD.DevPlayer"), 0,
		TEXT("[dev] Index of the player the RFDD dev commands act on (0 = host or first player)."));

	/** The selected player's character (see RFDD.DevPlayer), or on a client its own. */
	AFGCharacterPlayer* FindCharacter(UWorld* World)
	{
		if (!World)
		{
			return nullptr;
		}
		const int32 Wanted = World->GetNetMode() == NM_Client ? 0 : FMath::Max(0, CVarDevPlayer.GetValueOnGameThread());
		int32 Index = 0;
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			APawn* Pawn = It->Get() ? It->Get()->GetPawn() : nullptr;
			// A driving player's controller holds the vehicle; the character is its driver.
			const AFGDriveablePawn* Vehicle = Cast<AFGDriveablePawn>(Pawn);
			if (AFGCharacterPlayer* Character = Vehicle ? Vehicle->GetDriver() : Cast<AFGCharacterPlayer>(Pawn))
			{
				if (Index++ == Wanted)
				{
					return Character;
				}
			}
		}
		return nullptr;
	}

	FString Counts(AFGCharacterPlayer* Character, UClass* Item)
	{
		const AFGCentralStorageSubsystem* Depot = AFGCentralStorageSubsystem::Get(Character->GetWorld());
		return FString::Printf(TEXT("%s: inventory %d, depot %d"), *Item->GetName(),
			Character->GetInventory() ? Character->GetInventory()->GetNumItems(Item) : -1, Depot ? Depot->GetNumItemsFromCentralStorage(Item) : -1);
	}

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GCallsCommand(
		TEXT("RFDD.Calls"),
		TEXT("[dev] RFDD.Calls [reset] - hook call counts per second, to measure overhead."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			TArray<FString> Lines;
			FReloadFromDDHooks::DescribeCallCounts(Lines, Args.Num() > 0 && Args[0].Equals(TEXT("reset"), ESearchCase::IgnoreCase));
			LogLines(Ar, Lines);
		}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GDumpCommand(
		TEXT("RFDD.DumpEquipment"),
		TEXT("[dev] Lists every loaded equipment class with its cost to use, ammo and fuel."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			TArray<FString> Lines;
			FReloadFromDDHooks::DumpEquipment(Lines);
			LogLines(Ar, Lines);
		}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GCountCommand(
		TEXT("RFDD.Count"),
		TEXT("[dev] RFDD.Count <ItemDesc> - the player's inventory count (without the depot) and the depot count."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			AFGCharacterPlayer* Character = FindCharacter(World);
			UClass* Item = Args.Num() > 0 ? FindItemClass(Args[0]) : nullptr;
			if (!Character || !Item)
			{
				Ar.Log(TEXT("Usage: RFDD.Count <ItemDesc> (needs a player and a loaded item class)"));
				return;
			}
			LogLines(Ar, {Counts(Character, Item)});
		}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GDepotCommand(
		TEXT("RFDD.Depot"),
		TEXT("[dev] RFDD.Depot <ItemDesc> <+N|-N> - adds (via an empty inventory slot and the normal upload) or removes depot items. Host or server only."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			AFGCharacterPlayer* Character = FindCharacter(World);
			AFGCentralStorageSubsystem* Depot = AFGCentralStorageSubsystem::Get(World);
			UClass* Item = Args.Num() > 1 ? FindItemClass(Args[0]) : nullptr;
			if (!Character || !Depot || !Item || !Character->HasAuthority())
			{
				Ar.Log(TEXT("Usage (host or server): RFDD.Depot <ItemDesc> <+N|-N>"));
				return;
			}
			const int32 Delta = FCString::Atoi(*Args[1]);
			if (Delta < 0)
			{
				const int32 Taken = Depot->TryRemoveItemsFromCentralStorage(Item, -Delta);
				LogLines(Ar, {FString::Printf(TEXT("Removed %d from the depot. %s"), Taken, *Counts(Character, Item))});
				return;
			}
			UFGInventoryComponent* Inventory = Character->GetInventory();
			const int32 StackSize = FMath::Max(1, UFGItemDescriptor::GetStackSize(Item));
			int32 Remaining = Delta;
			int32 Uploaded = 0;
			while (Remaining > 0)
			{
				const int32 Slot = Inventory->FindEmptyIndex();
				if (Slot == INDEX_NONE)
				{
					Ar.Log(TEXT("Stopped: needs one empty inventory slot to stage the items."));
					break;
				}
				const int32 Batch = FMath::Min(Remaining, StackSize);
				Inventory->AddStackToIndex(Slot, FInventoryStack(Batch, Item), true);
				int32 Guard = 0;
				while (Inventory->IsSomethingOnIndex(Slot) && Guard++ < Batch + 1)
				{
					FInventoryStack Before;
					Inventory->GetStackFromIndex(Slot, Before);
					if (!Depot->UploadItemFromInventoryToCentralStorage(Inventory, Slot))
					{
						break;
					}
					FInventoryStack After;
					Inventory->GetStackFromIndex(Slot, After);
					Uploaded += Before.NumItems - (After.HasItems() ? After.NumItems : 0);
				}
				if (Inventory->IsSomethingOnIndex(Slot))
				{
					Inventory->RemoveAllFromIndex(Slot);
					Ar.Log(TEXT("Stopped: the depot is full for this item (leftover staged items were discarded)."));
					break;
				}
				Remaining -= Batch;
			}
			LogLines(Ar, {FString::Printf(TEXT("Uploaded %d. %s"), Uploaded, *Counts(Character, Item))});
		}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GInvCommand(
		TEXT("RFDD.Inv"),
		TEXT("[dev] RFDD.Inv <ItemDesc> <+N|-N|clear> - adds to or removes from the player's inventory. Host or server only."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			AFGCharacterPlayer* Character = FindCharacter(World);
			UClass* Item = Args.Num() > 1 ? FindItemClass(Args[0]) : nullptr;
			if (!Character || !Item || !Character->HasAuthority())
			{
				Ar.Log(TEXT("Usage (host or server): RFDD.Inv <ItemDesc> <+N|-N|clear>"));
				return;
			}
			UFGInventoryComponent* Inventory = Character->GetInventory();
			const int32 Have = Inventory->GetNumItems(Item);
			if (Args[1].Equals(TEXT("clear"), ESearchCase::IgnoreCase))
			{
				if (Have > 0)
				{
					Inventory->Remove(Item, Have);
				}
			}
			else
			{
				const int32 Delta = FCString::Atoi(*Args[1]);
				if (Delta > 0)
				{
					Inventory->AddStack(FInventoryStack(Delta, Item), true);
				}
				else if (Delta < 0)
				{
					Inventory->Remove(Item, FMath::Min(Have, -Delta));
				}
			}
			LogLines(Ar, {Counts(Character, Item)});
		}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GEquipCommand(
		TEXT("RFDD.Equip"),
		TEXT("[dev] RFDD.Equip <EquipmentDesc> <arms|back|head|body|legs> [count] - puts an item into an equipment slot and makes it active. Host or server only."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			AFGCharacterPlayer* Character = FindCharacter(World);
			UClass* Item = Args.Num() > 1 ? FindItemClass(Args[0]) : nullptr;
			static const TPair<const TCHAR*, EEquipmentSlot> Slots[] = {
				{TEXT("arms"), EEquipmentSlot::ES_ARMS}, {TEXT("back"), EEquipmentSlot::ES_BACK}, {TEXT("head"), EEquipmentSlot::ES_HEAD},
				{TEXT("body"), EEquipmentSlot::ES_BODY}, {TEXT("legs"), EEquipmentSlot::ES_LEGS}};
			EEquipmentSlot Slot = EEquipmentSlot::ES_NONE;
			for (const TPair<const TCHAR*, EEquipmentSlot>& Pair : Slots)
			{
				if (Args.Num() > 1 && Args[1].Equals(Pair.Key, ESearchCase::IgnoreCase))
				{
					Slot = Pair.Value;
				}
			}
			if (!Character || !Item || Slot == EEquipmentSlot::ES_NONE || !Character->HasAuthority())
			{
				Ar.Log(TEXT("Usage (host or server): RFDD.Equip <EquipmentDesc> <arms|back|head|body|legs> [count]"));
				return;
			}
			UFGInventoryComponentEquipment* SlotInventory = Character->GetEquipmentSlot(Slot);
			if (!SlotInventory)
			{
				Ar.Log(TEXT("No such equipment slot."));
				return;
			}
			int32 Index = SlotInventory->FindEmptyIndex();
			if (Index == INDEX_NONE)
			{
				// Test saves only: replace whatever is active in the full slot.
				Index = FMath::Max(0, SlotInventory->GetActiveIndex());
				FInventoryStack Replaced;
				SlotInventory->GetStackFromIndex(Index, Replaced);
				SlotInventory->RemoveAllFromIndex(Index);
				Ar.Logf(TEXT("Slot was full; discarded %s from index %d."), Replaced.HasItems() ? *Replaced.Item.GetItemClass()->GetName() : TEXT("nothing"), Index);
			}
			const int32 Count = Args.Num() > 2 ? FMath::Max(1, FCString::Atoi(*Args[2])) : 1;
			const int32 Added = SlotInventory->AddStackToIndex(Index, FInventoryStack(Count, Item), true);
			SlotInventory->SetActiveEquipmentIndex(Index);
			AFGEquipment* Equipped = Character->GetEquipmentInSlot(Slot);
			LogLines(Ar, {FString::Printf(TEXT("Added %d to slot index %d; now equipped: %s"), Added, Index, Equipped ? *Equipped->GetClass()->GetName() : TEXT("nothing"))});
		}));

	/** The vehicle RFDD.Drive spawned, removed again by "RFDD.Drive off". */
	TWeakObjectPtr<AFGDriveablePawn> GDevVehicle;

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GDriveCommand(
		TEXT("RFDD.Drive"),
		TEXT("[dev] RFDD.Drive <vehicle class path>|off - spawns a vehicle next to the player and puts the player in it as the driver, or gets out and removes it. Host or server only."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			AFGCharacterPlayer* Character = FindCharacter(World);
			if (!Character || Args.Num() < 1 || !Character->HasAuthority())
			{
				Ar.Log(TEXT("Usage (host or server): RFDD.Drive <vehicle class path>|off"));
				return;
			}
			if (Args[0].Equals(TEXT("off"), ESearchCase::IgnoreCase))
			{
				if (AFGDriveablePawn* Driven = Character->GetDrivenVehicle())
				{
					Driven->DriverLeave();
				}
				if (AFGDriveablePawn* Spawned = GDevVehicle.Get())
				{
					Spawned->Destroy();
				}
				GDevVehicle.Reset();
			}
			else
			{
				UClass* VehicleClass = FSoftClassPath(Args[0]).TryLoadClass<AFGDriveablePawn>();
				if (!VehicleClass || !VehicleClass->IsChildOf(AFGDriveablePawn::StaticClass()))
				{
					Ar.Logf(TEXT("Not a vehicle class: %s"), *Args[0]);
					return;
				}
				FActorSpawnParameters Params;
				Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
				const FVector Where = Character->GetActorLocation() + Character->GetActorForwardVector() * 800.0f + FVector(0.0f, 0.0f, 200.0f);
				AFGDriveablePawn* Vehicle = World->SpawnActor<AFGDriveablePawn>(VehicleClass, Where, Character->GetActorRotation(), Params);
				if (!Vehicle)
				{
					Ar.Log(TEXT("The vehicle could not be spawned."));
					return;
				}
				GDevVehicle = Vehicle;
				const bool bEntered = Vehicle->DriverEnter(Character);
				Ar.Logf(TEXT("DriverEnter: %s"), bEntered ? TEXT("true") : TEXT("false"));
			}
			// What the hooks see for this character: GetPlayerState() is cleared while driving, the controlling one isn't.
			const AFGPlayerState* Controlling = Character->GetControllingPlayerState();
			LogLines(Ar, {FString::Printf(TEXT("driving: %s, own player state: %s, controlling player state: %s; switches the hooks use: %s"),
				Character->IsDrivingVehicle() ? TEXT("yes") : TEXT("no"), Character->GetPlayerState() ? TEXT("set") : TEXT("none"),
				Controlling ? TEXT("set") : TEXT("none"), *UReloadFromDDLocal::DescribeMask(RFDD::GetMaskFor(Character)))});
		}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GPriorityCommand(
		TEXT("RFDD.InvFirst"),
		TEXT("[dev] RFDD.InvFirst <0|1> - sets the game's \"take from inventory before Dimensional Depot\" setting for the player."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			AFGCharacterPlayer* Character = FindCharacter(World);
			AFGPlayerState* PlayerState = Character ? Character->GetControllingPlayerState() : nullptr;
			if (!PlayerState)
			{
				Ar.Log(TEXT("No player state."));
				return;
			}
			if (Args.Num() > 0)
			{
				PlayerState->SetTakeFromInventoryBeforeCentralStorage(FCString::Atoi(*Args[0]) != 0);
			}
			LogLines(Ar, {FString::Printf(TEXT("Take from inventory first: %s"), PlayerState->GetTakeFromInventoryBeforeCentralStorage() ? TEXT("yes") : TEXT("no (depot first)"))});
		}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GUseCommand(
		TEXT("RFDD.Use"),
		TEXT("[dev] RFDD.Use <weapon|reload|empty|cycle|why|eat|charge [slot]|jetpack|drain|thrust <on|off>|chainsaw|saw [seconds]|stock> - drives equipment without input (why: the inputs of the game's reload check; stock: what the low-stock warning watches)."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			TArray<FString> Lines;
			FReloadFromDDHooks::DevUseEquipment(FindCharacter(World), Args.Num() > 0 ? Args[0].ToLower() : FString(), Args.Num() > 1 ? Args[1] : FString(), Lines);
			LogLines(Ar, Lines);
		}));
	FAutoConsoleCommandWithWorldArgsAndOutputDevice GDumpBPCommand(
		TEXT("RFDD.DumpBP"),
		TEXT("[dev] RFDD.DumpBP <name part|widgets> - writes the bytecode of matching loaded Blueprint classes to Saved/RFDDDump/."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			if (Args.Num() == 0)
			{
				Ar.Log(TEXT("Usage: RFDD.DumpBP <name part|widgets>"));
				return;
			}
			const bool bAllWidgets = Args[0].Equals(TEXT("widgets"), ESearchCase::IgnoreCase);
			const FString Dir = FPaths::ProjectSavedDir() / TEXT("RFDDDump");
			IFileManager::Get().MakeDirectory(*Dir, true);
			int32 Dumped = 0;
			for (TObjectIterator<UBlueprintGeneratedClass> It; It; ++It)
			{
				UBlueprintGeneratedClass* Class = *It;
				const FString Name = Class->GetName();
				if (Name.StartsWith(TEXT("SKEL_")) || Name.StartsWith(TEXT("REINST_")))
				{
					continue;
				}
				const bool bMatch = bAllWidgets ? Class->IsChildOf(UUserWidget::StaticClass()) : Name.Contains(Args[0]);
				if (!bMatch)
				{
					continue;
				}
				TStringBuilder<65536> Builder;
				FScriptExprHelper::DumpClassToString(Class, Builder);
				FFileHelper::SaveStringToFile(Builder.ToView(), *(Dir / Name + TEXT(".txt")));
				++Dumped;
			}
			LogLines(Ar, {FString::Printf(TEXT("DumpBP: %d classes written to %s"), Dumped, *Dir)});
		}));

	/** Text with every character outside printable ASCII written as <U+XXXX>, so test scripts can match it in plain ASCII. */
	FString EscapeNonAscii(const FString& In)
	{
		FString Out;
		Out.Reserve(In.Len());
		for (const TCHAR Char : In)
		{
			if (Char >= 0x20 && Char < 0x7F)
			{
				Out.AppendChar(Char);
			}
			else
			{
				Out += FString::Printf(TEXT("<U+%04X>"), static_cast<uint32>(Char));
			}
		}
		return Out;
	}

	/** The non-empty text blocks under a widget, nested user widgets included, as "Name=Text" (hidden ones marked). */
	void CollectTexts(const UUserWidget* Widget, TArray<FString>& Out, const int32 Depth = 0)
	{
		if (!Widget || !Widget->WidgetTree || Depth > 4)
		{
			return;
		}
		Widget->WidgetTree->ForEachWidget([&Out, Depth](UWidget* Child)
		{
			if (const UTextBlock* Text = Cast<UTextBlock>(Child))
			{
				const FString Value = EscapeNonAscii(Text->GetText().ToString());
				if (!Value.IsEmpty())
				{
					const ESlateVisibility Visibility = Text->GetVisibility();
					const bool bHidden = Visibility == ESlateVisibility::Collapsed || Visibility == ESlateVisibility::Hidden;
					Out.Add(FString::Printf(TEXT("%s=%s%s"), *Text->GetName(), *Value, bHidden ? TEXT(" (hidden)") : TEXT("")));
				}
			}
			else if (const UUserWidget* Nested = Cast<UUserWidget>(Child))
			{
				CollectTexts(Nested, Out, Depth + 1);
			}
		});
	}

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GHudTextCommand(
		TEXT("RFDD.HudText"),
		TEXT("[dev] RFDD.HudText - logs the text the equipment HUD slots show right now (BPW_HUD_ESlot_* widgets)."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			static const FName SlotParent(TEXT("BPW_HUD_ESlot_Content_C"));
			TArray<FString> Lines;
			for (TObjectIterator<UUserWidget> It; It; ++It)
			{
				const UUserWidget* Widget = *It;
				if (Widget->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || Widget->GetWorld() != World || !Widget->GetCachedWidget().IsValid())
				{
					continue;
				}
				bool bIsSlot = false;
				for (const UClass* Class = Widget->GetClass()->GetSuperClass(); Class && !bIsSlot; Class = Class->GetSuperClass())
				{
					bIsSlot = Class->GetFName() == SlotParent;
				}
				if (!bIsSlot)
				{
					continue;
				}
				TArray<FString> Texts;
				CollectTexts(Widget, Texts);
				Lines.Add(FString::Printf(TEXT("HudText %s%s: %s"), *Widget->GetClass()->GetName(),
					Widget->IsVisible() ? TEXT("") : TEXT(" (not visible)"), Texts.IsEmpty() ? TEXT("(no text)") : *FString::Join(Texts, TEXT(" | "))));
			}
			if (Lines.IsEmpty())
			{
				Lines.Add(TEXT("HudText: no equipment HUD slot widgets"));
			}
			LogLines(Ar, Lines);
		}));
#endif
}
