// SPDX-FileCopyrightText: 2026 Espresso contributors
// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <string>
#include <string_view>
#include <vector>

// Keys and other console secrets are never part of this program. Each one starts as zeros and is
// read from the player's own console_keys.txt in the user data folder. Values are never logged:
// when a key is needed and missing, the log names the key instead.
namespace PlayerKeys
{
	enum class Kind
	{
		Bytes, // written as hexadecimal
		Text, // written as it is
	};

	struct KeyInfo
	{
		std::string_view name; // the name used in console_keys.txt
		std::string_view title; // what the key is, for the game menu
		std::string_view usedFor; // what needs it
		Kind kind;
		size_t size; // bytes, or characters for text
	};

	// every key the program can use
	const std::vector<KeyInfo>& AllKeys();

	struct KeyStatus
	{
		const KeyInfo* info;
		bool present;
	};

	// present or missing for every key, never the values
	std::vector<KeyStatus> Status();

	// copies the key into out (exactly info.size bytes). When the key is missing, out is filled with
	// zeros, the missing key is named in the log once, and false is returned.
	bool Get(std::string_view name, void* out, size_t size);

	// a text key, or an empty string (also logged once) when it is missing
	std::string GetText(std::string_view name);

	bool Has(std::string_view name);

	// the file keys are read from
	std::string FilePathUtf8();

	// reads console_keys.txt again (for example after the player adds a key)
	void Reload();
} // namespace PlayerKeys
