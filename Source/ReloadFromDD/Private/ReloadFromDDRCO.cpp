#include "ReloadFromDDRCO.h"

#include "FGPlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Net/UnrealNetwork.h"
#include "ReloadFromDDConstants.h"
#include "ReloadFromDDLocal.h"
#include "ReloadFromDDLog.h"
#include "ReloadFromDDSubsystem.h"

void UReloadFromDDRCO::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UReloadFromDDRCO, mForceNetField_UReloadFromDDRCO);
}

void UReloadFromDDRCO::Server_SetPlayerSettings_Implementation(const uint8 Mask)
{
	const AFGPlayerController* Sender = GetOwnerPlayerController();
	APlayerState* Player = Sender ? Sender->PlayerState.Get() : nullptr;
	AReloadFromDDSubsystem* Subsystem = AReloadFromDDSubsystem::Get(GetWorld());
	if (!Player || !Subsystem)
	{
		UE_LOG(LogReloadFromDD, Log, TEXT("Player settings arrived before the player state or subsystem; the player's game sends them again"));
		return;
	}
	// A newer player's game may send categories this server doesn't have: keep the known ones.
	if (const uint8 Unknown = Mask & ~RFDD::AllCategoriesMask)
	{
		UE_LOG(LogReloadFromDD, Log, TEXT("Player settings carry categories this version doesn't know (0x%02x); ignoring those"), Unknown);
	}
	Subsystem->ServerSetPlayerSettings(Player, Mask & RFDD::AllCategoriesMask);
	Client_PlayerSettingsApplied(Mask); // confirm what was sent, or the player's game keeps resending
}

void UReloadFromDDRCO::Client_PlayerSettingsApplied_Implementation(const uint8 Mask)
{
	UE_LOG(LogReloadFromDD, Log, TEXT("The server applied this player's settings (mask 0x%02x)"), Mask);
	if (UReloadFromDDLocal* Local = UReloadFromDDLocal::Get(GetWorld()))
	{
		Local->OnServerAcknowledged(GetOwnerPlayerController(), Mask);
	}
}
