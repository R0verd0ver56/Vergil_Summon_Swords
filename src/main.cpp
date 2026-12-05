// Vergil's Summoned Swords: SKSE port of the Papyrus mod (Nexus 99230).

#include "input.h"
#include "judge.h"
#include "menu.h"
#include "settings.h"
#include "swords.h"
#include "tdm.h"

namespace
{
	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kPostLoad:  // all plugins loaded: TDM's API can be requested
			TDM::Init();
			break;
		case SKSE::MessagingInterface::kDataLoaded:  // forms exist
			if (!RE::TESDataHandler::GetSingleton()->LookupModByName(Settings::kPlugin)) {
				REX::ERROR("{} is not loaded; nothing to do", Settings::kPlugin);
				return;
			}
			Settings::OnDataLoaded();
			Swords::Install();
			Input::Install();
			Menu::Register();
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:  // drop the old game's state; the damage depends on the player's skills
			Input::Reset();
			Swords::Reset();
			Judge::Register();
			Settings::Apply();
			break;
		default:
			break;
		}
	}
}

SKSE_PLUGIN_LOAD(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
	return true;
}
