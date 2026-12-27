#pragma once

#include "CoreMinimal.h"

#if RELOADFROMDD_DEV_COMMANDS

class UWorld;

/**
 * Development aid: runs a text file of console commands in the game world, for tests without input.
 * Lines: a console command, "wait <seconds>", "log <text>", "# comment",
 *   "waitplayers <count> [timeout]" (until at least that many player pawns exist), or
 *   "waitenabled <Category> <on|off> [timeout]" (until this machine sees that switch so for the RFDD.DevPlayer player), or
 *   "expect <text>" (the last command's output must contain that text; otherwise a warning).
 * A wait that times out, or an expect that fails, logs a warning and the script goes on. Each command's output goes to the log.
 * RFDD.ScriptOnLoad <file> (typed at the main menu, e.g. via -ExecCmds) starts it when the next game world begins.
 */
namespace RFDD::DevScript
{
	/**
	 * Starts the armed script, if any. Called from the subsystem's BeginPlay (server, host, single player) and once this
	 * machine's own character exists (a client, whose replicated subsystem can arrive a minute or more after joining).
	 */
	void OnGameWorldBegan(UWorld* World);
}

#endif
