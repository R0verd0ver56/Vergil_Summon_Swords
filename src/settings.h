#pragma once

// Settings from Data\SummonSwords.ini and their effect on the plugin's forms.

namespace Settings
{
	inline constexpr const char* kPlugin = "SummonSwords.esp";
	inline constexpr const char* kIniPath = "Data/SummonSwords.ini";

	// techniques (order = INI sections, menu rows)
	enum class Technique : std::uint32_t
	{
		MirageBlade,
		SpiralBlades,
		BladeWorks,
		BlisteringBlades,
		StormBlades,
		HeavyRainBlades,
		TrickUp,
		TrickGrab,
		kTotal
	};
	inline constexpr std::size_t kTechniques = static_cast<std::size_t>(Technique::kTotal);

	enum class LockOn : std::uint32_t
	{
		Any,       // with or without TDM lock-on
		Required,  // only while locked on
		Without    // only while not locked on
	};

	// One technique's trigger: Fire + up to 2 held modifiers + an optional direction sequence.
	// Modifier: "" (none), a control name (Forward, Back, Left, Right, Sprint, Activate, Sneak, Jump, Shout, Block)
	// or a key code (SKSE scheme: keyboard DX scan code, mouse 256+, gamepad 266+).
	// Motion: comma-separated directions pressed in this order before Fire, e.g. "Back,Forward".
	struct Binding
	{
		bool        enabled = true;
		std::string modifier[2];
		std::string motion;
		bool        charged = true;  // holding the input also triggers the charged version (ChargedOf), if the technique has one

		bool operator==(const Binding&) const = default;
	};

	// charged version: triggered by holding the base technique's input instead of tapping it (no binding of its own)
	[[nodiscard]] constexpr std::optional<Technique> ChargedOf(Technique a_t)
	{
		switch (a_t) {
		case Technique::MirageBlade: return Technique::SpiralBlades;
		case Technique::BlisteringBlades: return Technique::BladeWorks;
		default: return std::nullopt;
		}
	}

	[[nodiscard]] constexpr bool HasBinding(Technique a_t) { return a_t != Technique::SpiralBlades && a_t != Technique::BladeWorks; }

	// TDM lock-on rule per technique: fixed by design, not a setting (charged versions follow their base)
	[[nodiscard]] constexpr LockOn LockOnRule(Technique a_t)
	{
		switch (a_t) {
		case Technique::StormBlades: return LockOn::Required;
		default: return LockOn::Any;
		}
	}

	[[nodiscard]] const char* TechniqueName(Technique a_t);  // INI section name, e.g. "MirageBlade"
	[[nodiscard]] const char* TechniqueLabel(Technique a_t); // menu label, e.g. "Mirage Blade"

	struct Values
	{
		// [Main]
		float mirageBladeDamageRate = 3.0f;      // base damage per sword; scaled by (100 + Conjuration + Archery) %
		float mirageBladeStaggerChance = 20.0f;  // %
		float mirageBladeLaunchStrength = 10.0f; // max push force (Heavy Rain); scaled by missing health; 0 = off
		bool  mirageBladeForceStagger = false;   // stagger by animation event (for poise mods)
		float mirageBladeCost = 3.0f;            // magicka per sword
		float spiralBladesCost = 18.0f;          // Spiral Blades' upkeep per second
		float stormBladesCost = 18.0f;
		float blisteringBladesCost = 24.0f;
		int   mirageBladesMaxNumber = 99;        // Blade Works cap
		int   rainBladesMaxNumber = 99;          // Heavy Rain cap
		bool  rainBladesInstant = true;          // false: one by one while held
		bool  bladeWorksInstant = false;         // false: row by row while held

		// [JudgeCut] Yamato's Judgement Cut (animation event PIE.$judge) fires a Trick Up sword at the lock-on target
		bool  judgeCut = true;
		bool  judgeRequireLockOn = false;  // false: without a lock-on the sword flies straight ahead (to where it sticks)
		bool  judgeFree = true;            // no magicka cost for the sword and the dash
		bool  judgeDebug = false;          // log (and show on screen) the player's PIE animation events and why a Judgement Cut did not fire
		bool  judgeCloneTrick = true;      // the doppelganger's Judgement Cut sword (ChaosYamato 0xDCB, cast by the clone) dashes the clone too
		float judgeCloneSide = 120.0f;     // the clone arrives this far behind the enemy, opposite the player (0 = on the enemy)
		bool  judgeLaunch = true;          // the hit casts ChaosYamato's Blowup2 (launch / Air Lock lift) on the target, like Bono's sword did
		bool  judgeFollow = true;          // after arriving, keep following a target the swords launched upward (Air Lock)
		float judgeFollowTime = 0.8f;      // seconds

		// [Input]
		int   fireKey = 34;        // G
		int   fireButton = 278;    // gamepad X
		float motionWindow = 0.3f; // max seconds between the steps of a direction sequence (and from the last step to Fire)

		std::array<Binding, kTechniques> bindings = DefaultBindings();

		bool operator==(const Values&) const = default;

		static std::array<Binding, kTechniques> DefaultBindings();
	};

	void OnDataLoaded();  // load the INI, register the skill-increase sink

	[[nodiscard]] Values Get();
	void                 Set(const Values& a_values);  // in memory only; queues Apply() on the main thread
	[[nodiscard]] Values Defaults();

	bool Load();  // reads the INI; missing keys keep their defaults. Returns false if the file is missing.
	bool Save();  // writes the INI (all keys, with comments)

	void Apply();  // main thread: writes the damage into the ESP's spells and the stagger chance into its global
	void QueueApply();

	[[nodiscard]] float CurrentDamage();  // last damage value Apply() computed
}
