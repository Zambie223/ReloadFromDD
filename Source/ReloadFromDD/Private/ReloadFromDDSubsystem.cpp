#include "ReloadFromDDSubsystem.h"

#include "ReloadFromDDConstants.h"
#include "ReloadFromDDDevScript.h"
#include "ReloadFromDDHooks.h"
#include "ReloadFromDDLocal.h"
#include "ReloadFromDDLog.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "FGPlayerState.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Net/UnrealNetwork.h"
#include "Subsystem/SubsystemActorManager.h"
#include "TimerManager.h"

namespace
{
	/** How often the server drops the settings of players who have left. */
	constexpr float PruneSeconds = 10.0f;

	const TCHAR* NetModeName(const UWorld* World)
	{
		if (!World)
		{
			return TEXT("no world");
		}
		switch (World->GetNetMode())
		{
		case NM_Standalone: return TEXT("single player");
		case NM_DedicatedServer: return TEXT("dedicated server");
		case NM_ListenServer: return TEXT("listen server (host)");
		case NM_Client: return TEXT("client");
		default: return TEXT("unknown");
		}
	}
}

AReloadFromDDSubsystem::AReloadFromDDSubsystem()
{
	ReplicationPolicy = ESubsystemReplicationPolicy::SpawnOnServer_Replicate;
	PrimaryActorTick.bCanEverTick = false;
	PrimaryActorTick.bStartWithTickEnabled = false;
	bReplicates = true;
	bAlwaysRelevant = true;
	SetNetUpdateFrequency(1.0f);
}

AReloadFromDDSubsystem* AReloadFromDDSubsystem::Get(UWorld* World)
{
	if (!World)
	{
		return nullptr;
	}
	USubsystemActorManager* Manager = World->GetSubsystem<USubsystemActorManager>();
	return Manager ? Manager->GetSubsystemActor<AReloadFromDDSubsystem>() : nullptr;
}

void AReloadFromDDSubsystem::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AReloadFromDDSubsystem, PlayerSettings);
}

void AReloadFromDDSubsystem::Init()
{
	Super::Init();
	UE_LOG(LogReloadFromDD, Log, TEXT("Init on %s; hooks %s"), NetModeName(GetWorld()), RFDD::DescribeHookState());
}

void AReloadFromDDSubsystem::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		GetWorldTimerManager().SetTimer(PruneTimer, this, &AReloadFromDDSubsystem::PruneLeftPlayers, PruneSeconds, true);
	}
	else
	{
		RebuildLookup();
	}
#if RELOADFROMDD_DEV_COMMANDS
	RFDD::DevScript::OnGameWorldBegan(GetWorld());
#endif
}

void AReloadFromDDSubsystem::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearAllTimersForObject(this);
	}
	RFDD::ResetPlayerMasks();
	Super::EndPlay(EndPlayReason);
}

void AReloadFromDDSubsystem::ServerSetPlayerSettings(APlayerState* Player, const uint8 Mask)
{
	if (!HasAuthority() || !Player)
	{
		return;
	}
	const uint8 Clean = Mask & RFDD::AllCategoriesMask;
	FReloadFromDDPlayerSettings* Entry = PlayerSettings.FindByPredicate([Player](const FReloadFromDDPlayerSettings& Settings) { return Settings.Player == Player; });
	if (Entry && Entry->Mask == Clean)
	{
		return;
	}
	if (!Entry)
	{
		Entry = &PlayerSettings.AddDefaulted_GetRef();
		Entry->Player = Player;
	}
	Entry->Mask = Clean;
	UE_LOG(LogReloadFromDD, Log, TEXT("Settings for player %s: %s"), *Player->GetPlayerName(), *UReloadFromDDLocal::DescribeMask(Clean));
	RebuildLookup();
	ForceNetUpdate();
	// Jetpacks cache which fuel types are available; recompute them with the new settings.
	FReloadFromDDHooks::RefreshJetpacks(GetWorld());
}

void AReloadFromDDSubsystem::PruneLeftPlayers()
{
	const int32 Removed = PlayerSettings.RemoveAll([](const FReloadFromDDPlayerSettings& Settings) { return !IsValid(Settings.Player); });
	if (Removed > 0)
	{
		RebuildLookup();
		ForceNetUpdate();
	}
}

void AReloadFromDDSubsystem::OnRep_PlayerSettings()
{
	RebuildLookup();
	FReloadFromDDHooks::RefreshJetpacks(GetWorld());
}

void AReloadFromDDSubsystem::RebuildLookup()
{
	RFDD::ResetPlayerMasks();
	for (const FReloadFromDDPlayerSettings& Settings : PlayerSettings)
	{
		// A player state not replicated to this client yet is null here; the array is replicated again once it resolves.
		if (IsValid(Settings.Player))
		{
			RFDD::SetPlayerMask(Settings.Player, Settings.Mask);
		}
	}
}

void AReloadFromDDSubsystem::DescribeStatus(FOutputDevice& Ar) const
{
	UWorld* World = GetWorld();
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("Reload From DD status (%s)"), NetModeName(World)));
	FReloadFromDDHooks::DescribeStatus(Lines);
	if (const UReloadFromDDLocal* Local = UReloadFromDDLocal::Get())
	{
		Local->DescribeStatus(World, Lines);
	}
	if (World && World->GetNetMode() != NM_Standalone)
	{
		Lines.Add(FString::Printf(TEXT("  Players known to %s: %d"), HasAuthority() ? TEXT("the server") : TEXT("this client"), PlayerSettings.Num()));
		for (const FReloadFromDDPlayerSettings& Settings : PlayerSettings)
		{
			Lines.Add(FString::Printf(TEXT("    %s: %s"), IsValid(Settings.Player) ? *Settings.Player->GetPlayerName() : TEXT("(not replicated yet)"),
				*UReloadFromDDLocal::DescribeMask(Settings.Mask)));
		}
	}
	if (World)
	{
		const APlayerController* Controller = World->GetGameInstance() ? World->GetGameInstance()->GetFirstLocalPlayerController(World) : nullptr;
		if (const AFGPlayerState* PlayerState = Controller ? Controller->GetPlayerState<AFGPlayerState>() : nullptr)
		{
			Lines.Add(FString::Printf(TEXT("  This player's priority: %s"), PlayerState->GetTakeFromInventoryBeforeCentralStorage()
				? TEXT("inventory first, then the depot") : TEXT("depot first, then the inventory")));
		}
	}

	for (const FString& Line : Lines)
	{
		Ar.Log(Line);
		UE_LOG(LogReloadFromDD, Log, TEXT("%s"), *Line);
	}
}
