// Dev-only console commands for scripted screenshots (the SMR page images): Slate input injection, visible-text
// lookup and clicks, and screenshots with the UI. Compiled out of release builds (RELOADFROMDD_DEV_COMMANDS=0).
// The input technique follows Dimensional Sinking Depot's screenshot run: events go straight into Slate, so they work
// while the game window is off-screen and unfocused, and the real cursor and keyboard are never touched.

#include "CoreMinimal.h"

#if RELOADFROMDD_DEV_COMMANDS

#include "Components/TextBlock.h"
#include "Containers/Ticker.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "Misc/Paths.h"
#include "ReloadFromDDLog.h"
#include "UnrealClient.h"
#include "UObject/UObjectIterator.h"

namespace
{
	/** The first visible, laid-out text block in World reading Text (case-insensitive). Logs every visible text when bLog. */
	UTextBlock* FindVisibleText(UWorld* World, const FString& Text, const bool bLog)
	{
		UTextBlock* Found = nullptr;
		FString All;
		for (TObjectIterator<UTextBlock> It; It; ++It)
		{
			UTextBlock* Block = *It;
			if (Block->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || Block->GetWorld() != World || !Block->IsVisible()
				|| !Block->GetCachedWidget().IsValid())
			{
				continue;
			}
			const FVector2D Size = Block->GetCachedGeometry().GetLocalSize();
			const FString Value = Block->GetText().ToString().TrimStartAndEnd();
			if (Size.X < 1.0 || Size.Y < 1.0 || Value.IsEmpty())
			{
				continue;
			}
			if (bLog && All.Len() < 4000)
			{
				All += TEXT(" | ") + Value.Left(40);
			}
			if (!Found && !Text.IsEmpty() && Value.Equals(Text, ESearchCase::IgnoreCase))
			{
				Found = Block;
			}
		}
		if (bLog)
		{
			UE_LOG(LogReloadFromDD, Log, TEXT("[screens] visible texts%s"), *All);
		}
		return Found;
	}

	/** A pointer move onto At (from a short distance away, so the game sees mouse movement), then a left click 0.3 s later. */
	void SlateClick(const FVector2D& At)
	{
		auto Send = [](const FVector2D& Where, const FVector2D& From, const bool bClick)
		{
			if (!FSlateApplication::IsInitialized())
			{
				return;
			}
			FSlateApplication& Slate = FSlateApplication::Get();
			const bool bOld = Slate.GetHandleDeviceInputWhenApplicationNotActive();
			Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
			const FModifierKeysState NoModifiers;
			const TSet<FKey> NoButtons;
			const TSet<FKey> LeftDown = {EKeys::LeftMouseButton};
			Slate.ProcessMouseMoveEvent(FPointerEvent(0, 0, Where, From, NoButtons, EKeys::Invalid, 0.0f, NoModifiers));
			if (bClick)
			{
				Slate.ProcessMouseButtonDownEvent(nullptr, FPointerEvent(0, 0, Where, Where, LeftDown, EKeys::LeftMouseButton, 0.0f, NoModifiers));
				Slate.ProcessMouseButtonUpEvent(FPointerEvent(0, 0, Where, Where, NoButtons, EKeys::LeftMouseButton, 0.0f, NoModifiers));
			}
			Slate.SetHandleDeviceInputWhenApplicationNotActive(bOld);
		};
		Send(At, At - FVector2D(30.0, 20.0), false);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Send, At](float)
		{
			Send(At, At, true);
			return false;
		}), 0.3f);
	}

	FAutoConsoleCommandWithWorldAndArgs GTextsCommand(
		TEXT("RFDD.Texts"),
		TEXT("[dev] RFDD.Texts - logs every visible text on screen (to learn a menu before scripting clicks)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
		{
			FindVisibleText(World, FString(), true);
		}));

	FAutoConsoleCommandWithWorldAndArgs GClickCommand(
		TEXT("RFDD.Click"),
		TEXT("[dev] RFDD.Click <text> - clicks the middle of the first visible text block reading <text> (case-insensitive)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const FString Text = FString::Join(Args, TEXT(" "));
			const UTextBlock* Block = FindVisibleText(World, Text, true);
			if (!Block)
			{
				UE_LOG(LogReloadFromDD, Warning, TEXT("[screens] click: no visible text '%s'"), *Text);
				return;
			}
			const FSlateRect Rect = Block->GetCachedGeometry().GetLayoutBoundingRect();
			const FVector2D Middle((Rect.Left + Rect.Right) * 0.5, (Rect.Top + Rect.Bottom) * 0.5);
			UE_LOG(LogReloadFromDD, Log, TEXT("[screens] click: '%s' at %s"), *Text, *Middle.ToString());
			SlateClick(Middle);
		}));

	FAutoConsoleCommandWithWorldAndArgs GKeyCommand(
		TEXT("RFDD.Key"),
		TEXT("[dev] RFDD.Key <key> [action] - a key press through Slate (menus), or with 'action' every Enhanced Input action mapped to the key."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const FKey Key(Args.Num() > 0 ? FName(*Args[0]) : NAME_None);
			if (!Key.IsValid())
			{
				UE_LOG(LogReloadFromDD, Warning, TEXT("[screens] key: unknown key '%s'"), Args.Num() > 0 ? *Args[0] : TEXT(""));
				return;
			}
			if (Args.Num() > 1 && Args[1].Equals(TEXT("action"), ESearchCase::IgnoreCase))
			{
				APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
				ULocalPlayer* LocalPlayer = Controller ? Controller->GetLocalPlayer() : nullptr;
				UEnhancedInputLocalPlayerSubsystem* Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer);
				const UEnhancedPlayerInput* PlayerInput = Controller ? Cast<UEnhancedPlayerInput>(Controller->PlayerInput) : nullptr;
				if (!Input || !PlayerInput)
				{
					UE_LOG(LogReloadFromDD, Warning, TEXT("[screens] key: no Enhanced Input for the local player"));
					return;
				}
				TSet<const UInputAction*> Injected;
				for (const FEnhancedActionKeyMapping& Mapping : PlayerInput->GetEnhancedActionMappings())
				{
					if (Mapping.Key == Key && Mapping.Action && !Injected.Contains(Mapping.Action))
					{
						Injected.Add(Mapping.Action);
						UE_LOG(LogReloadFromDD, Log, TEXT("[screens] key: injecting %s (mapped to %s)"), *Mapping.Action->GetName(), *Key.ToString());
						Input->InjectInputForAction(Mapping.Action, FInputActionValue(true), {}, {});
					}
				}
				if (Injected.IsEmpty())
				{
					UE_LOG(LogReloadFromDD, Warning, TEXT("[screens] key: no input action is mapped to %s"), *Key.ToString());
				}
				return;
			}
			if (!FSlateApplication::IsInitialized())
			{
				return;
			}
			FSlateApplication& Slate = FSlateApplication::Get();
			Slate.SetAllUserFocusToGameViewport();
			// Slate user 0 is the local player.
			constexpr uint32 LocalUser = 0;
			const FModifierKeysState NoModifiers;
			Slate.ProcessKeyDownEvent(FKeyEvent(Key, NoModifiers, LocalUser, false, 0, 0));
			Slate.ProcessKeyUpEvent(FKeyEvent(Key, NoModifiers, LocalUser, false, 0, 0));
			UE_LOG(LogReloadFromDD, Log, TEXT("[screens] key: %s through Slate"), *Key.ToString());
		}));

	FAutoConsoleCommandWithWorldAndArgs GShotCommand(
		TEXT("RFDD.Shot"),
		TEXT("[dev] RFDD.Shot <name> [noui] - screenshot of the game viewport with the UI to <ScreenShotDir>/RFDD_<name>.png."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld*)
		{
			if (Args.Num() == 0)
			{
				return;
			}
			const bool bUI = !(Args.Num() > 1 && Args[1].Equals(TEXT("noui"), ESearchCase::IgnoreCase));
			const FString File = FString::Printf(TEXT("RFDD_%s.png"), *Args[0]);
			FScreenshotRequest::RequestScreenshot(File, bUI, false);
			UE_LOG(LogReloadFromDD, Log, TEXT("[screens] shot %s (UI %d) to %s"), *File, bUI, *FPaths::ConvertRelativePathToFull(FPaths::ScreenShotDir()));
		}));
}

#endif
