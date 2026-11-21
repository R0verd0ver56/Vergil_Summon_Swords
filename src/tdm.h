#pragma once

// True Directional Movement API: lock-on state and target.

namespace TDM
{
	void Init();  // at kPostLoad (TDM's DLL must be loaded)

	[[nodiscard]] bool       Available();
	[[nodiscard]] bool       IsLockedOn();
	[[nodiscard]] RE::Actor* GetTarget();  // lock-on target, or nullptr
}
