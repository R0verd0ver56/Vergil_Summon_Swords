// SKSE Menu Framework pages "Settings" and "Inputs": edit SummonSwords.ini in game. Changes apply at once; "Save" writes the INI.
// The framework header includes <windows.h>, so only this file includes it (not the pch).

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <atomic>
#include <filesystem>

#include "API/SKSEMenuFramework.h"

#include "input.h"
#include "menu.h"
#include "settings.h"
#include "tdm.h"

namespace Menu
{
	namespace
	{
		using namespace ImGuiMCP;

		Settings::Values s_edit;   // what the page shows
		Settings::Values s_saved;  // what the INI holds
		bool             s_init = false;

		// --- widgets ---
		void Tooltip(const char* a_text)
		{
			if (IsItemHovered()) {
				SetTooltip("%s", a_text);
			}
		}

		// apply a slider/input once the user lets go of it (not every frame while dragging)
		void ApplyIfDone()
		{
			if (IsItemDeactivatedAfterEdit()) {
				Settings::Set(s_edit);
			}
		}

		void Slider(const char* a_label, float& a_value, float a_min, float a_max, const char* a_format, const char* a_tip)
		{
			SliderFloat(a_label, &a_value, a_min, a_max, a_format);
			ApplyIfDone();
			Tooltip(a_tip);
		}

		void Slider(const char* a_label, int& a_value, int a_min, int a_max, const char* a_tip)
		{
			SliderInt(a_label, &a_value, a_min, a_max);
			ApplyIfDone();
			Tooltip(a_tip);
		}

		void Check(const char* a_label, bool& a_value, const char* a_tip)
		{
			if (Checkbox(a_label, &a_value)) {
				Settings::Set(s_edit);
			}
			Tooltip(a_tip);
		}

		// --- Settings page ---
		void __stdcall Render()
		{
			if (!s_init) {
				s_edit = s_saved = Settings::Get();
				s_init = true;
			}

			SeparatorText("Damage");
			Slider("Damage per sword", s_edit.mirageBladeDamageRate, 0.0f, 50.0f, "%.1f",
				"Base health damage per sword (half of it as magicka damage).\nScaled by (100 + Conjuration + Archery) %. Storm Blades deal 6x, Blistering Blades 8. Spiral Blades deal this on every rotating hit");
			Text("Current damage per sword: %.1f", Settings::CurrentDamage());
			Slider("Stagger chance (%)", s_edit.mirageBladeStaggerChance, 0.0f, 100.0f, "%.0f", "Chance per hit to stagger the target.");
			Check("Force stagger (animation)", s_edit.mirageBladeForceStagger, "For combat / poise mods that block magic stagger: the plugin plays the stagger animation itself.");
			Slider("Launch strength", s_edit.mirageBladeLaunchStrength, 0.0f, 50.0f, "%.1f",
				"Max launch force of Heavy Rain Blades, scaled by the target's missing health. 0 = no launch.");

			SeparatorText("Magicka cost");
			Slider("Per sword", s_edit.mirageBladeCost, 0.0f, 50.0f, "%.1f", "Magicka per sword.");
			Slider("Spiral Blades", s_edit.spiralBladesCost, 0.0f, 100.0f, "%.0f", "Magicka per second while Spiral Blades is active.");
			Slider("Storm Blades", s_edit.stormBladesCost, 0.0f, 200.0f, "%.0f", "");
			Slider("Blistering Blades", s_edit.blisteringBladesCost, 0.0f, 200.0f, "%.0f", "");

			SeparatorText("Sword count");
			Slider("Heavy Rain Blades max", s_edit.rainBladesMaxNumber, 1, 200, "Max number of swords for Heavy Rain Blades.");
			Check("Heavy Rain: all swords at once", s_edit.rainBladesInstant, "Off: swords appear one by one, release early to cancel.");
			Slider("Unlimited Blade Works max", s_edit.mirageBladesMaxNumber, 1, 200, "Max number of swords while charging Blade Works.");
			Check("Blade Works: all swords at once", s_edit.bladeWorksInstant, "Off: one row of swords after another while you hold (each row needs the magicka for all its swords).");

			SeparatorText("Judgement Cut (Yamato)");
			Check("Trick Up sword on Judgement Cut", s_edit.judgeCut,
				"Yamato's Judgement Cut (animation event PIE.$judge) fires a Trick Up sword at the lock-on target and dashes you to where it hits.\nTurn off the $judge line of the Yamato JudgeCut ini, or the old sword fires as well.");
			Check("Require lock-on", s_edit.judgeRequireLockOn, "Off: without a lock-on the sword flies straight ahead and you dash to where it sticks.");
			Check("No magicka cost", s_edit.judgeFree, "The sword and the dash cost nothing.");
			Check("Debug: show animation events on screen", s_edit.judgeDebug, "Shows (and logs) the PIE animation events the player's animations send, and why a Judgement Cut did not fire.");
			Check("Dash the doppelganger clone too", s_edit.judgeCloneTrick, "The clone's Judgement Cut sword (cast by Bono's Doppelganger) also dashes the clone to the enemy.");
			Slider("Clone side distance", s_edit.judgeCloneSide, 0.0f, 400.0f, "%.0f", "The clone arrives this far behind the enemy, opposite the player, so you surround it. 0 = on the enemy.");
			Check("Launch the target (Blowup2)", s_edit.judgeLaunch, "The hit casts ChaosYamato's Blowup2 on the target (launch / Air Lock lift), as Bono's 1.6 sword did.");
			Check("Follow the target upward", s_edit.judgeFollow, "After arriving, keep following a target that the swords launched upward (Air Lock).");
			Slider("Follow time (s)", s_edit.judgeFollowTime, 0.0f, 2.0f, "%.2f", "How long to keep following the target after arriving.");

			Separator();
			if (Button("Save to INI")) {
				Settings::Set(s_edit);
				if (Settings::Save()) {
					s_saved = s_edit;
				}
			}
			SameLine();
			if (Button("Reload INI")) {
				Settings::Load();
				Settings::QueueApply();
				s_edit = s_saved = Settings::Get();
			}
			SameLine();
			if (Button("Defaults")) {
				s_edit = Settings::Defaults();
				Settings::Set(s_edit);
			}
			if (s_edit != s_saved) {
				SameLine();
				TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "unsaved changes");
			}

			Spacing();
			TextDisabled("True Directional Movement: %s", TDM::Available() ? "connected" : "not found (lock-on techniques disabled)");
		}

		// --- Inputs page ---

		// key capture target: one of the modifier strings or a Fire code
		std::string* s_captureText = nullptr;
		int*         s_captureCode = nullptr;

		// the input sink captures the key; the page picks it up on its next frame
		void PollCapture()
		{
			const auto code = Input::TakeCaptured();
			if (!code) {
				return;
			}
			if (*code > 0) {
				if (s_captureText) {
					*s_captureText = std::to_string(*code);
				}
				if (s_captureCode) {
					*s_captureCode = *code;
				}
				Settings::Set(s_edit);
			}
			s_captureText = nullptr;
			s_captureCode = nullptr;
		}

		bool Capturing(const void* a_target) { return Input::IsCapturing() && (a_target == s_captureText || a_target == s_captureCode); }

		void ModifierCombo(const char* a_label, std::string& a_value)
		{
			const auto preview = Capturing(&a_value) ? std::string("press a key / button (Esc = cancel)") : Input::Describe(a_value);
			SetNextItemWidth(220.0f);
			if (BeginCombo(a_label, preview.c_str())) {
				if (Selectable("-  (none)", a_value.empty())) {
					a_value.clear();
					Settings::Set(s_edit);
				}
				for (const auto* c : Input::kControls) {
					if (Selectable(c, a_value == c)) {
						a_value = c;
						Settings::Set(s_edit);
					}
				}
				if (Selectable("Key or button...")) {
					s_captureText = &a_value;
					s_captureCode = nullptr;
					Input::BeginCapture();
				}
				EndCombo();
			}
		}

		void MotionCombo(const char* a_label, std::string& a_value)
		{
			static constexpr std::array<const char*, 11> kMotions{ "", "Back,Forward", "Forward,Back", "Left,Right", "Right,Left", "Forward,Forward",
				"Back,Back", "Left,Left", "Right,Right", "Back,Forward,Back", "Forward,Back,Forward" };
			SetNextItemWidth(220.0f);
			if (BeginCombo(a_label, a_value.empty() ? "-" : a_value.c_str())) {
				for (const auto* m : kMotions) {
					if (Selectable(*m ? m : "-  (none)", a_value == m)) {
						a_value = m;
						Settings::Set(s_edit);
					}
				}
				EndCombo();
			}
		}

		void FireCode(const char* a_label, int& a_code)
		{
			AlignTextToFramePadding();
			Text("%s: %s", a_label, Capturing(&a_code) ? "press a key / button (Esc = cancel)" : Input::DescribeCode(a_code).c_str());
			SameLine();
			PushID(a_label);
			if (Button("Change")) {
				s_captureCode = &a_code;
				s_captureText = nullptr;
				Input::BeginCapture();
			}
			PopID();
		}

		void SaveButtons()
		{
			Separator();
			if (Button("Save to INI")) {
				Settings::Set(s_edit);
				if (Settings::Save()) {
					s_saved = s_edit;
				}
			}
			SameLine();
			if (Button("Default inputs")) {
				s_edit.bindings = Settings::Values::DefaultBindings();
				s_edit.fireKey = Settings::Defaults().fireKey;
				s_edit.fireButton = Settings::Defaults().fireButton;
				s_edit.motionWindow = Settings::Defaults().motionWindow;
				Settings::Set(s_edit);
			}
			if (s_edit != s_saved) {
				SameLine();
				TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "unsaved changes");
			}
		}

		void __stdcall RenderInputs()
		{
			if (!s_init) {
				s_edit = s_saved = Settings::Get();
				s_init = true;
			}
			PollCapture();

			SeparatorText("Fire");
			FireCode("Keyboard / mouse", s_edit.fireKey);
			FireCode("Gamepad", s_edit.fireButton);
			Slider("Motion time window (s)", s_edit.motionWindow, 0.1f, 1.0f, "%.2f",
				"Max time between the steps of a direction sequence, and from its last step to Fire.");

			SeparatorText("Techniques");
			TextWrapped(
				"Each technique: Gun + up to 2 held modifiers + an optional direction sequence done just before Fire. Holding an input instead of "
				"tapping it triggers the charged version: Mirage Blade -> Spiral Blades (0.7 s), Blistering Blades -> Unlimited Blade Works (1 s).");
			for (std::size_t i = 0; i < Settings::kTechniques; ++i) {
				const auto t = static_cast<Settings::Technique>(i);
				if (!Settings::HasBinding(t)) {
					continue;
				}
				auto&       b = s_edit.bindings[i];
				const auto  charged = Settings::ChargedOf(t);
				std::string header = Settings::TechniqueLabel(t);
				if (charged) {
					header += std::string("  /  hold: ") + Settings::TechniqueLabel(*charged);
				}
				PushID(static_cast<int>(i));
				if (CollapsingHeader(header.c_str())) {
					Check("Enabled", b.enabled, "");
					ModifierCombo("Modifier 1", b.modifier[0]);
					ModifierCombo("Modifier 2", b.modifier[1]);
					MotionCombo("Direction sequence", b.motion);
					if (charged) {
						const auto label = std::string("Hold = ") + Settings::TechniqueLabel(*charged);
						Check(label.c_str(), b.charged, "Holding this input (instead of tapping) also triggers the charged version.");
					}
					TextDisabled("TDM lock-on: %s", Settings::LockOnRule(t) == Settings::LockOn::Required ? "required" : "optional");
				}
				PopID();
			}
			SaveButtons();
		}

		// while the menu window is open the game's input sink gets no events: capture keys from the framework's
		bool __stdcall OnMenuInput(RE::InputEvent* a_event)
		{
			Input::TryCapture(a_event);
			return false;
		}
	}

	void Register()
	{
		if (!SKSEMenuFramework::IsInstalled()) {
			REX::INFO("SKSE Menu Framework not installed; settings only via {}", Settings::kIniPath);
			return;
		}
		SKSEMenuFramework::SetSection("Vergil's Summoned Swords");
		SKSEMenuFramework::AddSectionItem("Settings", Render);
		SKSEMenuFramework::AddSectionItem("Inputs", RenderInputs);
		SKSEMenuFramework::AddInputEvent(OnMenuInput);
		REX::INFO("SKSE Menu Framework page registered");
	}
}
