#pragma once

#include "CoreMinimal.h"
#include "ReloadFromDDConstants.h"

class AFGChainsaw;
class AFGCharacterPlayer;
class AFGEquipment;
class AFGJetPack;
class APlayerState;
class UWorld;

namespace RFDD
{
	/** One consumable the low-stock warning watches for a player. */
	struct FStockLine
	{
		const UClass* Item = nullptr;
		ECategory Category = ECategory::Count;
		/** Inventory (including the item in hand) plus depot. */
		int32 Total = 0;
		/** A total below this is "low". */
		int32 Threshold = 1;
	};
	enum class EHookState : uint8
	{
		NotStarted,
		/** Editor builds load the module for asset work only; nothing is hooked. */
		Editor,
		/** Vanilla Addons is enabled and already redirects the same calls. */
		DeferredToVanillaAddons,
		Installed,
	};

	/**
	 * Settings are per player (one bit per ECategory). Each machine applies its own Mod Options to its own locally
	 * controlled player. The server learns every other player's switches from that player's game and replicates them,
	 * so clients can predict other players too. A player whose switches are not known yet is treated as all off.
	 */
	void SetLocalMask(uint8 Mask);
	uint8 GetLocalMask();
	/** Game thread only. */
	void SetPlayerMask(const APlayerState* Player, uint8 Mask);
	void RemovePlayerMask(const APlayerState* Player);
	void ResetPlayerMasks();
	/** The switches in effect for this character. Remote players' switches are only read on the game thread. */
	uint8 GetMaskFor(const AFGCharacterPlayer* Character);
	bool IsEnabledFor(const AFGCharacterPlayer* Character, ECategory Category);
	/** True if any player here has this category on (to skip work nobody needs). */
	bool IsEnabledForAnyone(ECategory Category);

	EHookState GetHookState();
	const TCHAR* DescribeHookState();
}

/**
 * Makes equipment draw its consumables from the Dimensional Depot.
 *
 * Each equipment function that checks for or spends a consumable is wrapped so that, while it runs, a thread-local
 * scope names the player's inventory, the items that may be redirected and the player's priority setting. The inventory
 * hooks (GetNumItems, HasItems, Remove, RemoveFromIndex) act only inside such a scope, only on that inventory and only
 * for those items: counts then include the depot, and removals are split between inventory and depot. Everything else
 * passes straight through, so the game's own logic still decides how much is used.
 *
 * Named as a friend of the hooked classes in Config/AccessTransformers.ini, so it may subscribe to their protected functions.
 */
class FReloadFromDDHooks
{
public:
	static void Install();
	/** Disables every redirect. The handlers stay registered and pass through (the module only unloads at exit). */
	static void Uninstall();

	/**
	 * Re-evaluates equipped jetpacks' cached fuel availability (the HUD count and which fuel types can be used).
	 * The game refreshes it only on inventory changes, so depot changes and settings changes call this.
	 * @param OnlyItem If set, only jetpacks that burn this item are refreshed.
	 */
	static void RefreshJetpacks(UWorld* World, const UClass* OnlyItem = nullptr);

	/** Fuel items the jetpack can burn, from its fuel parameters. */
	static void GetJetpackFuelTypes(const AFGJetPack* Jetpack, TArray<const UClass*, TInlineAllocator<6>>& OutTypes);

	/** The chainsaw's fuel item (AFGChainsaw::mFuelClass is protected; this class is a friend of AFGChainsaw). */
	static const UClass* GetChainsawFuelClass(const AFGChainsaw* Chainsaw);

	static void DescribeStatus(TArray<FString>& OutLines);

	/**
	 * The consumables of the character's active equipment (held and worn) whose category is on for that character,
	 * with their totals and low-stock levels. Uses replicated data only, so it works on the character's own client.
	 */
	static void GetWatchedStock(const AFGCharacterPlayer* Character, TArray<RFDD::FStockLine>& OutLines);

	/**
	 * What an equipment HUD counter of this character shows, split by source: the amount in the inventory (or, for a
	 * held healing item, in the hand) and the amount in the depot. False if this item's category is off for the
	 * character, the item isn't one its equipment takes from the depot, or there is no depot on this machine yet.
	 * Uses replicated data only, so it works on the character's own client.
	 * @param ItemClass The counter's item; ignored for bHeldItem (the item in the character's hand is used).
	 */
	static bool GetHudSplit(const AFGCharacterPlayer* Character, const UClass* ItemClass, bool bHeldItem, int32& OutInventory, int32& OutDepot);

#if RELOADFROMDD_DEV_COMMANDS
	/** Hook call counts since the last reset, for measuring overhead. */
	static void DescribeCallCounts(TArray<FString>& OutLines, bool bReset);
	/** Consumable data of every loaded equipment class (cost to use, ammo, fuel). */
	static void DumpEquipment(TArray<FString>& OutLines);
	/**
	 * Drives the player's equipment without input, for automated tests: weapon/reload/empty, eat, charge <slot>,
	 * jetpack/drain/thrust <on|off>, chainsaw/saw, cycle (ammo switch), why (the reload check's inputs), stock (low-stock view). Runs on the machine the command is typed on.
	 */
	static void DevUseEquipment(class AFGCharacterPlayer* Character, const FString& Action, const FString& Argument, TArray<FString>& OutLines);
#endif

private:
	static void InstallInventoryHooks();
	static void InstallEquipmentHooks();
};
