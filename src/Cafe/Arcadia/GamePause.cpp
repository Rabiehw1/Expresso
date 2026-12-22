// SPDX-FileCopyrightText: 2026 Espresso contributors
// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/Arcadia/GamePause.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace snd_core
{
	void AXOut_updateDevicePlayState(bool isPlaying);
}

// NEEDS PROPER TESTING on real games: pausing between guest threads, and the guest clock jumping
// forward by the length of the pause when it resumes.
namespace GamePause
{
	namespace
	{
		std::atomic<bool> s_paused{false};
		std::atomic<int> s_parkedCores{0};
		std::atomic<bool> s_audioStoppedByCore{false};
		std::mutex s_mutex;
		std::condition_variable s_cv;
	} // namespace

	void Pause()
	{
		if (s_paused.exchange(true))
			return;
		cemuLog_log(LogType::Force, "Game menu: game paused");
		// silence the game's sound now; the first core to stop silences it again, in case an audio frame
		// restarted it on the way
		s_audioStoppedByCore = false;
		snd_core::AXOut_updateDevicePlayState(false);
	}

	void Resume()
	{
		{
			std::lock_guard lock(s_mutex);
			if (!s_paused.exchange(false))
				return;
		}
		s_cv.notify_all();
		cemuLog_log(LogType::Force, "Game menu: game resumed");
		// the sound starts again with the next audio frame the game produces
	}

	bool IsPaused()
	{
		return s_paused.load(std::memory_order_relaxed);
	}

	void WaitWhilePaused()
	{
		if (!s_paused.load(std::memory_order_relaxed))
			return;
		s_parkedCores++;
		if (!s_audioStoppedByCore.exchange(true))
			snd_core::AXOut_updateDevicePlayState(false);
		{
			std::unique_lock lock(s_mutex);
			s_cv.wait(lock, [] { return !s_paused.load(); });
		}
		s_parkedCores--;
	}
} // namespace GamePause
