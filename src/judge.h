#pragma once

// Yamato's Judgement Cut: the animation event PIE.$judge fires a Trick Up sword (swords.cpp, Swords::JudgeCut).

namespace Judge
{
	void Register();  // at load / new game: listen to the player's animation graph (the graph is recreated with the player)
}
