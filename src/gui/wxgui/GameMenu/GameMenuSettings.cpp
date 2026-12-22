// SPDX-FileCopyrightText: 2026 Espresso contributors
// SPDX-License-Identifier: MPL-2.0
#include "wxgui/GameMenu/GameMenuSettings.h"
#include "wxgui/wxgui.h"
#include "wxgui/wxCemuConfig.h"
#include "config/CemuConfig.h"
#include "audio/IAudioAPI.h"
#include "Cemu/Logging/CemuLogging.h"

#include <type_traits>

// Every line that starts with S_ is one setting, and tools/list_settings.py reads these lines to build
// bin/resources/settings-catalogue.json. Keep one setting per line. The arguments are, in order:
//   tab, group, XML section, XML key, default, [choices or bounds], title, help, when it applies, the stored value
// Settings that need a list built at run time (controllers, accounts, audio devices, graphic packs, keys,
// per-game settings, hotkeys, log types and storage paths) are added by the game menu itself.

namespace GameMenuSettings
{
	namespace
	{
		template<typename T>
		struct ValueTraits
		{
			using type = T;
		};
		template<typename T>
		struct ValueTraits<ConfigValue<T>>
		{
			using type = T;
		};
		template<typename T>
		struct ValueTraits<ConfigValueBounds<T>>
		{
			using type = T;
		};

		template<typename T>
		double ToNumberValue(const T& v)
		{
			if constexpr (std::is_enum_v<T>)
				return (double)static_cast<std::underlying_type_t<T>>(v);
			else
				return (double)v;
		}

		template<typename T>
		T FromNumberValue(double v)
		{
			if constexpr (std::is_enum_v<T>)
				return static_cast<T>(static_cast<std::underlying_type_t<T>>(std::llround(v)));
			else if constexpr (std::is_same_v<T, bool>)
				return v != 0.0;
			else if constexpr (std::is_integral_v<T>)
				return (T)std::llround(v);
			else
				return (T)v;
		}

		template<typename T>
		double ToNumber(const ConfigValue<T>& v) { return ToNumberValue<T>(v.GetValue()); }
		template<typename T>
		double ToNumber(const ConfigValueBounds<T>& v) { return ToNumberValue<T>(v.GetValue()); }
		template<typename T>
		double ToNumber(const T& v) { return ToNumberValue<T>(v); }

		template<typename T>
		void FromNumber(ConfigValue<T>& v, double n) { v.SetValue(FromNumberValue<T>(n)); }
		template<typename T>
		void FromNumber(ConfigValueBounds<T>& v, double n) { v = FromNumberValue<T>(n); }
		template<typename T>
		void FromNumber(T& v, double n) { v = FromNumberValue<T>(n); }

		std::string ToText(const ConfigValue<std::string>& v) { return v.GetValue(); }
		void FromText(ConfigValue<std::string>& v, const std::string& s) { v.SetValue(s); }
		std::string ToText(const std::string& v) { return v; }
		void FromText(std::string& v, const std::string& s) { v = s; }

		std::vector<Setting>& Registry()
		{
			static std::vector<Setting> s_settings;
			return s_settings;
		}

		void Add(Setting s) { Registry().emplace_back(std::move(s)); }
	} // namespace

#define CFG GetConfig()
#define WX GetWxGUIConfig()
#define CH(v, l) Choice{(double)(v), l}
#define CHOICES(...) std::vector<Choice>{__VA_ARGS__}
#define S_BOOL(tab, group, section, key, def, title, help, apply, expr) Add(Setting{tab, group, section, key, Kind::Bool, title, help, Apply::apply, {}, 0, 1, 1, nullptr, [] { return ToNumber(expr); }, [](double v) { FromNumber(expr, v); }, nullptr, nullptr})
#define S_ENUM(tab, group, section, key, def, choices, title, help, apply, expr) Add(Setting{tab, group, section, key, Kind::Enum, title, help, Apply::apply, choices, 0, 0, 1, nullptr, [] { return ToNumber(expr); }, [](double v) { FromNumber(expr, v); }, nullptr, nullptr})
#define S_INT(tab, group, section, key, def, lo, hi, st, title, help, apply, expr) Add(Setting{tab, group, section, key, Kind::Integer, title, help, Apply::apply, {}, lo, hi, st, nullptr, [] { return ToNumber(expr); }, [](double v) { FromNumber(expr, v); }, nullptr, nullptr})
#define S_FLOAT(tab, group, section, key, def, lo, hi, st, title, help, apply, expr) Add(Setting{tab, group, section, key, Kind::Float, title, help, Apply::apply, {}, lo, hi, st, nullptr, [] { return ToNumber(expr); }, [](double v) { FromNumber(expr, v); }, nullptr, nullptr})
#define S_TEXT(tab, group, section, key, def, title, help, apply, expr) Add(Setting{tab, group, section, key, Kind::Text, title, help, Apply::apply, {}, 0, 0, 1, nullptr, nullptr, nullptr, [] { return ToText(expr); }, [](const std::string& v) { FromText(expr, v); }})

	static void RegisterAll()
	{
		// General
		S_BOOL("General", "Interface", "content", "fullscreen", false, "Start games in full screen", "Opens the game window in full screen.", Live, WX.fullscreen);
		S_BOOL("General", "Interface", "content", "fullscreen_menubar", false, "Menu bar in full screen", "Shows Espresso's menu bar at the top of a full-screen window when the mouse is there. Standalone window only.", Live, WX.fullscreen_menubar);
		S_ENUM("General", "Interface", "content", "msw_theme", 0, CHOICES(CH(0, "Follow Windows"), CH(1, "Light"), CH(2, "Dark")), "Window theme", "The light or dark style of Espresso's standalone windows on Windows 10 and later.", Restart, WX.msw_theme);
		S_INT("General", "Interface", "content", "language", 0, 0, 1000, 1, "Interface language", "The language of Espresso's own windows and messages. 0 follows the system.", Restart, WX.language);
		S_BOOL("General", "Interface", "content", "save_screenshot", true, "Save screenshots to files", "Saves screenshots in the screenshots folder. When off, a screenshot goes to the clipboard.", Live, WX.save_screenshot);
		S_BOOL("General", "Interface", "content", "disable_screensaver", true, "Keep the screen on", "Stops the screen saver and sleep while a game runs.", NextGame, CFG.disable_screensaver);
		S_BOOL("General", "Interface", "content", "feral_gamemode", false, "Use GameMode on Linux", "Asks Linux to run Espresso in GameMode while a game runs.", NextGame, WX.feral_gamemode);
		S_BOOL("General", "Emulation", "content", "play_boot_sound", false, "Play the boot sound", "Plays the game's boot sound while shaders and pipelines are compiled.", NextGame, CFG.play_boot_sound);
		S_BOOL("General", "Emulation", "content", "permanent_storage", true, "Keep emulated storage", "Keeps the emulated console's storage between sessions.", NextGame, CFG.permanent_storage);
		S_ENUM("General", "Debugging", "content/Debug", "CrashDumpWindows", 0, CHOICES(CH(0, "Off"), CH(1, "Small"), CH(2, "Full")), "Crash dumps", "Writes a dump when Espresso crashes. Full dumps include the whole emulated memory and are very large.", Restart, CFG.crash_dump);
		S_INT("General", "Debugging", "content/Debug", "GDBPort", 1337, 1024, 65535, 1, "GDB stub port", "The port the GDB stub listens on when it is turned on.", NextGame, CFG.gdb_port);
		S_BOOL("General", "Debugging", "content", "advanced_ppc_logging", false, "Detailed CPU logging", "Adds detailed CPU information to the log for the types that support it.", Live, CFG.advanced_ppc_logging);

		// Video
		S_ENUM("Video", "Display", "content/Graphic", "FullscreenScaling", 0, CHOICES(CH(0, "Keep the shape"), CH(1, "Stretch to the window")), "Picture size", "Keeps the picture's shape, or stretches it to fill the window.", Live, CFG.fullscreen_scaling);
		S_ENUM("Video", "GamePad screen", "content/Graphic", "GamePadScreen", 0, CHOICES(CH(0, "Hidden"), CH(1, "Beside the TV picture"), CH(2, "In place of the TV picture")), "GamePad screen", "Where the GamePad's screen is shown in the game window. Hidden shows only the TV picture.", Live, CFG.gamepad_screen);
		S_BOOL("Video", "GamePad screen", "content", "open_pad", false, "GamePad in its own window", "Opens the GamePad's screen in a separate window. Standalone window only.", NextGame, WX.pad_open);
		S_ENUM("Video", "Display", "content/Graphic", "UpscaleFilter", 2, CHOICES(CH(0, "Bilinear"), CH(1, "Bicubic"), CH(2, "Hermite"), CH(3, "Nearest neighbour")), "Upscaling filter", "How the picture is smoothed when it is made larger than the game draws it.", Live, CFG.upscale_filter);
		S_ENUM("Video", "Display", "content/Graphic", "DownscaleFilter", 0, CHOICES(CH(0, "Bilinear"), CH(1, "Bicubic"), CH(2, "Hermite"), CH(3, "Nearest neighbour")), "Downscaling filter", "How the picture is smoothed when it is made smaller than the game draws it.", Live, CFG.downscale_filter);
		S_ENUM("Video", "Display", "content/Graphic", "VSync", 0, CHOICES(CH(0, "Off"), CH(1, "Double buffering"), CH(2, "Triple buffering"), CH(3, "Match the emulated display")), "Vertical sync", "Waits for the display before showing each picture. With OpenGL, any choice but Off means on.", NextGame, CFG.vsync);
		S_ENUM("Video", "Renderer", "content/Graphic", "api", 1, CHOICES(CH(0, "OpenGL"), CH(1, "Vulkan")), "Renderer", "The graphics interface used to draw games.", NextGame, CFG.graphic_api);
		S_BOOL("Video", "Renderer", "content/Graphic", "AsyncCompile", true, "Compile shaders in the background", "Keeps the game running while new shaders compile, with brief missing objects instead of stutter. Vulkan only.", NextGame, CFG.async_compile);
		S_BOOL("Video", "Renderer", "content/Graphic", "GX2DrawdoneSync", true, "Full sync at GX2DrawDone", "Waits for the GPU when the game asks for it. Turning it off can be faster but less accurate.", NextGame, CFG.gx2drawdone_sync);
		S_BOOL("Video", "Renderer", "content/Graphic", "vkAccurateBarriers", true, "Accurate barriers", "Accurate synchronisation in Vulkan. Turning it off can be faster with some graphics errors.", NextGame, CFG.vk_accurate_barriers);
		S_BOOL("Video", "Colour", "content/Graphic", "OverrideAppGammaPreference", false, "Override the game's gamma", "Uses the gamma below in place of the one the game asks for.", Live, CFG.overrideAppGammaPreference);
		S_FLOAT("Video", "Colour", "content/Graphic", "OverrideGammaValue", 2.2, 0.1, 4.0, 0.05, "Target gamma", "The gamma used when the game's own is overridden.", Live, CFG.overrideGammaValue);
		S_FLOAT("Video", "Colour", "content/Graphic", "UserDisplayGamma", 2.2, 0.0, 4.0, 0.05, "Display gamma", "Your display's gamma. 0 means the display uses the sRGB curve.", Live, CFG.userDisplayGamma);
		S_ENUM("Video", "Overlay", "content/Graphic/Overlay", "Position", 0, CHOICES(CH(0, "Off"), CH(1, "Top left"), CH(2, "Top centre"), CH(3, "Top right"), CH(4, "Bottom left"), CH(5, "Bottom centre"), CH(6, "Bottom right")), "Performance overlay", "Where the performance figures are shown.", Live, CFG.overlay.position);
		S_INT("Video", "Overlay", "content/Graphic/Overlay", "TextColor", 4294967295, 0, 4294967295, 1, "Overlay text colour", "The overlay's text colour, set as red, green, blue and opacity.", Live, CFG.overlay.text_color);
		S_INT("Video", "Overlay", "content/Graphic/Overlay", "TextScale", 100, 50, 300, 25, "Overlay text size", "The overlay's text size in percent.", Live, CFG.overlay.text_scale);
		S_BOOL("Video", "Overlay", "content/Graphic/Overlay", "FPS", true, "Frames per second", "Shows the frame rate.", Live, CFG.overlay.fps);
		S_BOOL("Video", "Overlay", "content/Graphic/Overlay", "DrawCalls", false, "Draw calls per frame", "Shows how many draw calls each frame has.", Live, CFG.overlay.drawcalls);
		S_BOOL("Video", "Overlay", "content/Graphic/Overlay", "CPUUsage", false, "CPU use", "Shows Espresso's CPU use in percent.", Live, CFG.overlay.cpu_usage);
		S_BOOL("Video", "Overlay", "content/Graphic/Overlay", "CPUPerCoreUsage", false, "CPU use per core", "Shows the use of each emulated CPU core.", Live, CFG.overlay.cpu_per_core_usage);
		S_BOOL("Video", "Overlay", "content/Graphic/Overlay", "RAMUsage", false, "Memory use", "Shows Espresso's memory use in MB.", Live, CFG.overlay.ram_usage);
		S_BOOL("Video", "Overlay", "content/Graphic/Overlay", "VRAMUsage", false, "Video memory use", "Shows Espresso's video memory use in MB, where the driver reports it.", Live, CFG.overlay.vram_usage);
		S_BOOL("Video", "Overlay", "content/Graphic/Overlay", "Debug", false, "Debug information", "Shows renderer debug information.", Live, CFG.overlay.debug);
		S_ENUM("Video", "Notifications", "content/Graphic/Notification", "Position", 1, CHOICES(CH(0, "Off"), CH(1, "Top left"), CH(2, "Top centre"), CH(3, "Top right"), CH(4, "Bottom left"), CH(5, "Bottom centre"), CH(6, "Bottom right")), "Notifications", "Where notifications are shown.", Live, CFG.notification.position);
		S_INT("Video", "Notifications", "content/Graphic/Notification", "TextColor", 4294967295, 0, 4294967295, 1, "Notification text colour", "The notifications' text colour, set as red, green, blue and opacity.", Live, CFG.notification.text_color);
		S_INT("Video", "Notifications", "content/Graphic/Notification", "TextScale", 100, 50, 300, 25, "Notification text size", "The notifications' text size in percent.", Live, CFG.notification.text_scale);
		S_BOOL("Video", "Notifications", "content/Graphic/Notification", "ControllerProfiles", true, "Controller profiles", "Tells you when a controller profile is loaded.", Live, CFG.notification.controller_profiles);
		S_BOOL("Video", "Notifications", "content/Graphic/Notification", "ControllerBattery", false, "Low controller battery", "Tells you when a controller's battery is low.", Live, CFG.notification.controller_battery);
		S_BOOL("Video", "Notifications", "content/Graphic/Notification", "ShaderCompiling", true, "Shader compiling", "Tells you while shaders are being compiled.", Live, CFG.notification.shader_compiling);
		S_BOOL("Video", "Notifications", "content/Graphic/Notification", "FriendService", true, "Friend service", "Tells you when you connect to the friend service.", Live, CFG.notification.friends);

		// Audio
		S_INT("Audio", "TV", "content/Audio", "TVVolume", 50, 0, 100, 5, "TV volume", "The volume of the TV's sound.", Live, CFG.tv_volume);
		S_ENUM("Audio", "TV", "content/Audio", "TVChannels", 1, CHOICES(CH(0, "Mono"), CH(1, "Stereo"), CH(2, "Surround")), "TV channels", "The TV sound's channels.", NextGame, CFG.tv_channels);
		S_INT("Audio", "GamePad", "content/Audio", "PadVolume", 0, 0, 100, 5, "GamePad volume", "The volume of the GamePad's speaker.", Live, CFG.pad_volume);
		S_ENUM("Audio", "GamePad", "content/Audio", "PadChannels", 1, CHOICES(CH(1, "Stereo")), "GamePad channels", "The GamePad's speaker is stereo.", NextGame, CFG.pad_channels);
		S_INT("Audio", "Microphone", "content/Audio", "InputVolume", 50, 0, 100, 5, "Microphone volume", "The volume of the GamePad's microphone.", Live, CFG.input_volume);
		S_ENUM("Audio", "Microphone", "content/Audio", "InputChannels", 0, CHOICES(CH(0, "Mono")), "Microphone channels", "The GamePad's microphone is mono.", NextGame, CFG.input_channels);
		S_INT("Audio", "Toy portal", "content/Audio", "PortalVolume", 50, 0, 100, 5, "Toy portal volume", "The volume of the emulated toy portal's speaker.", Live, CFG.portal_volume);
		S_ENUM("Audio", "Output", "content/Audio", "api", 0, CHOICES(CH(0, "DirectSound"), CH(1, "XAudio 2.7"), CH(2, "XAudio 2"), CH(3, "Cubeb")), "Audio interface", "The system interface used for sound. The ones this computer has are used.", NextGame, CFG.audio_api);
		S_INT("Audio", "Output", "content/Audio", "delay", 2, 1, 23, 1, "Latency", "How many audio buffers are filled ahead, about 24 milliseconds each. Fewer is quicker but can crackle.", NextGame, CFG.audio_delay);

		// Controllers
		S_TEXT("Controllers", "Motion server", "content/Input/DSUC", "@host", "127.0.0.1", "Motion server address", "The address of a DSU (cemuhook) motion server.", NextGame, CFG.dsu_client.host);
		S_INT("Controllers", "Motion server", "content/Input/DSUC", "@port", 26760, 1, 65535, 1, "Motion server port", "The port of the DSU motion server.", NextGame, CFG.dsu_client.port);
		S_BOOL("Controllers", "Accessories", "content/EmulatedUsbDevices", "EmulateSkylanderPortal", false, "Skylanders portal", "Emulates a Skylanders portal for games that use one.", NextGame, CFG.emulated_usb_devices.emulate_skylander_portal);
		S_BOOL("Controllers", "Accessories", "content/EmulatedUsbDevices", "EmulateInfinityBase", false, "Disney Infinity base", "Emulates a Disney Infinity base. Figures need your own Disney Infinity figure constant in console_keys.txt.", NextGame, CFG.emulated_usb_devices.emulate_infinity_base);
		S_BOOL("Controllers", "Accessories", "content/EmulatedUsbDevices", "EmulateDimensionsToypad", false, "LEGO Dimensions toy pad", "Emulates a LEGO Dimensions toy pad. Figures need your own LEGO Dimensions keys in console_keys.txt.", NextGame, CFG.emulated_usb_devices.emulate_dimensions_toypad);

		// Wii U
		S_ENUM("Wii U", "Console", "content", "console_language", 1, CHOICES(CH(0, "Japanese"), CH(1, "English"), CH(2, "French"), CH(3, "German"), CH(4, "Italian"), CH(5, "Spanish"), CH(6, "Chinese (simplified)"), CH(7, "Korean"), CH(8, "Dutch"), CH(9, "Portuguese"), CH(10, "Russian"), CH(11, "Chinese (traditional)")), "Console language", "The language the emulated console tells games to use.", NextGame, CFG.console_language);
		S_INT("Wii U", "Accounts", "content/Account", "PersistentId", 2147483649, 2147483649, 4294967295, 1, "Active account", "The account games use, by its persistent ID. Pick it on the Accounts page.", NextGame, CFG.account.m_persistent_id);
		S_BOOL("Wii U", "Online", "content/Account", "OnlineEnabled", false, "Online play (older setting)", "The older single switch for online play, kept for settings made with older versions. Each account now has its own online service.", NextGame, CFG.account.legacy_online_enabled);
		S_TEXT("Wii U", "Online", "content", "proxy_server", "", "Proxy server", "A proxy for Espresso's online connections, such as http://host:port. Leave empty for none.", NextGame, CFG.proxy_server);
		S_TEXT("Wii U", "Storage", "content", "mlc_path", "", "Internal storage folder", "Where the emulated internal storage (saves, updates and DLC) is kept. Empty uses mlc01 in the data folder.", Restart, CFG.mlc_path);
	}

#undef CFG
#undef WX

	const std::vector<Setting>& All()
	{
		static bool s_registered = false;
		if (!s_registered)
		{
			s_registered = true;
			RegisterAll();
		}
		return Registry();
	}

	void Changed(const Setting& setting)
	{
		const std::string key = setting.key;
		const std::string section = setting.section;
		// live audio volumes
		if (section == "content/Audio")
		{
			std::shared_lock lock(g_audioMutex);
			if (key == "TVVolume" && g_tvAudio)
				g_tvAudio->SetVolume(GetConfig().tv_volume);
			else if (key == "PadVolume")
			{
				g_padVolume = GetConfig().pad_volume;
				if (g_padAudio)
					g_padAudio->SetVolume(GetConfig().pad_volume);
			}
			else if (key == "InputVolume" && g_padAudio)
				g_padAudio->SetInputVolume(GetConfig().input_volume);
			else if (key == "PortalVolume" && g_portalAudio)
				g_portalAudio->SetVolume(GetConfig().portal_volume);
		}
		if (section == "content" && key == "logflag")
			cemuLog_setActiveLoggingFlags(GetConfig().log_flag.GetValue());
		// settings.xml is written on the interface thread
		wxTheApp->CallAfter([] { GetConfigHandle().Save(); });
	}

	std::string DisplayValue(const Setting& setting)
	{
		switch (setting.kind)
		{
		case Kind::Bool:
			return setting.getNumber() != 0.0 ? "On" : "Off";
		case Kind::Enum:
		{
			const double v = setting.getNumber();
			for (const auto& c : setting.choices)
				if (std::abs(c.value - v) < 0.001)
					return c.label;
			return fmt::format("{}", (long long)v);
		}
		case Kind::Integer:
			return fmt::format("{}", (long long)std::llround(setting.getNumber()));
		case Kind::Float:
			return fmt::format("{:.2f}", setting.getNumber());
		case Kind::Text:
		{
			auto t = setting.getText();
			return t.empty() ? std::string("(none)") : t;
		}
		}
		return {};
	}
} // namespace GameMenuSettings
