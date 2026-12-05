#pragma once

// Every technique's swords: spawning, aiming, firing, hits, stuck swords and tricks (driven by a per-frame hook).

namespace Swords
{
	enum class Kind
	{
		Mirage,      // 1 sword in a random slot
		Blistering,  // all 8 slots
		BladeWorks,  // charged Blistering: rows of swords while Fire is held
		HeavyRain,   // swords above the target / ahead of the player, pointing down
	};

	void Install();  // at kDataLoaded: forms, per-frame hook, hit event sink
	void Reset();    // at load / new game: forget all state, delete leftover swords

	void Spawn(Kind a_kind);  // Fire pressed: pays magicka, places the swords; they hover until Release()
	void Release();           // Fire released: every hovering volley fires after its delay
	bool Storm();             // Storm Blades on the lock-on target (pays its cost); false: no target / forms missing
	bool JudgeCut();          // Yamato's PIE.$judge: fires a Trick Up sword at the lock-on target (main thread); false: not fired
	void SpiralPress();       // charged Mirage input: orbiting swords after a short hold; while they orbit: the finish
}
