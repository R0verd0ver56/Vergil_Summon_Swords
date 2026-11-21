#pragma once

// Input layer: Gun key/button + held modifiers + direction sequences -> technique.

namespace Input
{
	void Install();  // at kDataLoaded: forms + input event sink
	void Reset();    // at load / new game: remove leftover trick flag abilities, clear state

	// for the menu
	[[nodiscard]] std::string Describe(const std::string& a_input);  // "Sprint", "L-Shift (42)", "" -> "-"
	[[nodiscard]] std::string DescribeCode(int a_code);
	inline constexpr std::array<const char*, 10> kControls{ "Forward", "Back", "Left", "Right", "Sprint", "Activate", "Sneak", "Jump", "Shout",
		"Block" };

	void BeginCapture();                     // the next key/button press is captured instead of used (Esc cancels)
	[[nodiscard]] bool IsCapturing();
	[[nodiscard]] std::optional<int> TakeCaptured();  // code once captured; 0 = cancelled
	bool TryCapture(const RE::InputEvent* a_events);  // also fed by the menu framework while its window has the input
}
