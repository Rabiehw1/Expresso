// SPDX-FileCopyrightText: 2026 Espresso contributors
// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cemu/ncrypto/PlayerKeys.h"
#include "config/ActiveSettings.h"
#include "Cemu/Logging/CemuLogging.h"

#include <fstream>
#include <mutex>
#include <set>
#include <unordered_map>

namespace PlayerKeys
{
	namespace
	{
		const std::vector<KeyInfo> s_keys = {
			{"common_key", "Wii U common key", "Encrypted games (.wud, .wux and installed eShop content)", Kind::Bytes, 16},
			{"amiibo_key_retail", "amiibo keys (key_retail.bin)", "Reading and writing amiibo figures", Kind::Bytes, 160},
			{"ccr_nfc_key", "GamePad NFC key", "amiibo figures on the GamePad's NFC reader", Kind::Bytes, 16},
			{"ccr_nfc_iv", "GamePad NFC IV", "amiibo figures on the GamePad's NFC reader", Kind::Bytes, 16},
			{"idbe_key_0", "Game icon key 0", "Game icons downloaded from the online service", Kind::Bytes, 16},
			{"idbe_key_1", "Game icon key 1", "Game icons downloaded from the online service", Kind::Bytes, 16},
			{"idbe_key_2", "Game icon key 2", "Game icons downloaded from the online service", Kind::Bytes, 16},
			{"idbe_key_3", "Game icon key 3", "Game icons downloaded from the online service", Kind::Bytes, 16},
			{"idbe_iv", "Game icon IV", "Game icons downloaded from the online service", Kind::Bytes, 16},
			{"boss_aes_key", "SpotPass AES key", "SpotPass downloads", Kind::Bytes, 16},
			{"boss_hmac_key", "SpotPass HMAC key", "SpotPass downloads", Kind::Text, 64},
			{"account_client_id", "Account server client ID", "Signing in to the online service", Kind::Text, 32},
			{"account_client_secret", "Account server client secret", "Signing in to the online service", Kind::Text, 32},
			{"olv_client_id", "Miiverse client ID", "Miiverse features in games", Kind::Text, 32},
			{"eshop_client_id", "eShop client ID", "eShop features in games", Kind::Text, 32},
			{"infinity_sha1_constant", "Disney Infinity figure constant", "Disney Infinity figures on the emulated base", Kind::Bytes, 32},
			{"dimensions_command_key", "LEGO Dimensions command key", "LEGO Dimensions figures on the emulated pad", Kind::Bytes, 16},
			{"dimensions_char_constant", "LEGO Dimensions figure constant", "LEGO Dimensions figures on the emulated pad", Kind::Bytes, 17},
			{"dimensions_pwd_constant", "LEGO Dimensions password constant", "LEGO Dimensions figures on the emulated pad", Kind::Bytes, 25},
		};

		std::mutex s_mutex;
		bool s_loaded = false;
		std::unordered_map<std::string, std::vector<uint8>> s_values;
		std::set<std::string> s_reportedMissing;

		const KeyInfo* Find(std::string_view name)
		{
			for (const auto& k : s_keys)
				if (k.name == name)
					return &k;
			return nullptr;
		}

		std::string Trim(std::string_view s)
		{
			size_t a = 0, b = s.size();
			while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
				a++;
			while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n'))
				b--;
			return std::string(s.substr(a, b - a));
		}

		bool ParseHex(std::string_view text, std::vector<uint8>& out)
		{
			std::string digits;
			for (char c : text)
			{
				if (c == ' ' || c == '\t' || c == ':' || c == '-')
					continue;
				if (!isxdigit((unsigned char)c))
					return false;
				digits.push_back(c);
			}
			if (digits.size() % 2 != 0)
				return false;
			out.clear();
			for (size_t i = 0; i < digits.size(); i += 2)
				out.push_back((uint8)std::stoul(digits.substr(i, 2), nullptr, 16));
			return true;
		}

		bool AllZero(const std::vector<uint8>& v)
		{
			return std::all_of(v.begin(), v.end(), [](uint8 b) { return b == 0; });
		}

		void LoadLocked()
		{
			s_values.clear();
			s_loaded = true;
			const fs::path path = ActiveSettings::GetUserDataPath("console_keys.txt");
			std::ifstream file(path);
			if (file)
			{
				std::string line;
				int lineNumber = 0;
				while (std::getline(file, line))
				{
					lineNumber++;
					std::string trimmed = Trim(line);
					if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';')
						continue;
					const size_t eq = trimmed.find('=');
					if (eq == std::string::npos)
					{
						cemuLog_log(LogType::Force, "console_keys.txt line {} has no '=' and was skipped", lineNumber);
						continue;
					}
					const std::string name = Trim(std::string_view(trimmed).substr(0, eq));
					const std::string value = Trim(std::string_view(trimmed).substr(eq + 1));
					const KeyInfo* info = Find(name);
					if (!info)
					{
						cemuLog_log(LogType::Force, "console_keys.txt line {} names an unknown key '{}'", lineNumber, name);
						continue;
					}
					if (value.empty())
						continue;
					std::vector<uint8> bytes;
					if (info->kind == Kind::Text)
						bytes.assign(value.begin(), value.end());
					else if (!ParseHex(value, bytes))
					{
						cemuLog_log(LogType::Force, "Key '{}' in console_keys.txt is not hexadecimal and was skipped", name);
						continue;
					}
					if (bytes.size() != info->size)
					{
						cemuLog_log(LogType::Force, "Key '{}' in console_keys.txt has the wrong length ({} instead of {}) and was skipped", name, bytes.size(), info->size);
						continue;
					}
					if (info->kind == Kind::Bytes && AllZero(bytes))
						continue;
					s_values[name] = std::move(bytes);
				}
			}
			// amiibo keys are often kept as key_retail.bin, so read that file too
			if (!s_values.contains("amiibo_key_retail"))
			{
				std::ifstream retail(ActiveSettings::GetUserDataPath("key_retail.bin"), std::ios::binary);
				if (retail)
				{
					std::vector<uint8> bytes((std::istreambuf_iterator<char>(retail)), std::istreambuf_iterator<char>());
					if (bytes.size() == 160 && !AllZero(bytes))
						s_values["amiibo_key_retail"] = std::move(bytes);
					else if (!bytes.empty())
						cemuLog_log(LogType::Force, "key_retail.bin is {} bytes instead of 160 and was skipped", bytes.size());
				}
			}
			cemuLog_log(LogType::Force, "Console keys: {} of {} present", s_values.size(), s_keys.size());
		}

		const std::vector<uint8>* Lookup(std::string_view name)
		{
			if (!s_loaded)
				LoadLocked();
			auto it = s_values.find(std::string(name));
			if (it != s_values.end())
				return &it->second;
			if (s_reportedMissing.insert(std::string(name)).second)
			{
				const KeyInfo* info = Find(name);
				cemuLog_log(LogType::Force, "Key '{}' ({}) is missing from console_keys.txt. Needed for: {}",
					name, info ? info->title : std::string_view("unknown"), info ? info->usedFor : std::string_view("unknown"));
			}
			return nullptr;
		}
	} // namespace

	const std::vector<KeyInfo>& AllKeys()
	{
		return s_keys;
	}

	std::vector<KeyStatus> Status()
	{
		std::lock_guard lock(s_mutex);
		if (!s_loaded)
			LoadLocked();
		std::vector<KeyStatus> result;
		for (const auto& k : s_keys)
			result.push_back({&k, s_values.contains(std::string(k.name))});
		return result;
	}

	bool Get(std::string_view name, void* out, size_t size)
	{
		std::lock_guard lock(s_mutex);
		memset(out, 0, size);
		const std::vector<uint8>* value = Lookup(name);
		if (!value)
			return false;
		cemu_assert_debug(value->size() == size);
		memcpy(out, value->data(), std::min(size, value->size()));
		return true;
	}

	std::string GetText(std::string_view name)
	{
		std::lock_guard lock(s_mutex);
		const std::vector<uint8>* value = Lookup(name);
		if (!value)
			return {};
		return std::string(value->begin(), value->end());
	}

	bool Has(std::string_view name)
	{
		std::lock_guard lock(s_mutex);
		if (!s_loaded)
			LoadLocked();
		return s_values.contains(std::string(name));
	}

	std::string FilePathUtf8()
	{
		return _pathToUtf8(ActiveSettings::GetUserDataPath("console_keys.txt"));
	}

	void Reload()
	{
		std::lock_guard lock(s_mutex);
		s_reportedMissing.clear();
		LoadLocked();
	}
} // namespace PlayerKeys
