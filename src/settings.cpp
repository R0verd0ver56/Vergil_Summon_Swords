#include "settings.h"

#include <atomic>
#include <cctype>
#include <charconv>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>

namespace Settings
{
	namespace
	{
		// form IDs in SummonSwords.esp
		namespace ID
		{
			constexpr RE::FormID ForceEdgeStagger = 0x82B;  // global: stagger chance of the swords' stagger effects (GetRandomPercent <= it)
			// spells whose first effect is the damage
			constexpr RE::FormID MirageBladeSP = 0xD78;
			constexpr std::array<RE::FormID, 7> MirageBladeSPCopies{ 0x874, 0x875, 0x876, 0x877, 0x878, 0x879, 0x87A };  // SS_MirageBladeSP2..8
			constexpr RE::FormID HeavyRainBladeSP = 0x851;
			constexpr std::array<RE::FormID, 8> RainBladeSPs{ 0x87F, 0x880, 0x881, 0x882, 0x883, 0x884, 0x885, 0x886 };  // SS_RainBladeSP1..8
			constexpr RE::FormID SpiralBlades2SP = 0x864;  // Spiral finish
			constexpr RE::FormID SpiralBlades1SP = 0x826;  // Spiral orbit hit: 0.5x
			constexpr RE::FormID StormBladesSP = 0x853;  // 6x
		}

		constexpr std::array<const char*, kTechniques> kNames{ "MirageBlade", "SpiralBlades", "BladeWorks", "BlisteringBlades", "StormBlades",
			"HeavyRainBlades", "TrickUp", "TrickGrab" };
		constexpr std::array<const char*, kTechniques> kLabels{ "Mirage Blade", "Spiral Blades", "Unlimited Blade Works", "Blistering Blades",
			"Storm Blades", "Heavy Rain Blades", "Trick Up (teleport to sword)", "Trick Grab (pull enemy)" };

		std::mutex         g_lock;  // the menu edits g_values from its render thread
		Values             g_values;
		std::atomic<float> g_damage{ 0.0f };

		// --- INI parsing ---
		std::string Lower(std::string a_s)
		{
			for (auto& c : a_s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_s;
		}

		std::string Trim(const std::string& a_s)
		{
			const auto b = a_s.find_first_not_of(" \t\r\n");
			if (b == std::string::npos) {
				return {};
			}
			const auto e = a_s.find_last_not_of(" \t\r\n");
			return a_s.substr(b, e - b + 1);
		}

		bool ParseBool(const std::string& a_s, bool a_default)
		{
			const auto s = Lower(a_s);
			if (s == "true" || s == "1" || s == "yes" || s == "on") {
				return true;
			}
			if (s == "false" || s == "0" || s == "no" || s == "off") {
				return false;
			}
			return a_default;
		}

		template <class T>
		T ParseNumber(const std::string& a_s, T a_default, std::string_view a_key)
		{
			T    v{};
			auto [ptr, ec] = std::from_chars(a_s.data(), a_s.data() + a_s.size(), v);
			if (ec != std::errc{}) {
				REX::WARN("{} = '{}' is not a number; using {}", a_key, a_s, a_default);
				return a_default;
			}
			return v;
		}

		// --- forms ---
		template <class T>
		T* Form(RE::FormID a_local)
		{
			auto* form = RE::TESDataHandler::GetSingleton()->LookupForm<T>(a_local, kPlugin);
			if (!form) {
				REX::ERROR("form {:03X} not found in {}", a_local, kPlugin);
			}
			return form;
		}

		void SetGlobal(RE::FormID a_id, float a_value)
		{
			if (auto* g = Form<RE::TESGlobal>(a_id)) {
				g->value = a_value;
			}
		}

		void SetFirstMagnitude(RE::FormID a_id, float a_value)
		{
			// untyped lookup: the typed one casts by form type, and MagicItem is a base class (SPEL / ENCH)
			auto* form = RE::TESDataHandler::GetSingleton()->LookupForm(a_id, kPlugin);
			auto* item = form ? form->As<RE::MagicItem>() : nullptr;
			if (!item || item->effects.empty() || !item->effects[0]) {
				REX::ERROR("magic item {:03X} not found or has no effects", a_id);
				return;
			}
			item->effects[0]->effectItem.magnitude = a_value;
		}

		// the damage scales with Conjuration + Archery: re-apply when either rises
		struct SkillSink : RE::BSTEventSink<RE::SkillIncrease::Event>
		{
			static SkillSink* GetSingleton()
			{
				static SkillSink sink;
				return &sink;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::SkillIncrease::Event* a_event, RE::BSTEventSource<RE::SkillIncrease::Event>*) override
			{
				if (a_event && (a_event->actorValue == RE::ActorValue::kConjuration || a_event->actorValue == RE::ActorValue::kArchery)) {
					QueueApply();
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	const char* TechniqueName(Technique a_t) { return kNames[static_cast<std::size_t>(a_t)]; }
	const char* TechniqueLabel(Technique a_t) { return kLabels[static_cast<std::size_t>(a_t)]; }

	// the original mod's inputs, except Heavy Rain: Back -> Forward + Fire instead of Forward + Back held
	std::array<Binding, kTechniques> Values::DefaultBindings()
	{
		std::array<Binding, kTechniques> b{};
		const auto set = [&](Technique a_t, const char* a_mod, const char* a_motion) {
			auto& x = b[static_cast<std::size_t>(a_t)];
			x.modifier[0] = a_mod;
			x.motion = a_motion;
		};
		set(Technique::MirageBlade, "", "");
		set(Technique::SpiralBlades, "", "");
		set(Technique::BladeWorks, "", "");
		set(Technique::BlisteringBlades, "Forward", "");
		set(Technique::StormBlades, "Back", "");
		set(Technique::HeavyRainBlades, "", "Back,Forward");
		set(Technique::TrickUp, "Sprint", "");
		set(Technique::TrickGrab, "Activate", "");
		return b;
	}

	void OnDataLoaded()
	{
		Load();
		if (auto* source = RE::SkillIncrease::GetEventSource()) {
			source->AddEventSink(SkillSink::GetSingleton());
		}
	}

	Values Get()
	{
		std::scoped_lock lock(g_lock);
		return g_values;
	}

	void Set(const Values& a_values)
	{
		{
			std::scoped_lock lock(g_lock);
			g_values = a_values;
		}
		QueueApply();
	}

	Values Defaults() { return Values{}; }

	bool Load()
	{
		std::ifstream in(kIniPath);
		if (!in) {
			REX::WARN("{} not found; using defaults", kIniPath);
			return false;
		}
		std::map<std::string, std::string> kv;  // "section.key" (lower case) -> value
		std::string                        line, section;
		while (std::getline(in, line)) {
			line = Trim(line);
			if (line.empty() || line[0] == ';' || line[0] == '#') {
				continue;
			}
			if (line.front() == '[') {
				section = Lower(Trim(line.substr(1, line.find(']') - 1)));
				continue;
			}
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			auto value = line.substr(eq + 1);
			if (const auto c = value.find(';'); c != std::string::npos) {
				value = value.substr(0, c);
			}
			kv[section + "." + Lower(Trim(line.substr(0, eq)))] = Trim(value);
		}

		Values      v;
		std::string sec = "main";
		const auto  find = [&](const char* a_key) { return kv.find(sec + "." + Lower(a_key)); };
		const auto  num = [&](const char* a_key, auto& a_out) {
            if (const auto it = find(a_key); it != kv.end()) {
                a_out = ParseNumber(it->second, a_out, a_key);
            }
		};
		const auto flag = [&](const char* a_key, bool& a_out) {
			if (const auto it = find(a_key); it != kv.end()) {
				a_out = ParseBool(it->second, a_out);
			}
		};
		const auto text = [&](const char* a_key, std::string& a_out) {
			if (const auto it = find(a_key); it != kv.end()) {
				a_out = it->second;
			}
		};
		num("MirageBladeDamageRate", v.mirageBladeDamageRate);
		num("MirageBladeStaggerChance", v.mirageBladeStaggerChance);
		num("MirageBladeLaunchStrength", v.mirageBladeLaunchStrength);
		flag("MirageBladeForceStagger", v.mirageBladeForceStagger);
		num("MirageBladeCost", v.mirageBladeCost);
		num("SpiralBladesCost", v.spiralBladesCost);
		num("StormBladesCost", v.stormBladesCost);
		num("BlisteringBladesCost", v.blisteringBladesCost);
		num("MirageBladesMaxNumber", v.mirageBladesMaxNumber);
		num("RainBladesMaxNumber", v.rainBladesMaxNumber);
		flag("RainBladesInstant", v.rainBladesInstant);
		flag("BladeWorksInstant", v.bladeWorksInstant);

		sec = "judgecut";
		flag("Enabled", v.judgeCut);
		flag("RequireLockOn", v.judgeRequireLockOn);
		flag("FreeCost", v.judgeFree);
		flag("Debug", v.judgeDebug);
		flag("CloneTrick", v.judgeCloneTrick);
		num("CloneSideDistance", v.judgeCloneSide);
		flag("LaunchTarget", v.judgeLaunch);
		flag("FollowTarget", v.judgeFollow);
		num("FollowTime", v.judgeFollowTime);

		sec = "input";
		num("FireKey", v.fireKey);
		num("FireButton", v.fireButton);
		num("MotionWindow", v.motionWindow);
		// one section per technique with a binding (charged versions have none)
		for (std::size_t i = 0; i < kTechniques; ++i) {
			const auto t = static_cast<Technique>(i);
			if (!HasBinding(t)) {
				continue;
			}
			sec = Lower(kNames[i]);
			auto& b = v.bindings[i];
			flag("Enabled", b.enabled);
			text("Modifier1", b.modifier[0]);
			text("Modifier2", b.modifier[1]);
			text("Motion", b.motion);
			if (ChargedOf(t)) {
				flag("Charged", b.charged);
			}
		}

		{
			std::scoped_lock lock(g_lock);
			g_values = v;
		}
		REX::INFO("read {} keys from {}: damage rate {}, stagger {}%, launch {}, force stagger {}, costs {}/{}/{}/{}, caps {}/{}, instant rain {} / blade works {}",
			kv.size(), kIniPath, v.mirageBladeDamageRate, v.mirageBladeStaggerChance, v.mirageBladeLaunchStrength, v.mirageBladeForceStagger,
			v.mirageBladeCost, v.spiralBladesCost, v.stormBladesCost, v.blisteringBladesCost, v.mirageBladesMaxNumber, v.rainBladesMaxNumber, v.rainBladesInstant,
			v.bladeWorksInstant);
		return true;
	}

	bool Save()
	{
		const auto         v = Get();
		const auto         b = [](bool a_v) { return a_v ? "true" : "false"; };
		std::ostringstream o;
		o << "; Vergil's Summoned Swords settings. Edited in game: SKSE Menu Framework -> Vergil's Summoned Swords -> Settings.\n"
		  << "[Main]\n\n"
		  << "; base damage per sword (health; half of it as magicka damage). Scaled by (100 + Conjuration + Archery) %.\n"
		  << "MirageBladeDamageRate=" << v.mirageBladeDamageRate << "\n"
		  << "; stagger chance per hit in %\n"
		  << "MirageBladeStaggerChance=" << v.mirageBladeStaggerChance << "\n"
		  << "; max launch force (Heavy Rain Blades), scaled by the target's missing health. 0 = no launch\n"
		  << "MirageBladeLaunchStrength=" << v.mirageBladeLaunchStrength << "\n"
		  << "; for combat / poise mods that block magic stagger: roll the stagger chance in the plugin and play the stagger animation\n"
		  << "MirageBladeForceStagger=" << b(v.mirageBladeForceStagger) << "\n\n"
		  << "; magicka per sword\n"
		  << "MirageBladeCost=" << v.mirageBladeCost << "\n"
		  << "; Spiral Blades' upkeep per second\n"
		  << "SpiralBladesCost=" << v.spiralBladesCost << "\n"
		  << "StormBladesCost=" << v.stormBladesCost << "\n"
		  << "BlisteringBladesCost=" << v.blisteringBladesCost << "\n\n"
		  << "; max number of swords for Unlimited Blade Works / Heavy Rain Blades\n"
		  << "MirageBladesMaxNumber=" << v.mirageBladesMaxNumber << "\n"
		  << "RainBladesMaxNumber=" << v.rainBladesMaxNumber << "\n\n"
		  << "; true: all swords appear at once; false: Heavy Rain one by one, Blade Works row by row (release early to cancel)\n"
		  << "RainBladesInstant=" << b(v.rainBladesInstant) << "\n"
		  << "BladeWorksInstant=" << b(v.bladeWorksInstant) << "\n\n"
		  << "[JudgeCut]\n"
		  << "; Yamato's Judgement Cut (animation event PIE.$judge) fires a Trick Up sword at the lock-on target and dashes you to where it hits.\n"
		  << "; Turn off the $judge line of the Yamato JudgeCut ini, or the old sword fires as well.\n"
		  << "Enabled=" << b(v.judgeCut) << "\n"
		  << "; false: without a lock-on the sword flies straight ahead and you dash to where it sticks\n"
		  << "RequireLockOn=" << b(v.judgeRequireLockOn) << "\n"
		  << "; true: no magicka cost\n"
		  << "FreeCost=" << b(v.judgeFree) << "\n"
		  << "; true: log and show on screen the player's PIE animation events, to find out what the Judgement Cut animation sends\n"
		  << "Debug=" << b(v.judgeDebug) << "\n"
		  << "; true: the doppelganger clone's Judgement Cut sword also dashes the clone, to CloneSideDistance behind the enemy (opposite the player)\n"
		  << "CloneTrick=" << b(v.judgeCloneTrick) << "\n"
		  << "CloneSideDistance=" << v.judgeCloneSide << "\n"
		  << "; true: the hit casts ChaosYamato.esp's Blowup2 (launch, Air Lock lift) on the target, as Bono's 1.6 sword did\n"
		  << "LaunchTarget=" << b(v.judgeLaunch) << "\n"
		  << "; true: after arriving keep following a target that was launched upward (Air Lock), for FollowTime seconds\n"
		  << "FollowTarget=" << b(v.judgeFollow) << "\n"
		  << "FollowTime=" << v.judgeFollowTime << "\n\n"
		  << "[Input]\n"
		  << "; key codes: keyboard = DX scan code (G = 34), mouse = 256+, gamepad = 266+ (X = 278). The menu page (Inputs) can capture keys.\n"
		  << "FireKey=" << v.fireKey << "\n"
		  << "FireButton=" << v.fireButton << "\n"
		  << "; max seconds between the steps of a Motion (and from its last step to Fire)\n"
		  << "MotionWindow=" << v.motionWindow << "\n\n"
		  << "; Each technique: Fire + Modifier1 + Modifier2 held + Motion done just before.\n"
		  << ";   Modifier: empty, a control (Forward, Back, Left, Right, Sprint, Activate, Sneak, Jump, Shout, Block) or a key code.\n"
		  << ";   Motion: directions in order, e.g. Back,Forward (empty = none).\n"
		  << "; Holding an input instead of tapping it also triggers the charged version (Charged=true):\n"
		  << ";   Mirage Blade -> Spiral Blades (hold 0.7 s), Blistering Blades -> Unlimited Blade Works (hold 1 s).\n"
		  << "; TDM lock-on is fixed: required for Storm Blades, optional for the rest.\n"
		  << "; When several techniques match, only those with the most modifiers (a Motion counts as 2) trigger; equally specific ones together.\n";
		for (std::size_t i = 0; i < kTechniques; ++i) {
			const auto t = static_cast<Technique>(i);
			if (!HasBinding(t)) {
				continue;
			}
			const auto& x = v.bindings[i];
			o << "\n[" << kNames[i] << "]\n"
			  << "Enabled=" << b(x.enabled) << "\n"
			  << "Modifier1=" << x.modifier[0] << "\n"
			  << "Modifier2=" << x.modifier[1] << "\n"
			  << "Motion=" << x.motion << "\n";
			if (const auto c = ChargedOf(t)) {
				o << "; hold the input = " << kLabels[static_cast<std::size_t>(*c)] << " (charged version)\n"
				  << "Charged=" << b(x.charged) << "\n";
			}
		}

		std::ofstream out(kIniPath, std::ios::trunc);
		if (!out || !(out << o.str())) {
			REX::ERROR("could not write {}", kIniPath);
			return false;
		}
		REX::INFO("saved {}", kIniPath);
		return true;
	}

	void Apply()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !RE::TESDataHandler::GetSingleton()->LookupModByName(kPlugin)) {
			return;
		}
		const auto v = Get();
		auto*      av = static_cast<RE::ActorValueOwner*>(player);  // libxse is AE-only: the static base offset is right
		const auto skills = av->GetActorValue(RE::ActorValue::kConjuration) + av->GetActorValue(RE::ActorValue::kArchery);
		const auto damage = v.mirageBladeDamageRate * 0.01f * (100.0f + skills);
		g_damage = damage;

		SetFirstMagnitude(ID::MirageBladeSP, damage);
		for (const auto id : ID::MirageBladeSPCopies) {
			SetFirstMagnitude(id, damage);
		}
		SetFirstMagnitude(ID::HeavyRainBladeSP, damage);
		for (const auto id : ID::RainBladeSPs) {
			SetFirstMagnitude(id, damage);
		}
		SetFirstMagnitude(ID::SpiralBlades2SP, damage);
		SetFirstMagnitude(ID::SpiralBlades1SP, damage * 0.5f);
		SetFirstMagnitude(ID::StormBladesSP, damage * 6.0f);

		// with forced stagger the plugin rolls the chance itself (swords.cpp), so the native effects are off (one roll per hit)
		SetGlobal(ID::ForceEdgeStagger, v.mirageBladeForceStagger ? 0.0f : v.mirageBladeStaggerChance);
		REX::INFO("applied settings: damage {:.2f} (rate {} x (100 + {:.0f} skill) %)", damage, v.mirageBladeDamageRate, skills);
	}

	void QueueApply()
	{
		if (auto* tasks = SKSE::GetTaskInterface()) {
			tasks->AddTask([] { Apply(); });
		}
	}

	float CurrentDamage() { return g_damage.load(); }
}
