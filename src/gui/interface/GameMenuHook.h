// SPDX-FileCopyrightText: 2026 Espresso contributors
// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <atomic>
#include <cstdint>

// The Arcadia game menu, drawn inside the game window. The emulator core calls these; the frontend
// implements them (src/gui/wxgui/GameMenu).
namespace GameMenu
{
	// draws the menu (and reads its input) inside the renderer's ImGui frame; padView is the separate GamePad window
	void Render(bool padView);

	// Escape was pressed in the game window: opens the menu, or backs out one level
	void OnEscapePressed();

	bool IsOpen();

	// a character typed in the game window; returns true when the menu is editing text and took it
	bool OnCharInput(uint32 ch);

	// true while the menu is open, and after it closes until every input it used has been released,
	// so no menu input reaches the game
	inline std::atomic<bool> g_blockGameInput{false};
	inline bool BlocksGameInput() { return g_blockGameInput.load(std::memory_order_relaxed); }
} // namespace GameMenu
