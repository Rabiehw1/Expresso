// SPDX-FileCopyrightText: 2026 Espresso contributors
// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/Arcadia/Arcadia.h"
#include "config/LaunchSettings.h"
#include "config/ActiveSettings.h"
#include "Common/version.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>

#if BOOST_OS_WINDOWS
#include <Windows.h>
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

namespace Arcadia
{
	namespace
	{
		std::wstring s_dataPath;
		std::wstring s_logsPath;
		std::mutex s_sessionMutex;
		std::string s_sessionGame;
		std::string s_sessionStarted;
		std::string s_sessionState;
		bool s_sessionFailedRecorded = false;
		std::wstring s_logFile;

		std::string NowUtc()
		{
			const auto now = std::chrono::system_clock::now();
			const std::time_t t = std::chrono::system_clock::to_time_t(now);
			std::tm tm{};
#if BOOST_OS_WINDOWS
			gmtime_s(&tm, &t);
#else
			gmtime_r(&t, &tm);
#endif
			char buf[32];
			std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
			return buf;
		}

		std::string JsonEscape(std::string_view s)
		{
			std::string out;
			for (unsigned char c : s)
			{
				switch (c)
				{
				case '"': out += "\\\""; break;
				case '\\': out += "\\\\"; break;
				case '\n': out += "\\n"; break;
				case '\r': out += "\\r"; break;
				case '\t': out += "\\t"; break;
				default:
					if (c < 0x20)
						out += fmt::format("\\u{:04x}", c);
					else
						out.push_back((char)c);
				}
			}
			return out;
		}

		fs::path LogsFolder()
		{
			if (!s_logsPath.empty())
				return fs::path(s_logsPath);
			return ActiveSettings::GetUserDataPath();
		}

		void WriteSessionLocked(std::string_view state, std::string_view detail, bool ended)
		{
			s_sessionState = std::string(state);
			std::error_code ec;
			const fs::path folder = LogsFolder();
			fs::create_directories(folder, ec);
			const fs::path target = folder / "last-session.json";
			const fs::path temp = folder / "last-session.json.tmp";
			std::string json = "{\n";
			json += "  \"schema\": 1,\n";
			json += fmt::format("  \"version\": \"{}\",\n", JsonEscape(BUILD_VERSION_STRING));
			json += fmt::format("  \"commit\": \"{}\",\n", JsonEscape(_XSTRINGFY(EMULATOR_HASH)));
			json += fmt::format("  \"pid\": {},\n", (int)getpid());
			json += fmt::format("  \"started\": \"{}\",\n", JsonEscape(s_sessionStarted));
			json += fmt::format("  \"ended\": \"{}\",\n", ended ? JsonEscape(NowUtc()) : std::string());
			json += fmt::format("  \"state\": \"{}\",\n", JsonEscape(state));
			json += fmt::format("  \"detail\": \"{}\",\n", JsonEscape(detail));
			json += fmt::format("  \"game\": \"{}\",\n", JsonEscape(s_sessionGame));
			json += fmt::format("  \"log\": \"{}\"\n", JsonEscape(_pathToUtf8(fs::path(s_logFile.empty() ? (LogsFolder() / "espresso.log").wstring() : s_logFile))));
			json += "}\n";
			{
				std::ofstream out(temp, std::ios::binary | std::ios::trunc);
				if (!out)
					return;
				out << json;
			}
			fs::rename(temp, target, ec);
			if (ec)
			{
				// rename over an existing file can fail on some file systems; fall back to writing in place
				std::ofstream out(target, std::ios::binary | std::ios::trunc);
				out << json;
				fs::remove(temp, ec);
			}
		}
		fs::path ExecutableFolder()
		{
#if BOOST_OS_WINDOWS
			wchar_t buffer[32768];
			const DWORD length = GetModuleFileNameW(nullptr, buffer, (DWORD)std::size(buffer));
			if (length == 0 || length >= std::size(buffer))
				return {};
			return fs::path(std::wstring(buffer, length)).parent_path();
#else
			std::error_code ec;
			return fs::read_symlink("/proc/self/exe", ec).parent_path();
#endif
		}
	} // namespace

	void SetDataPath(std::wstring path)
	{
		s_dataPath = std::move(path);
	}

	const std::wstring& GetDataPath()
	{
		return s_dataPath;
	}

	bool HasDataPath()
	{
		return !s_dataPath.empty();
	}

	void SetLogsPath(std::wstring path)
	{
		s_logsPath = std::move(path);
	}

	const std::wstring& GetLogsPath()
	{
		return s_logsPath;
	}

	bool HasLogsPath()
	{
		return !s_logsPath.empty();
	}

	bool IsStartedByArcadia()
	{
		// a game file alone does not mean Arcadia started Espresso: it also gives its data folder
		return HasDataPath() && (LaunchSettings::GetLoadFile().has_value() || LaunchSettings::GetLoadTitleID().has_value());
	}

	std::wstring PrepareLogFile()
	{
		if (!s_logFile.empty())
			return s_logFile;
		std::error_code ec;
		const fs::path folder = LogsFolder();
		fs::create_directories(folder, ec);
		const fs::path current = folder / "espresso.log";
		const fs::path previous = folder / "espresso.prev.log";
		if (fs::exists(current, ec))
		{
			fs::remove(previous, ec);
			fs::rename(current, previous, ec);
		}
		s_logFile = current.wstring();
		return s_logFile;
	}

	void BeginSession(std::string_view game)
	{
		std::lock_guard lock(s_sessionMutex);
		s_sessionGame = std::string(game);
		s_sessionStarted = NowUtc();
		s_sessionFailedRecorded = false;
		WriteSessionLocked("running", "", false);
	}

	void EndSession(std::string_view state, std::string_view detail)
	{
		std::lock_guard lock(s_sessionMutex);
		// closing Espresso without having started a game leaves the last session as it was
		if (s_sessionStarted.empty() && state == "exited")
			return;
		if (s_sessionStarted.empty())
			s_sessionStarted = NowUtc();
		// a recorded failure or crash is not replaced by the ordinary exit that follows it
		if (state == "exited" && (s_sessionState == "failed" || s_sessionState == "crashed"))
			return;
		WriteSessionLocked(state, detail, true);
	}

	void FailSession(std::string_view detail)
	{
		std::lock_guard lock(s_sessionMutex);
		if (s_sessionFailedRecorded)
			return;
		s_sessionFailedRecorded = true;
		if (s_sessionStarted.empty())
			s_sessionStarted = NowUtc();
		WriteSessionLocked("failed", detail, true);
	}

	bool PrintSettingsCatalogue()
	{
		// the catalogue ships in resources/ next to the executable; this runs before any folder is set up
		std::vector<fs::path> candidates;
		candidates.emplace_back(ExecutableFolder() / "resources" / "settings-catalogue.json");
		candidates.emplace_back(fs::path("resources/settings-catalogue.json"));
		for (const auto& path : candidates)
		{
			std::ifstream file(path, std::ios::binary);
			if (!file)
				continue;
			std::stringstream ss;
			ss << file.rdbuf();
			const std::string text = ss.str();
			fwrite(text.data(), 1, text.size(), stdout);
			fflush(stdout);
			return true;
		}
		fprintf(stderr, "resources/settings-catalogue.json is missing\n");
		return false;
	}
} // namespace Arcadia
