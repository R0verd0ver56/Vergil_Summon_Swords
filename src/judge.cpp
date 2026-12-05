#include "judge.h"

#include "swords.h"

#include <algorithm>
#include <cctype>

namespace Judge
{
	namespace
	{
		// the annotation of the Yamato / MCO Judgement Cut animations (PIE payload "$judge")
		bool IsJudgeTag(std::string_view a_tag)
		{
			constexpr std::string_view kTags[]{ "PIE.$judge", "$judge" };
			return std::ranges::any_of(kTags, [&](std::string_view a_t) {
				return std::ranges::equal(a_tag, a_t, [](char a, char b) {
					return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
				});
			});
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
				if (a_event && a_event->tag.c_str() && a_event->holder == static_cast<const RE::TESObjectREFR*>(RE::PlayerCharacter::GetSingleton()) &&
					IsJudgeTag(a_event->tag.c_str())) {
					// animation thread: do the game work on the main thread
					if (auto* tasks = SKSE::GetTaskInterface()) {
						tasks->AddTask([] { Swords::JudgeCut(); });
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void Register()
	{
		if (auto* player = RE::PlayerCharacter::GetSingleton()) {
			const bool ok = player->AddAnimationGraphEventSink(Sink::GetSingleton());
			REX::INFO("judge: player animation sink {}", ok ? "added (PIE.$judge -> Trick Up sword)" : "NOT added (no animation graph yet)");
		}
	}
}
