#include "tdm.h"

#include "API/TrueDirectionalMovementAPI.h"

namespace TDM
{
	namespace
	{
		TDM_API::IVTDM1* g_api = nullptr;  // V1 has everything we need (lock state, target)
	}

	void Init()
	{
		g_api = static_cast<TDM_API::IVTDM1*>(TDM_API::RequestPluginAPI(TDM_API::InterfaceVersion::V1));
		if (g_api) {
			REX::INFO("True Directional Movement API (V1) acquired");
		} else {
			REX::WARN("True Directional Movement API not available: lock-on techniques will not work");
		}
	}

	bool Available() { return g_api != nullptr; }

	bool IsLockedOn() { return g_api && g_api->GetTargetLockState(); }

	RE::Actor* GetTarget()
	{
		if (!g_api || !g_api->GetTargetLockState()) {
			return nullptr;
		}
		auto target = g_api->GetCurrentTarget().get();
		return target ? target.get() : nullptr;
	}
}
