#include "input.h"

#include "settings.h"
#include "swords.h"
#include "tdm.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <set>
#include <sstream>

namespace Input
{
	namespace
	{
		using Settings::Technique;
		using Clock = std::chrono::steady_clock;

		// SummonSwords.esp: flag abilities. While one is on the player, the next Mirage sword is a trick sword
		// (swords.cpp; the sword spell's conditions turn its damage off and the trick's stagger on)
		namespace ID
		{
			constexpr RE::FormID TrickUp = 0x840;
			constexpr RE::FormID TrickGrab = 0x847;
		}

		enum Dir : std::uint32_t
		{
			kForward,
			kBack,
			kLeft,
			kRight,
			kDirs
		};
		constexpr std::array<const char*, kDirs> kDirNames{ "Forward", "Back", "Left", "Right" };

		struct Abilities
		{
			RE::SpellItem* technique[Settings::kTechniques]{};  // only the trick entries are set (their flag abilities)
		} g_spells;

		// --- state (main thread: input sink) ---
		std::set<std::uint32_t> g_heldCodes;   // SKSE key codes
		std::set<std::string>   g_heldEvents;  // user events of held buttons ("Sprint", "Forward", ...)
		bool                    g_stick[kDirs]{};
		bool                    g_dirHeld[kDirs]{};
		struct Step
		{
			Dir               dir;
			Clock::time_point time;
		};
		std::deque<Step> g_history;  // direction presses, oldest first

		bool                        g_fireHeld = false;
		struct HeldFlag
		{
			RE::SpellItem*           spell;
			std::vector<std::string> modifiers;  // flag stays while all of these are held
		};
		std::vector<HeldFlag> g_flags;

		// key capture for the menu (set from the menu's thread)
		std::atomic<bool> g_capturing{ false };
		std::atomic<int>  g_captured{ -1 };

		// --- key codes (SKSE scheme: keyboard DX scan code, mouse 256+, gamepad 266+) ---
		std::uint32_t GamepadCode(std::uint32_t a_mask)
		{
			switch (a_mask) {
			case 0x0001: return 266;  // D-pad up
			case 0x0002: return 267;
			case 0x0004: return 268;
			case 0x0008: return 269;
			case 0x0010: return 270;  // Start
			case 0x0020: return 271;  // Back
			case 0x0040: return 272;  // LS
			case 0x0080: return 273;  // RS
			case 0x0100: return 274;  // LB
			case 0x0200: return 275;  // RB
			case 0x1000: return 276;  // A
			case 0x2000: return 277;  // B
			case 0x4000: return 278;  // X
			case 0x8000: return 279;  // Y
			case 0x0009: return 280;  // LT
			case 0x000A: return 281;  // RT
			default: return 0;
			}
		}

		std::uint32_t CodeOf(const RE::ButtonEvent* a_event)
		{
			const auto id = a_event->GetIDCode();
			switch (a_event->GetDevice()) {
			case RE::INPUT_DEVICE::kKeyboard: return id;
			case RE::INPUT_DEVICE::kMouse: return id + 256;
			case RE::INPUT_DEVICE::kGamepad: return GamepadCode(id);
			default: return 0;
			}
		}

		std::optional<int> ParseCode(const std::string& a_s)
		{
			int  v = 0;
			auto [p, ec] = std::from_chars(a_s.data(), a_s.data() + a_s.size(), v);
			if (ec != std::errc{} || p != a_s.data() + a_s.size() || v <= 0) {
				return std::nullopt;
			}
			return v;
		}

		// names of the common codes, for the menu
		const char* KeyName(int a_code)
		{
			static const std::map<int, const char*> names{ { 1, "Esc" }, { 2, "1" }, { 3, "2" }, { 4, "3" }, { 5, "4" }, { 6, "5" }, { 7, "6" },
				{ 8, "7" }, { 9, "8" }, { 10, "9" }, { 11, "0" }, { 12, "-" }, { 13, "=" }, { 14, "Backspace" }, { 15, "Tab" }, { 16, "Q" },
				{ 17, "W" }, { 18, "E" }, { 19, "R" }, { 20, "T" }, { 21, "Y" }, { 22, "U" }, { 23, "I" }, { 24, "O" }, { 25, "P" }, { 26, "[" },
				{ 27, "]" }, { 28, "Enter" }, { 29, "L-Ctrl" }, { 30, "A" }, { 31, "S" }, { 32, "D" }, { 33, "F" }, { 34, "G" }, { 35, "H" },
				{ 36, "J" }, { 37, "K" }, { 38, "L" }, { 39, ";" }, { 40, "'" }, { 41, "`" }, { 42, "L-Shift" }, { 43, "\\" }, { 44, "Z" },
				{ 45, "X" }, { 46, "C" }, { 47, "V" }, { 48, "B" }, { 49, "N" }, { 50, "M" }, { 51, "," }, { 52, "." }, { 53, "/" },
				{ 54, "R-Shift" }, { 55, "Num *" }, { 56, "L-Alt" }, { 57, "Space" }, { 58, "Caps Lock" }, { 59, "F1" }, { 60, "F2" },
				{ 61, "F3" }, { 62, "F4" }, { 63, "F5" }, { 64, "F6" }, { 65, "F7" }, { 66, "F8" }, { 67, "F9" }, { 68, "F10" }, { 87, "F11" },
				{ 88, "F12" }, { 71, "Num 7" }, { 72, "Num 8" }, { 73, "Num 9" }, { 74, "Num -" }, { 75, "Num 4" }, { 76, "Num 5" },
				{ 77, "Num 6" }, { 78, "Num +" }, { 79, "Num 1" }, { 80, "Num 2" }, { 81, "Num 3" }, { 82, "Num 0" }, { 157, "R-Ctrl" },
				{ 184, "R-Alt" }, { 199, "Home" }, { 200, "Up" }, { 201, "PgUp" }, { 203, "Left" }, { 205, "Right" }, { 207, "End" },
				{ 208, "Down" }, { 209, "PgDn" }, { 210, "Insert" }, { 211, "Delete" }, { 256, "Mouse 1" }, { 257, "Mouse 2" },
				{ 258, "Mouse 3" }, { 259, "Mouse 4" }, { 260, "Mouse 5" }, { 261, "Mouse 6" }, { 262, "Mouse 7" }, { 263, "Mouse 8" },
				{ 264, "Wheel up" }, { 265, "Wheel down" }, { 266, "Pad Up" }, { 267, "Pad Down" }, { 268, "Pad Left" }, { 269, "Pad Right" },
				{ 270, "Pad Start" }, { 271, "Pad Back" }, { 272, "Pad LS" }, { 273, "Pad RS" }, { 274, "Pad LB" }, { 275, "Pad RB" },
				{ 276, "Pad A" }, { 277, "Pad B" }, { 278, "Pad X" }, { 279, "Pad Y" }, { 280, "Pad LT" }, { 281, "Pad RT" } };
			const auto it = names.find(a_code);
			return it != names.end() ? it->second : nullptr;
		}

		// --- controls and directions ---
		const RE::BSFixedString* UserEventOf(std::string_view a_control)
		{
			auto* ue = RE::UserEvents::GetSingleton();
			if (!ue) {
				return nullptr;
			}
			if (a_control == "Forward") return &ue->forward;
			if (a_control == "Back") return &ue->back;
			if (a_control == "Left") return &ue->strafeLeft;
			if (a_control == "Right") return &ue->strafeRight;
			if (a_control == "Sprint") return &ue->sprint;
			if (a_control == "Activate") return &ue->activate;
			if (a_control == "Sneak") return &ue->sneak;
			if (a_control == "Jump") return &ue->jump;
			if (a_control == "Shout") return &ue->shout;
			if (a_control == "Block") return &ue->leftAttack;
			return nullptr;
		}

		std::optional<Dir> DirOf(std::string_view a_name)
		{
			for (std::uint32_t d = 0; d < kDirs; ++d) {
				if (a_name == kDirNames[d]) {
					return static_cast<Dir>(d);
				}
			}
			return std::nullopt;
		}

		// a modifier: "" (always), a direction, a control or a key code
		bool IsHeld(const std::string& a_input)
		{
			if (a_input.empty()) {
				return true;
			}
			if (const auto d = DirOf(a_input)) {
				return g_dirHeld[*d];
			}
			if (const auto* ue = UserEventOf(a_input)) {
				return g_heldEvents.contains(ue->c_str());
			}
			if (const auto code = ParseCode(a_input)) {
				return g_heldCodes.contains(static_cast<std::uint32_t>(*code));
			}
			return false;  // unknown name: never matches
		}

		// directions from keys or the left stick; each new press goes into the history
		void UpdateDirections()
		{
			auto* ue = RE::UserEvents::GetSingleton();
			if (!ue) {
				return;
			}
			const RE::BSFixedString* events[kDirs]{ &ue->forward, &ue->back, &ue->strafeLeft, &ue->strafeRight };
			const auto               now = Clock::now();
			for (std::uint32_t d = 0; d < kDirs; ++d) {
				const bool held = g_stick[d] || g_heldEvents.contains(events[d]->c_str());
				if (held && !g_dirHeld[d]) {
					g_history.push_back({ static_cast<Dir>(d), now });
					while (g_history.size() > 16) {
						g_history.pop_front();
					}
				}
				g_dirHeld[d] = held;
			}
		}

		// --- direction sequences ---
		std::vector<Dir> ParseMotion(const std::string& a_motion)
		{
			std::vector<Dir>  out;
			std::stringstream ss(a_motion);
			std::string       part;
			while (std::getline(ss, part, ',')) {
				part.erase(0, part.find_first_not_of(" \t"));
				part.erase(part.find_last_not_of(" \t") + 1);
				if (const auto d = DirOf(part)) {
					out.push_back(*d);
				} else if (!part.empty()) {
					return {};  // invalid -> treated as "no motion possible"
				}
			}
			return out;
		}

		// steps in order, each within the window of the next, the last one within the window of now
		bool MotionDone(const std::vector<Dir>& a_steps, float a_window, Clock::time_point a_now)
		{
			const auto window = std::chrono::duration<float>(a_window);
			auto       next = a_now;
			auto       j = static_cast<std::ptrdiff_t>(g_history.size()) - 1;
			for (auto k = static_cast<std::ptrdiff_t>(a_steps.size()) - 1; k >= 0; --k) {
				while (j >= 0 && g_history[j].dir != a_steps[k]) {
					--j;
				}
				if (j < 0 || next - g_history[j].time > window) {
					return false;
				}
				next = g_history[j].time;
				--j;
			}
			return true;
		}

		// --- triggering ---
		bool CanAct()
		{
			auto* ui = RE::UI::GetSingleton();
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!ui || !player || !player->Is3DLoaded() || ui->GameIsPaused() || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) {
				return false;
			}
			return true;
		}

		float Magicka()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			return static_cast<RE::ActorValueOwner*>(player)->GetActorValue(RE::ActorValue::kMagicka);
		}

		// trick flags stay while their modifiers are held (a trick without modifiers: while Fire is held)
		void UpdateFlags()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			std::erase_if(g_flags, [&](const HeldFlag& a_flag) {
				const bool keep = std::ranges::all_of(a_flag.modifiers, IsHeld) && (!a_flag.modifiers.empty() || g_fireHeld);
				if (!keep) {
					player->RemoveSpell(a_flag.spell);
				}
				return !keep;
			});
		}

		void ReleaseFire()
		{
			Swords::Release();
		}

		// Fire pressed: the matching techniques with the most modifiers trigger (a sequence counts as 2; equally specific ones together)
		void PressFire()
		{
			ReleaseFire();  // a release we missed (menu, alt-tab)
			if (!CanAct()) {
				return;
			}
			const auto v = Settings::Get();
			const bool locked = TDM::IsLockedOn();
			const auto now = Clock::now();

			int                      best = -1;
			std::vector<std::size_t> matches;
			for (std::size_t i = 0; i < Settings::kTechniques; ++i) {
				const auto& b = v.bindings[i];
				const auto lock = Settings::LockOnRule(static_cast<Technique>(i));
				const bool trick = i == static_cast<std::size_t>(Technique::TrickUp) || i == static_cast<std::size_t>(Technique::TrickGrab);
				if (!Settings::HasBinding(static_cast<Technique>(i)) || !b.enabled || (trick && !g_spells.technique[i]) ||
					(lock == Settings::LockOn::Required && !locked) ||
					(lock == Settings::LockOn::Without && locked)) {
					continue;
				}
				int spec = 0;
				for (const auto& m : b.modifier) {
					if (!m.empty()) {
						if (!IsHeld(m)) {
							spec = -1;
							break;
						}
						++spec;
					}
				}
				if (spec < 0) {
					continue;
				}
				if (!b.motion.empty()) {
					const auto steps = ParseMotion(b.motion);
					if (steps.empty() || !MotionDone(steps, v.motionWindow, now)) {
						continue;
					}
					spec += 2;
				}
				if (spec > best) {
					best = spec;
					matches.clear();
				}
				if (spec == best) {
					matches.push_back(i);
				}
			}
			if (matches.empty()) {
				return;
			}

			const float           magicka = Magicka();
			std::string           log;
			bool                  mirageSpawned = false;  // one Mirage Blade per press (Trick Up + Trick Grab may both match)
			const auto            spawnMirage = [&] {
				if (!mirageSpawned) {
					Swords::Spawn(Swords::Kind::Mirage);
					mirageSpawned = true;
				}
			};
			for (const auto i : matches) {
				const auto t = static_cast<Technique>(i);
				// charged version: started together with the base; swords.cpp only spawns it if Fire is still held after its hold time.
				// Started even when the base lacks magicka (Spiral pays per second, Blade Works per sword).
				if (const auto c = Settings::ChargedOf(t); c && v.bindings[i].charged && *c == Technique::BladeWorks) {
					Swords::Spawn(Swords::Kind::BladeWorks);
					log += std::format(" {}(hold)", Settings::TechniqueName(*c));
				} else if (c && v.bindings[i].charged && *c == Technique::SpiralBlades) {
					Swords::SpiralPress();
					log += std::format(" {}(hold)", Settings::TechniqueName(*c));
				}
				float cost = 0.0f;
				switch (t) {
				case Technique::MirageBlade:
				case Technique::TrickUp:
				case Technique::TrickGrab: cost = v.mirageBladeCost; break;
				case Technique::BlisteringBlades: cost = v.blisteringBladesCost; break;
				case Technique::StormBlades: cost = v.stormBladesCost; break;
				default: break;  // Heavy Rain pays per sword
				}
				if (magicka < cost) {
					log += std::format(" {}(no magicka)", Settings::TechniqueName(t));
					continue;
				}
				if (t == Technique::TrickUp || t == Technique::TrickGrab) {
					// flag ability + a Mirage Blade that carries it
					auto* flag = g_spells.technique[i];
					if (std::ranges::none_of(g_flags, [&](const HeldFlag& f) { return f.spell == flag; })) {
						RE::PlayerCharacter::GetSingleton()->AddSpell(flag);
						HeldFlag held{ flag, {} };
						for (const auto& m : v.bindings[i].modifier) {
							if (!m.empty()) {
								held.modifiers.push_back(m);
							}
						}
						g_flags.push_back(std::move(held));
					}
					spawnMirage();
				} else if (t == Technique::MirageBlade) {
					spawnMirage();
				} else if (t == Technique::BlisteringBlades) {
					Swords::Spawn(Swords::Kind::Blistering);
				} else if (t == Technique::HeavyRainBlades) {
					Swords::Spawn(Swords::Kind::HeavyRain);
				} else if (t == Technique::StormBlades) {
					Swords::Storm();
				}
				log += std::format(" {}", Settings::TechniqueName(t));
			}
			g_fireHeld = true;
			REX::INFO("Fire ({}lock-on):{}", locked ? "" : "no ", log);
		}

		// --- input event sink ---
		bool TryCapture(const RE::ButtonEvent* a_button)
		{
			if (!g_capturing || !a_button->IsDown()) {
				return false;
			}
			const auto code = CodeOf(a_button);
			if (!code) {
				return false;
			}
			g_captured = code == 1 ? 0 : static_cast<int>(code);  // Esc cancels
			g_capturing = false;
			return true;
		}

		struct Sink : RE::BSTEventSink<RE::InputEvent*>
		{
			static Sink* GetSingleton()
			{
				static Sink sink;
				return &sink;
			}

			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_events, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				if (!a_events) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto v = Settings::Get();
				bool       firePressed = false, fireReleased = false;
				for (auto* e = *a_events; e; e = e->next) {
					if (auto* stick = e->AsThumbstickEvent(); stick && stick->IsLeft()) {
						g_stick[kForward] = stick->yValue > 0.5f;
						g_stick[kBack] = stick->yValue < -0.5f;
						g_stick[kRight] = stick->xValue > 0.5f;
						g_stick[kLeft] = stick->xValue < -0.5f;
						continue;
					}
					auto* button = e->AsButtonEvent();
					if (!button) {
						continue;
					}
					const auto  code = CodeOf(button);
					const auto& ue = button->QUserEvent();
					if (button->IsDown()) {
						if (TryCapture(button)) {
							continue;
						}
						if (code) {
							g_heldCodes.insert(code);
						}
						if (!ue.empty()) {
							g_heldEvents.insert(ue.c_str());
						}
						if (code && (code == static_cast<std::uint32_t>(v.fireKey) || code == static_cast<std::uint32_t>(v.fireButton))) {
							firePressed = true;
						}
					} else if (button->IsUp()) {
						g_heldCodes.erase(code);
						if (!ue.empty()) {
							g_heldEvents.erase(ue.c_str());
						}
						if (code && (code == static_cast<std::uint32_t>(v.fireKey) || code == static_cast<std::uint32_t>(v.fireButton))) {
							fireReleased = true;
						}
					}
				}
				UpdateDirections();
				if (firePressed) {
					PressFire();
				}
				if (fireReleased && g_fireHeld) {
					g_fireHeld = false;
					ReleaseFire();
				}
				UpdateFlags();
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		RE::SpellItem* Spell(RE::FormID a_id)
		{
			auto* spell = RE::TESDataHandler::GetSingleton()->LookupForm<RE::SpellItem>(a_id, Settings::kPlugin);
			if (!spell) {
				REX::ERROR("trick flag ability {:03X} not found in {}", a_id, Settings::kPlugin);
			}
			return spell;
		}
	}

	void Install()
	{
		const auto at = [](Technique t) -> RE::SpellItem*& { return g_spells.technique[static_cast<std::size_t>(t)]; };
		at(Technique::TrickUp) = Spell(ID::TrickUp);
		at(Technique::TrickGrab) = Spell(ID::TrickGrab);

		if (auto* devices = RE::BSInputDeviceManager::GetSingleton()) {
			devices->AddEventSink(Sink::GetSingleton());
			const auto v = Settings::Get();
			REX::INFO("input sink installed (Fire: {} / {})", DescribeCode(v.fireKey), DescribeCode(v.fireButton));
		}
	}

	void Reset()
	{
		g_heldCodes.clear();
		g_heldEvents.clear();
		std::ranges::fill(g_stick, false);
		std::ranges::fill(g_dirHeld, false);
		g_history.clear();
		g_fireHeld = false;
		g_flags.clear();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		// a save made while a trick modifier was held still has the flag ability
		std::size_t removed = 0;
		for (auto* spell : g_spells.technique) {
			if (spell && player->HasSpell(spell)) {
				player->RemoveSpell(spell);
				++removed;
			}
		}
		if (removed) {
			REX::INFO("removed {} leftover trick flag abilities from the player", removed);
		}
	}

	std::string Describe(const std::string& a_input)
	{
		if (a_input.empty()) {
			return "-";
		}
		if (const auto code = ParseCode(a_input)) {
			return DescribeCode(*code);
		}
		return a_input;
	}

	std::string DescribeCode(int a_code)
	{
		if (a_code <= 0) {
			return "-";
		}
		const auto* name = KeyName(a_code);
		return name ? std::format("{} ({})", name, a_code) : std::format("Key {}", a_code);
	}

	void BeginCapture()
	{
		g_captured = -1;
		g_capturing = true;
	}

	bool IsCapturing() { return g_capturing; }

	std::optional<int> TakeCaptured()
	{
		const int c = g_captured.exchange(-1);
		return c >= 0 ? std::optional<int>(c) : std::nullopt;
	}

	bool TryCapture(const RE::InputEvent* a_events)
	{
		for (auto* e = a_events; e; e = e->next) {
			if (const auto* button = e->AsButtonEvent(); button && TryCapture(button)) {
				return true;
			}
		}
		return false;
	}
}
