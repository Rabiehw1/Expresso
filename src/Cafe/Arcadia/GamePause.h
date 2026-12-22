// SPDX-FileCopyrightText: 2026 Espresso contributors
// SPDX-License-Identifier: MPL-2.0
#pragma once

// Pauses the emulated console while the game menu is open: the CPU cores stop at their next thread
// switch, the game's sound stops, and the GPU keeps showing the last frame with the menu over it.
namespace GamePause
{
	void Pause();
	void Resume();
	bool IsPaused();

	// called by each emulated CPU core between threads; blocks while paused
	void WaitWhilePaused();
} // namespace GamePause
