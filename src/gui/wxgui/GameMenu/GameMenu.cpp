// SPDX-FileCopyrightText: 2026 Espresso contributors
// SPDX-License-Identifier: MPL-2.0
//
// The Arcadia game menu: drawn inside the game window with ImGui, over the paused game. It follows
// Arcadia's docs/game-menu-and-settings.md: five actions (Resume game, Save state, Load state, Settings,
// Return to library), the Settings panel with General, Video, Audio, Controllers and Wii U tabs, controller,
// keyboard and mouse input, and a neutral text-only theme until Espresso has an approved one.
//
// NEEDS PROPER TESTING on Windows with real games, a controller, keyboard and mouse: input timing, pause and
// resume, and every page of the Settings panel.

#include "wxgui/GameMenu/GameMenuSettings.h"
#include "wxgui/GameMenu/arcadia_tv.h"
#include "wxgui/wxgui.h"
#include "wxgui/MainWindow.h"
#include "wxgui/wxCemuConfig.h"
#include "interface/GameMenuHook.h"
#include "interface/WindowSystem.h"

#include "imgui/imgui_extension.h"
#include "Cafe/CafeSystem.h"
#include "Cafe/Arcadia/Arcadia.h"
#include "Cafe/Arcadia/GamePause.h"
#include "Cafe/Account/Account.h"
#include "Cafe/GameProfile/GameProfile.h"
#include "Cafe/GraphicPack/GraphicPack2.h"
#include "Cafe/HW/Latte/Renderer/Renderer.h"
#include "Cafe/TitleList/SaveInfo.h"
#include "Cemu/ncrypto/PlayerKeys.h"
#include "config/ActiveSettings.h"
#include "config/CemuConfig.h"
#include "input/InputManager.h"
#include "input/api/Controller.h"
#include "input/api/ControllerProvider.h"
#include "audio/IAudioAPI.h"
#include "audio/IAudioInputAPI.h"
#include "input/emulated/VPADController.h"
#include "input/emulated/ProController.h"
#include "input/emulated/ClassicController.h"
#include "input/emulated/WiimoteController.h"

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>

std::optional<std::string> SaveScreenshot(std::vector<uint8> data, int width, int height, bool mainWindow);

// gives the game menu the per-game settings that GameProfileWindow can also change
class GameMenuProfileAccess
{
public:
	static GameProfile& Profile() { return *g_current_game_profile; }
	static std::optional<bool>& LoadSharedLibraries() { return Profile().m_loadSharedLibraries; }
	static bool& StartWithPadView() { return Profile().m_startWithPadView; }
	static std::optional<GraphicAPI>& GraphicsApi() { return Profile().m_graphics_api; }
	static AccurateShaderMulOption& ShaderMul() { return Profile().m_accurateShaderMul; }
	static std::optional<PrecompiledShaderOption>& PrecompiledShaders() { return Profile().m_precompiledShaders; }
	static uint32& ThreadQuantum() { return Profile().m_threadQuantum; }
	static std::optional<CPUMode>& CpuMode() { return Profile().m_cpuMode; }
	static bool& DisableAudio() { return Profile().m_disableAudio; }
	static std::optional<std::string>& ControllerProfile(size_t i) { return Profile().m_controllerProfile[i]; }
	static void Save() { Profile().Save(CafeSystem::GetForegroundTitleId()); }
};

namespace GameMenu
{
	namespace
	{
		using namespace GameMenuSettings;

		// ---- theme: neutral colours, text only, until a theme is approved --------------------------------
		constexpr ImU32 kBackdrop = IM_COL32(12, 12, 14, 200);
		constexpr ImU32 kPanel = IM_COL32(28, 29, 32, 245);
		constexpr ImU32 kPanelBorder = IM_COL32(255, 255, 255, 56);
		constexpr ImU32 kFocus = IM_COL32(214, 214, 214, 255);
		constexpr ImU32 kFocusFill = IM_COL32(255, 255, 255, 28);
		constexpr ImU32 kHeading = IM_COL32(176, 176, 182, 255);
		constexpr ImU32 kText = IM_COL32(236, 236, 238, 255);
		constexpr ImU32 kTextDim = IM_COL32(150, 150, 156, 255);
		constexpr ImU32 kTextDisabled = IM_COL32(104, 104, 110, 255);
		constexpr ImU32 kGroupBox = IM_COL32(255, 255, 255, 10);
		constexpr ImU32 kSeparator = IM_COL32(255, 255, 255, 22);
		constexpr ImU32 kSwitchOff = IM_COL32(80, 80, 86, 255);

		const char* const kTabs[] = {"General", "Video", "Audio", "Controllers", "Wii U"};
		constexpr int kTabCount = 5;

		// ---- input -----------------------------------------------------------------------------------
		enum Input : uint32
		{
			kUp = 1 << 0,
			kDown = 1 << 1,
			kLeft = 1 << 2,
			kRight = 1 << 3,
			kAccept = 1 << 4,
			kBack = 1 << 5,
			kTabPrev = 1 << 6,
			kTabNext = 1 << 7,
			kGuide = 1 << 8,
		};

		struct InputState
		{
			uint32 held = 0;
			uint32 pressed = 0; // edges this frame
		};

		// ---- rows ------------------------------------------------------------------------------------
		struct Row
		{
			enum class Type
			{
				Heading,
				Toggle,
				Choice, // left/right through values
				Slider,
				Text, // edited with the keyboard
				Action,
				Subpage,
				Info,
			};
			Type type = Type::Info;
			std::string id;
			std::string label;
			std::string value;
			std::string help;
			std::string note; // "Next game" or "Restart"
			bool enabled = true;
			std::string disabledReason;
			bool on = false; // toggles
			std::function<void(int)> adjust; // -1 / +1
			std::function<void()> activate;
			std::function<std::string()> getText;
			std::function<void(const std::string&)> setText;
		};

		struct Page
		{
			std::string id; // "tab:General" or a subpage id
			std::string title;
		};

		// ---- state -----------------------------------------------------------------------------------
		std::mutex s_mutex;
		std::atomic<bool> s_open{false};
		std::atomic<bool> s_escapeRequest{false};
		std::atomic<bool> s_wasAlreadyPaused{false};

		enum class Focus
		{
			Root,
			Settings,
		};
		Focus s_focus = Focus::Root;
		int s_rootIndex = 0;
		bool s_settingsShown = false;
		int s_tab = 0;
		std::vector<Page> s_pageStack; // subpages above the current tab
		std::map<std::string, int> s_rowByPage; // remembered row per page
		std::map<std::string, float> s_scrollByPage;
		int s_row = 0;
		InputState s_input;
		uint32 s_lastHeld = 0;
		bool s_waitForNeutralAfterClose = false;
		bool s_mouseWasDown = false;
		std::mutex s_messageMutex;
		std::string s_message; // result of the last action, shown in the footer
		std::chrono::steady_clock::time_point s_messageTime;

		// confirmation dialog
		struct Confirm
		{
			bool shown = false;
			std::string text;
			std::string confirmLabel;
			std::function<void()> onConfirm;
			int choice = 0; // 0 Cancel (focused first), 1 Confirm
		} s_confirm;

		// text editing
		struct TextEdit
		{
			bool active = false;
			std::string rowId;
			std::string buffer;
			std::function<void(const std::string&)> commit;
		} s_textEdit;
		std::mutex s_charMutex;
		std::vector<uint32> s_pendingChars;

		// binding capture
		struct Capture
		{
			bool active = false;
			bool waitingForRelease = true;
			size_t player = 0;
			uint64 mapping = 0;
			std::string label;
			std::map<ControllerBase*, std::vector<uint32>> initialButtons;
			std::chrono::steady_clock::time_point started;
		} s_capture;

		// devices offered on the add device page, read when the page opens
		std::vector<std::shared_ptr<ControllerBase>> s_deviceCache;

		void ShowMessage(std::string text)
		{
			std::lock_guard lock(s_messageMutex);
			s_message = std::move(text);
			s_messageTime = std::chrono::steady_clock::now();
		}

		MainWindow* GetMainWindow()
		{
			return wxTheApp ? dynamic_cast<MainWindow*>(wxTheApp->GetTopWindow()) : nullptr;
		}

		// ---- input reading ---------------------------------------------------------------------------
		uint32 ReadKeyboard()
		{
			using K = WindowSystem::PlatformKeyCodes;
			uint32 held = 0;
			if (WindowSystem::IsKeyDown(K::UP)) held |= kUp;
			if (WindowSystem::IsKeyDown(K::DOWN)) held |= kDown;
			if (WindowSystem::IsKeyDown(K::LEFT)) held |= kLeft;
			if (WindowSystem::IsKeyDown(K::RIGHT)) held |= kRight;
			if (WindowSystem::IsKeyDown(K::RETURN)) held |= kAccept;
			if (WindowSystem::IsKeyDown(K::PAGEUP)) held |= kTabPrev;
			if (WindowSystem::IsKeyDown(K::PAGEDOWN)) held |= kTabNext;
			return held;
		}

		// update reads the devices; while the game runs it reads them itself, so the menu only looks at the last state
		uint32 ReadEmulatedController(EmulatedController& c, bool update)
		{
			if (update)
				c.controllers_update_states();
			uint32 held = 0;
			auto down = [&](uint64 m) { return c.is_mapping_down_raw(m); };
			switch (c.type())
			{
			case EmulatedController::VPAD:
				if (down(VPADController::kButtonId_Up) || down(VPADController::kButtonId_StickL_Up)) held |= kUp;
				if (down(VPADController::kButtonId_Down) || down(VPADController::kButtonId_StickL_Down)) held |= kDown;
				if (down(VPADController::kButtonId_Left) || down(VPADController::kButtonId_StickL_Left)) held |= kLeft;
				if (down(VPADController::kButtonId_Right) || down(VPADController::kButtonId_StickL_Right)) held |= kRight;
				if (down(VPADController::kButtonId_A)) held |= kAccept;
				if (down(VPADController::kButtonId_B)) held |= kBack;
				if (down(VPADController::kButtonId_L)) held |= kTabPrev;
				if (down(VPADController::kButtonId_R)) held |= kTabNext;
				if (down(VPADController::kButtonId_Home)) held |= kGuide;
				break;
			case EmulatedController::Pro:
				if (down(ProController::kButtonId_Up) || down(ProController::kButtonId_StickL_Up)) held |= kUp;
				if (down(ProController::kButtonId_Down) || down(ProController::kButtonId_StickL_Down)) held |= kDown;
				if (down(ProController::kButtonId_Left) || down(ProController::kButtonId_StickL_Left)) held |= kLeft;
				if (down(ProController::kButtonId_Right) || down(ProController::kButtonId_StickL_Right)) held |= kRight;
				if (down(ProController::kButtonId_A)) held |= kAccept;
				if (down(ProController::kButtonId_B)) held |= kBack;
				if (down(ProController::kButtonId_L)) held |= kTabPrev;
				if (down(ProController::kButtonId_R)) held |= kTabNext;
				if (down(ProController::kButtonId_Home)) held |= kGuide;
				break;
			case EmulatedController::Classic:
				if (down(ClassicController::kButtonId_Up) || down(ClassicController::kButtonId_StickL_Up)) held |= kUp;
				if (down(ClassicController::kButtonId_Down) || down(ClassicController::kButtonId_StickL_Down)) held |= kDown;
				if (down(ClassicController::kButtonId_Left) || down(ClassicController::kButtonId_StickL_Left)) held |= kLeft;
				if (down(ClassicController::kButtonId_Right) || down(ClassicController::kButtonId_StickL_Right)) held |= kRight;
				if (down(ClassicController::kButtonId_A)) held |= kAccept;
				if (down(ClassicController::kButtonId_B)) held |= kBack;
				if (down(ClassicController::kButtonId_L)) held |= kTabPrev;
				if (down(ClassicController::kButtonId_R)) held |= kTabNext;
				if (down(ClassicController::kButtonId_Home)) held |= kGuide;
				break;
			case EmulatedController::Wiimote:
				if (down(WiimoteController::kButtonId_Up)) held |= kUp;
				if (down(WiimoteController::kButtonId_Down)) held |= kDown;
				if (down(WiimoteController::kButtonId_Left)) held |= kLeft;
				if (down(WiimoteController::kButtonId_Right)) held |= kRight;
				if (down(WiimoteController::kButtonId_A)) held |= kAccept;
				if (down(WiimoteController::kButtonId_B)) held |= kBack;
				if (down(WiimoteController::kButtonId_Minus)) held |= kTabPrev;
				if (down(WiimoteController::kButtonId_Plus)) held |= kTabNext;
				if (down(WiimoteController::kButtonId_Home)) held |= kGuide;
				break;
			default:
				break;
			}
			return held;
		}

		uint32 ReadControllers(bool update)
		{
			uint32 held = 0;
			auto& im = InputManager::instance();
			for (size_t i = 0; i < InputManager::kMaxController; ++i)
			{
				if (auto c = im.get_controller(i))
					held |= ReadEmulatedController(*c, update);
			}
			return held;
		}

		uint32 s_lastKeyboard = 0;

		void PollInput(bool keyboardAllowed)
		{
			const uint32 pad = ReadControllers(true);
			const uint32 keys = ReadKeyboard();
			// keys typed into a text row are not menu input, and a key still held when typing ends is not a press
			const uint32 held = keyboardAllowed ? (pad | keys) : pad;
			s_input.held = held;
			s_input.pressed = (pad & ~s_lastHeld) | (keyboardAllowed ? (keys & ~s_lastKeyboard) : 0);
			s_lastHeld = pad;
			s_lastKeyboard = keys;
			// Escape comes from the window's key event so that it is seen once
			if (s_escapeRequest.exchange(false))
				s_input.pressed |= kBack;
		}

		// ---- actions on the interface thread ----------------------------------------------------------
		void OpenMenu()
		{
			std::lock_guard lock(s_mutex);
			if (s_open)
				return;
			s_wasAlreadyPaused = GamePause::IsPaused();
			GamePause::Pause();
			g_blockGameInput = true;
			s_open = true;
			s_focus = Focus::Root;
			s_rootIndex = 0; // Resume game
			s_settingsShown = false;
			s_confirm = {};
			s_textEdit = {};
			s_capture = {};
			// buttons held while opening are not presses
			s_lastHeld = ReadControllers(true);
			s_lastKeyboard = ReadKeyboard();
		}

		void CloseMenu()
		{
			std::lock_guard lock(s_mutex);
			if (!s_open)
				return;
			s_open = false;
			s_waitForNeutralAfterClose = true; // g_blockGameInput stays on until every input is released
			if (!s_wasAlreadyPaused)
				GamePause::Resume();
		}

		void ReturnToLibrary()
		{
			// flush settings, then exit without resuming play: Arcadia's library comes back when Espresso closes
			s_open = false;
			wxTheApp->CallAfter([] {
				GetConfigHandle().Save();
				InputManager::instance().save();
				if (auto* w = GetMainWindow())
					w->Close(true);
			});
		}

		void TakeScreenshot()
		{
			if (!g_renderer)
				return;
			// taken from the game's picture, without the menu
			g_renderer->RequestScreenshot([](const std::vector<uint8>& data, int width, int height, bool mainWindow) {
				auto result = SaveScreenshot(data, width, height, mainWindow);
				ShowMessage(result.value_or("Screenshot taken"));
				return result;
			});
			ShowMessage("Taking a screenshot...");
		}

		// ---- row builders ----------------------------------------------------------------------------
		const char* ApplyNote(Apply apply)
		{
			switch (apply)
			{
			case Apply::NextGame: return "Next game";
			case Apply::Restart: return "Restart";
			default: return "";
			}
		}

		std::string ColourChannelLabel(int channel)
		{
			static const char* names[] = {"red", "green", "blue", "opacity"};
			return names[channel];
		}

		Row RowFromSetting(const Setting& s)
		{
			Row r;
			r.id = s.Id();
			r.label = s.title;
			r.help = s.help;
			r.note = ApplyNote(s.apply);
			switch (s.kind)
			{
			case Kind::Bool:
				r.type = Row::Type::Toggle;
				r.on = s.getNumber() != 0.0;
				r.value = r.on ? "On" : "Off";
				r.adjust = [&s](int) { s.setNumber(s.getNumber() != 0.0 ? 0.0 : 1.0); Changed(s); };
				r.activate = [&s] { s.setNumber(s.getNumber() != 0.0 ? 0.0 : 1.0); Changed(s); };
				break;
			case Kind::Enum:
				r.type = Row::Type::Choice;
				r.value = DisplayValue(s);
				r.adjust = [&s](int dir) {
					if (s.choices.empty())
						return;
					const double v = s.getNumber();
					int index = 0;
					for (size_t i = 0; i < s.choices.size(); i++)
						if (std::abs(s.choices[i].value - v) < 0.001)
							index = (int)i;
					index = std::clamp(index + dir, 0, (int)s.choices.size() - 1);
					s.setNumber(s.choices[index].value);
					Changed(s);
				};
				break;
			case Kind::Integer:
			case Kind::Float:
				r.type = Row::Type::Slider;
				r.value = DisplayValue(s);
				r.adjust = [&s](int dir) {
					const double v = std::clamp(s.getNumber() + dir * s.step, s.minimum, s.maximum);
					s.setNumber(v);
					Changed(s);
				};
				break;
			case Kind::Text:
				r.type = Row::Type::Text;
				r.value = DisplayValue(s);
				r.getText = s.getText;
				r.setText = [&s](const std::string& v) { s.setText(v); Changed(s); };
				break;
			}
			return r;
		}

		void AddHeading(std::vector<Row>& rows, std::string text)
		{
			Row r;
			r.type = Row::Type::Heading;
			r.label = std::move(text);
			r.enabled = false;
			rows.push_back(std::move(r));
		}

		void AddInfo(std::vector<Row>& rows, std::string id, std::string label, std::string value, std::string help = {})
		{
			Row r;
			r.type = Row::Type::Info;
			r.id = std::move(id);
			r.label = std::move(label);
			r.value = std::move(value);
			r.help = std::move(help);
			rows.push_back(std::move(r));
		}

		void AddAction(std::vector<Row>& rows, std::string id, std::string label, std::string help, std::function<void()> fn, std::string disabledReason = {})
		{
			Row r;
			r.type = Row::Type::Action;
			r.id = std::move(id);
			r.label = std::move(label);
			r.help = std::move(help);
			r.activate = std::move(fn);
			if (!disabledReason.empty())
			{
				r.enabled = false;
				r.disabledReason = std::move(disabledReason);
			}
			rows.push_back(std::move(r));
		}

		void AddSubpage(std::vector<Row>& rows, std::string id, std::string label, std::string help, std::string value = {})
		{
			Row r;
			r.type = Row::Type::Subpage;
			r.id = id;
			r.label = label;
			r.help = std::move(help);
			r.value = std::move(value);
			r.activate = [id, label] {
				s_rowByPage[s_pageStack.empty() ? std::string("tab:") + kTabs[s_tab] : s_pageStack.back().id] = s_row;
				s_pageStack.push_back({id, label});
				s_row = s_rowByPage.count(id) ? s_rowByPage[id] : 0;
			};
			rows.push_back(std::move(r));
		}

		Row MakeChoice(std::string id, std::string label, std::string help, std::vector<std::string> labels, int current, std::function<void(int)> set, std::string note = {})
		{
			Row r;
			r.type = Row::Type::Choice;
			r.id = std::move(id);
			r.label = std::move(label);
			r.help = std::move(help);
			r.note = std::move(note);
			current = std::clamp(current, 0, std::max(0, (int)labels.size() - 1));
			r.value = labels.empty() ? std::string() : labels[current];
			const int count = (int)labels.size();
			r.adjust = [current, count, set](int dir) {
				const int next = std::clamp(current + dir, 0, count - 1);
				if (next != current)
					set(next);
			};
			return r;
		}

		Row MakeToggle(std::string id, std::string label, std::string help, bool on, std::function<void(bool)> set, std::string note = {})
		{
			Row r;
			r.type = Row::Type::Toggle;
			r.id = std::move(id);
			r.label = std::move(label);
			r.help = std::move(help);
			r.note = std::move(note);
			r.on = on;
			r.value = on ? "On" : "Off";
			r.adjust = [on, set](int) { set(!on); };
			r.activate = [on, set] { set(!on); };
			return r;
		}

		void AddSettingsOfGroup(std::vector<Row>& rows, const char* tab, const char* group, bool withHeading = true)
		{
			bool first = true;
			for (const auto& s : All())
			{
				if (strcmp(s.tab, tab) != 0 || strcmp(s.group, group) != 0)
					continue;
#if !BOOST_OS_WINDOWS
				if (strcmp(s.key, "msw_theme") == 0)
					continue;
#endif
#if !BOOST_OS_LINUX
				if (strcmp(s.key, "feral_gamemode") == 0)
					continue;
#endif
				if (first && withHeading)
					AddHeading(rows, group);
				first = false;
				if (strcmp(s.key, "logflag") == 0)
					continue; // the Log types page sets these one at a time
				if (strcmp(s.key, "TextColor") == 0)
				{
					// a colour is edited as four channels
					rows.push_back(RowFromSetting(s));
					rows.back().type = Row::Type::Info;
					rows.back().value = fmt::format("#{:08X}", (uint32)s.getNumber());
					for (int ch = 0; ch < 4; ch++)
					{
						Row r;
						r.type = Row::Type::Slider;
						r.id = s.Id() + "." + std::to_string(ch);
						r.label = std::string(s.title) + " (" + ColourChannelLabel(ch) + ")";
						r.help = "From 0 to 255.";
						// ImGui colours are stored as 0xAABBGGRR
						const int shift = ch == 3 ? 24 : ch * 8;
						const uint32 colour = (uint32)s.getNumber();
						r.value = std::to_string((colour >> shift) & 0xFF);
						r.adjust = [&s, shift](int dir) {
							uint32 c = (uint32)s.getNumber();
							int v = (int)((c >> shift) & 0xFF) + dir * 15;
							v = std::clamp(v, 0, 255);
							c = (c & ~(0xFFu << shift)) | ((uint32)v << shift);
							s.setNumber((double)c);
							Changed(s);
						};
						rows.push_back(std::move(r));
					}
					continue;
				}
				rows.push_back(RowFromSetting(s));
			}
		}

		// ---- General ---------------------------------------------------------------------------------
		void BuildGeneral(std::vector<Row>& rows)
		{
			AddHeading(rows, "Game session");
			AddAction(rows, "session.screenshot", "Screenshot", "Saves the game's picture, without this menu.", [] { TakeScreenshot(); });
			AddAction(rows, "session.change_disc", "Change disc", "", {}, "Wii U games run from a single disc image, so there is no disc to change.");
			AddAction(rows, "session.restart", "Restart game", "", {}, "Espresso can't restart a game in place yet. Return to the library and start it again.");

			AddHeading(rows, "Saves & storage");
			AddSubpage(rows, "page:saves", "Manage saves", "Back up this game's save data, and see where it is kept.");
			AddInfo(rows, "storage.state_slot", "State slot", "None", "Espresso has no save states, so there are no state slots.");
			AddSubpage(rows, "page:this_game", "Settings for this game", "Settings kept only for the game that is running.");

			AddSettingsOfGroup(rows, "General", "Interface");
			AddSettingsOfGroup(rows, "General", "Emulation");
			AddHeading(rows, "Hotkeys");
			AddSubpage(rows, "page:hotkeys", "Hotkeys", "Keys and controller buttons for full screen, screenshots and fast-forward.");
			AddSettingsOfGroup(rows, "General", "Debugging");
			AddSubpage(rows, "page:logtypes", "Log types", "Each extra type of message that can be written to espresso.log.");
		}

		void BuildSaves(std::vector<Row>& rows)
		{
			const TitleId titleId = CafeSystem::GetForegroundTitleId();
			const fs::path savePath = SaveInfo(titleId).GetPath();
			AddInfo(rows, "saves.path", "Save folder", _pathToUtf8(savePath), "The game's own saves, separate from save states.");
			AddAction(rows, "saves.backup", "Back up saves", "Copies this game's save data into the save_backups folder, named by date and time.", [savePath, titleId] {
				std::error_code ec;
				const std::time_t now = std::time(nullptr);
				std::tm tm{};
#if BOOST_OS_WINDOWS
				localtime_s(&tm, &now);
#else
				localtime_r(&now, &tm);
#endif
				const auto stamp = fmt::format("{:04}{:02}{:02}-{:02}{:02}{:02}", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
				const fs::path target = ActiveSettings::GetUserDataPath("save_backups/{:016x}/{}", (uint64)titleId, stamp);
				fs::create_directories(target, ec);
				fs::copy(savePath, target, fs::copy_options::recursive, ec);
				ShowMessage(ec ? std::string("The backup failed: ") + ec.message() : std::string("Saves backed up to ") + _pathToUtf8(target));
			});
			AddAction(rows, "saves.delete", "Delete saves", "", {}, "Saves can't be deleted while the game is running.");
		}

		void BuildThisGame(std::vector<Row>& rows)
		{
			if (!g_current_game_profile)
				return;
			using P = GameMenuProfileAccess;
			auto save = [] { P::Save(); };
			AddHeading(rows, "This game");
			{
				const auto& cpu = P::CpuMode();
				const std::vector<std::string> labels = {"Default (automatic)", "Single core, interpreter", "Single core, recompiler", "Multi-core, recompiler"};
				const std::vector<CPUMode> values = {CPUMode::Auto, CPUMode::SinglecoreInterpreter, CPUMode::SinglecoreRecompiler, CPUMode::MulticoreRecompiler};
				int cur = 0;
				for (size_t i = 0; i < values.size(); i++)
					if (cpu.has_value() && *cpu == values[i])
						cur = (int)i;
				rows.push_back(MakeChoice("game.cpuMode", "CPU mode", "How the game's CPU is emulated.", labels, cur, [values, save](int i) {
					P::CpuMode() = i == 0 ? std::optional<CPUMode>{} : std::optional<CPUMode>{values[i]};
					save();
				}, "Next game"));
			}
			{
				const std::vector<uint32> quanta = {20000, 45000, 60000, 80000, 100000};
				int cur = 1;
				for (size_t i = 0; i < quanta.size(); i++)
					if (P::ThreadQuantum() == quanta[i])
						cur = (int)i;
				std::vector<std::string> labels;
				for (auto q : quanta)
					labels.push_back(std::to_string(q));
				rows.push_back(MakeChoice("game.threadQuantum", "Thread quantum", "How long each emulated thread runs before the next one. The default is 45000.", labels, cur, [quanta, save](int i) {
					P::ThreadQuantum() = quanta[i];
					save();
				}, "Next game"));
			}
			{
				const std::vector<std::string> labels = {"Default", "Load from the console", "Use Espresso's own"};
				int cur = !P::LoadSharedLibraries().has_value() ? 0 : (*P::LoadSharedLibraries() ? 1 : 2);
				rows.push_back(MakeChoice("game.loadSharedLibraries", "Shared libraries", "Whether the game uses system libraries from the emulated console's storage, when they are there.", labels, cur, [save](int i) {
					P::LoadSharedLibraries() = i == 0 ? std::optional<bool>{} : std::optional<bool>{i == 1};
					save();
				}, "Next game"));
			}
			rows.push_back(MakeToggle("game.startWithPadView", "Start on the GamePad screen", "Shows the GamePad picture first when this game starts.", P::StartWithPadView(), [save](bool v) { P::StartWithPadView() = v; save(); }, "Next game"));
			{
				const std::vector<std::string> labels = {"Default", "OpenGL", "Vulkan"};
				int cur = !P::GraphicsApi().has_value() ? 0 : (*P::GraphicsApi() == kOpenGL ? 1 : 2);
				rows.push_back(MakeChoice("game.graphicsApi", "Renderer for this game", "Uses this renderer for this game instead of the one in Video.", labels, cur, [save](int i) {
					P::GraphicsApi() = i == 0 ? std::optional<GraphicAPI>{} : std::optional<GraphicAPI>{i == 1 ? kOpenGL : kVulkan};
					save();
				}, "Next game"));
			}
			rows.push_back(MakeToggle("game.accurateShaderMul", "Accurate shader multiplication", "Emulates how the console multiplies in shaders. Turning it off can be faster with some graphics errors.", P::ShaderMul() == AccurateShaderMulOption::True, [save](bool v) { P::ShaderMul() = v ? AccurateShaderMulOption::True : AccurateShaderMulOption::False; save(); }, "Next game"));
			{
				const std::vector<std::string> labels = {"Default", "Automatic", "On", "Off"};
				int cur = 0;
				if (P::PrecompiledShaders().has_value())
					cur = *P::PrecompiledShaders() == PrecompiledShaderOption::Auto ? 1 : (*P::PrecompiledShaders() == PrecompiledShaderOption::Enable ? 2 : 3);
				rows.push_back(MakeChoice("game.precompiledShaders", "Precompiled shaders", "Whether compiled shaders are kept in the shader cache for this game.", labels, cur, [save](int i) {
					static const PrecompiledShaderOption opts[] = {PrecompiledShaderOption::Auto, PrecompiledShaderOption::Auto, PrecompiledShaderOption::Enable, PrecompiledShaderOption::Disable};
					P::PrecompiledShaders() = i == 0 ? std::optional<PrecompiledShaderOption>{} : std::optional<PrecompiledShaderOption>{opts[i]};
					save();
				}, "Next game"));
			}
			rows.push_back(MakeToggle("game.disableAudio", "Turn off sound for this game", "Plays no sound in this game.", P::DisableAudio(), [save](bool v) { P::DisableAudio() = v; save(); }, "Next game"));
			AddHeading(rows, "Controller profiles for this game");
			const auto profiles = InputManager::get_profiles();
			for (size_t i = 0; i < InputManager::kMaxController; i++)
			{
				std::vector<std::string> labels = {"Default"};
				int cur = 0;
				for (size_t p = 0; p < profiles.size(); p++)
				{
					labels.push_back(profiles[p]);
					if (P::ControllerProfile(i).has_value() && *P::ControllerProfile(i) == profiles[p])
						cur = (int)p + 1;
				}
				rows.push_back(MakeChoice(fmt::format("game.controller{}", i), fmt::format("Player {}", i + 1), "A controller profile loaded for this player when this game starts.", labels, cur, [i, labels, save](int idx) {
					P::ControllerProfile(i) = idx == 0 ? std::optional<std::string>{} : std::optional<std::string>{labels[idx]};
					save();
				}, "Next game"));
			}
		}

		struct HotkeyRef
		{
			const char* label;
			sHotkeyCfg* cfg;
		};

		std::vector<HotkeyRef> Hotkeys()
		{
			auto& h = GetWxGUIConfig().hotkeys;
			return {
				{"Controller modifier", &h.modifiers},
				{"Toggle full screen", &h.toggleFullscreen},
				{"Toggle full screen (second key)", &h.toggleFullscreenAlt},
				{"Leave full screen (outside games)", &h.exitFullscreen},
				{"Take a screenshot", &h.takeScreenshot},
				{"Toggle fast-forward", &h.toggleFastForward},
				{"Quit Espresso", &h.exitApplication},
			};
		}

		void BuildHotkeys(std::vector<Row>& rows)
		{
			AddHeading(rows, "Hotkeys");
			AddInfo(rows, "hotkeys.note", "Escape", "Game menu", "Escape and the Guide button open this menu and can't be used as hotkeys.");
			for (const auto& hk : Hotkeys())
			{
				const auto controllerText = hk.cfg->controller < 0 ? std::string("None") : fmt::format("Button {}", hk.cfg->controller);
				Row r = MakeChoice(fmt::format("hotkey.{}", hk.label), hk.label, "Left and right pick the controller button (the modifier must be held with it). Changes apply when Espresso starts again.",
					{controllerText}, 0, [](int) {}, "Restart");
				sHotkeyCfg* cfg = hk.cfg;
				r.adjust = [cfg](int dir) {
					cfg->controller = (ControllerHotkey_t)std::clamp<int>((int)cfg->controller + dir, -1, 63);
					wxTheApp->CallAfter([] { GetConfigHandle().Save(); });
				};
				rows.push_back(std::move(r));
				// the keyboard key is shown; it is set in the hotkey settings of the standalone window
				AddInfo(rows, fmt::format("hotkey.{}.key", hk.label), std::string(hk.label) + " (key)", hk.cfg->keyboard.raw == sHotkeyCfg::keyboardNone ? std::string("None") : fmt::format("Key code {}", (int)hk.cfg->keyboard.key),
					"The keyboard key for this hotkey.");
			}
		}

		void BuildLogTypes(std::vector<Row>& rows)
		{
			// the same log types the standalone window's Debug menu offers
			static const std::pair<LogType, const char*> kTypes[] = {
				{LogType::UnsupportedAPI, "Unsupported API calls"},
				{LogType::APIErrors, "Invalid API usage"},
				{LogType::CoreinitLogging, "Coreinit logging (OSReport and OSConsole)"},
				{LogType::CoreinitFile, "coreinit file access"},
				{LogType::CoreinitThreadSync, "coreinit thread synchronisation"},
				{LogType::CoreinitMem, "coreinit memory"},
				{LogType::CoreinitMP, "coreinit MP"},
				{LogType::CoreinitThread, "coreinit threads"},
				{LogType::Save, "nn_save"},
				{LogType::NN_NFP, "nn_nfp"},
				{LogType::NN_FP, "nn_fp"},
				{LogType::PRUDP, "nn_fp PRUDP"},
				{LogType::NN_BOSS, "nn_boss"},
				{LogType::NFC, "nfc"},
				{LogType::NTAG, "ntag"},
				{LogType::Socket, "nsysnet"},
				{LogType::H264, "h264"},
				{LogType::GX2, "gx2"},
				{LogType::SWKBD, "swkbd"},
				{LogType::SoundAPI, "Audio API"},
				{LogType::InputAPI, "Input API"},
				{LogType::DSUProvider, "Motion server client"},
				{LogType::Patches, "Graphic pack patches"},
				{LogType::TextureCache, "Texture cache warnings"},
				{LogType::TextureReadback, "Texture readback"},
				{LogType::OpenGLLogging, "OpenGL debug output"},
				{LogType::VulkanValidation, "Vulkan validation layer (slow)"},
			};
			AddHeading(rows, "Log types");
			const uint64 flags = GetConfig().log_flag.GetValue();
			for (const auto& [type, name] : kTypes)
			{
				const uint64 bit = cemuLog_getFlag(type);
				rows.push_back(MakeToggle(fmt::format("log.{}", (int)type), name, "Writes this type of message to espresso.log.", (flags & bit) != 0, [bit](bool v) {
					uint64 f = GetConfig().log_flag.GetValue();
					f = v ? (f | bit) : (f & ~bit);
					GetConfig().log_flag = f;
					cemuLog_setActiveLoggingFlags(f);
					wxTheApp->CallAfter([] { GetConfigHandle().Save(); });
				}));
			}
		}

		// ---- Video -----------------------------------------------------------------------------------
		void BuildVideo(std::vector<Row>& rows)
		{
			AddHeading(rows, "Display");
			{
				Row r = MakeToggle("video.fullscreen_now", "Full screen", "Switches this window between full screen and a window.", WindowSystem::IsFullScreen(), [](bool v) {
					wxTheApp->CallAfter([v] { if (auto* w = GetMainWindow()) w->SetFullScreen(v); });
				});
				rows.push_back(std::move(r));
			}
			AddSettingsOfGroup(rows, "Video", "Display", false);
			AddSettingsOfGroup(rows, "Video", "GamePad screen");
			AddSettingsOfGroup(rows, "Video", "Renderer");
			AddSettingsOfGroup(rows, "Video", "Colour");
			AddHeading(rows, "Graphic packs");
			AddSubpage(rows, "page:graphicpacks", "Graphic packs for this game", "Turn graphic packs you have on or off and choose their presets.");
			AddSettingsOfGroup(rows, "Video", "Overlay");
			AddSettingsOfGroup(rows, "Video", "Notifications");
		}

		void SaveGraphicPacks()
		{
			auto& data = GetConfigHandle().data();
			data.graphic_pack_entries.clear();
			for (const auto& gp : GraphicPack2::GetGraphicPacks())
			{
				auto filename = _utf8ToPath(gp->GetNormalizedPathString());
				if (gp->IsEnabled())
				{
					auto& it = data.graphic_pack_entries[filename];
					for (const auto& preset : gp->GetActivePresets())
						it.try_emplace(preset->category, preset->name);
				}
				else if (gp->IsDefaultEnabled())
				{
					auto& it = data.graphic_pack_entries[filename];
					it.try_emplace("_disabled", "false");
				}
			}
			wxTheApp->CallAfter([] { GetConfigHandle().Save(); });
		}

		void BuildGraphicPacks(std::vector<Row>& rows)
		{
			const uint64 titleId = CafeSystem::GetForegroundTitleId();
			bool any = false;
			for (const auto& gp : GraphicPack2::GetGraphicPacks())
			{
				if (!gp->ContainsTitleId(titleId))
					continue;
				any = true;
				AddHeading(rows, gp->GetVirtualPath());
				auto pack = gp;
				rows.push_back(MakeToggle("gp." + gp->GetNormalizedPathString(), gp->GetName(), "Turns this graphic pack on or off.", gp->IsEnabled(), [pack](bool v) {
					pack->SetEnabled(v);
					SaveGraphicPacks();
				}, "Next game"));
				// presets, grouped by category
				std::map<std::string, std::vector<GraphicPack2::PresetPtr>> byCategory;
				for (const auto& p : gp->GetPresets())
					if (gp->IsPresetVisible(p))
						byCategory[p->category].push_back(p);
				for (const auto& [category, presets] : byCategory)
				{
					std::vector<std::string> labels;
					int cur = 0;
					const auto active = gp->GetActivePreset(category);
					for (size_t i = 0; i < presets.size(); i++)
					{
						labels.push_back(presets[i]->name);
						if (presets[i]->name == active)
							cur = (int)i;
					}
					std::vector<std::string> names = labels;
					rows.push_back(MakeChoice("gp." + gp->GetNormalizedPathString() + "." + category, category.empty() ? std::string("Preset") : category, "A preset of this graphic pack.", labels, cur, [pack, category, names](int i) {
						pack->SetActivePreset(category, names[i]);
						SaveGraphicPacks();
					}, "Next game"));
				}
			}
			if (!any)
				AddInfo(rows, "gp.none", "No graphic packs", "", "There are no graphic packs for this game in the graphicPacks folder. Espresso downloads none.");
		}

		// ---- Audio -----------------------------------------------------------------------------------
		void AddAudioDevice(std::vector<Row>& rows, const char* id, const char* label, std::wstring& device, bool input)
		{
			std::vector<std::string> labels = {"Default"};
			std::vector<std::wstring> ids = {L"default"};
			try
			{
				const auto api = (IAudioAPI::AudioAPI)GetConfig().audio_api;
				if (input)
				{
					for (const auto& d : IAudioInputAPI::GetDevices(IAudioInputAPI::Cubeb))
					{
						ids.push_back(d->GetIdentifier());
						labels.push_back(boost::nowide::narrow(d->GetName()));
					}
				}
				else
				{
					for (const auto& d : IAudioAPI::GetDevices(api))
					{
						ids.push_back(d->GetIdentifier());
						labels.push_back(boost::nowide::narrow(d->GetName()));
					}
				}
			}
			catch (const std::exception&)
			{
			}
			int cur = 0;
			for (size_t i = 0; i < ids.size(); i++)
				if (ids[i] == device || (i == 0 && device.empty()))
					cur = (int)i;
			labels.push_back("None");
			ids.push_back(L"");
			std::wstring* target = &device;
			rows.push_back(MakeChoice(id, label, "The sound device used. Pick None to turn this sound off.", labels, cur, [target, ids](int i) {
				*target = ids[i];
				wxTheApp->CallAfter([] { GetConfigHandle().Save(); });
			}, "Next game"));
		}

		void BuildAudio(std::vector<Row>& rows)
		{
			auto& cfg = GetConfig();
			AddSettingsOfGroup(rows, "Audio", "Output");
			AddSettingsOfGroup(rows, "Audio", "TV");
			AddAudioDevice(rows, "audio.TVDevice", "TV device", cfg.tv_device, false);
			AddSettingsOfGroup(rows, "Audio", "GamePad");
			AddAudioDevice(rows, "audio.PadDevice", "GamePad device", cfg.pad_device, false);
			AddSettingsOfGroup(rows, "Audio", "Microphone");
			AddAudioDevice(rows, "audio.InputDevice", "Microphone device", cfg.input_device, true);
			AddSettingsOfGroup(rows, "Audio", "Toy portal");
			AddAudioDevice(rows, "audio.PortalDevice", "Toy portal device", cfg.portal_device, false);
		}

		// ---- Controllers -----------------------------------------------------------------------------
		std::string MappingName(const EmulatedController& c, uint64 id)
		{
			switch (c.type())
			{
			case EmulatedController::VPAD: return std::string(VPADController::get_button_name((VPADController::ButtonId)id));
			case EmulatedController::Pro: return std::string(ProController::get_button_name((ProController::ButtonId)id));
			case EmulatedController::Classic: return std::string(ClassicController::get_button_name((ClassicController::ButtonId)id));
			case EmulatedController::Wiimote: return std::string(WiimoteController::get_button_name((WiimoteController::ButtonId)id));
			default: return std::to_string(id);
			}
		}

		void BeginCapture(size_t player, uint64 mapping, std::string label)
		{
			s_capture = {};
			s_capture.active = true;
			s_capture.waitingForRelease = true;
			s_capture.player = player;
			s_capture.mapping = mapping;
			s_capture.label = std::move(label);
			s_capture.started = std::chrono::steady_clock::now();
		}

		void BuildControllers(std::vector<Row>& rows)
		{
			auto& im = InputManager::instance();
			AddHeading(rows, "Players");
			for (size_t i = 0; i < InputManager::kMaxController; i++)
			{
				auto c = im.get_controller(i);
				std::string value = c ? fmt::format("{}", c->type()) : std::string("Not connected");
				if (c && c->has_profile_name())
					value += " (" + c->get_profile_name() + ")";
				AddSubpage(rows, fmt::format("page:player{}", i), fmt::format("Player {}", i + 1), "The controller type, devices, button mapping, dead zones and profile of this player.", value);
			}
			AddSettingsOfGroup(rows, "Controllers", "Accessories");
			AddSettingsOfGroup(rows, "Controllers", "Motion server");
		}

		void BuildPlayer(std::vector<Row>& rows, size_t player)
		{
			auto& im = InputManager::instance();
			auto c = im.get_controller(player);
			AddHeading(rows, fmt::format("Player {}", player + 1));
			{
				const std::vector<std::string> labels = {"Not connected", "Wii U GamePad", "Wii U Pro Controller", "Wii U Classic Controller Pro", "Wii Remote"};
				int cur = !c ? 0 : 1 + (int)c->type();
				rows.push_back(MakeChoice(fmt::format("player{}.type", player), "Controller type", "What this player's controller is to the game. Two GamePads at most.", labels, cur, [player](int i) {
					auto& im = InputManager::instance();
					if (i == 0)
						im.delete_controller(player);
					else if (!im.set_controller(player, (EmulatedController::Type)(i - 1)))
						ShowMessage("That controller type can't be used for this player.");
					im.save(player);
				}));
			}
			if (!c)
				return;
			// profiles
			{
				const auto profiles = InputManager::get_profiles();
				std::vector<std::string> labels = {"(choose a profile)"};
				for (const auto& p : profiles)
					labels.push_back(p);
				Row r = MakeChoice(fmt::format("player{}.profile", player), "Load profile", "Loads a saved controller profile for this player. Left and right pick one, A loads it.", labels, 0, [](int) {});
				static std::map<size_t, int> s_profilePick;
				int pick = s_profilePick[player];
				pick = std::clamp(pick, 0, (int)labels.size() - 1);
				r.value = labels[pick];
				r.adjust = [player, count = (int)labels.size()](int dir) { s_profilePick[player] = std::clamp(s_profilePick[player] + dir, 0, count - 1); };
				r.activate = [player, labels] {
					const int p = s_profilePick[player];
					if (p <= 0)
						return;
					if (InputManager::instance().load(player, labels[p]))
					{
						InputManager::instance().save(player);
						ShowMessage("Loaded " + labels[p]);
					}
					else
						ShowMessage("The profile couldn't be loaded.");
				};
				rows.push_back(std::move(r));
			}
			if (c->type() == EmulatedController::VPAD)
			{
				auto vpad = std::static_pointer_cast<VPADController>(c);
				rows.push_back(MakeToggle(fmt::format("player{}.toggle_display", player), "Screen button toggles", "When on, the Screen button switches between the TV and GamePad pictures; when off, it shows the GamePad only while held.", vpad->is_screen_active_toggle(), [vpad, player](bool v) {
					vpad->set_screen_toggle(v);
					InputManager::instance().save(player);
				}));
			}
			if (c->type() == EmulatedController::Wiimote)
			{
				auto wm = std::static_pointer_cast<WiimoteController>(c);
				const std::vector<std::string> labels = {"None", "Nunchuk", "Classic Controller", "MotionPlus", "MotionPlus and Nunchuk", "MotionPlus and Classic Controller"};
				const std::vector<WPADDeviceType> types = {kWAPDevCore, kWAPDevFreestyle, kWAPDevClassic, kWAPDevMPLS, kWAPDevMPLSFreeStyle, kWAPDevMPLSClassic};
				int cur = 0;
				for (size_t i = 0; i < types.size(); i++)
					if (wm->get_device_type() == types[i])
						cur = (int)i;
				rows.push_back(MakeChoice(fmt::format("player{}.extension", player), "Extension", "What is plugged into the Wii Remote.", labels, cur, [wm, types, player](int i) {
					wm->set_device_type(types[i]);
					InputManager::instance().save(player);
				}));
			}
			// devices
			AddHeading(rows, "Devices");
			for (const auto& dev : c->get_controllers())
			{
				auto device = dev;
				AddSubpage(rows, fmt::format("page:device{}:{}", player, dev->uuid()), fmt::format("{} ({})", dev->display_name(), dev->api_name()), "Dead zones, range, rumble and motion for this device, or remove it.", dev->is_connected() ? "Connected" : "Not connected");
			}
			AddSubpage(rows, fmt::format("page:adddevice{}", player), "Add a device", "Adds a keyboard, controller or other input device to this player.");
			// mappings
			AddHeading(rows, "Buttons");
			for (uint64 m = 1; m < c->get_highest_mapping_id(); m++)
			{
				const std::string name = MappingName(*c, m);
				if (name.empty())
					continue;
				std::string bound = c->get_mapping_name(m);
				Row r;
				r.type = Row::Type::Action;
				r.id = fmt::format("player{}.map{}", player, m);
				r.label = name;
				r.value = bound.empty() ? std::string("Not set") : bound;
				r.help = "A, then press the control to use. Guide or Escape cancels.";
				const bool capturing = s_capture.active && s_capture.player == player && s_capture.mapping == m;
				if (capturing)
					r.value = "Press a control...";
				r.activate = [player, m, name] { BeginCapture(player, m, name); };
				rows.push_back(std::move(r));
			}
			AddAction(rows, fmt::format("player{}.clear", player), "Clear all buttons", "Removes every button mapping of this player.", [player] {
				s_confirm = {};
				s_confirm.shown = true;
				s_confirm.text = fmt::format("Clear every button of player {}?", player + 1);
				s_confirm.confirmLabel = "Clear";
				s_confirm.onConfirm = [player] {
					if (auto c = InputManager::instance().get_controller(player))
					{
						c->clear_mappings();
						InputManager::instance().save(player);
					}
				};
			});
		}

		void BuildDevice(std::vector<Row>& rows, size_t player, const std::string& uuid)
		{
			auto c = InputManager::instance().get_controller(player);
			if (!c)
				return;
			std::shared_ptr<ControllerBase> dev;
			for (const auto& d : c->get_controllers())
				if (d->uuid() == uuid)
					dev = d;
			if (!dev)
			{
				AddInfo(rows, "device.gone", "This device is no longer there", "");
				return;
			}
			AddHeading(rows, dev->display_name());
			auto settingRow = [&](const char* id, const char* label, float ControllerBase::AxisSetting::*field, int which) {
				const auto st = dev->get_settings();
				const ControllerBase::AxisSetting& axis = which == 0 ? st.axis : (which == 1 ? st.rotation : st.trigger);
				Row r;
				r.type = Row::Type::Slider;
				r.id = fmt::format("device.{}.{}", uuid, id);
				r.label = label;
				r.value = fmt::format("{}%", (int)std::lround(axis.*field * 100.0f));
				r.help = "From 0% to 100% in steps of 5%.";
				r.adjust = [dev, field, which, player](int dir) {
					auto s = dev->get_settings();
					ControllerBase::AxisSetting& a = which == 0 ? s.axis : (which == 1 ? s.rotation : s.trigger);
					a.*field = std::clamp(a.*field + dir * 0.05f, 0.0f, 1.0f);
					dev->set_settings(s);
					InputManager::instance().save(player);
				};
				rows.push_back(std::move(r));
			};
			settingRow("axis.deadzone", "Left stick dead zone", &ControllerBase::AxisSetting::deadzone, 0);
			settingRow("axis.range", "Left stick range", &ControllerBase::AxisSetting::range, 0);
			settingRow("rotation.deadzone", "Right stick dead zone", &ControllerBase::AxisSetting::deadzone, 1);
			settingRow("rotation.range", "Right stick range", &ControllerBase::AxisSetting::range, 1);
			settingRow("trigger.deadzone", "Trigger dead zone", &ControllerBase::AxisSetting::deadzone, 2);
			settingRow("trigger.range", "Trigger range", &ControllerBase::AxisSetting::range, 2);
			if (dev->has_rumble())
			{
				const auto st = dev->get_settings();
				Row r;
				r.type = Row::Type::Slider;
				r.id = fmt::format("device.{}.rumble", uuid);
				r.label = "Rumble";
				r.value = fmt::format("{}%", (int)std::lround(st.rumble * 100.0f));
				r.help = "Rumble strength. 0% turns it off.";
				r.adjust = [dev, player](int dir) {
					auto s = dev->get_settings();
					s.rumble = std::clamp(s.rumble + dir * 0.05f, 0.0f, 1.0f);
					dev->set_settings(s);
					InputManager::instance().save(player);
				};
				rows.push_back(std::move(r));
			}
			if (dev->has_motion())
				rows.push_back(MakeToggle(fmt::format("device.{}.motion", uuid), "Use motion", "Uses this device's motion sensor for the controller's motion.", dev->get_settings().motion, [dev, player](bool v) {
					dev->set_use_motion(v);
					InputManager::instance().save(player);
				}));
			AddAction(rows, fmt::format("device.{}.remove", uuid), "Remove this device", "Stops this player using the device. Its mappings go with it.", [dev, player] {
				if (auto c = InputManager::instance().get_controller(player))
				{
					c->remove_controller(dev);
					InputManager::instance().save(player);
					if (!s_pageStack.empty())
						s_pageStack.pop_back();
					s_row = 0;
				}
			});
		}

		void BuildAddDevice(std::vector<Row>& rows, size_t player)
		{
			AddHeading(rows, "Devices found");
			if (s_deviceCache.empty())
				AddInfo(rows, "adddevice.none", "No devices found", "", "Connect a controller and open this page again.");
			for (const auto& dev : s_deviceCache)
			{
				auto device = dev;
				AddAction(rows, fmt::format("adddevice.{}", dev->uuid()), fmt::format("{} ({})", dev->display_name(), dev->api_name()), "Adds this device to the player and maps its buttons the usual way.", [device, player] {
					auto& im = InputManager::instance();
					auto c = im.get_controller(player);
					if (!c)
						return;
					device->connect();
					c->add_controller(device);
					if (c->get_mapping_name(1).empty())
						c->set_default_mapping(device);
					im.save(player);
					ShowMessage("Added " + device->display_name());
					if (!s_pageStack.empty())
						s_pageStack.pop_back();
				});
			}
		}

		void RefreshDeviceCache()
		{
			s_deviceCache.clear();
			for (const auto& providers : InputManager::instance().get_api_providers())
				for (const auto& provider : providers)
				{
					try
					{
						for (const auto& d : provider->get_controllers())
							s_deviceCache.push_back(d);
					}
					catch (const std::exception&)
					{
					}
				}
		}

		// ---- Wii U -----------------------------------------------------------------------------------
		void BuildWiiU(std::vector<Row>& rows)
		{
			AddHeading(rows, "Accounts");
			AddSubpage(rows, "page:accounts", "Accounts", "Choose the account games use, and its online service.",
				boost::nowide::narrow(std::wstring(Account::GetAccount(GetConfig().account.m_persistent_id.GetValue()).GetMiiName())));
			AddSettingsOfGroup(rows, "Wii U", "Console");
			AddInfo(rows, "wiiu.region", "Console region", "Follows each game", "Espresso uses the region of the game that is running, so there is no region to set.");
			AddHeading(rows, "Storage");
			AddSettingsOfGroup(rows, "Wii U", "Storage", false);
			AddInfo(rows, "wiiu.mlc_now", "Storage in use", _pathToUtf8(ActiveSettings::GetMlcPath()));
			AddSubpage(rows, "page:gamepaths", "Game folders", "The folders Espresso's own game list looks in. Arcadia keeps its own list.", fmt::format("{}", GetConfig().game_paths.size()));
			AddHeading(rows, "Keys");
			AddSubpage(rows, "page:keys", "Your console keys", "Which of your own keys Espresso has. Values are never shown.");
			AddSettingsOfGroup(rows, "Wii U", "Online");
		}

		void BuildAccounts(std::vector<Row>& rows)
		{
			auto& cfg = GetConfig();
			const uint32 active = cfg.account.m_persistent_id.GetValue();
			AddHeading(rows, "Accounts");
			for (const auto& acc : Account::GetAccounts())
			{
				const uint32 pid = acc.GetPersistentId();
				const std::string name = boost::nowide::narrow(std::wstring(acc.GetMiiName()));
				Row r = MakeToggle(fmt::format("account.{:x}", pid), fmt::format("{} ({:x})", name, pid), "Makes this the account games use.", pid == active, [pid](bool) {
					GetConfig().account.m_persistent_id = pid;
					wxTheApp->CallAfter([] { GetConfigHandle().Save(); });
				}, "Next game");
				r.value = pid == active ? "In use" : "";
				rows.push_back(std::move(r));
				const std::vector<std::string> labels = {"Offline", "Nintendo", "Pretendo", "Custom server"};
				const int cur = (int)cfg.GetAccountNetworkService(pid);
				rows.push_back(MakeChoice(fmt::format("account.{:x}.service", pid), "Online service", "The online service this account uses. Online play needs your own otp.bin and seeprom.bin.", labels, cur, [pid](int i) {
					GetConfig().SetAccountSelectedService(pid, (NetworkService)i);
					wxTheApp->CallAfter([] { GetConfigHandle().Save(); });
				}, "Next game"));
			}
			AddInfo(rows, "account.create", "New accounts", "Standalone window", "Accounts are created and renamed in Espresso's standalone settings window, under Account.");
		}

		void BuildGamePaths(std::vector<Row>& rows)
		{
			auto& paths = GetConfig().game_paths;
			AddHeading(rows, "Game folders");
			for (size_t i = 0; i < paths.size(); i++)
			{
				const std::string p = paths[i];
				AddAction(rows, fmt::format("gamepath.{}", i), p, "A removes this folder from Espresso's game list.", [p] {
					s_confirm = {};
					s_confirm.shown = true;
					s_confirm.text = "Remove " + p + " from the game list?";
					s_confirm.confirmLabel = "Remove";
					s_confirm.onConfirm = [p] {
						auto& v = GetConfig().game_paths;
						v.erase(std::remove(v.begin(), v.end(), p), v.end());
						wxTheApp->CallAfter([] { GetConfigHandle().Save(); });
					};
				});
			}
			Row add;
			add.type = Row::Type::Text;
			add.id = "gamepath.add";
			add.label = "Add a folder";
			add.value = "(type a path)";
			add.help = "A, then type the folder's full path and press Enter.";
			add.getText = [] { return std::string(); };
			add.setText = [](const std::string& v) {
				if (v.empty())
					return;
				GetConfig().game_paths.push_back(v);
				wxTheApp->CallAfter([] { GetConfigHandle().Save(); });
			};
			rows.push_back(std::move(add));
		}

		void BuildKeys(std::vector<Row>& rows)
		{
			AddHeading(rows, "Your console keys");
			AddInfo(rows, "keys.file", "Key file", PlayerKeys::FilePathUtf8(), "Add your own keys there as name = value, one per line. Values are never shown or logged.");
			for (const auto& st : PlayerKeys::Status())
				AddInfo(rows, std::string("keys.") + std::string(st.info->name), std::string(st.info->title), st.present ? "Present" : "Missing", std::string(st.info->usedFor));
			std::error_code ec;
			AddInfo(rows, "keys.otp", "otp.bin", fs::exists(ActiveSettings::GetUserDataPath("otp.bin"), ec) ? "Present" : "Missing", "Your console's own otp.bin, for online play.");
			AddInfo(rows, "keys.seeprom", "seeprom.bin", fs::exists(ActiveSettings::GetUserDataPath("seeprom.bin"), ec) ? "Present" : "Missing", "Your console's own seeprom.bin, for online play.");
			AddInfo(rows, "keys.disc", "Disc keys (keys.txt)", fs::exists(ActiveSettings::GetUserDataPath("keys.txt"), ec) ? "File present" : "Missing", "Your own disc keys for encrypted disc images (.wud and .wux). Decrypted games need none.");
			AddAction(rows, "keys.reload", "Read the keys again", "Reads console_keys.txt again after you add a key.", [] {
				PlayerKeys::Reload();
				ShowMessage("Keys read again");
			});
		}

		// ---- page assembly ---------------------------------------------------------------------------
		std::string CurrentPageId()
		{
			return s_pageStack.empty() ? std::string("tab:") + kTabs[s_tab] : s_pageStack.back().id;
		}

		std::vector<Row> BuildRows()
		{
			std::vector<Row> rows;
			const std::string page = CurrentPageId();
			if (page == "tab:General") BuildGeneral(rows);
			else if (page == "tab:Video") BuildVideo(rows);
			else if (page == "tab:Audio") BuildAudio(rows);
			else if (page == "tab:Controllers") BuildControllers(rows);
			else if (page == "tab:Wii U") BuildWiiU(rows);
			else if (page == "page:saves") BuildSaves(rows);
			else if (page == "page:this_game") BuildThisGame(rows);
			else if (page == "page:hotkeys") BuildHotkeys(rows);
			else if (page == "page:logtypes") BuildLogTypes(rows);
			else if (page == "page:graphicpacks") BuildGraphicPacks(rows);
			else if (page == "page:accounts") BuildAccounts(rows);
			else if (page == "page:gamepaths") BuildGamePaths(rows);
			else if (page == "page:keys") BuildKeys(rows);
			else if (page.rfind("page:player", 0) == 0) BuildPlayer(rows, (size_t)std::stoul(page.substr(11)));
			else if (page.rfind("page:adddevice", 0) == 0) BuildAddDevice(rows, (size_t)std::stoul(page.substr(14)));
			else if (page.rfind("page:device", 0) == 0)
			{
				const auto rest = page.substr(11);
				const auto colon = rest.find(':');
				BuildDevice(rows, (size_t)std::stoul(rest.substr(0, colon)), rest.substr(colon + 1));
			}
			return rows;
		}

		bool Selectable(const Row& r)
		{
			return r.type != Row::Type::Heading;
		}

		int ClampToSelectable(const std::vector<Row>& rows, int index, int dir)
		{
			if (rows.empty())
				return 0;
			index = std::clamp(index, 0, (int)rows.size() - 1);
			int i = index;
			while (i >= 0 && i < (int)rows.size() && !Selectable(rows[i]))
				i += dir;
			if (i < 0 || i >= (int)rows.size())
			{
				i = index;
				while (i >= 0 && i < (int)rows.size() && !Selectable(rows[i]))
					i -= dir;
			}
			return std::clamp(i, 0, (int)rows.size() - 1);
		}

		void SwitchTab(int tab)
		{
			s_rowByPage[CurrentPageId()] = s_row;
			s_pageStack.clear();
			s_tab = (tab + kTabCount) % kTabCount;
			s_row = s_rowByPage.count(CurrentPageId()) ? s_rowByPage[CurrentPageId()] : 0;
		}

		void BackOut()
		{
			if (!s_pageStack.empty())
			{
				s_rowByPage[CurrentPageId()] = s_row;
				s_pageStack.pop_back();
				s_row = s_rowByPage.count(CurrentPageId()) ? s_rowByPage[CurrentPageId()] : 0;
				return;
			}
			// from Settings back to the Settings row
			s_rowByPage[CurrentPageId()] = s_row;
			s_focus = Focus::Root;
			s_rootIndex = 3;
		}

		void OpenPage(const std::string& id)
		{
			if (id.rfind("page:adddevice", 0) == 0)
				RefreshDeviceCache();
		}

		// ---- binding capture -------------------------------------------------------------------------
		void UpdateCapture()
		{
			if (!s_capture.active)
				return;
			auto c = InputManager::instance().get_controller(s_capture.player);
			if (!c || c->get_controllers().empty())
			{
				s_capture.active = false;
				ShowMessage("The device went away; the button keeps its old mapping.");
				return;
			}
			// the emulated Guide (Home) button and Escape stay reserved for the menu
			const bool guide = (ReadControllers(false) & kGuide) != 0;
			bool anyHeld = guide;
			c->controllers_update_states();
			for (const auto& dev : c->get_controllers())
			{
				const auto& state = dev->get_state();
				auto buttons = state.buttons.GetButtonList();
				if (dev->api() == InputAPI::Keyboard)
				{
					// Escape is never bound
					buttons.erase(std::remove(buttons.begin(), buttons.end(), (uint32)0x1B), buttons.end());
				}
				if (s_capture.waitingForRelease)
				{
					if (!buttons.empty())
						anyHeld = true;
					continue;
				}
				for (uint32 b : buttons)
				{
					auto& initial = s_capture.initialButtons[dev.get()];
					if (std::find(initial.begin(), initial.end(), b) != initial.end())
						continue;
					c->set_mapping(s_capture.mapping, dev, b);
					InputManager::instance().save(s_capture.player);
					ShowMessage(s_capture.label + ": " + dev->get_button_name(b));
					s_capture.active = false;
					return;
				}
			}
			if (s_capture.waitingForRelease)
			{
				if (!anyHeld || std::chrono::steady_clock::now() - s_capture.started > std::chrono::seconds(3))
				{
					s_capture.waitingForRelease = false;
					// anything still held (a resting trigger, for example) is not a press
					for (const auto& dev : c->get_controllers())
						s_capture.initialButtons[dev.get()] = dev->get_state().buttons.GetButtonList();
				}
				return;
			}
			if (guide && !s_capture.waitingForRelease)
			{
				s_capture.active = false;
				ShowMessage("Mapping cancelled");
			}
		}

		// ---- drawing ---------------------------------------------------------------------------------
		struct Metrics
		{
			float s = 1.0f; // design pixels to window pixels
			ImVec2 origin; // top-left of the 1600 x 960 reference area
			float W(float v) const { return v * s; }
			ImVec2 P(float x, float y) const { return ImVec2(origin.x + x * s, origin.y + y * s); }
		};

		ImFont* Font(float px)
		{
			ImFont* f = ImGui_GetFont(std::max(8.0f, std::round(px)));
			return f ? f : ImGui::GetFont();
		}

		void Text(ImDrawList* dl, float px, ImVec2 pos, ImU32 col, const std::string& text, float wrap = 0.0f)
		{
			ImFont* f = Font(px);
			dl->AddText(f, std::round(px), pos, col, text.c_str(), nullptr, wrap);
		}

		ImVec2 TextSize(float px, const std::string& text, float wrap = 0.0f)
		{
			ImFont* f = Font(px);
			return f->CalcTextSizeA(std::round(px), FLT_MAX, wrap, text.c_str());
		}

		bool MouseIn(ImVec2 a, ImVec2 b)
		{
			const ImVec2 m = ImGui::GetIO().MousePos;
			return m.x >= a.x && m.x < b.x && m.y >= a.y && m.y < b.y;
		}

		struct MouseEvents
		{
			bool clicked = false;
			float wheel = 0.0f;
		};

		MouseEvents ReadMouse()
		{
			MouseEvents e;
			const bool down = ImGui::GetIO().MouseDown[0];
			e.clicked = s_mouseWasDown && !down; // a click is a release, so a press can't confirm the next screen
			s_mouseWasDown = down;
			e.wheel = ImGui::GetIO().MouseWheel;
			return e;
		}

		void DrawRoot(ImDrawList* dl, const Metrics& m, const MouseEvents& mouse)
		{
			const ImVec2 a = m.P(81, 84), b = m.P(81 + 438, 84 + 792);
			dl->AddRectFilled(a, b, kPanel, m.W(26));
			dl->AddRect(a, b, kPanelBorder, m.W(26), 0, 1.0f);
			// artwork area: the import has no art, so the name and console are shown as text
			Text(dl, m.W(44), m.P(81 + 24, 84 + 120), kText, "Espresso");
			Text(dl, m.W(24), m.P(81 + 26, 84 + 180), kHeading, "Wii U");
			const bool arcadia = Arcadia::IsStartedByArcadia();
			const char* labels[] = {"Resume game", "Save state", "Load state", "Settings", arcadia ? "Return to library" : "Quit Espresso"};
			const bool enabled[] = {true, false, false, true, true};
			float y = 84 + 351;
			for (int i = 0; i < 5; i++)
			{
				if (i == 4)
				{
					dl->AddLine(m.P(81 + 24, y + 2), m.P(81 + 438 - 24, y + 2), kSeparator, 1.0f);
					y += 6;
				}
				const ImVec2 ra = m.P(81 + 24, y), rb = m.P(81 + 438 - 24, y + 70);
				const bool selected = s_rootIndex == i;
				const bool parent = i == 3 && s_settingsShown;
				if (selected || parent)
				{
					dl->AddRectFilled(ra, rb, kFocusFill, m.W(15));
					if (selected && s_focus == Focus::Root)
						dl->AddRect(ra, rb, kFocus, m.W(15), 0, std::max(1.0f, m.W(2)));
				}
				Text(dl, m.W(24), ImVec2(ra.x + m.W(20), ra.y + m.W(20)), enabled[i] ? kText : kTextDisabled, labels[i]);
				if (i == 3)
					Text(dl, m.W(24), ImVec2(rb.x - m.W(30), ra.y + m.W(20)), kTextDim, ">");
				if (mouse.clicked && MouseIn(ra, rb) && !s_confirm.shown)
				{
					s_rootIndex = i;
					s_focus = Focus::Root;
					s_input.pressed |= kAccept;
				}
				y += 74;
			}
			// the reason Save and Load state are unavailable
			if (s_rootIndex == 1 || s_rootIndex == 2)
				Text(dl, m.W(19), m.P(81 + 24, 84 + 792 - 70), kTextDim, "Espresso has no save states yet.", m.W(390));
		}

		void DrawSwitch(ImDrawList* dl, const Metrics& m, ImVec2 rightCentre, bool on, bool enabled)
		{
			const float w = m.W(53), h = m.W(29);
			const ImVec2 a(rightCentre.x - w, rightCentre.y - h / 2), b(rightCentre.x, rightCentre.y + h / 2);
			dl->AddRectFilled(a, b, on && enabled ? kFocus : kSwitchOff, h / 2);
			const float r = h / 2 - m.W(4);
			const float cx = on ? b.x - h / 2 : a.x + h / 2;
			dl->AddCircleFilled(ImVec2(cx, rightCentre.y), r, on && enabled ? IM_COL32(30, 30, 32, 255) : kText);
		}

		void DrawSettings(ImDrawList* dl, const Metrics& m, std::vector<Row>& rows, const MouseEvents& mouse)
		{
			const float px = 553, py = 84, pw = 966, ph = 792;
			const ImVec2 a = m.P(px, py), b = m.P(px + pw, py + ph);
			dl->AddRectFilled(a, b, kPanel, m.W(26));
			dl->AddRect(a, b, kPanelBorder, m.W(26), 0, 1.0f);
			// header
			std::string title = "Settings";
			if (!s_pageStack.empty())
				title += "  /  " + s_pageStack.back().title;
			Text(dl, m.W(40), m.P(px + 38, py + 36), kText, title);
			dl->AddRectFilled(m.P(px + 38, py + 104), m.P(px + 158, py + 107), kHeading);
			// pointer-only close button
			const ImVec2 ca = m.P(px + pw - 38 - 45, py + 36), cb = m.P(px + pw - 38, py + 81);
			dl->AddText(Font(m.W(28)), std::round(m.W(28)), ImVec2(ca.x + m.W(12), ca.y + m.W(6)), MouseIn(ca, cb) ? kText : kTextDim, "x");
			if (mouse.clicked && MouseIn(ca, cb))
			{
				CloseMenu();
				return;
			}
			// tabs
			float tx = px + 38;
			for (int i = 0; i < kTabCount; i++)
			{
				const ImVec2 sz = TextSize(m.W(20), kTabs[i]);
				const ImVec2 ta = m.P(tx, py + 120), tb = ImVec2(ta.x + sz.x + m.W(24), m.P(0, py + 194).y);
				Text(dl, m.W(20), ImVec2(ta.x + m.W(12), ta.y + m.W(24)), i == s_tab ? kText : kTextDim, kTabs[i]);
				if (i == s_tab)
					dl->AddRectFilled(ImVec2(ta.x, tb.y - m.W(3)), ImVec2(tb.x, tb.y), kFocus);
				if (mouse.clicked && MouseIn(ta, tb))
				{
					SwitchTab(i);
					s_focus = Focus::Settings;
				}
				tx += (sz.x / m.s) + 24 + 8;
			}
			dl->AddLine(m.P(px, py + 194), m.P(px + pw, py + 194), kSeparator, 1.0f);
			// body
			const float bodyTop = py + 194 + 16, bodyBottom = py + ph - 76 - 8;
			const ImVec2 ba = m.P(px + 38, bodyTop), bb = m.P(px + pw - 38, bodyBottom);
			float& scroll = s_scrollByPage[CurrentPageId()];
			// keep the focused row in view
			float y = 0;
			float focusTop = 0, focusBottom = 0, total = 0;
			std::vector<float> rowY(rows.size());
			for (size_t i = 0; i < rows.size(); i++)
			{
				const float hgt = rows[i].type == Row::Type::Heading ? 44.0f : 65.0f;
				rowY[i] = y;
				if ((int)i == s_row)
				{
					focusTop = y;
					focusBottom = y + hgt;
				}
				y += hgt + (rows[i].type == Row::Type::Heading ? 0 : 2);
			}
			total = y;
			const float viewH = bodyBottom - bodyTop;
			if (s_focus == Focus::Settings)
			{
				if (focusTop < scroll)
					scroll = focusTop;
				if (focusBottom > scroll + viewH)
					scroll = focusBottom - viewH;
			}
			if (MouseIn(ba, bb) && mouse.wheel != 0.0f)
				scroll -= mouse.wheel * 65.0f;
			scroll = std::clamp(scroll, 0.0f, std::max(0.0f, total - viewH));
			dl->PushClipRect(ba, bb, true);
			for (size_t i = 0; i < rows.size(); i++)
			{
				const Row& r = rows[i];
				const float top = bodyTop + rowY[i] - scroll;
				if (top > bodyBottom || top + 65 < bodyTop)
					continue;
				if (r.type == Row::Type::Heading)
				{
					std::string upper = r.label;
					for (auto& ch : upper)
						ch = (char)toupper((unsigned char)ch);
					Text(dl, m.W(16), m.P(px + 38 + 4, top + 18), kHeading, upper);
					continue;
				}
				const ImVec2 ra = m.P(px + 38, top), rb = m.P(px + pw - 38, top + 65);
				dl->AddRectFilled(ra, rb, kGroupBox, m.W(10));
				const bool focused = (int)i == s_row && s_focus == Focus::Settings;
				if (focused)
				{
					dl->AddRectFilled(ra, rb, kFocusFill, m.W(10));
					dl->AddRect(ra, rb, kFocus, m.W(10), 0, std::max(1.0f, m.W(2)));
				}
				const ImU32 labelCol = r.enabled ? kText : kTextDisabled;
				std::string label = r.label;
				Text(dl, m.W(22), ImVec2(ra.x + m.W(18), ra.y + m.W(10)), labelCol, label, (rb.x - ra.x) * 0.55f);
				if (!r.note.empty())
					Text(dl, m.W(16), ImVec2(ra.x + m.W(18), ra.y + m.W(40)), kTextDim, r.note);
				// value on the right
				const ImVec2 right(rb.x - m.W(18), (ra.y + rb.y) / 2);
				if (r.type == Row::Type::Toggle)
				{
					DrawSwitch(dl, m, right, r.on, r.enabled);
					Text(dl, m.W(20), ImVec2(right.x - m.W(53) - m.W(14) - TextSize(m.W(20), r.value).x, right.y - m.W(12)), kTextDim, r.value);
				}
				else
				{
					std::string value = r.value;
					if (s_textEdit.active && s_textEdit.rowId == r.id)
						value = s_textEdit.buffer + "_";
					if (r.type == Row::Type::Choice || r.type == Row::Type::Slider)
						value = "<  " + value + "  >";
					if (r.type == Row::Type::Subpage)
						value = value.empty() ? ">" : value + "  >";
					const float maxW = (rb.x - ra.x) * 0.42f;
					ImVec2 sz = TextSize(m.W(20), value);
					while (sz.x > maxW && value.size() > 4)
					{
						value = value.substr(0, value.size() - 4) + "...";
						sz = TextSize(m.W(20), value);
					}
					Text(dl, m.W(20), ImVec2(right.x - sz.x, right.y - m.W(12)), r.enabled ? kTextDim : kTextDisabled, value);
				}
				if (mouse.clicked && MouseIn(ra, rb) && MouseIn(ba, bb) && !s_confirm.shown)
				{
					s_focus = Focus::Settings;
					s_row = (int)i;
					// a click on the value's arrows changes it; elsewhere it activates
					if ((r.type == Row::Type::Choice || r.type == Row::Type::Slider) && r.adjust && r.enabled)
					{
						const float mx = ImGui::GetIO().MousePos.x;
						r.adjust(mx > right.x - m.W(40) ? +1 : -1);
					}
					else
						s_input.pressed |= kAccept;
				}
			}
			dl->PopClipRect();
			// footer: help for the focused row, then the hints
			const float fy = py + ph - 76;
			dl->AddLine(m.P(px, fy), m.P(px + pw, fy), kSeparator, 1.0f);
			std::string help;
			if (s_capture.active)
				help = "Press the control for " + s_capture.label + ". Guide or Escape cancels.";
			else if (s_textEdit.active)
				help = "Type, then press Enter to keep it or Escape to cancel.";
			else if (std::lock_guard lock(s_messageMutex); !s_message.empty() && std::chrono::steady_clock::now() - s_messageTime < std::chrono::seconds(4))
				help = s_message;
			else if (s_focus == Focus::Settings && s_row >= 0 && s_row < (int)rows.size())
				help = rows[s_row].enabled ? rows[s_row].help : rows[s_row].disabledReason;
			Text(dl, m.W(17), m.P(px + 38, fy + 8), kTextDim, help, m.W(pw - 76));
			Text(dl, m.W(19), m.P(px + 38, fy + 44), kTextDim, "LB / RB  Tabs");
			const std::string hints = "D-pad  Navigate     A  Select     B  Back";
			Text(dl, m.W(19), ImVec2(m.P(px + pw - 38, 0).x - TextSize(m.W(19), hints).x, m.P(0, fy + 44).y), kTextDim, hints);
		}

		void DrawConfirm(ImDrawList* dl, const Metrics& m, const MouseEvents& mouse)
		{
			const ImVec2 a = m.P(500, 360), b = m.P(1100, 600);
			dl->AddRectFilled(m.P(0, 0), m.P(1600, 960), IM_COL32(0, 0, 0, 120));
			dl->AddRectFilled(a, b, kPanel, m.W(20));
			dl->AddRect(a, b, kPanelBorder, m.W(20), 0, 1.0f);
			Text(dl, m.W(24), m.P(540, 400), kText, s_confirm.text, m.W(520));
			const char* labels[] = {"Cancel", s_confirm.confirmLabel.c_str()};
			for (int i = 0; i < 2; i++)
			{
				const ImVec2 ra = m.P(540 + i * 270, 510), rb = m.P(540 + i * 270 + 250, 570);
				dl->AddRectFilled(ra, rb, kGroupBox, m.W(12));
				if (s_confirm.choice == i)
					dl->AddRect(ra, rb, kFocus, m.W(12), 0, std::max(1.0f, m.W(2)));
				Text(dl, m.W(22), ImVec2(ra.x + m.W(20), ra.y + m.W(16)), kText, labels[i]);
				if (mouse.clicked && MouseIn(ra, rb))
				{
					s_confirm.choice = i;
					s_input.pressed |= kAccept;
				}
			}
		}

		// ---- update ----------------------------------------------------------------------------------
		void HandleRootInput()
		{
			const uint32 p = s_input.pressed;
			if (p & kUp)
				s_rootIndex = std::max(0, s_rootIndex - 1);
			if (p & kDown)
				s_rootIndex = std::min(4, s_rootIndex + 1);
			if (p & (kBack | kGuide))
			{
				CloseMenu();
				return;
			}
			if (p & kAccept || ((p & kRight) && s_rootIndex == 3))
			{
				switch (s_rootIndex)
				{
				case 0:
					CloseMenu();
					break;
				case 1:
				case 2:
					ShowMessage("Espresso has no save states yet.");
					break;
				case 3:
					s_settingsShown = true;
					s_focus = Focus::Settings;
					s_row = s_rowByPage.count(CurrentPageId()) ? s_rowByPage[CurrentPageId()] : 0;
					break;
				case 4:
					ReturnToLibrary();
					break;
				}
			}
		}

		void HandleSettingsInput(std::vector<Row>& rows)
		{
			const uint32 p = s_input.pressed;
			if (p & (kBack | kGuide))
			{
				BackOut();
				return;
			}
			if (p & kTabPrev)
				SwitchTab(s_tab - 1);
			if (p & kTabNext)
				SwitchTab(s_tab + 1);
			if (p & (kTabPrev | kTabNext))
				return;
			if (rows.empty())
				return;
			if (p & kUp)
				s_row = ClampToSelectable(rows, s_row - 1, -1);
			if (p & kDown)
				s_row = ClampToSelectable(rows, s_row + 1, +1);
			s_row = ClampToSelectable(rows, s_row, +1);
			Row& r = rows[s_row];
			if (!r.enabled)
				return;
			if ((p & kLeft) && r.adjust)
				r.adjust(-1);
			if ((p & kRight) && r.adjust)
				r.adjust(+1);
			if ((p & kRight) && r.type == Row::Type::Subpage && r.activate)
			{
				r.activate();
				OpenPage(r.id);
				return;
			}
			if (p & kAccept)
			{
				if (r.type == Row::Type::Text)
				{
					s_textEdit = {};
					s_textEdit.active = true;
					s_textEdit.rowId = r.id;
					s_textEdit.buffer = r.getText ? r.getText() : std::string();
					s_textEdit.commit = r.setText;
					std::lock_guard lock(s_charMutex);
					s_pendingChars.clear();
					return;
				}
				if (r.activate)
				{
					r.activate();
					if (r.type == Row::Type::Subpage)
						OpenPage(r.id);
				}
			}
		}

		void HandleTextEdit()
		{
			std::vector<uint32> chars;
			{
				std::lock_guard lock(s_charMutex);
				chars.swap(s_pendingChars);
			}
			for (uint32 ch : chars)
			{
				if (ch == 13)
				{
					if (s_textEdit.commit)
						s_textEdit.commit(s_textEdit.buffer);
					s_textEdit = {};
					return;
				}
				if (ch == 8)
				{
					// remove one UTF-8 character
					while (!s_textEdit.buffer.empty() && ((unsigned char)s_textEdit.buffer.back() & 0xC0) == 0x80)
						s_textEdit.buffer.pop_back();
					if (!s_textEdit.buffer.empty())
						s_textEdit.buffer.pop_back();
					continue;
				}
				if (ch < 32)
					continue;
				std::string utf8;
				if (ch < 0x80) utf8 += (char)ch;
				else if (ch < 0x800) { utf8 += (char)(0xC0 | (ch >> 6)); utf8 += (char)(0x80 | (ch & 0x3F)); }
				else if (ch < 0x10000) { utf8 += (char)(0xE0 | (ch >> 12)); utf8 += (char)(0x80 | ((ch >> 6) & 0x3F)); utf8 += (char)(0x80 | (ch & 0x3F)); }
				else { utf8 += (char)(0xF0 | (ch >> 18)); utf8 += (char)(0x80 | ((ch >> 12) & 0x3F)); utf8 += (char)(0x80 | ((ch >> 6) & 0x3F)); utf8 += (char)(0x80 | (ch & 0x3F)); }
				if (s_textEdit.buffer.size() < 1024)
					s_textEdit.buffer += utf8;
			}
			if (s_input.pressed & (kBack | kGuide))
				s_textEdit = {};
		}

		void UpdateAndDraw()
		{
			ImGuiIO& io = ImGui::GetIO();
			const float W = io.DisplaySize.x, H = io.DisplaySize.y;
			if (W <= 0 || H <= 0)
				return;
			Metrics m;
			m.s = std::min(W / 1600.0f, H / 960.0f);
			m.origin = ImVec2((W - 1600.0f * m.s) / 2, (H - 960.0f * m.s) / 2);
			// when the two panels would be too small, the reference layout is shown at a readable size around the active panel
			const bool compact = m.s < 0.6f;
			if (compact)
			{
				m.s = std::min(W / 1000.0f, H / 960.0f);
				const float shift = s_settingsShown ? 553.0f : 81.0f;
				const float width = s_settingsShown ? 966.0f : 438.0f;
				m.origin = ImVec2((W - width * m.s) / 2 - shift * m.s, (H - 960.0f * m.s) / 2);
			}

			ImGui::SetNextWindowPos(ImVec2(0, 0));
			ImGui::SetNextWindowSize(io.DisplaySize);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
			const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
				ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
			if (ImGui::Begin("##EspressoGameMenu", nullptr, flags))
			{
				ImDrawList* dl = ImGui::GetWindowDrawList();
				dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, kBackdrop);
				const MouseEvents mouse = ReadMouse();

				std::vector<Row> rows;
				if (s_settingsShown)
					rows = BuildRows();
				if (!compact || !s_settingsShown)
					DrawRoot(dl, m, s_confirm.shown ? MouseEvents{} : mouse);
				if (s_settingsShown && s_open)
					DrawSettings(dl, m, rows, s_confirm.shown ? MouseEvents{} : mouse);
				if (s_confirm.shown)
					DrawConfirm(dl, m, mouse);

				// input, after drawing so mouse clicks found above count this frame
				if (s_confirm.shown)
				{
					const uint32 p = s_input.pressed;
					if (p & (kLeft | kUp)) s_confirm.choice = 0;
					if (p & (kRight | kDown)) s_confirm.choice = 1;
					if (p & (kBack | kGuide))
						s_confirm = {};
					else if (p & kAccept)
					{
						auto fn = s_confirm.choice == 1 ? s_confirm.onConfirm : nullptr;
						s_confirm = {};
						if (fn)
							fn();
					}
				}
				else if (s_capture.active)
				{
					if (s_input.pressed & kBack) // Escape
					{
						s_capture.active = false;
						ShowMessage("Mapping cancelled");
					}
					else
						UpdateCapture();
				}
				else if (s_textEdit.active)
					HandleTextEdit();
				else if (s_focus == Focus::Root)
					HandleRootInput();
				else
					HandleSettingsInput(rows);
			}
			ImGui::End();
			ImGui::PopStyleVar(2);
		}
	} // namespace

	// ---- public ---------------------------------------------------------------------------------------
	void Render(bool padView)
	{
		if (padView)
			return; // the menu lives in the main game window
		if (!CafeSystem::IsTitleRunning())
			return;

		// a held input from the menu never reaches the game: the hold stays on until everything is released
		if (s_waitForNeutralAfterClose && !s_open)
		{
			const uint32 held = ReadControllers(false) | ReadKeyboard();
			const bool mouseDown = ImGui::GetIO().MouseDown[0];
			if (held == 0 && !mouseDown)
			{
				s_waitForNeutralAfterClose = false;
				g_blockGameInput = false;
			}
		}

		if (!s_open)
		{
			const bool canOpen = !s_waitForNeutralAfterClose;
			// Arcadia's TV pause (a Helios disconnect) opens the menu; it never toggles it
			const bool tvPause = arcadia_tv::take_pause(canOpen);
			static bool s_guideWasDown = false;
			const bool guideDown = (ReadControllers(false) & kGuide) != 0;
			const bool guide = guideDown && !s_guideWasDown;
			s_guideWasDown = guideDown;
			const bool escape = s_escapeRequest.exchange(false);
			if (canOpen && (guide || tvPause || escape))
				OpenMenu();
			if (!s_open)
				return;
		}
		else
		{
			arcadia_tv::take_pause(true); // repeat requests are drained while open
		}

		PollInput(!s_textEdit.active);
		UpdateAndDraw();
	}

	void OnEscapePressed()
	{
		s_escapeRequest = true;
	}

	bool OnCharInput(uint32 ch)
	{
		if (!s_open || !s_textEdit.active)
			return false;
		std::lock_guard lock(s_charMutex);
		s_pendingChars.push_back(ch);
		return true;
	}

	bool IsOpen()
	{
		return s_open;
	}
} // namespace GameMenu
