// SPDX-FileCopyrightText: 2026 Espresso contributors
// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>
#include <string>
#include <vector>

// The settings registry behind the game menu's Settings panel. Each entry is one value in settings.xml,
// with its stable section/key, label, help, group, kind, choices, bounds, default and when a change
// applies. tools/list_settings.py reads the S_* lines in GameMenuSettings.cpp to build
// bin/resources/settings-catalogue.json, which Arcadia copies and `espresso --list-settings` prints.
namespace GameMenuSettings
{
	enum class Kind
	{
		Bool,
		Integer,
		Float,
		Enum,
		Text,
	};

	enum class Apply
	{
		Live, // takes effect at once
		NextGame, // takes effect when the next game starts
		Restart, // takes effect when Espresso starts again
	};

	struct Choice
	{
		double value;
		std::string label;
	};

	struct Setting
	{
		const char* tab; // General, Video, Audio, Controllers, Wii U
		const char* group;
		const char* section; // XML path in settings.xml, such as content/Graphic
		const char* key;
		Kind kind;
		const char* title;
		const char* help;
		Apply apply;
		std::vector<Choice> choices;
		double minimum = 0, maximum = 0, step = 1;
		const char* availableIf = nullptr; // a reason it is unavailable, or nullptr
		std::function<double()> getNumber;
		std::function<void(double)> setNumber;
		std::function<std::string()> getText;
		std::function<void(const std::string&)> setText;

		std::string Id() const { return std::string(section) + "." + key; }
	};

	const std::vector<Setting>& All();

	// called after a value changed: applies live settings and saves settings.xml
	void Changed(const Setting& setting);

	// the text shown for a value, using the choice labels
	std::string DisplayValue(const Setting& setting);
} // namespace GameMenuSettings
