#pragma once

#include "CoreMinimal.h"

/**
 * Equipment HUD counters split by source: with the player's "DepotSplitHud" switch on, a counter that includes depot
 * stock shows "inventory + depot" (e.g. "5 + 35") instead of one total, so the player sees where the next refill
 * comes from. Covers the equipment-slot widgets: ammo, chainsaw and jetpack fuel, filters (Widget_CostSlotWrapper's
 * mStackSizeLbl inside a BPW_HUD_ESlot_* widget) and the held healing item (BPW_HUD_ESlot_Consumable's mAmountText).
 *
 * The game writes these labels through UTextBlock::SetText (directly, or from its view-model binding). A hook there
 * rewrites only those labels, and only while the depot holds some of the item and the item's category is on for the
 * player; everything else passes through unchanged. The game rewrites a label only when its total changes, so the
 * labels seen so far are also re-checked on a timer and on depot changes (moving items between the inventory and the
 * depot changes the split but not the total).
 */
namespace RFDD::HudSplit
{
	/** Hooks UTextBlock::SetText, once per process. Does nothing on a dedicated server (it has no HUD). */
	void Install();

	/** This player's switch. Re-draws the labels at once when it changes. Game thread. */
	void SetEnabled(bool bEnabled);
	bool IsEnabled();

	/** Re-draws any label whose split no longer matches what it shows. Game thread. */
	void Refresh();
}
