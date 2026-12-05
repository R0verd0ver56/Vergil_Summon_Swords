#pragma once

// Yamato's Judgement Cut: the animation event PIE.$judge fires a Trick Up sword (swords.cpp, Swords::JudgeCut).

namespace Judge
{
	// Listen to the player's animation graph. Called at load / new game and every few seconds (the graph is recreated with the player;
	// adding the same sink twice does nothing).
	void Register(bool a_quiet = false);
}
