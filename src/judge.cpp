#include "judge.h"

#include "settings.h"
#include "swords.h"

#include <algorithm>
#include <cctype>

namespace Judge
{
	namespace
	{
		bool Contains(std::string_view a_hay, std::string_view a_needle)
		{
			const auto it = std::ranges::search(a_hay, a_needle, [](char a, char b) {
				return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
			});
			return !it.empty();
		}

		class Sink final : public RE::BSTEventSink<RE::BSAnimationGraphEvent>
		{
		public:
			static Sink* GetSingleton()
			{
				static Sink singleton;
				return std::addressof(singleton);
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::BSAnimationGraphEvent* a_event, RE::BSTEventSource<RE::BSAnimationGraphEvent>*) override
			{
				if (!a_event || a_event->holder != static_cast<const RE::TESObjectREFR*>(RE::PlayerCharacter::GetSingleton())) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const std::string tag = a_event->tag.c_str() ? a_event->tag.c_str() : "";
				const std::string payload = a_event->payload.c_str() ? a_event->payload.c_str() : "";
				// the Judgement Cut animations' annotation: PIE payload "$judge" (event "PIE.$judge")
				const bool judge = Contains(tag, "$judge") || Contains(payload, "$judge");
				const bool debug = Settings::Get().judgeDebug && (Contains(tag, "PIE") || Contains(payload, "$"));
				if (judge || debug) {
					// animation thread: do the game work on the main thread
					if (auto* tasks = SKSE::GetTaskInterface()) {
						tasks->AddTask([tag, payload, judge] {
							if (Settings::Get().judgeDebug) {
								REX::INFO("judge: animation event '{}' payload '{}'{}", tag, payload, judge ? " -> Judgement Cut" : "");
								const auto text = std::format("anim: {} {}", tag, payload);
								RE::SendHUDMessage::ShowHUDMessage(text.c_str());
							}
							if (judge) {
								Swords::JudgeCut();
							}
						});
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		bool g_added = false;
	}

	void Register(bool a_quiet)
	{
		if (auto* player = RE::PlayerCharacter::GetSingleton()) {
			const bool ok = player->AddAnimationGraphEventSink(Sink::GetSingleton());
			if (!a_quiet || ok != g_added) {
				REX::INFO("judge: player animation sink {}", ok ? "added (PIE.$judge -> Trick Up sword)" : "NOT added (no animation graph yet)");
			}
			g_added = ok;
		}
	}
}
