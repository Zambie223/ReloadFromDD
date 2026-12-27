#include "ReloadFromDDHudSplit.h"

#include "Blueprint/UserWidget.h"
#include "Components/TextBlock.h"
#include "CoreGlobals.h"
#include "FGCharacterPlayer.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "ItemAmount.h"
#include "Patching/NativeHookManager.h"
#include "ReloadFromDDHooks.h"
#include "ReloadFromDDLog.h"
#include "Rendering/SlateRenderer.h"

namespace RFDD::HudSplit
{
	namespace
	{
		enum class ELabel : uint8
		{
			/** mStackSizeLbl of the item icon (Widget_CostSlotWrapper_C) in an equipment slot: ammo, fuel, filters. */
			CostSlot,
			/** mAmountText of the held healing item's slot (BPW_HUD_ESlot_Consumable_C). */
			Held,
		};

		struct FLabel
		{
			ELabel Kind = ELabel::CostSlot;
			/** The item icon widget (CostSlot) or the slot widget itself (Held). */
			TWeakObjectPtr<UUserWidget> Owner;
			/** The equipment slot widget, whose owning player is the one the counter is for. */
			TWeakObjectPtr<UUserWidget> Slot;
			/** What the game last wrote, so the label can be re-drawn without the game's help. */
			FText Vanilla;
			/** Held only: the label's own font, while a smaller one is set so the split fits the slot. */
			FSlateFontInfo OriginalFont;
			bool bFontReduced = false;
			/** Held only: the font was fitted before the slot's first layout (a guessed size); Refresh fits it again. */
			bool bFitWithoutLayout = false;
		};

		bool GInstalled = false;
		bool GEnabled = true;

		/**
		 * "inventory + depot" with thin spaces (U+2009) around the plus: plain spaces read as too far apart on the HUD.
		 * Written as character codes so the source stays ASCII (the game's HUD font renders it, checked in screenshots).
		 */
		const TCHAR* Separator()
		{
			static const TCHAR Text[] = { static_cast<TCHAR>(0x2009), TCHAR('+'), static_cast<TCHAR>(0x2009), TCHAR(0) };
			return Text;
		}

		/** Labels identified as equipment HUD counters. Game thread only. */
		TMap<TWeakObjectPtr<UTextBlock>, FLabel> GLabels;
		/** Labels with a counter's name that are not equipment HUD counters (build menu, crafting...), to skip them fast. */
		TSet<TWeakObjectPtr<UTextBlock>> GIgnored;

		/** The counter labels' widget names (function statics: no FName is made while the DLL loads). */
		FName StackSizeName()
		{
			static const FName Name(TEXT("mStackSizeLbl"));
			return Name;
		}

		FName AmountTextName()
		{
			static const FName Name(TEXT("mAmountText"));
			return Name;
		}

		bool DerivesFrom(const UObject* Object, const FName ClassName)
		{
			for (const UClass* Class = Object ? Object->GetClass() : nullptr; Class; Class = Class->GetSuperClass())
			{
				if (Class->GetFName() == ClassName)
				{
					return true;
				}
			}
			return false;
		}

		bool Identify(UTextBlock* Label, FLabel& Out)
		{
			static const FName CostSlotClass(TEXT("Widget_CostSlotWrapper_C"));
			static const FName SlotParentClass(TEXT("BPW_HUD_ESlot_Content_C"));
			static const FName HeldSlotClass(TEXT("BPW_HUD_ESlot_Consumable_C"));
			// A widget's outer is its owner's widget tree, whose outer is the owning user widget.
			UUserWidget* Owner = Label->GetTypedOuter<UUserWidget>();
			if (Label->GetFName() == StackSizeName())
			{
				UUserWidget* Slot = Owner ? Owner->GetTypedOuter<UUserWidget>() : nullptr;
				if (!DerivesFrom(Owner, CostSlotClass) || !DerivesFrom(Slot, SlotParentClass))
				{
					return false;
				}
				Out.Kind = ELabel::CostSlot;
				Out.Owner = Owner;
				Out.Slot = Slot;
				return true;
			}
			if (!DerivesFrom(Owner, HeldSlotClass))
			{
				return false;
			}
			Out.Kind = ELabel::Held;
			Out.Owner = Owner;
			Out.Slot = Owner;
			return true;
		}

		/** The item an item icon widget shows: its cost struct, else its descriptor, else the fuel slot's fuel class. */
		const UClass* CostSlotItem(const UUserWidget* Icon, const UUserWidget* Slot)
		{
			static const FName CostName(TEXT("mItemCost"));
			static const FName DescriptorName(TEXT("itemDescriptor"));
			static const FName FuelClassName(TEXT("mFuelClass"));
			const FStructProperty* Cost = FindFProperty<FStructProperty>(Icon->GetClass(), CostName);
			if (Cost && Cost->Struct == FItemAmount::StaticStruct())
			{
				if (const UClass* Item = Cost->ContainerPtrToValuePtr<FItemAmount>(Icon)->ItemClass.Get())
				{
					return Item;
				}
			}
			if (const FClassProperty* Descriptor = FindFProperty<FClassProperty>(Icon->GetClass(), DescriptorName))
			{
				if (const UClass* Item = Cast<UClass>(Descriptor->GetObjectPropertyValue_InContainer(Icon)))
				{
					return Item;
				}
			}
			const FClassProperty* FuelClass = Slot ? FindFProperty<FClassProperty>(Slot->GetClass(), FuelClassName) : nullptr;
			return FuelClass ? Cast<UClass>(FuelClass->GetObjectPropertyValue_InContainer(Slot)) : nullptr;
		}

		/** The split text for this label, or false to show what the game wrote. */
		bool MakeSplit(const FLabel& Label, FText& OutText)
		{
			const UUserWidget* Owner = Label.Owner.Get();
			const UUserWidget* Slot = Label.Slot.Get();
			if (!GEnabled || !Owner || !Slot)
			{
				return false;
			}
			const AFGCharacterPlayer* Character = Cast<AFGCharacterPlayer>(Slot->GetOwningPlayerPawn());
			const UClass* Item = Label.Kind == ELabel::CostSlot ? CostSlotItem(Owner, Slot) : nullptr;
			int32 InInventory = 0;
			int32 InDepot = 0;
			if (!FReloadFromDDHooks::GetHudSplit(Character, Item, Label.Kind == ELabel::Held, InInventory, InDepot) || InDepot <= 0)
			{
				return false; // nothing comes from the depot: the game's own count is the inventory count
			}
			OutText = FText::FromString(FText::AsNumber(InInventory).ToString() + Separator() + FText::AsNumber(InDepot).ToString());
			return true;
		}

		/**
		 * The held healing item's count is a large number above a narrow slot; a split is wider than the slot. While it
		 * shows one, the label's font is scaled down so the text fits 90% of the slot's width; otherwise its own font is
		 * restored. (The orange number boxes of the other slots grow with their text, so they keep their font.)
		 */
		void FitHeldFont(UTextBlock* Label, FLabel& Entry, const FText* Split)
		{
			if (Entry.Kind != ELabel::Held)
			{
				return;
			}
			if (!Split)
			{
				if (Entry.bFontReduced)
				{
					Label->SetFont(Entry.OriginalFont);
					Entry.bFontReduced = false;
				}
				Entry.bFitWithoutLayout = false;
				return;
			}
			if (!Entry.bFontReduced)
			{
				Entry.OriginalFont = Label->GetFont();
			}
			const UUserWidget* Slot = Entry.Slot.Get();
			const float SlotWidth = Slot ? static_cast<float>(Slot->GetCachedGeometry().GetLocalSize().X) : 0.0f;
			float Scale = 0.6f; // before the slot's first layout
			Entry.bFitWithoutLayout = true;
			if (SlotWidth > 1.0f && FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer())
			{
				Entry.bFitWithoutLayout = false;
				const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
				const float TextWidth = static_cast<float>(Measure->Measure(*Split, Entry.OriginalFont).X);
				Scale = TextWidth > 0.0f ? FMath::Min(1.0f, 0.9f * SlotWidth / TextWidth) : 1.0f;
			}
			FSlateFontInfo Font = Entry.OriginalFont;
			Font.Size = FMath::Max(6.0f, Font.Size * Scale);
			if (!Entry.bFontReduced || Label->GetFont().Size != Font.Size)
			{
				Label->SetFont(Font);
#if RELOADFROMDD_DEV_COMMANDS
				UE_LOG(LogReloadFromDD, Log, TEXT("[dev] HUD split: held font %.1f -> %.1f for \"%s\" (slot width %.0f)"),
					Entry.OriginalFont.Size, Font.Size, *Split->ToString(), SlotWidth);
#endif
			}
			Entry.bFontReduced = true;
		}

		/** Before UTextBlock::SetText. Returns the label's entry if it is an equipment HUD counter. */
		FLabel* Track(UTextBlock* Label)
		{
			if (FLabel* Found = GLabels.Find(Label))
			{
				return Found;
			}
			if (GIgnored.Contains(Label))
			{
				return nullptr;
			}
			FLabel New;
			if (!Identify(Label, New))
			{
				GIgnored.Add(Label);
				return nullptr;
			}
#if RELOADFROMDD_DEV_COMMANDS
			const UClass* Item = New.Kind == ELabel::CostSlot ? CostSlotItem(New.Owner.Get(), New.Slot.Get()) : nullptr;
			UE_LOG(LogReloadFromDD, Log, TEXT("[dev] HUD split: tracking %s in %s (item %s)"), *Label->GetName(), *New.Slot->GetClass()->GetName(),
				New.Kind == ELabel::Held ? TEXT("in hand") : (Item ? *Item->GetName() : TEXT("not set yet")));
#endif
			return &GLabels.Add(Label, MoveTemp(New));
		}
	}

	void Install()
	{
		if (GInstalled || IsRunningDedicatedServer())
		{
			return;
		}
		GInstalled = true;
		SUBSCRIBE_METHOD_VIRTUAL(UTextBlock::SetText, GetMutableDefault<UTextBlock>(), [](auto& Call, UTextBlock* Self, FText InText)
		{
			// Cheapest test first: every text label in the game passes through here.
			if (!Self || !IsInGameThread())
			{
				return;
			}
			const FName Name = Self->GetFName();
			if ((Name != StackSizeName() && Name != AmountTextName()) || Self->IsTemplate())
			{
				return;
			}
			FLabel* Label = Track(Self);
			if (!Label)
			{
				return;
			}
			Label->Vanilla = InText;
			FText Split;
			const bool bSplit = MakeSplit(*Label, Split);
			FitHeldFont(Self, *Label, bSplit ? &Split : nullptr);
			if (bSplit)
			{
				Call(Self, Split);
			}
		});
	}

	void SetEnabled(const bool bEnabled)
	{
		if (GEnabled == bEnabled)
		{
			return;
		}
		GEnabled = bEnabled;
		if (IsInGameThread())
		{
			Refresh();
		}
	}

	bool IsEnabled()
	{
		return GEnabled;
	}

	void Refresh()
	{
		check(IsInGameThread());
		for (auto It = GLabels.CreateIterator(); It; ++It)
		{
			UTextBlock* Label = It->Key.Get();
			if (!Label || !It->Value.Slot.IsValid())
			{
				It.RemoveCurrent();
				continue;
			}
			FText Split;
			const bool bSplit = MakeSplit(It->Value, Split);
			if (!Label->GetText().EqualTo(bSplit ? Split : It->Value.Vanilla))
			{
				// Through the hook, which applies the split (or leaves the game's text) as for the game's own writes.
				const FText Vanilla = It->Value.Vanilla;
				Label->SetText(Vanilla);
			}
			else if (bSplit && It->Value.bFitWithoutLayout)
			{
				// The text is current but its size was guessed before the slot had a width; fit it now that it may have one.
				FitHeldFont(Label, It->Value, &Split);
			}
		}
		for (auto It = GIgnored.CreateIterator(); It; ++It)
		{
			if (!It->IsValid())
			{
				It.RemoveCurrent();
			}
		}
	}
}
