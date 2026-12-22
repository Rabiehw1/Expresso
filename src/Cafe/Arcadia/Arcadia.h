// SPDX-FileCopyrightText: 2026 Espresso contributors
// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <string>
#include <string_view>

// What Espresso does when Arcadia starts it, and the conventions every Arcadia emulator shares:
// -config_path, -logs_path, espresso.log with espresso.prev.log, last-session.json and --list-settings.
namespace Arcadia
{
	// The folder given with -config_path. Espresso keeps its settings, saves (mlc01), keys and caches in it.
	void SetDataPath(std::wstring path);
	const std::wstring& GetDataPath();
	bool HasDataPath();

	// The folder given with -logs_path. Espresso writes espresso.log and last-session.json there.
	void SetLogsPath(std::wstring path);
	const std::wstring& GetLogsPath();
	bool HasLogsPath();

	// True when Arcadia gave its data folder and named a game, so the game menu shows "Return to library"
	// and that action closes Espresso.
	bool IsStartedByArcadia();

	// The log file to write. The first call of a run moves the previous espresso.log to espresso.prev.log.
	std::wstring PrepareLogFile();

	// Records the session in last-session.json: "running" when a game starts, then "exited", "failed"
	// (with a short reason) or "crashed". Without -logs_path, the file goes next to espresso.log.
	void BeginSession(std::string_view game);
	void EndSession(std::string_view state, std::string_view detail = {});
	// for a failure before or while a game starts, such as a missing key; recorded once
	void FailSession(std::string_view detail);

	// Prints the settings catalogue (resources/settings-catalogue.json) to standard output.
	bool PrintSettingsCatalogue();
} // namespace Arcadia
