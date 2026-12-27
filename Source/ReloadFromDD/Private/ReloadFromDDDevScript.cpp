#include "ReloadFromDDDevScript.h"

#if RELOADFROMDD_DEV_COMMANDS

#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "FGCharacterPlayer.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceRedirector.h"
#include "ReloadFromDDConstants.h"
#include "ReloadFromDDHooks.h"
#include "ReloadFromDDLog.h"

namespace RFDD::DevScript
{
	namespace
	{
		struct FState
		{
			TArray<FString> Lines;
			int32 Next = 0;
			double ResumeAt = 0.0;
			double WaitStarted = 0.0;
			TWeakObjectPtr<UWorld> World;
			FTSTicker::FDelegateHandle Ticker;
			FString PendingFile; // armed by RFDD.ScriptOnLoad
			FString LastCommand;
			FString LastOutput; // what the last console command printed, for "expect"
		};
		FState GState;

		/** Passes a command's output on to the log and keeps a copy of it. */
		struct FTeeOutput : public FOutputDevice
		{
			FOutputDevice& Inner;
			FString Captured;

			explicit FTeeOutput(FOutputDevice& InInner)
				: Inner(InInner)
			{
			}

			virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
			{
				Captured += Text;
				Captured += TEXT("\n");
				Inner.Serialize(Text, Verbosity, Category);
			}
		};

		void Stop(const TCHAR* Why)
		{
			if (GState.Ticker.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(GState.Ticker);
				GState.Ticker.Reset();
			}
			UE_LOG(LogReloadFromDD, Log, TEXT("[script] stopped: %s"), Why);
			GState.Lines.Reset();
			GState.Next = 0;
		}

		bool Tick(float)
		{
			UWorld* World = GState.World.Get();
			if (!World)
			{
				Stop(TEXT("world ended"));
				return false;
			}
			double Now = FPlatformTime::Seconds();
			while (GState.Next < GState.Lines.Num() && Now >= GState.ResumeAt)
			{
				// Read per line: a slow command (the first dev stack trace stalls 4-11 s) must not shorten the wait after it.
				Now = FPlatformTime::Seconds();
				const FString Line = GState.Lines[GState.Next++].TrimStartAndEnd();
				if (Line.IsEmpty() || Line.StartsWith(TEXT("#")))
				{
					continue;
				}
				if (Line.StartsWith(TEXT("wait "), ESearchCase::IgnoreCase))
				{
					GState.ResumeAt = Now + FCString::Atod(*Line.Mid(5));
					break;
				}
				if (Line.StartsWith(TEXT("waitplayers "), ESearchCase::IgnoreCase))
				{
					// waitplayers <count> [timeout seconds]: holds until that many player pawns exist (or the timeout passes).
					TArray<FString> Parts;
					Line.ParseIntoArrayWS(Parts);
					const int32 Wanted = Parts.Num() > 1 ? FCString::Atoi(*Parts[1]) : 1;
					const double Timeout = Parts.Num() > 2 ? FCString::Atod(*Parts[2]) : 300.0;
					int32 Pawns = 0;
					for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
					{
						Pawns += (It->Get() && It->Get()->GetPawn()) ? 1 : 0;
					}
					if (Pawns < Wanted)
					{
						if (GState.WaitStarted == 0.0)
						{
							GState.WaitStarted = Now;
						}
						if (Now - GState.WaitStarted < Timeout)
						{
							--GState.Next; // retry this line next tick
							GState.ResumeAt = Now + 1.0;
							break;
						}
						UE_LOG(LogReloadFromDD, Warning, TEXT("[script] waitplayers %d timed out with %d"), Wanted, Pawns);
					}
					else
					{
						UE_LOG(LogReloadFromDD, Log, TEXT("[script] %d player(s) present"), Pawns);
					}
					GState.WaitStarted = 0.0;
					continue;
				}
				if (Line.StartsWith(TEXT("waitenabled "), ESearchCase::IgnoreCase))
				{
					// waitenabled <Category> <on|off> [timeout seconds]: holds until this machine sees that switch in that
					// state for the RFDD.DevPlayer character (another machine's switch arrives by replication), so a
					// multiplayer script syncs on the state it tests instead of on the other machine's clock.
					TArray<FString> Parts;
					Line.ParseIntoArrayWS(Parts);
					int32 Category = INDEX_NONE;
					for (int32 Index = 0; Parts.Num() > 1 && Index < static_cast<int32>(ECategory::Count); ++Index)
					{
						if (Parts[1].Equals(CategoryKeys[Index], ESearchCase::IgnoreCase))
						{
							Category = Index;
						}
					}
					if (Parts.Num() < 3 || Category == INDEX_NONE)
					{
						UE_LOG(LogReloadFromDD, Warning, TEXT("[script] bad line: %s"), *Line);
						continue;
					}
					const bool bWantOn = Parts[2].Equals(TEXT("on"), ESearchCase::IgnoreCase);
					const double Timeout = Parts.Num() > 3 ? FCString::Atod(*Parts[3]) : 120.0;
					const IConsoleVariable* DevPlayer = IConsoleManager::Get().FindConsoleVariable(TEXT("RFDD.DevPlayer"));
					const int32 Wanted = World->GetNetMode() == NM_Client || !DevPlayer ? 0 : FMath::Max(0, DevPlayer->GetInt());
					const AFGCharacterPlayer* Character = nullptr;
					int32 Found = 0;
					for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It && !Character; ++It)
					{
						const AFGCharacterPlayer* Candidate = Cast<AFGCharacterPlayer>(It->Get() ? It->Get()->GetPawn() : nullptr);
						if (Candidate && Found++ == Wanted)
						{
							Character = Candidate;
						}
					}
					const bool bIsOn = Character && IsEnabledFor(Character, static_cast<ECategory>(Category));
					if (!Character || bIsOn != bWantOn)
					{
						if (GState.WaitStarted == 0.0)
						{
							GState.WaitStarted = Now;
						}
						if (Now - GState.WaitStarted < Timeout)
						{
							--GState.Next; // retry this line next tick
							GState.ResumeAt = Now + 0.5;
							break;
						}
						UE_LOG(LogReloadFromDD, Warning, TEXT("[script] waitenabled %s %s timed out (player %d %s)"), CategoryKeys[Category],
							bWantOn ? TEXT("on") : TEXT("off"), Wanted, Character ? (bIsOn ? TEXT("on") : TEXT("off")) : TEXT("not found"));
					}
					else
					{
						UE_LOG(LogReloadFromDD, Log, TEXT("[script] player %d has %s %s after %.1f s"), Wanted, CategoryKeys[Category],
							bWantOn ? TEXT("on") : TEXT("off"), GState.WaitStarted == 0.0 ? 0.0 : Now - GState.WaitStarted);
					}
					GState.WaitStarted = 0.0;
					continue;
				}
				if (Line.StartsWith(TEXT("expect "), ESearchCase::IgnoreCase))
				{
					// The last command's output must contain this text (case-sensitive), or the script logs a warning.
					const FString Wanted = Line.Mid(7).TrimStartAndEnd();
					if (GState.LastOutput.Contains(Wanted, ESearchCase::CaseSensitive))
					{
						UE_LOG(LogReloadFromDD, Log, TEXT("[script] expect ok: %s"), *Wanted);
					}
					else
					{
						UE_LOG(LogReloadFromDD, Warning, TEXT("[script] expect failed: \"%s\" is not in the output of \"%s\""), *Wanted, *GState.LastCommand);
					}
					continue;
				}
				if (Line.StartsWith(TEXT("log "), ESearchCase::IgnoreCase))
				{
					UE_LOG(LogReloadFromDD, Log, TEXT("[script] ==== %s"), *Line.Mid(4));
					continue;
				}
				UE_LOG(LogReloadFromDD, Log, TEXT("[script] > %s"), *Line);
				FTeeOutput Output(*GLog);
				GEngine->Exec(World, *Line, Output);
				GState.LastCommand = Line;
				GState.LastOutput = MoveTemp(Output.Captured);
				if (!GState.World.IsValid())
				{
					break; // the command ended the world (e.g. quit)
				}
			}
			if (GState.Next >= GState.Lines.Num())
			{
				Stop(TEXT("end of script"));
				return false;
			}
			return true;
		}

		bool Start(UWorld* World, const FString& File)
		{
			TArray<FString> Lines;
			if (!World || !FFileHelper::LoadFileToStringArray(Lines, *File))
			{
				UE_LOG(LogReloadFromDD, Error, TEXT("[script] could not read %s"), *File);
				return false;
			}
			if (GState.Ticker.IsValid())
			{
				Stop(TEXT("replaced by a new script"));
			}
			GState.Lines = MoveTemp(Lines);
			GState.Next = 0;
			GState.ResumeAt = 0.0;
			GState.World = World;
			GState.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick), 0.0f);
			UE_LOG(LogReloadFromDD, Log, TEXT("[script] started %s (%d lines)"), *File, GState.Lines.Num());
			return true;
		}

		FAutoConsoleCommandWithWorldAndArgs GScriptCommand(
			TEXT("RFDD.Script"),
			TEXT("[dev] RFDD.Script <file> - runs a file of console commands (wait <s>, log <text>, # comments) in this world."),
			FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
			{
				if (Args.Num() > 0)
				{
					Start(World, FString::Join(Args, TEXT(" ")));
				}
			}));

		FAutoConsoleCommandWithWorldAndArgs GScriptOnLoadCommand(
			TEXT("RFDD.ScriptOnLoad"),
			TEXT("[dev] RFDD.ScriptOnLoad <file> - runs the script when the next game world begins (use from -ExecCmds)."),
			FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
			{
				if (Args.Num() > 0)
				{
					GState.PendingFile = FString::Join(Args, TEXT(" "));
					UE_LOG(LogReloadFromDD, Log, TEXT("[script] armed %s for the next game world"), *GState.PendingFile);
				}
			}));
	}

	void OnGameWorldBegan(UWorld* World)
	{
		if (!GState.PendingFile.IsEmpty())
		{
			const FString File = MoveTemp(GState.PendingFile);
			GState.PendingFile.Reset();
			Start(World, File);
		}
	}
}

#endif
