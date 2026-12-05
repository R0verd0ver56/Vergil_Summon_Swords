// Every technique's swords: spawning, aiming, firing, hits, stuck swords and tricks.
// Driven by a per-frame hook on PlayerCharacter::Update; all state is main-thread only, except the queued hits.

#include "swords.h"

#include "judge.h"
#include "settings.h"
#include "tdm.h"

#include <chrono>
#include <mutex>
#include <numbers>
#include <random>
#include <unordered_set>

namespace Swords
{
	namespace
	{
		using namespace std::chrono_literals;

		// ===== Forms =====

		// form IDs in SummonSwords.esp (XMarker: Skyrim.esm)
		namespace ID
		{
			// hovering swords: Mirage Blade, Blistering Blades, Unlimited Blade Works
			constexpr std::array<RE::FormID, 8> kSlots{ 0xD75, 0x84A, 0x84B, 0x84C, 0x84D, 0x84E, 0x84F, 0x850 };  // SSSummonBlade1..8Act
			// SS_MirageBladeSP + 7 copies: one spell + caster damages a target only once per frame, so the swords cycle through 8 spells
			constexpr std::array<RE::FormID, 8> kSpellCopies{ 0xD78, 0x874, 0x875, 0x876, 0x877, 0x878, 0x879, 0x87A };
			constexpr RE::FormID MirageBladeSpell = 0xD78; // SS_MirageBladeSP
			constexpr RE::FormID BladeWorksSword = 0x863;  // SSSummonBlade0Act
			constexpr RE::FormID SummonExplosion = 0x83A;  // SSSummonExplosion1: spawn VFX + sound
			constexpr RE::FormID BlisteringSound = 0x809;  // SS_BlisteringSFX: spawn
			constexpr RE::FormID ShotSound = 0xD6F;        // SS_Shot: one sword fired
			constexpr RE::FormID BladeWorksShot = 0x830;   // SS_RainBladesShotSFX: a big volley fired (Blade Works, Heavy Rain)
			constexpr RE::FormID XMarker = 0x3B;           // Skyrim.esm XMarker: cast target for free aim and rain swords
			// Heavy Rain Blades
			constexpr RE::FormID RainSword = 0x800;        // SSSummonRainAct
			constexpr std::array<RE::FormID, 8> kRainSpells{ 0x87F, 0x880, 0x881, 0x882, 0x883, 0x884, 0x885, 0x886 };  // SS_RainBladeSP1..8, cycled like kSpellCopies
			constexpr RE::FormID RainSpell = 0x851;        // SS_HeavyRainBladeSP: extra hit (and launch) on the lock-on target
			constexpr RE::FormID RainSound = 0x828;        // SS_RainBladesSFX: spawn
			// Storm Blades
			constexpr RE::FormID StormSpell = 0x853;       // SS_StormBladesSP: 6x damage
			constexpr RE::FormID StormArt = 0x810;         // SSStormbladesArt (SwordStormF.nif): swords circling the target, then striking it
			constexpr RE::FormID StormSound = 0x80E;       // SS_StormbladesSFX: summon
			constexpr RE::FormID StormShot = 0x80D;        // SS_StormbladesShotSFX: hit
			// Spiral Blades
			constexpr RE::FormID SpiralArt = 0x822;        // SSSpiralbladesArt (SpiralSword.nif): swords orbiting the player
			constexpr RE::FormID SpiralOrbitHit = 0x826;   // SS_SpiralBlades1SP: an orbiting sword passing an enemy
			constexpr RE::FormID SpiralShotArt = 0x824;    // SSSpiralbladesShotArt (SwordStormC.nif): swords flung out (finish)
			constexpr RE::FormID SpiralFinish = 0x864;     // SS_SpiralBlades2SP: a flung sword passing an enemy
			constexpr RE::FormID SpiralSound = 0x820;      // SS_SpiralbladesSFX: start
			constexpr RE::FormID SpiralShotSound = 0x821;  // SS_SpiralbladesShotSFX: finish
			// projectiles and hits
			constexpr RE::FormID SwordProjectile = 0x856;  // SSForceEdgeSpellProjectile: projectile of every sword spell
			constexpr RE::FormID StuckExplosion = 0x873;   // SSStuckSwordExplosion: SummonedSwordStuck.nif, a stuck sword fading out
			constexpr RE::FormID SlowTime = 0x813;         // SS_SlowTimeSP: on Heavy Rain hits
			constexpr RE::FormID HitSound = 0xD64;         // SS_HitSFX: Spiral orbit hit
			constexpr std::array<RE::FormID, 4> kHitVfx{ 0xD6B, 0x82D, 0x833, 0x834 };  // SSForceEdgeHit01..04VFX: Spiral orbit hit, 1 of 4
			// tricks
			constexpr RE::FormID TrickUpFlag = 0x840;      // SS_triggerTrickUpSP: flag ability, on the player while Trick Up's modifiers are held (input.cpp)
			constexpr RE::FormID TrickGrabFlag = 0x847;    // SS_triggerTrickDownSP: the same for Trick Grab
			constexpr RE::FormID TrickShader = 0x862;      // SSTrickShader: on the player during Trick Up
			constexpr RE::FormID TrickUpSound = 0x845;     // SS_Trick01SFX
			constexpr RE::FormID TrickInvis = 0x87E;       // SS_TrickInvisSP: invisibility during Trick Up
			constexpr RE::FormID TrickWarpVfx = 0x842;     // SSTrickWarpVFX: on the pulled target
			constexpr RE::FormID TrickGrabSound = 0x86B;   // SS_Trick03SFX
		}

		struct Forms
		{
			// hovering swords
			std::array<RE::TESObjectACTI*, 8> slots{};
			RE::TESObjectACTI*                bladeWorksSword = nullptr;
			RE::SpellItem*                    spell = nullptr;  // = spells[0]
			std::array<RE::SpellItem*, 8>     spells{};
			RE::BGSExplosion*                 explosion = nullptr;
			RE::TESSound*                     blisteringSound = nullptr;
			RE::BGSSoundDescriptorForm*       shotSound = nullptr;
			RE::TESSound*                     bladeWorksShot = nullptr;
			RE::TESBoundObject*               marker = nullptr;
			// Heavy Rain
			RE::TESObjectACTI*                rainSword = nullptr;
			std::array<RE::SpellItem*, 8>     rainSpells{};
			RE::SpellItem*                    rainSpell = nullptr;
			RE::TESSound*                     rainSound = nullptr;
			// Storm
			RE::SpellItem*                    stormSpell = nullptr;
			RE::BGSArtObject*                 stormArt = nullptr;
			RE::TESSound*                     stormSound = nullptr;
			RE::TESSound*                     stormShot = nullptr;
			// Spiral
			RE::BGSArtObject*                 spiralArt = nullptr;
			RE::SpellItem*                    spiralOrbitHit = nullptr;
			RE::BGSArtObject*                 spiralShotArt = nullptr;
			RE::SpellItem*                    spiralFinish = nullptr;
			RE::TESSound*                     spiralSound = nullptr;
			RE::TESSound*                     spiralShotSound = nullptr;
			// projectiles and hits
			RE::BGSProjectile*                swordProjectile = nullptr;
			RE::BGSExplosion*                 stuckExplosion = nullptr;
			RE::SpellItem*                    slowTime = nullptr;
			RE::TESSound*                     hitSound = nullptr;
			std::array<RE::BGSReferenceEffect*, 4> hitVfx{};
			// tricks
			RE::SpellItem*                    trickUpFlag = nullptr;
			RE::SpellItem*                    trickGrabFlag = nullptr;
			RE::TESEffectShader*              trickShader = nullptr;
			RE::TESSound*                     trickUpSound = nullptr;
			RE::SpellItem*                    trickInvis = nullptr;
			RE::BGSReferenceEffect*           trickWarpVfx = nullptr;
			RE::TESSound*                     trickGrabSound = nullptr;
			bool                              ok = false;  // the hovering swords' forms were found
		} g_forms;

		// ===== Tuning (distances in game units, times in seconds) =====

		// hovering swords: placement and aim
		constexpr float  kForward = 50.0f;          // sword distance in front of the player
		constexpr float  kHeightFactor = 0.8f;      // swords hover at 0.8 x the player's height
		constexpr float  kAimHeight = 0.6f;         // lock-on aim point: 0.6 x the target's height (torso)
		constexpr float  kTrackEpsilon = 0.005f;    // rad: smaller aim changes don't re-set the angle
		constexpr float  kAimRange = 10000.0f;      // free aim: crosshair ray length (no hit: aim at its end)
		constexpr float  kMinAimAhead = 150.0f;     // free aim: ignore ray hits less than this beyond the player (third-person camera)
		constexpr float  kSpreadSide = 40.0f;       // free aim with several swords: the outermost aim points lie this far to the side ...
		constexpr float  kSpreadUp = 50.0f;         // ... and up / down of the crosshair point (about an NPC's size)
		// sword rows (RowSlot): row 1 = the 8 Mirage / Blistering slots, Blade Works continues with rows 2, 3, ...
		constexpr float  kRowRadius1 = 75.0f;
		constexpr float  kRowRadiusStep = 40.0f;    // each row this much wider ...
		constexpr float  kRowBackStep = 15.0f;      // ... and this much further back
		constexpr float  kRowArc1 = 53.0f;          // deg: how far up row 1's arcs reach
		constexpr float  kRowArcStep = 12.0f;       // deg more per row
		constexpr float  kRowArcMax = 88.0f;        // deg: the top swords of both sides nearly meet above the player
		// firing
		constexpr double kDespawnAfter = 2.0;       // fired (hidden) swords are deleted after this
		constexpr double kBlisteringInterval = 0.05;  // between Blistering's shots
		constexpr double kBladeWorksSpread = 0.4;   // a Blade Works volley launches over this time
		constexpr std::size_t kMaxShotSounds = 8;   // only the first swords of a volley get their own shot sound
		constexpr std::uint32_t kSoundFlags = 0x10;  // BSAudioManager::GetSoundHandle flags of the game's script Sound.Play (CommonLib default 0x1A)
		// Unlimited Blade Works
		constexpr double kBladeWorksHold = 1.0;     // hold Fire this long for the first swords
		constexpr double kBladeWorksRowInterval = 0.2;  // not instant: one more row per interval while held
		// Heavy Rain Blades
		constexpr double kRainSwordInterval = 0.03;  // not instant: one more sword per interval while held
		constexpr int    kRainManySwords = 3;       // more swords: volley sound, extra hit on the lock-on target, later launch
		constexpr double kRainSoundDelay = 0.4;     // release -> sound (and launch, with few swords)
		constexpr double kRainFireDelayMany = 0.5;  // release -> launch, with many swords
		constexpr double kRainSpread = 0.25;        // a rain volley launches over this time
		constexpr float  kRainAimDepth = 5000.0f;   // rain swords are cast at a marker this far below them
		// Storm Blades
		constexpr double kStormVfxDelay = 0.1;      // summon sound -> VFX
		constexpr double kStormHitTime = 2.45;      // VFX -> the swords meet in the target: damage + stagger
		constexpr float  kStormArtDuration = 3.0f;  // the NIF's animation ends at 2.9 s
		// Spiral Blades
		constexpr double kSpiralHold = 0.7;         // hold the Mirage input this long for the orbit
		constexpr float  kSpiralMaxDuration = 20.0f;  // the orbit ends (finish) after this at the latest
		constexpr double kSpiralDrainInterval = 1.0;  // magicka is paid this often
		constexpr double kSpiralShotSoundDelay = 0.1;  // finish VFX -> its sound
		constexpr float  kSpiralShotArtDuration = 1.3f;  // SwordStormC.nif ends at 1.2 s
		constexpr double kSpiralFlingStart = 0.85;  // finish VFX -> the swords fly out (before: pulled in, no hits)
		constexpr double kSpiralFinishEnd = 1.3;    // finish VFX -> no more hits
		constexpr float  kSpiralFinishStagger = 0.5f;  // staggerMagnitude of the finishing hit
		constexpr float  kSwordHitRadius = 50.0f;   // a sword's hit sphere round its node
		constexpr float  kSpiralCandidateRange = 1200.0f;  // only actors this close to the player are checked
		// stuck swords
		constexpr float  kMinTravel = 30.0f;        // a new projectile waits a few frames at the launch point: only one that got this far can be stuck
		constexpr float  kStillDistance = 0.5f;     // moved less than this in a frame = not moving
		constexpr double kMaxFlight = 5.0;          // a projectile still flying after this is lost -> killed
		constexpr double kKillAfterSwapMax = 0.25;  // kill the stuck projectile once its model has 3D, at the latest after this
		constexpr double kStuckModelTime = 7.5;     // stuck-sword model lifetime (its NIF ends at 7.0 s)
		constexpr std::uint32_t kTempEffectFlags = 7;  // BSTempEffectParticle::Spawn flags, as used by the engine's impact effects
		constexpr double kAttachedSweep = 0.25;     // all NPCs are checked this often for stuck swords ...
		constexpr double kHitWatch = 1.0;           // ... a just-hit one every frame for this long
		// hits
		constexpr float  kForcedStagger = 0.25f;    // staggerMagnitude of the forced stagger (= the native stagger effects)
		constexpr double kLaunchDelay = 0.1;        // Heavy Rain lock-on hit -> launch
		constexpr float  kHitVfxDuration = 2.0f;
		// tricks
		constexpr float  kTrickUpSpeed = 5000.0f;   // units per second
		constexpr float  kTrickGrabSpeed = 4000.0f;
		constexpr float  kTrickCost = 0.1f;         // x max magicka per trick
		constexpr double kTrickFxTime = 0.5;        // Trick Up's transparency, shader and invisibility (at least until arrival)
		constexpr double kTrickMaxMove = 2.0;       // a move ends after this at the latest (blocked, very far)
		constexpr float  kTrickStandOff = 60.0f;    // Trick Up stops this far short of the sword / the target's edge
		constexpr float  kTrickGrabFront = 100.0f;  // Trick Grab pulls the target to this far in front of the player
		constexpr float  kTrickMatchRadius = 200.0f;  // the trick sword's projectile appears within this of the sword ...
		constexpr double kTrickMatchTime = 0.5;     // ... and this soon after the cast
		constexpr float  kTrickActorRange = 200.0f;  // a vanished trick projectile went into the nearest actor within this (~ one frame of flight)
		constexpr float  kWarpVfxDuration = 1.5f;

		// ===== State =====

		std::chrono::steady_clock::time_point g_last{};
		double              g_time = 0.0;  // unpaused game time; every timer below uses it
		double              g_dt = 0.0;    // this frame's time step
		std::mt19937        g_rng{ std::random_device{}() };

		enum class Trick
		{
			kNone,
			kUp,
			kGrab
		};

		// one technique use: its swords from spawn to despawn
		struct Volley
		{
			Kind                             kind;
			Trick                            trick = Trick::kNone;  // Mirage volley fired while a trick flag was held
			std::vector<RE::ObjectRefHandle> swords;
			std::vector<RE::ObjectRefHandle> aimMarkers;       // free aim / rain: the XMarkers the swords were cast at
			double                           fireAt = -1.0;    // < 0: still hovering (Fire held)
			double                           removeAt = -1.0;  // set when fired
			double                           spawnAt = -1.0;   // Blade Works / Heavy Rain: next spawn (< 0: no more)
			// set when the volley starts firing: swords in launch order, what each is cast at, how many are fired
			std::vector<RE::ObjectRefHandle> queue;
			std::vector<RE::ObjectRefHandle> queueCastAt;
			std::size_t                      fired = 0;
			bool                             weapon = false;
			bool                             firing = false;
			bool                             judge = false;  // Judgement Cut: carries the Trick Up flag without the player holding a modifier
			float                            maxFacingError = 0.0f;  // diagnostics: engine rotation vs the aim (deg)
			// Heavy Rain
			RE::NiPoint3                     rainCentre;
			double                           soundAt = -1.0;
		};
		std::vector<Volley> g_volleys;

		struct StormStrike
		{
			RE::ActorHandle target;
			double          vfxAt;
			double          hitAt;
			bool            vfxDone = false;
		};
		std::vector<StormStrike>                             g_storms;

		// one art object's 6 swords: their positions last frame, and which (actor, sword) pairs touch / were hit
		struct TrackedSwords
		{
			RE::NiPointer<RE::ModelReferenceEffect> effect;
			double                                  seenAt = -1.0;  // its 3D first found
			std::array<RE::NiPoint3, 6>             prev{};
			bool                                    havePrev = false;
			std::unordered_set<std::uint64_t>       touching;       // orbit: hit on entering
			std::unordered_set<std::uint64_t>       done;           // finish: once per pair
			bool                                    warned = false;
		};
		struct SpiralState
		{
			double        chargeAt = -1.0;  // input pressed: orbit at this time if still held
			bool          active = false;
			double        startedAt = 0.0;
			double        nextDrain = 0.0;
			double        shotSoundAt = -1.0;  // finish sequence
			bool          finishing = false;
			double        finishStartedAt = 0.0;
			TrackedSwords orbit;
			TrackedSwords finish;
			int           orbitHits = 0;
			int           finishHits = 0;
		} g_spiral;

		// the trick sword in flight (only the sword fired by a trick volley counts; a new trick replaces it)
		struct PendingTrick
		{
			Trick                        kind = Trick::kNone;
			double                       firedAt = 0.0;
			RE::NiPoint3                 origin;      // the sword's position when cast
			std::optional<std::uint32_t> projectile;  // its projectile's handle once found
		} g_trick;
		struct Move  // a ref moved towards a point at a speed, every frame
		{
			RE::ObjectRefHandle who;
			RE::NiPoint3        to;
			float               speed;
			double              startedAt;
			bool                toPlayer;  // Trick Grab: the destination follows the player
			// Judgement Cut: keep following the actor (destination = its position + offset) until followUntil
			RE::ActorHandle     follow;
			RE::NiPoint3        followOffset;
			double              followUntil = 0.0;
		};
		std::vector<Move> g_moves;
		double            g_trickFxStart = -1.0;  // Trick Up: player alpha / shader / invisibility on since (< 0: off)
		bool              g_trickJudge = false;   // the trick sword in flight came from a Judgement Cut (no modifier held, maybe free)
		bool              g_judgeAddedFlag = false;  // we added the Trick Up flag for a Judgement Cut volley (and remove it when it fires)
		double            g_judgeLast = -10.0;    // debounce
		double            g_nextJudgeSink = 0.0;

		struct TrackedProjectile
		{
			double       first = 0.0;  // g_time first seen (~launch)
			RE::NiPoint3 origin;       // first seen position
			RE::NiPoint3 last;
			int          still = 0;    // frames in a row without moving (after it left the launch point)
			bool         flew = false; // got kMinTravel from origin
			bool         swapped = false;
		};
		std::unordered_map<std::uint32_t, TrackedProjectile> g_projectiles;  // our sword projectiles by handle
		struct StuckSword  // a projectile stuck in the world and the stuck-sword model replacing it
		{
			RE::ProjectileHandle projectile;
			RE::ObjectRefHandle  model;  // the SSStuckSwordExplosion
			double               placedAt = 0.0;
			bool                 killed = false;
		};
		std::vector<StuckSword>                              g_stuck;
		struct AttachedModel  // stuck-sword model on an actor (temp effect)
		{
			RE::NiPointer<RE::BSTempEffectParticle> effect;
			double                                  spawnedAt;
			bool                                    started = false;
		};
		std::vector<AttachedModel> g_attachedModels;
		std::unordered_map<const RE::NiAVObject*, double> g_attachedSeen;  // stuck sword's 3D -> first seen (handled one frame later)
		std::unordered_map<std::uint32_t, double>         g_watch;         // just-hit actor (handle) -> checked every frame until
		double                                            g_nextSweep = 0.0;

		// sword hits from the TESHitEvent sink (not necessarily on the main thread), handled in Update
		struct Hit
		{
			RE::ObjectRefHandle target;
			RE::FormID          source;
			bool                blocked;
		};
		std::mutex       g_hitLock;
		std::vector<Hit> g_hits;
		struct CloneHit  // the doppelganger clone's Judgement Cut sword (ChaosYamato 0xDCB, cast by the clone) hit an actor
		{
			RE::ObjectRefHandle target;
			RE::ObjectRefHandle cause;
		};
		std::vector<CloneHit> g_cloneHits;  // guarded by g_hitLock, like g_hits
		double                g_cloneLast = -10.0;
		RE::SpellItem* JudgeSpell()  // zzSSJudgeCut: the sword the clone casts on Judgement Cut
		{
			static RE::SpellItem* spell = nullptr;
			if (!spell) {
				spell = RE::TESDataHandler::GetSingleton()->LookupForm<RE::SpellItem>(0xDCB, "ChaosYamato.esp");
			}
			return spell;
		}
		struct Push  // Heavy Rain lock-on hit: launch the target a moment later
		{
			RE::ObjectRefHandle target;
			double              at;
		};
		std::vector<Push> g_pushes;

		// ===== Helpers =====

		template <class T>
		T* Lookup(RE::FormID a_id)
		{
			auto* form = RE::TESDataHandler::GetSingleton()->LookupForm<T>(a_id, Settings::kPlugin);
			if (!form) {
				REX::ERROR("swords: form {:03X} not found in {}", a_id, Settings::kPlugin);
			}
			return form;
		}

		void Delete(RE::TESObjectREFR* a_ref)
		{
			a_ref->Disable();
			a_ref->SetDelete(true);
		}

		RE::MagicCaster* PlayerCaster()
		{
			return RE::PlayerCharacter::GetSingleton()->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
		}

		// sound at a ref, following its 3D
		void PlaySound(RE::BGSSoundDescriptorForm* a_descriptor, RE::TESObjectREFR* a_at)
		{
			auto* audio = RE::BSAudioManager::GetSingleton();
			if (!a_descriptor || !audio || !a_at) {
				return;
			}
			RE::BSSoundHandle handle;
			if (audio->GetSoundHandle(handle, a_descriptor, kSoundFlags)) {
				if (auto* node = a_at->Get3D()) {
					handle.SetObjectToFollow(node);
				} else {
					handle.SetPosition(a_at->GetPosition());
				}
				handle.Play();
			}
		}

		void PlaySound(RE::TESSound* a_sound, RE::TESObjectREFR* a_at)
		{
			if (a_sound) {
				PlaySound(a_sound->descriptor, a_at);
			}
		}

		// sound at a fixed point (a fired sword is hidden at once, its sound must not follow it)
		void PlaySoundAt(RE::BGSSoundDescriptorForm* a_descriptor, const RE::NiPoint3& a_pos)
		{
			auto*             audio = RE::BSAudioManager::GetSingleton();
			RE::BSSoundHandle handle;
			if (a_descriptor && audio && audio->GetSoundHandle(handle, a_descriptor, kSoundFlags)) {
				handle.SetPosition(a_pos);
				handle.Play();
			}
		}

		// ApplyArtObject that returns the new effect: on 1.7.104 the engine function returns a bool, so CommonLib's
		// ModelReferenceEffect* is garbage. The effect is looked up in ProcessLists instead (same art and target, youngest).
		RE::NiPointer<RE::ModelReferenceEffect> ApplyArt(RE::TESObjectREFR* a_ref, RE::BGSArtObject* a_art, float a_duration)
		{
			a_ref->ApplyArtObject(a_art, a_duration);  // return value ignored, see above
			RE::NiPointer<RE::ModelReferenceEffect> found;
			auto*                                   lists = RE::ProcessLists::GetSingleton();
			if (!lists) {
				return found;
			}
			const auto target = a_ref->GetHandle().native_handle();
			lists->ForEachModelEffect([&](RE::ModelReferenceEffect* a_effect) {
				if (a_effect->artObject == a_art && a_effect->target.native_handle() == target && !a_effect->finished &&
					(!found || a_effect->age < found->age)) {
					found.reset(a_effect);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			if (!found) {
				REX::WARN("swords: art object {:08X} applied but its effect not found", a_art->GetFormID());
			}
			return found;
		}

		// angle (pitch x, yaw z; radians, +x = nose down) that points from a_from at a_to
		RE::NiPoint3 AimAt(const RE::NiPoint3& a_from, const RE::NiPoint3& a_to)
		{
			const RE::NiPoint3 d = a_to - a_from;
			return { std::atan2(-d.z, std::sqrt(d.x * d.x + d.y * d.y)), 0.0f, std::atan2(d.x, d.y) };
		}

		// lock-on aim point: the target's torso
		RE::NiPoint3 TorsoOf(RE::Actor* a_target)
		{
			RE::NiPoint3 to = a_target->GetPosition();
			to.z += a_target->GetHeight() * kAimHeight;
			return to;
		}

		// rotation that points the sword model's blade (+Y) along a_dir, without roll. Set on the 3D directly because the engine's
		// rotation from the Euler angles is off at steep pitch.
		RE::NiMatrix3 FacingMatrix(RE::NiPoint3 a_dir)
		{
			a_dir.Unitize();
			RE::NiPoint3 right = a_dir.Cross(RE::NiPoint3(0.0f, 0.0f, 1.0f));
			if (right.Unitize() < 0.001f) {
				right = { 1.0f, 0.0f, 0.0f };  // straight up / down
			}
			const RE::NiPoint3 up = right.Cross(a_dir);
			RE::NiMatrix3      m;
			for (int r = 0; r < 3; ++r) {
				m.entry[r][0] = right[r];
				m.entry[r][1] = a_dir[r];
				m.entry[r][2] = up[r];
			}
			return m;
		}

		// first havok hit on the line a_from -> a_to (projectile layer, ignoring the player), as a fraction of the line
		std::optional<float> Raycast(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_from, const RE::NiPoint3& a_to)
		{
			auto* cell = a_player->GetParentCell();
			auto* world = cell ? cell->GetbhkWorld() : nullptr;
			if (!world) {
				return std::nullopt;
			}
			const float     s = RE::bhkWorld::GetWorldScale();
			RE::bhkPickData pick;
			pick.rayInput.from = RE::hkVector4(a_from.x * s, a_from.y * s, a_from.z * s, 0.0f);
			pick.rayInput.to = RE::hkVector4(a_to.x * s, a_to.y * s, a_to.z * s, 0.0f);
			RE::CFilter filter{};
			a_player->GetCollisionFilterInfo(filter);
			// the player's system group = no collision with the player
			pick.rayInput.filterInfo.filter = (filter.filter & 0xFFFF0000) | static_cast<std::uint32_t>(RE::COL_LAYER::kProjectile);
			{
				RE::BSReadLockGuard lock(world->worldLock);
				world->PickObject(pick);
			}
			if (!pick.rayOutput.HasHit()) {
				return std::nullopt;
			}
			return pick.rayOutput.hitFraction;
		}

		// free aim: the world point under the crosshair (camera ray; the camera looks along its local x axis)
		RE::NiPoint3 CrosshairPoint(RE::PlayerCharacter* a_player)
		{
			RE::NiPoint3 from, fwd;
			if (auto* cam = RE::Main::WorldRootCamera()) {
				from = cam->world.translate;
				fwd = { cam->world.rotate.entry[0][0], cam->world.rotate.entry[1][0], cam->world.rotate.entry[2][0] };
			} else {
				const auto a = a_player->GetAngle();
				from = a_player->GetPosition();
				from.z += a_player->GetHeight() * kHeightFactor;
				fwd = { std::sin(a.z) * std::cos(a.x), std::cos(a.z) * std::cos(a.x), -std::sin(a.x) };
			}
			fwd.Unitize();
			const RE::NiPoint3 to = from + fwd * kAimRange;
			// third person: a hit between the camera and just past the player would turn the swords back -> use the far point
			const float minAhead = (a_player->GetPosition() - from).Dot(fwd) + kMinAimAhead;
			if (const auto hit = Raycast(a_player, from, to); hit && *hit * kAimRange > minAhead) {
				return from + fwd * (*hit * kAimRange);
			}
			return to;
		}

		// ===== Placing swords =====

		struct Placement
		{
			float xMove, zPos, forward;
		};

		// sword j of a row: arcs on both sides of the player round a point at shoulder height in front of them.
		// Even j right, odd j left, in pairs from level at the side upwards.
		Placement RowSlot(int row, std::size_t j)
		{
			const int   perSide = 2 * row + 2;
			const float side = (j % 2 == 0) ? 1.0f : -1.0f;
			const float k = static_cast<float>(j / 2) / static_cast<float>(perSide - 1);
			const float r = kRowRadius1 + kRowRadiusStep * static_cast<float>(row - 1);
			const float arc = RE::deg_to_rad(std::min(kRowArc1 + kRowArcStep * static_cast<float>(row - 1), kRowArcMax));
			return { side * r * std::cos(arc * k), r * std::sin(arc * k), kForward - kRowBackStep * static_cast<float>(row - 1) };
		}

		// the row of Blade Works sword a_index (Blade Works starts at row 2): row number, its first index and size
		struct RowOf
		{
			int         row;
			std::size_t first, size;
		};
		RowOf BladeWorksRow(std::size_t a_index)
		{
			int         row = 2;
			std::size_t first = 0;
			for (;; ++row) {
				const auto inRow = static_cast<std::size_t>(2 * (2 * row + 2));
				if (a_index < first + inRow) {
					return { row, first, inRow };
				}
				first += inRow;
			}
		}

		Placement BladeWorksSlot(std::size_t a_index)
		{
			const auto r = BladeWorksRow(a_index);
			return RowSlot(r.row, a_index - r.first);
		}

		// a hovering sword at (sideways, up, forward) from the player, turned towards the lock-on target, pointing at the target
		// (else at a_aimPoint), plus the spawn VFX
		RE::ObjectRefHandle PlaceSword(float a_xMove, float a_zPos, RE::TESObjectACTI* a_base, RE::PlayerCharacter* a_player, RE::Actor* a_target,
			const RE::NiPoint3& a_aimPoint, float a_forward = kForward)
		{
			RE::NiPoint3 angle = a_player->GetAngle();
			if (a_target) {
				angle.z += RE::deg_to_rad(a_player->GetHeadingAngle(a_target->GetPosition(), false));
			}
			const float  s = std::sin(angle.z), c = std::cos(angle.z);
			const float  zOffset = static_cast<float>(static_cast<int>(a_player->GetHeight() * kHeightFactor));
			RE::NiPoint3 pos = a_player->GetPosition();
			pos.x += s * a_forward + c * a_xMove;
			pos.y += c * a_forward - s * a_xMove;
			pos.z += a_zPos + zOffset;
			angle = AimAt(pos, a_target ? TorsoOf(a_target) : a_aimPoint);

			auto handle = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(a_base, pos, angle, a_player->GetParentCell(),
				a_player->GetWorldspace(), nullptr, nullptr, RE::ObjectRefHandle(), false, true);
			if (auto sword = handle.get(); sword && g_forms.explosion) {
				sword->PlaceObjectAtMe(g_forms.explosion, false);
			}
			return handle;
		}

		// a rain sword at a random point round the rain centre, pointing down, plus the spawn VFX
		void PlaceRainSword(Volley& a_volley, int a_spread)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto  roll = [&] { return static_cast<float>(std::uniform_int_distribution<int>(-a_spread, a_spread)(g_rng)); };
			RE::NiPoint3 pos = a_volley.rainCentre;
			pos.x += roll();
			pos.y += roll();
			auto handle = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(g_forms.rainSword, pos,
				RE::NiPoint3(std::numbers::pi_v<float> / 2.0f, 0.0f, 0.0f), player->GetParentCell(), player->GetWorldspace(), nullptr, nullptr,
				RE::ObjectRefHandle(), false, true);
			if (auto sword = handle.get()) {
				if (g_forms.explosion) {
					sword->PlaceObjectAtMe(g_forms.explosion, false);
				}
				a_volley.swords.push_back(handle);
			}
		}

		// ===== Spawning while Fire is held (Blade Works, Heavy Rain) =====

		// one more Blade Works sword if the cap and magicka allow it
		bool SpawnBladeWorksSword(Volley& a_volley)
		{
			auto*      player = RE::PlayerCharacter::GetSingleton();
			const auto v = Settings::Get();
			auto*      av = static_cast<RE::ActorValueOwner*>(player);
			if (static_cast<int>(a_volley.swords.size()) >= v.mirageBladesMaxNumber ||
				av->GetActorValue(RE::ActorValue::kMagicka) < v.mirageBladeCost) {
				return false;
			}
			const auto at = BladeWorksSlot(a_volley.swords.size());
			RE::Actor* target = TDM::GetTarget();
			a_volley.swords.push_back(PlaceSword(at.xMove, at.zPos, g_forms.bladeWorksSword, player, target,
				target ? TorsoOf(target) : CrosshairPoint(player), at.forward));
			av->DamageActorValue(RE::ActorValue::kMagicka, v.mirageBladeCost);
			return true;
		}

		// instant: every affordable sword at once; else one whole row per interval, only if magicka pays the whole row
		void UpdateBladeWorks(Volley& a_volley)
		{
			if (a_volley.spawnAt < 0.0 || g_time < a_volley.spawnAt) {
				return;
			}
			const auto v = Settings::Get();
			if (v.bladeWorksInstant) {
				auto*       av = static_cast<RE::ActorValueOwner*>(RE::PlayerCharacter::GetSingleton());
				const auto  affordable = v.mirageBladeCost > 0.0f ? static_cast<int>(av->GetActorValue(RE::ActorValue::kMagicka) / v.mirageBladeCost) : v.mirageBladesMaxNumber;
				const auto  count = static_cast<std::size_t>(std::max(0, std::min(v.mirageBladesMaxNumber, affordable)));
				while (a_volley.swords.size() < count && SpawnBladeWorksSword(a_volley)) {}
				a_volley.spawnAt = -1.0;
			} else {
				// the rest of the current row, capped at MirageBladesMaxNumber
				const auto n = a_volley.swords.size();
				const auto r = BladeWorksRow(n);
				const auto end = std::min(r.first + r.size, static_cast<std::size_t>(std::max(0, v.mirageBladesMaxNumber)));
				auto*      av = static_cast<RE::ActorValueOwner*>(RE::PlayerCharacter::GetSingleton());
				if (end > n && av->GetActorValue(RE::ActorValue::kMagicka) >= v.mirageBladeCost * static_cast<float>(end - n)) {
					while (a_volley.swords.size() < end && SpawnBladeWorksSword(a_volley)) {}
					a_volley.spawnAt += kBladeWorksRowInterval;
				} else {
					a_volley.spawnAt = -1.0;  // cap reached or the next row unaffordable; the swords hover until release
				}
			}
			if (a_volley.spawnAt < 0.0) {
				REX::INFO("swords: Blade Works {} swords", a_volley.swords.size());
			}
		}

		// one more rain sword if the cap and magicka allow it; the spawn sound comes with the first
		bool SpawnRainSword(Volley& a_volley, int a_spread)
		{
			auto*      player = RE::PlayerCharacter::GetSingleton();
			const auto v = Settings::Get();
			auto*      av = static_cast<RE::ActorValueOwner*>(player);
			if (static_cast<int>(a_volley.swords.size()) >= v.rainBladesMaxNumber || av->GetActorValue(RE::ActorValue::kMagicka) < v.mirageBladeCost) {
				return false;
			}
			const bool first = a_volley.swords.empty();
			PlaceRainSword(a_volley, a_spread);
			av->DamageActorValue(RE::ActorValue::kMagicka, v.mirageBladeCost);
			if (first && g_forms.rainSound) {
				PlaySound(g_forms.rainSound, player);
			}
			return true;
		}

		// not instant: one more sword per interval; the spread grows with the count
		void UpdateHeavyRain(Volley& a_volley)
		{
			if (a_volley.spawnAt < 0.0 || g_time < a_volley.spawnAt) {
				return;
			}
			if (SpawnRainSword(a_volley, 3 * static_cast<int>(a_volley.swords.size() + 1))) {
				a_volley.spawnAt += kRainSwordInterval;
			} else {
				a_volley.spawnAt = -1.0;
				REX::INFO("swords: Heavy Rain {} swords", a_volley.swords.size());
			}
		}

		// ===== Aiming hovering swords =====

		// the volley's live swords with their positions
		std::vector<std::pair<RE::NiPointer<RE::TESObjectREFR>, RE::NiPoint3>> LiveSwords(const Volley& a_volley)
		{
			std::vector<std::pair<RE::NiPointer<RE::TESObjectREFR>, RE::NiPoint3>> out;
			for (const auto& handle : a_volley.swords) {
				if (auto sword = handle.get()) {
					const auto pos = sword->GetPosition();
					out.emplace_back(std::move(sword), pos);
				}
			}
			return out;
		}

		// free aim: one aim point per sword round a_point, mirroring the swords' layout, so several swords don't converge in one point
		std::vector<RE::NiPoint3> SpreadPoints(const std::vector<std::pair<RE::NiPointer<RE::TESObjectREFR>, RE::NiPoint3>>& a_swords,
			const RE::NiPoint3& a_point)
		{
			std::vector<RE::NiPoint3> out(a_swords.size(), a_point);
			if (a_swords.size() < 2) {
				return out;
			}
			RE::NiPoint3 centre;
			for (const auto& s : a_swords) {
				centre += s.second;
			}
			centre /= static_cast<float>(a_swords.size());
			RE::NiPoint3 dir = a_point - centre;
			if (dir.Unitize() < 1.0f) {
				return out;
			}
			RE::NiPoint3 right = dir.Cross(RE::NiPoint3(0.0f, 0.0f, 1.0f));
			if (right.Unitize() < 0.001f) {
				right = { 1.0f, 0.0f, 0.0f };  // aiming straight up / down
			}
			const RE::NiPoint3 up = right.Cross(dir);
			float maxR = 0.0f, maxU = 0.0f;
			for (const auto& s : a_swords) {
				const auto d = s.second - centre;
				maxR = std::max(maxR, std::abs(d.Dot(right)));
				maxU = std::max(maxU, std::abs(d.Dot(up)));
			}
			for (std::size_t i = 0; i < a_swords.size(); ++i) {
				const auto d = a_swords[i].second - centre;
				if (maxR > 1.0f) {
					out[i] += right * (d.Dot(right) / maxR * kSpreadSide);
				}
				if (maxU > 1.0f) {
					out[i] += up * (d.Dot(up) / maxU * kSpreadUp);
				}
			}
			return out;
		}

		// every frame while hovering: point the swords at the lock-on target or their crosshair point
		// (data angle for when the 3D is rebuilt, plus the 3D's rotation set directly)
		void Track(Volley& a_volley, const RE::NiPoint3& a_point, bool a_spread)
		{
			const auto swords = LiveSwords(a_volley);
			const auto points = a_spread ? SpreadPoints(swords, a_point) : std::vector<RE::NiPoint3>(swords.size(), a_point);
			for (std::size_t i = 0; i < swords.size(); ++i) {
				auto&      sword = swords[i].first;
				const auto want = AimAt(swords[i].second, points[i]);
				const auto have = sword->GetAngle();
				const auto diff = [](float a, float b) { return std::abs(std::remainder(a - b, 2.0f * std::numbers::pi_v<float>)); };
				if (diff(want.x, have.x) > kTrackEpsilon || diff(want.z, have.z) > kTrackEpsilon) {
					sword->SetAngle(want);
				}
				auto* node = sword->Get3D();
				if (!node) {
					continue;
				}
				const auto m = FacingMatrix(points[i] - swords[i].second);
				float      delta = 0.0f;
				for (int r = 0; r < 3; ++r) {
					for (int c = 0; c < 3; ++c) {
						delta = std::max(delta, std::abs(node->local.rotate.entry[r][c] - m.entry[r][c]));
					}
				}
				if (delta > 0.001f) {
					// diagnostics: how far the engine's blade axis was off (logged at fire)
					const RE::NiPoint3 engineDir(node->local.rotate.entry[0][1], node->local.rotate.entry[1][1], node->local.rotate.entry[2][1]);
					const RE::NiPoint3 wantDir(m.entry[0][1], m.entry[1][1], m.entry[2][1]);
					const float        cosA = std::clamp(engineDir.Dot(wantDir), -1.0f, 1.0f);
					a_volley.maxFacingError = std::max(a_volley.maxFacingError, RE::rad_to_deg(std::acos(cosA)));
					node->local.rotate = m;
					RE::NiUpdateData ctx;
					node->Update(ctx);
				}
			}
		}

		// ===== Firing =====

		// cast the sword's spell from the sword at a_castAt (lock-on target or aim marker), then hide the sword.
		// A spell, not a weapon shot: its arrow-type projectile impales NPCs and gets the damage setting.
		void FireSword(RE::TESObjectREFR* a_sword, RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_castAt, bool a_weapon, bool a_sound,
			RE::SpellItem* a_spell)
		{
			if (a_sound) {
				PlaySoundAt(g_forms.shotSound, a_sword->GetPosition());
			}
			if (a_weapon) {
				REX::WARN("swords: FireSword with a weapon is no longer supported");
			} else if (auto* caster = a_sword->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant); caster && a_castAt) {
				caster->CastSpellImmediate(a_spell, false, a_castAt, 1.0f, false, 0.0f, a_player);
			}
			a_sword->SetScale(0.0f);
		}

		// the same for a rain sword: cast at the marker below it
		void FireRainSword(RE::TESObjectREFR* a_sword, RE::TESObjectREFR* a_castAt, RE::SpellItem* a_spell)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (auto* caster = a_sword->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant); caster && a_castAt && a_spell) {
				caster->CastSpellImmediate(a_spell, false, a_castAt, 1.0f, false, 0.0f, player);
			}
			a_sword->SetScale(0.0f);
		}

		// first call: pick each sword's cast target and the launch order; every call: launch the swords that are due.
		// Swords of one volley launch over several frames (random order), each with its own spell copy, so every hit counts.
		void FireVolley(Volley& a_volley)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!a_volley.firing) {
				a_volley.firing = true;
				RE::Actor* target = TDM::GetTarget();
				// a trick sword = a Mirage sword fired while exactly one trick flag is held (both = neither, as in the spell's conditions)
				const bool up = g_forms.trickUpFlag && player->HasSpell(g_forms.trickUpFlag);
				const bool grab = g_forms.trickGrabFlag && player->HasSpell(g_forms.trickGrabFlag);
				if (a_volley.kind == Kind::Mirage && up != grab) {
					a_volley.trick = up ? Trick::kUp : Trick::kGrab;
				}
				if (a_volley.judge && g_judgeAddedFlag && g_forms.trickUpFlag) {
					player->RemoveSpell(g_forms.trickUpFlag);  // only needed for the line above
					g_judgeAddedFlag = false;
				}
				const bool rain = a_volley.kind == Kind::HeavyRain;
				a_volley.weapon = false;
				auto swords = LiveSwords(a_volley);
				if (rain && target && static_cast<int>(swords.size()) > kRainManySwords && g_forms.rainSpell) {
					// extra hit on the lock-on target, cast from the first sword
					if (auto* caster = swords.front().first->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
						caster->CastSpellImmediate(g_forms.rainSpell, false, target, 1.0f, false, 0.0f, player);
					}
				}
				// cast targets: the lock-on target; rain: a marker straight below each sword; free aim: a marker per sword round the crosshair
				// (a spell cast from an activator without a target always flies in the same world direction)
				std::vector<RE::ObjectRefHandle> castAt(swords.size(), target ? target->CreateRefHandle() : RE::ObjectRefHandle());
				if (rain && g_forms.marker) {
					for (std::size_t i = 0; i < swords.size(); ++i) {
						const auto below = swords[i].first->GetPosition() - RE::NiPoint3(0.0f, 0.0f, kRainAimDepth);
						auto handle = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(g_forms.marker, below, RE::NiPoint3(),
							player->GetParentCell(), player->GetWorldspace(), nullptr, nullptr, RE::ObjectRefHandle(), false, true);
						castAt[i] = handle;
						if (handle.get()) {
							a_volley.aimMarkers.push_back(handle);
						}
					}
				} else if (!target && g_forms.marker && !swords.empty()) {
					const auto centre = CrosshairPoint(player);
					const auto points = SpreadPoints(swords, centre);
					for (std::size_t i = 0; i < swords.size(); ++i) {
						auto handle = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(g_forms.marker, points[i], RE::NiPoint3(),
							player->GetParentCell(), player->GetWorldspace(), nullptr, nullptr, RE::ObjectRefHandle(), false, true);
						if (handle.get()) {
							castAt[i] = handle;
							a_volley.aimMarkers.push_back(handle);
						}
					}
					REX::INFO("swords: free aim at ({:.0f}, {:.0f}, {:.0f}), {:.0f} from the player, {} of {} markers placed", centre.x, centre.y,
						centre.z, centre.GetDistance(player->GetPosition()), a_volley.aimMarkers.size(), swords.size());
				}
				std::vector<std::size_t> order(swords.size());
				for (std::size_t i = 0; i < order.size(); ++i) {
					order[i] = i;
				}
				if (a_volley.kind != Kind::Mirage) {
					std::ranges::shuffle(order, g_rng);
				}
				for (const auto i : order) {
					a_volley.queue.push_back(swords[i].first->CreateRefHandle());
					a_volley.queueCastAt.push_back(castAt[i]);
				}
				if (a_volley.kind == Kind::BladeWorks && !a_volley.queue.empty()) {
					PlaySound(g_forms.bladeWorksShot, player);
				}
				if (a_volley.maxFacingError > 1.0f) {
					REX::INFO("swords: facing: engine rotation was up to {:.0f} deg off the aim (fixed by setting the matrix)", a_volley.maxFacingError);
				}
			}
			const double n = static_cast<double>(std::max<std::size_t>(a_volley.queue.size(), 1));
			const double interval = a_volley.kind == Kind::Blistering ? kBlisteringInterval :
			                        a_volley.kind == Kind::HeavyRain  ? kRainSpread / n :
			                        a_volley.kind == Kind::BladeWorks ? kBladeWorksSpread / n :
			                                                            0.0;
			while (a_volley.fired < a_volley.queue.size() && g_time >= a_volley.fireAt + interval * static_cast<double>(a_volley.fired)) {
				const auto i = a_volley.fired++;
				auto       sword = a_volley.queue[i].get();
				auto       at = a_volley.queueCastAt[i].get();
				if (!sword || (!at && !a_volley.weapon)) {
					continue;  // deleted meanwhile / target gone
				}
				const auto pos = sword->GetPosition();
				if (at && a_volley.kind != Kind::HeavyRain) {  // rain swords keep pointing down
					// point along the line it will fly (the target may have moved)
					auto* actor = at->As<RE::Actor>();
					sword->SetAngle(AimAt(pos, actor ? TorsoOf(actor) : at->GetPosition()));
				}
				if (a_volley.kind == Kind::HeavyRain) {
					FireRainSword(sword.get(), at.get(), g_forms.rainSpells[i % g_forms.rainSpells.size()]);
				} else {
					auto* spell = g_forms.spells[i % g_forms.spells.size()];
					FireSword(sword.get(), player, at.get(), a_volley.weapon, i < kMaxShotSounds, spell ? spell : g_forms.spell);
					if (a_volley.trick != Trick::kNone) {
						g_trick = { a_volley.trick, g_time, pos, std::nullopt };
						g_trickJudge = a_volley.judge;
						REX::INFO("swords: Trick {} sword fired", a_volley.trick == Trick::kUp ? "Up" : "Grab");
					}
				}
			}
			if (a_volley.fired >= a_volley.queue.size()) {
				a_volley.removeAt = g_time + kDespawnAfter;
			}
		}

		// ===== Tricks: Trick Up (teleport to the sword / hit actor), Trick Grab (pull the hit actor) =====

		bool TrickFlagHeld(Trick a_kind)
		{
			auto* flag = a_kind == Trick::kUp ? g_forms.trickUpFlag : g_forms.trickGrabFlag;
			return flag && RE::PlayerCharacter::GetSingleton()->HasSpell(flag);
		}

		void PayTrick(bool a_judge = false)
		{
			if (a_judge && Settings::Get().judgeFree) {
				return;
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			static_cast<RE::ActorValueOwner*>(player)->DamageActorValue(RE::ActorValue::kMagicka,
				player->GetActorValueMax(RE::ActorValue::kMagicka) * kTrickCost);
		}

		// Trick Grab's destination
		RE::NiPoint3 PlayerFront()
		{
			auto*       player = RE::PlayerCharacter::GetSingleton();
			const float z = player->GetAngle().z;
			return player->GetPosition() + RE::NiPoint3(std::sin(z), std::cos(z), 0.0f) * kTrickGrabFront;
		}

		// move a ref to a_to at a_speed (done in UpdateMoves); replaces a move of the same ref
		void StartMove(RE::TESObjectREFR* a_ref, const RE::NiPoint3& a_to, float a_speed, bool a_toPlayer)
		{
			const auto handle = a_ref->GetHandle();
			std::erase_if(g_moves, [&](const Move& a_m) { return a_m.who.native_handle() == handle.native_handle(); });
			g_moves.push_back({ handle, a_to, a_speed, g_time, a_toPlayer });
		}

		void EndTrickFx()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			g_trickFxStart = -1.0;
			if (g_forms.trickInvis && player->HasSpell(g_forms.trickInvis)) {
				player->RemoveSpell(g_forms.trickInvis);
			}
			player->SetAlpha(1.0f);
		}

		// dash to a_to: sound, half transparent, shader, invisibility
		void TrickUp(const RE::NiPoint3& a_to, std::string_view a_what, bool a_judge = false)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			PlaySound(g_forms.trickUpSound, player);
			player->SetAlpha(0.5f);
			if (g_forms.trickShader) {
				player->ApplyEffectShader(g_forms.trickShader, static_cast<float>(kTrickFxTime));
			}
			if (g_forms.trickInvis && !player->HasSpell(g_forms.trickInvis)) {
				player->AddSpell(g_forms.trickInvis);
			}
			g_trickFxStart = g_time;
			REX::INFO("swords: Trick Up to {} ({:.0f} away)", a_what, a_to.GetDistance(player->GetPosition()));
			StartMove(player, a_to, kTrickUpSpeed, false);
			PayTrick(a_judge);
		}

		// Trick Up at an actor: stop in front of it, not inside it
		void TrickUpToActor(RE::Actor* a_target, bool a_judge = false)
		{
			const auto   from = RE::PlayerCharacter::GetSingleton()->GetPosition();
			auto         to = a_target->GetPosition();
			RE::NiPoint3 d(to.x - from.x, to.y - from.y, 0.0f);
			const float  len = d.Length();
			const auto   bmin = a_target->GetBoundMin(), bmax = a_target->GetBoundMax();
			const float  radius = std::clamp(0.5f * std::max(bmax.x - bmin.x, bmax.y - bmin.y), 15.0f, 150.0f);
			if (len > 1.0f) {
				to -= d * (std::min(radius + kTrickStandOff, len) / len);
			}
			TrickUp(to, a_target->GetName(), a_judge);
			if (a_judge) {
				const auto v = Settings::Get();
				if (v.judgeFollow && v.judgeFollowTime > 0.0f) {
					auto* player = RE::PlayerCharacter::GetSingleton();
					for (auto& m : g_moves) {
						if (m.who.native_handle() == player->GetHandle().native_handle()) {
							m.follow = a_target->GetHandle();
							m.followOffset = to - a_target->GetPosition();
							m.followUntil = std::min(g_time + static_cast<double>(v.judgeFollowTime), m.startedAt + kTrickMaxMove);
						}
					}
				}
			}
		}

		// pull the target in front of the player: VFX, sound, optional forced stagger (the normal stagger is the sword spell's trick effect)
		void TrickGrab(RE::Actor* a_target)
		{
			if (auto* vfx = g_forms.trickWarpVfx) {
				if (vfx->data.artObject) {
					a_target->ApplyArtObject(vfx->data.artObject, kWarpVfxDuration);  // return value unusable on 1.7.104 (see ApplyArt)
				}
				if (vfx->data.effectShader) {
					a_target->ApplyEffectShader(vfx->data.effectShader, kWarpVfxDuration);
				}
			}
			PlaySound(g_forms.trickGrabSound, a_target);
			if (Settings::Get().mirageBladeForceStagger && !a_target->IsDead()) {
				a_target->SetGraphVariableFloat("staggerMagnitude", kForcedStagger);
				a_target->NotifyAnimationGraph("staggerStart");
			}
			REX::INFO("swords: Trick Grab pulls {} ({:.0f} away)", a_target->GetName(),
				a_target->GetPosition().GetDistance(RE::PlayerCharacter::GetSingleton()->GetPosition()));
			StartMove(a_target, PlayerFront(), kTrickGrabSpeed, true);
			PayTrick();
		}

		// the trick sword hit an actor (a_target) or stuck in the world (at a_at, flown from a_origin)
		void ResolveTrick(RE::Actor* a_target, const RE::NiPoint3& a_at, const RE::NiPoint3& a_origin)
		{
			const auto kind = g_trick.kind;
			const bool judge = g_trickJudge;  // Judgement Cut: no modifier to check
			g_trick = {};
			g_trickJudge = false;
			if (!judge && !TrickFlagHeld(kind)) {
				REX::INFO("swords: Trick {} cancelled (modifier released)", kind == Trick::kUp ? "Up" : "Grab");
			} else if (a_target) {
				if (judge && kind == Trick::kUp && Settings::Get().judgeLaunch) {
					// Bono's 1.6 sword carried zzblowup2 (the launch Air Lock lifts); ours doesn't: cast Blowup2 Aim (ChaosYamato 0xE66, which picks
					// the TDM lock-on target, else the nearest hostile) at the hit actor
					static RE::SpellItem* blowup2 = RE::TESDataHandler::GetSingleton()->LookupForm<RE::SpellItem>(0xE66, "ChaosYamato.esp");
					auto*                 player = RE::PlayerCharacter::GetSingleton();
					if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant); caster && blowup2) {
						caster->CastSpellImmediate(blowup2, false, a_target, 1.0f, false, 0.0f, player);
					} else {
						REX::WARN("swords: Judgement Cut launch: ChaosYamato.esp Blowup2 Aim (0xE66) not found");
					}
				}
				kind == Trick::kUp ? TrickUpToActor(a_target, judge) : TrickGrab(a_target);
			} else if (kind == Trick::kUp) {
				auto dir = a_at - a_origin;
				dir.Unitize();
				TrickUp(a_at - dir * kTrickStandOff, "the sword", judge);
			}  // Trick Grab into the world: nothing
		}

		// the actor (not the player) whose body (upright cylinder) is nearest a_p within kTrickActorRange.
		// Finds what a vanished trick projectile went into: an impaling projectile ends, and may send no hit event.
		RE::Actor* ActorNear(const RE::NiPoint3& a_p)
		{
			auto*      player = RE::PlayerCharacter::GetSingleton();
			auto*      lists = RE::ProcessLists::GetSingleton();
			RE::Actor* best = nullptr;
			float      bestDist = kTrickActorRange;
			if (!lists) {
				return nullptr;
			}
			for (const auto& handle : lists->highActorHandles) {
				auto actor = handle.get();
				if (!actor || actor.get() == player || !actor->Is3DLoaded()) {
					continue;
				}
				const auto  pos = actor->GetPosition();
				const auto  bmin = actor->GetBoundMin(), bmax = actor->GetBoundMax();
				const float radius = std::clamp(0.5f * std::max(bmax.x - bmin.x, bmax.y - bmin.y), 15.0f, 150.0f);
				const float horiz = std::max(0.0f, std::hypot(a_p.x - pos.x, a_p.y - pos.y) - radius);
				const float dz = std::clamp(a_p.z, pos.z, pos.z + std::max(actor->GetHeight(), 50.0f)) - a_p.z;
				if (const float d = std::hypot(horiz, dz); d < bestDist) {
					bestDist = d;
					best = actor.get();
				}
			}
			return best;
		}

		// every frame: moves, the end of Trick Up's effects, lost trick swords
		void UpdateMoves()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			std::erase_if(g_moves, [&](const Move& a_m) {
				auto ref = a_m.who.get();
				if (!ref || !ref->Is3DLoaded()) {
					return true;
				}
				auto        to = a_m.toPlayer ? PlayerFront() : a_m.to;
				bool        following = false;
				if (a_m.followUntil > g_time) {
					if (auto followed = a_m.follow.get()) {
						to = followed->GetPosition() + a_m.followOffset;  // an actor launched upward (Air Lock): go up with it
						following = true;
					}
				}
				auto        pos = ref->GetPosition();
				const auto  d = to - pos;
				const float dist = d.Length();
				const float step = a_m.speed * static_cast<float>(g_dt);
				const bool  arrived = dist <= step;
				const bool  done = (arrived && !following) || g_time - a_m.startedAt >= kTrickMaxMove;
				pos = (done || arrived) ? to : pos + d * (step / dist);
				if (auto* actor = ref->As<RE::Actor>()) {
					actor->SetPosition(pos, true);
				} else {
					ref->SetPosition(pos);
				}
				if (done && ref.get() == player && g_trickFxStart >= 0.0 && g_forms.trickShader) {
					player->ApplyEffectShader(g_forms.trickShader, static_cast<float>(kTrickFxTime));  // again on arrival
				}
				return done;
			});
			if (g_trickFxStart >= 0.0 && g_time - g_trickFxStart >= kTrickFxTime &&
				std::ranges::none_of(g_moves, [&](const Move& a_m) { return a_m.who.get().get() == player; })) {
				EndTrickFx();
			}
			if (g_trick.kind != Trick::kNone && g_time - g_trick.firedAt > kMaxFlight + 0.5) {
				g_trick = {};  // the sword was lost (no hit, never stuck)
			}
		}

		// ===== Stuck swords =====
		// In the world: a sword projectile that stopped is swapped for the stuck-sword model (live flames, then fade).
		// In an actor (attached arrow): hidden; on NPCs the same model follows its node as a temp effect.

		// every frame: track our projectiles, swap stuck ones, and find the trick sword's projectile.
		// Uses only the refs' position / angle / 3D and base object (no Projectile members).
		void UpdateProjectiles()
		{
			auto* manager = RE::Projectile::Manager::GetSingleton();
			if (manager && g_forms.swordProjectile) {
				std::vector<RE::ProjectileHandle> ours;
				{
					RE::BSSpinLockGuard lock(manager->projectileLock);
					for (auto* list : { &manager->unlimited, &manager->limited, &manager->pending }) {
						for (const auto& handle : *list) {
							if (auto proj = handle.get(); proj && proj->GetBaseObject() == g_forms.swordProjectile) {
								ours.push_back(handle);
							}
						}
					}
				}
				std::unordered_map<std::uint32_t, TrackedProjectile> seen;
				for (const auto& handle : ours) {
					auto proj = handle.get();
					if (!proj) {
						continue;
					}
					const auto key = handle.native_handle();
					const auto it = g_projectiles.find(key);
					const auto pos = proj->GetPosition();
					auto       t = it != g_projectiles.end() ? it->second : TrackedProjectile{ g_time, pos, pos };
					if (it == g_projectiles.end() && g_trick.kind != Trick::kNone && !g_trick.projectile &&
						g_time - g_trick.firedAt <= kTrickMatchTime && pos.GetDistance(g_trick.origin) <= kTrickMatchRadius) {
						g_trick.projectile = key;  // the trick sword's projectile
					}
					t.flew = t.flew || pos.GetDistance(t.origin) >= kMinTravel;
					if (it != g_projectiles.end() && !t.swapped && t.flew) {
						t.still = pos.GetDistance(t.last) < kStillDistance ? t.still + 1 : 0;
					}
					t.last = pos;
					if (!t.swapped && t.still >= 2 && proj->Get3D() && g_forms.stuckExplosion) {
						t.swapped = true;
						if (g_trick.projectile == key) {
							ResolveTrick(nullptr, pos, t.origin);  // Trick Up: to where the sword stuck
						}
						if (auto model = proj->PlaceObjectAtMe(g_forms.stuckExplosion, false)) {
							model->SetAngle(proj->GetAngle());
							REX::INFO("swords: stuck model at ({:.0f}, {:.0f}, {:.0f}), {:.0f} from launch, {:.2f} s after launch", pos.x, pos.y,
								pos.z, pos.GetDistance(t.origin), g_time - t.first);
							g_stuck.push_back({ handle, model->CreateRefHandle(), g_time, false });
						} else {
							proj->Kill();
						}
					} else if (!t.swapped && g_time - t.first >= kMaxFlight) {
						proj->Kill();
						continue;
					}
					seen.emplace(key, t);
				}
				// the trick sword's projectile ended without sticking in the world: it went into an actor (or was lost)
				if (g_trick.projectile && !seen.contains(*g_trick.projectile)) {
					if (const auto old = g_projectiles.find(*g_trick.projectile); old != g_projectiles.end()) {
						if (auto* actor = ActorNear(old->second.last)) {
							ResolveTrick(actor, actor->GetPosition(), old->second.origin);
						} else {
							REX::INFO("swords: Trick sword ended without a hit");
							g_trick = {};
						}
					}
				}
				g_projectiles = std::move(seen);
			}
			std::erase_if(g_stuck, [](StuckSword& a_s) {
				auto model = a_s.model.get();
				if (!a_s.killed && (!model || model->Get3D() || g_time - a_s.placedAt >= kKillAfterSwapMax)) {
					if (auto proj = a_s.projectile.get()) {
						proj->Kill();
					}
					a_s.killed = true;
				}
				if (g_time - a_s.placedAt >= kStuckModelTime) {
					if (model) {
						Delete(model.get());
					}
					return true;
				}
				return false;
			});
		}

		// hide an actor's stuck swords; on an NPC the stuck-sword model takes their place. Returns how many were handled.
		int HandleAttachedSwords(RE::Actor* a_actor, bool a_isPlayer)
		{
			auto* arrows = a_actor->extraList.GetByType<RE::ExtraAttachedArrows3D>();
			if (!arrows) {
				return 0;
			}
			int n = 0;
			for (auto& item : arrows->data) {
				auto* obj = item.arrow3D.get();
				if (!obj || item.source != g_forms.swordProjectile || obj->GetAppCulled()) {
					continue;
				}
				if (!a_isPlayer) {
					// still pulled by Trick Grab: the model would attach at a wrong offset -> wait until the move ended
					const auto self = a_actor->GetHandle().native_handle();
					if (std::ranges::any_of(g_moves, [&](const Move& a_m) { return a_m.who.native_handle() == self; })) {
						continue;
					}
					// the arrow's world transform is valid from the frame after it appeared
					const auto [it, added] = g_attachedSeen.try_emplace(obj, g_time);
					if (added || it->second == g_time) {
						continue;
					}
					g_attachedSeen.erase(it);
					auto*       cell = a_actor->GetParentCell();
					const char* model = g_forms.stuckExplosion ? g_forms.stuckExplosion->GetModel() : nullptr;
					RE::NiAVObject* follow = obj->parent ? static_cast<RE::NiAVObject*>(obj->parent) : a_actor->Get3D();
					if (cell && model && *model && follow) {
						// on 1.7.104 Spawn does return the new effect
						if (auto* effect = RE::BSTempEffectParticle::Spawn(cell, static_cast<float>(kStuckModelTime), model, obj->world.rotate,
								obj->world.translate, obj->world.scale, kTempEffectFlags, follow)) {
							g_attachedModels.push_back({ RE::NiPointer<RE::BSTempEffectParticle>(effect), g_time });
						}
					}
				}
				obj->SetAppCulled(true);
				++n;
			}
			return n;
		}

		// the player every frame; NPCs every kAttachedSweep, just-hit ones every frame
		void UpdateAttachedSwords()
		{
			if (!g_forms.swordProjectile) {
				return;
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (const int n = HandleAttachedSwords(player, true)) {
				REX::INFO("swords: cleared {} sword(s) stuck in the player", n);
			}
			std::erase_if(g_watch, [](const auto& a_e) { return g_time > a_e.second; });
			std::erase_if(g_attachedSeen, [](const auto& a_e) { return g_time - a_e.second > 1.0; });
			const bool sweep = g_time >= g_nextSweep;
			if (sweep) {
				g_nextSweep = g_time + kAttachedSweep;
			} else if (g_watch.empty() && g_attachedSeen.empty()) {
				return;
			}
			auto* lists = RE::ProcessLists::GetSingleton();
			if (!lists) {
				return;
			}
			for (const auto& handle : lists->highActorHandles) {
				if (!sweep && !g_watch.contains(handle.native_handle()) && g_attachedSeen.empty()) {
					continue;
				}
				auto actor = handle.get();
				if (!actor || actor.get() == player || !actor->Is3DLoaded()) {
					continue;
				}
				if (const int n = HandleAttachedSwords(actor.get(), false)) {
					REX::INFO("swords: {} sword(s) stuck in {}: fading model", n, actor->GetName());
				}
			}
		}

		// a temp effect doesn't start the NIF's animation (an explosion does): start it once loaded, end the effect after kStuckModelTime
		void UpdateAttachedModels()
		{
			std::erase_if(g_attachedModels, [](AttachedModel& a_m) {
				auto* effect = a_m.effect.get();
				auto* obj = effect ? effect->particleObject.get() : nullptr;
				if (!a_m.started && obj) {
					a_m.started = true;
					auto*                     manager = netimmerse_cast<RE::NiControllerManager*>(obj->GetControllers());
					RE::NiControllerSequence* seq = manager ? manager->GetSequenceByName("SpecialIdle_AreaEffect") : nullptr;
					if (manager && !seq && !manager->stringMap.empty()) {
						seq = manager->stringMap.begin()->second;
					}
					const bool ok = seq && seq->Activate(0, false, 1.0f, 0.0f, nullptr, false);
					REX::INFO("swords: stuck model on actor: sequence {}{}", seq ? seq->name.c_str() : "(none)", ok ? " started" : " NOT started");
				}
				if (g_time - a_m.spawnedAt >= kStuckModelTime) {
					if (obj) {
						obj->SetAppCulled(true);
					}
					if (effect) {
						effect->lifetime = 0.0f;  // the temp effect manager removes it on its next update
					}
					return true;
				}
				return false;
			});
		}

		// ===== Hits =====
		// Damage, the stagger chance and XP stay in the ESP's spells. Here: the forced stagger option, Heavy Rain's slow time and
		// launch, and the trick sword's hit.

		// a single sword's hit (one that has the stagger chance)
		bool IsSwordHit(RE::FormID a_source)
		{
			const auto is = [&](const RE::TESForm* a_form) { return a_form && a_form->GetFormID() == a_source; };
			return std::ranges::any_of(g_forms.spells, is) || std::ranges::any_of(g_forms.rainSpells, is) || is(g_forms.rainSpell) ||
			       is(g_forms.spiralOrbitHit);
		}

		// queues the player's sword hits for ProcessHits
		struct HitSink : RE::BSTEventSink<RE::TESHitEvent>
		{
			static HitSink* GetSingleton()
			{
				static HitSink sink;
				return &sink;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* a_event, RE::BSTEventSource<RE::TESHitEvent>*) override
			{
				// the clone's Judgement Cut sword (not the player's): queued for ProcessCloneHits
				if (a_event && a_event->target && a_event->target->Is(RE::FormType::ActorCharacter) && a_event->cause &&
					a_event->cause.get() != RE::PlayerCharacter::GetSingleton()) {
					if (const auto* spell = JudgeSpell(); spell && spell->GetFormID() == a_event->source) {
						std::scoped_lock lock(g_hitLock);
						g_cloneHits.push_back({ a_event->target->GetHandle(), a_event->cause->GetHandle() });
					}
					return RE::BSEventNotifyControl::kContinue;
				}
				if (!a_event || !a_event->target || !a_event->target->Is(RE::FormType::ActorCharacter) ||
					a_event->cause.get() != RE::PlayerCharacter::GetSingleton()) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto is = [&](const RE::TESForm* a_form) { return a_form && a_form->GetFormID() == a_event->source; };
				if (IsSwordHit(a_event->source) || is(g_forms.spiralFinish) || is(g_forms.stormSpell)) {
					std::scoped_lock lock(g_hitLock);
					g_hits.push_back({ a_event->target->GetHandle(), a_event->source, a_event->flags.any(RE::TESHitEvent::Flag::kHitBlocked) });
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		// the doppelganger clone's Judgement Cut sword hit an enemy: dash the clone to the far side of it (Bono's CloneTrick),
		// the sword's own zzblowup2 effect launches the enemy
		void ProcessCloneHits()
		{
			std::vector<CloneHit> hits;
			{
				std::scoped_lock lock(g_hitLock);
				hits.swap(g_cloneHits);
			}
			if (hits.empty()) {
				return;
			}
			const auto v = Settings::Get();
			auto*      player = RE::PlayerCharacter::GetSingleton();
			for (const auto& h : hits) {
				auto  targetRef = h.target.get();
				auto  cloneRef = h.cause.get();
				auto* target = targetRef ? targetRef->As<RE::Actor>() : nullptr;
				auto* clone = cloneRef ? cloneRef->As<RE::Actor>() : nullptr;
				if (!v.judgeCut || !v.judgeCloneTrick || !target || !clone || clone == player || target == player || clone->IsDead()) {
					continue;
				}
				if (g_time - g_cloneLast < 0.3) {
					continue;  // the spell's two effects send one hit event each
				}
				g_cloneLast = g_time;
				const auto   t = target->GetPosition();
				const auto   p = player->GetPosition();
				RE::NiPoint3 d(t.x - p.x, t.y - p.y, 0.0f);
				float        len = d.Length();
				if (len < 1.0f) {
					const float z = player->GetAngle().z;
					d = RE::NiPoint3(std::sin(z), std::cos(z), 0.0f);
					len = 1.0f;
				}
				const auto dest = t + d * (v.judgeCloneSide / len);  // behind the enemy, opposite the player
				StartMove(clone, dest, kTrickUpSpeed, false);
				if (v.judgeFollow && v.judgeFollowTime > 0.0f) {
					for (auto& m : g_moves) {
						if (m.who.native_handle() == clone->GetHandle().native_handle()) {
							m.follow = target->GetHandle();
							m.followOffset = dest - t;
							m.followUntil = std::min(g_time + static_cast<double>(v.judgeFollowTime), m.startedAt + kTrickMaxMove);
						}
					}
				}
				REX::INFO("swords: Judgement Cut clone dashes to {} ({:.0f} behind it)", target->GetName(), v.judgeCloneSide);
			}
		}

		void ProcessHits()
		{
			std::vector<Hit> hits;
			{
				std::scoped_lock lock(g_hitLock);
				hits.swap(g_hits);
			}
			if (hits.empty()) {
				return;
			}
			// a spell hit sends one event per effect: keep one per target + source and frame
			const auto key = [](const Hit& a_h) { return std::pair{ a_h.target.native_handle(), a_h.source }; };
			std::ranges::sort(hits, {}, key);
			const auto dup = std::ranges::unique(hits, {}, key);
			hits.erase(dup.begin(), dup.end());

			auto*      player = RE::PlayerCharacter::GetSingleton();
			const auto v = Settings::Get();
			for (const auto& h : hits) {
				auto  ref = h.target.get();
				auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (!actor || actor == player) {
					continue;
				}
				g_watch[h.target.native_handle()] = g_time + kHitWatch;  // look for the sword stuck in it from the next frame on
				// the trick sword (one of the Mirage spell copies) hit an actor
				if (g_trick.kind != Trick::kNone &&
					std::ranges::any_of(g_forms.spells, [&](const RE::SpellItem* a_s) { return a_s && a_s->GetFormID() == h.source; })) {
					ResolveTrick(actor, actor->GetPosition(), g_trick.origin);
				}
				const bool  rainSpell = g_forms.rainSpell && h.source == g_forms.rainSpell->GetFormID();
				const bool  rain = rainSpell ||
				                  std::ranges::any_of(g_forms.rainSpells, [&](const RE::SpellItem* a_s) { return a_s && a_s->GetFormID() == h.source; });
				std::string extra;
				if (rain && g_forms.slowTime) {
					if (auto* caster = PlayerCaster()) {
						caster->CastSpellImmediate(g_forms.slowTime, false, player, 1.0f, false, 0.0f, player);
						extra += ", slow time";
					}
				}
				if (rainSpell && v.mirageBladeLaunchStrength != 0.0f) {
					g_pushes.push_back({ h.target, g_time + kLaunchDelay });
				}
				// forced stagger: the same roll as the native effects (GetRandomPercent 0..99 <= chance), not while already staggering
				if (v.mirageBladeForceStagger && IsSwordHit(h.source) && !actor->IsDead() &&
					std::uniform_int_distribution<int>(0, 99)(g_rng) <= v.mirageBladeStaggerChance) {
					bool staggering = false;
					actor->GetGraphVariableBool("IsStaggering", staggering);
					if (!staggering) {
						actor->SetGraphVariableFloat("staggerMagnitude", kForcedStagger);
						actor->NotifyAnimationGraph("staggerStart");
						extra += ", forced stagger";
					}
				}
				REX::INFO("swords: hit {} by {:08X} at {:.2f} s, health {:.1f}{}{}", actor->GetName(), h.source, g_time,
					static_cast<RE::ActorValueOwner*>(actor)->GetActorValue(RE::ActorValue::kHealth), h.blocked ? " (blocked)" : "", extra);
			}
		}

		// Heavy Rain launch: force = launch strength x the target's missing health
		void UpdatePushes()
		{
			if (g_pushes.empty()) {
				return;
			}
			const float strength = Settings::Get().mirageBladeLaunchStrength;
			std::erase_if(g_pushes, [&](const Push& a_p) {
				if (g_time < a_p.at) {
					return false;
				}
				auto  ref = a_p.target.get();
				auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (actor && actor->Is3DLoaded() && actor->currentProcess) {
					const float max = actor->GetActorValueMax(RE::ActorValue::kHealth);
					const float cur = static_cast<RE::ActorValueOwner*>(actor)->GetActorValue(RE::ActorValue::kHealth);
					const float missing = max > 0.0f ? 1.0f - std::clamp(cur / max, 0.0f, 1.0f) : 0.0f;
					if (const float force = missing * strength; force > 0.0f) {
						// pushed away from its own position
						actor->currentProcess->KnockExplosion(actor, actor->GetPosition(), force);
						REX::INFO("swords: Heavy Rain pushed {} (force {:.1f})", actor->GetName(), force);
					}
				}
				return true;
			});
		}

		// ===== Storm Blades =====

		// the swords meet in the target: damage spell (cast by the player: aggro, kill credit), sound, large stagger
		void StormHit(RE::Actor* a_target)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
				caster->CastSpellImmediate(g_forms.stormSpell, false, a_target, 1.0f, false, 0.0f, player);
			}
			PlaySound(g_forms.stormShot, a_target);
			if (!a_target->IsDead()) {
				// staggerMagnitude 1 = the strongest stagger animation, even if already staggering
				a_target->SetGraphVariableFloat("staggerMagnitude", 1.0f);
				a_target->NotifyAnimationGraph("staggerStart");
			}
			REX::INFO("swords: Storm Blades hit {}", a_target->GetName());
		}

		void UpdateStorms()
		{
			std::erase_if(g_storms, [](StormStrike& a_s) {
				auto target = a_s.target.get();
				if (!target || target->IsDead() || !target->Is3DLoaded()) {
					return true;  // gone before the swords hit
				}
				if (!a_s.vfxDone && g_time >= a_s.vfxAt) {
					a_s.vfxDone = true;
					if (g_forms.stormArt) {
						target->ApplyArtObject(g_forms.stormArt, kStormArtDuration);  // return value unusable on 1.7.104 (see ApplyArt)
					}
				}
				if (g_time >= a_s.hitAt) {
					StormHit(target.get());
					return true;
				}
				return false;
			});
		}

		// ===== Spiral Blades =====
		// The orbiting swords are an art object on the player; hits come from its 6 sword nodes' real positions, each node a sphere
		// of kSwordHitRadius swept from its last-frame position. The finish is a second art object flinging the swords out.

		void StopEffect(TrackedSwords& a_t)
		{
			if (a_t.effect) {
				a_t.effect->finished = true;
			}
			a_t = {};
		}

		// the 6 sword nodes' world positions (none while the effect's 3D is still loading)
		std::optional<std::array<RE::NiPoint3, 6>> SwordPositions(TrackedSwords& a_t, bool a_orbit)
		{
			auto* root = a_t.effect ? a_t.effect->artObject3D.get() : nullptr;
			if (!root) {
				return std::nullopt;
			}
			static const std::array<RE::BSFixedString, 6> kOrbit{ "ForceEdge:01", "ForceEdge:02", "ForceEdge:03", "ForceEdge:04",
				"ForceEdge:05", "ForceEdge:06" };
			static const std::array<RE::BSFixedString, 6> kFinish{ "Load : 0", "Load : 1", "Load : 2", "Load : 3", "Load : 4", "Load : 5" };
			std::array<RE::NiPoint3, 6> out{};
			for (std::size_t i = 0; i < out.size(); ++i) {
				auto* node = root->GetObjectByName(a_orbit ? kOrbit[i] : kFinish[i]);
				if (!node) {
					if (!a_t.warned) {
						a_t.warned = true;
						REX::WARN("swords: Spiral Blades: sword node {} not found in the effect", (a_orbit ? kOrbit[i] : kFinish[i]).c_str());
					}
					return std::nullopt;
				}
				out[i] = node->world.translate;
			}
			if (a_t.seenAt < 0.0) {
				a_t.seenAt = g_time;
			}
			return out;
		}

		// actors the swords can hit: loaded, alive, near, not the player / followers / the player's summons
		std::vector<RE::NiPointer<RE::Actor>> SpiralCandidates()
		{
			std::vector<RE::NiPointer<RE::Actor>> out;
			auto*                                 player = RE::PlayerCharacter::GetSingleton();
			auto*                                 lists = RE::ProcessLists::GetSingleton();
			if (!lists) {
				return out;
			}
			const auto origin = player->GetPosition();
			for (const auto& handle : lists->highActorHandles) {
				auto actor = handle.get();
				if (!actor || actor.get() == player || actor->IsDead() || actor->IsPlayerTeammate() || !actor->Is3DLoaded()) {
					continue;
				}
				if (actor->IsCommandedActor() && actor->GetCommandingActor().get() == player) {
					continue;
				}
				if (actor->GetPosition().GetDistance(origin) <= kSpiralCandidateRange) {
					out.push_back(actor);
				}
			}
			return out;
		}

		// does a sword (sphere) moving a_from -> a_to touch the actor (upright cylinder from its bounds and height)?
		bool SwordTouches(RE::Actor* a_actor, const RE::NiPoint3& a_from, const RE::NiPoint3& a_to)
		{
			const auto pos = a_actor->GetPosition();
			const auto bmin = a_actor->GetBoundMin(), bmax = a_actor->GetBoundMax();
			const float radius = std::clamp(0.5f * std::max(bmax.x - bmin.x, bmax.y - bmin.y), 15.0f, 150.0f);
			const float height = std::max(a_actor->GetHeight(), 50.0f);
			if (a_to.z < pos.z - kSwordHitRadius || a_to.z > pos.z + height + kSwordHitRadius) {
				return false;
			}
			// horizontal distance from the actor's axis to the swept segment
			const float dx = a_to.x - a_from.x, dy = a_to.y - a_from.y;
			const float len2 = dx * dx + dy * dy;
			float       t = len2 > 0.0f ? ((pos.x - a_from.x) * dx + (pos.y - a_from.y) * dy) / len2 : 0.0f;
			t = std::clamp(t, 0.0f, 1.0f);
			const float cx = a_from.x + dx * t - pos.x, cy = a_from.y + dy * t - pos.y;
			return cx * cx + cy * cy <= (radius + kSwordHitRadius) * (radius + kSwordHitRadius);
		}

		// orbit hit: hit sound + 1 of 4 slash VFX on the target
		void HitEffects(RE::Actor* a_target)
		{
			PlaySound(g_forms.hitSound, a_target);
			auto* vfx = g_forms.hitVfx[std::uniform_int_distribution<std::size_t>(0, g_forms.hitVfx.size() - 1)(g_rng)];
			if (vfx && vfx->data.artObject) {
				a_target->ApplyArtObject(vfx->data.artObject, kHitVfxDuration);  // return value unusable on 1.7.104 (see ApplyArt)
			}
			if (vfx && vfx->data.effectShader) {
				a_target->ApplyEffectShader(vfx->data.effectShader, kHitVfxDuration);
			}
		}

		void SpiralHit(RE::Actor* a_target, bool a_finish)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* spell = a_finish ? g_forms.spiralFinish : g_forms.spiralOrbitHit;
			if (auto* caster = PlayerCaster(); caster && spell) {
				caster->CastSpellImmediate(spell, false, a_target, 1.0f, false, 0.0f, player);
			}
			if (!a_finish) {
				HitEffects(a_target);
			}
			if (a_finish && !a_target->IsDead()) {
				a_target->SetGraphVariableFloat("staggerMagnitude", kSpiralFinishStagger);
				a_target->NotifyAnimationGraph("staggerStart");
			}
			++(a_finish ? g_spiral.finishHits : g_spiral.orbitHits);
		}

		// every frame: orbit = a hit each time a sword enters an actor; finish = once per sword and actor, only while flung out
		void TrackSwords(TrackedSwords& a_t, bool a_orbit)
		{
			const auto now = SwordPositions(a_t, a_orbit);
			if (!now) {
				a_t.havePrev = false;
				return;
			}
			if (!a_t.havePrev) {
				a_t.prev = *now;
				a_t.havePrev = true;
				return;
			}
			const bool hitting = a_orbit || (g_time - a_t.seenAt >= kSpiralFlingStart && g_time - a_t.seenAt <= kSpiralFinishEnd);
			if (hitting) {
				std::unordered_set<std::uint64_t> touching;
				for (const auto& actor : SpiralCandidates()) {
					const std::uint64_t id = static_cast<std::uint64_t>(actor->GetHandle().native_handle()) << 3;
					for (std::size_t i = 0; i < now->size(); ++i) {
						if (!SwordTouches(actor.get(), a_t.prev[i], (*now)[i])) {
							continue;
						}
						const auto key = id | i;
						if (a_orbit) {
							touching.insert(key);
							if (!a_t.touching.contains(key)) {
								SpiralHit(actor.get(), false);
							}
						} else if (a_t.done.insert(key).second) {
							SpiralHit(actor.get(), true);
						}
					}
				}
				if (a_orbit) {
					a_t.touching = std::move(touching);
				}
			}
			a_t.prev = *now;
		}

		// end of the orbit (input again / out of magicka / time limit): the finish effect flings the swords out
		void FinishSpiral(const char* a_why)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			g_spiral.active = false;
			StopEffect(g_spiral.orbit);
			StopEffect(g_spiral.finish);
			if (g_forms.spiralShotArt) {
				g_spiral.finish.effect = ApplyArt(player, g_forms.spiralShotArt, kSpiralShotArtDuration);
			}
			g_spiral.finishing = true;
			g_spiral.finishStartedAt = g_time;
			g_spiral.finishHits = 0;
			g_spiral.shotSoundAt = g_time + kSpiralShotSoundDelay;
			REX::INFO("swords: Spiral Blades end ({}) after {:.1f} s, {} orbit hits", a_why, g_time - g_spiral.startedAt, g_spiral.orbitHits);
		}

		// every frame: start after the hold time, hits, magicka drain, end, finish
		void UpdateSpiral()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (g_spiral.chargeAt >= 0.0 && g_time >= g_spiral.chargeAt) {
				g_spiral.chargeAt = -1.0;
				if (g_forms.spiralArt) {
					PlaySound(g_forms.spiralSound, player);
					StopEffect(g_spiral.orbit);
					g_spiral.orbit.effect = ApplyArt(player, g_forms.spiralArt, kSpiralMaxDuration + 1.0f);
					g_spiral.active = true;
					g_spiral.startedAt = g_time;
					g_spiral.nextDrain = g_time + kSpiralDrainInterval;
					g_spiral.orbitHits = 0;
					REX::INFO("swords: Spiral Blades start");
				}
			}
			if (g_spiral.active) {
				TrackSwords(g_spiral.orbit, true);
				if (g_time - g_spiral.startedAt >= kSpiralMaxDuration) {
					FinishSpiral("20 s");
				} else if (g_time >= g_spiral.nextDrain) {
					// pay while magicka > cost, else end
					auto*       av = static_cast<RE::ActorValueOwner*>(player);
					const float cost = Settings::Get().spiralBladesCost * static_cast<float>(kSpiralDrainInterval);
					if (av->GetActorValue(RE::ActorValue::kMagicka) > cost) {
						av->DamageActorValue(RE::ActorValue::kMagicka, cost);
						g_spiral.nextDrain += kSpiralDrainInterval;
					} else {
						FinishSpiral("out of magicka");
					}
				}
			}
			if (g_spiral.shotSoundAt >= 0.0 && g_time >= g_spiral.shotSoundAt) {
				g_spiral.shotSoundAt = -1.0;
				PlaySound(g_forms.spiralShotSound, player);
			}
			if (g_spiral.finishing) {
				TrackSwords(g_spiral.finish, false);
				const bool noModel = g_spiral.finish.seenAt < 0.0 && g_time - g_spiral.finishStartedAt > 1.0;
				if (noModel || (g_spiral.finish.seenAt >= 0.0 && g_time - g_spiral.finish.seenAt > kSpiralFinishEnd)) {
					REX::INFO("swords: Spiral Blades finish: {} hits{}", g_spiral.finishHits, noModel ? " (effect 3D never appeared)" : "");
					g_spiral.finishing = false;
					g_spiral.finish = {};  // its own lifetime ends the effect
				}
			}
		}

		// ===== Per-frame update =====

		// every unpaused frame: all timers and effects, then each volley (despawn, sound, fire, spawn, aim)
		void Update()
		{
			const auto now = std::chrono::steady_clock::now();
			const auto dt = std::chrono::duration<double>(now - g_last).count();
			g_last = now;
			auto* ui = RE::UI::GetSingleton();
			if (!ui || ui->GameIsPaused()) {
				return;
			}
			g_dt = std::min(dt, 0.1);
			g_time += g_dt;
			if (g_time >= g_nextJudgeSink) {
				g_nextJudgeSink = g_time + 3.0;
				Judge::Register(true);  // the player's animation graph can be recreated; adding the same sink again is harmless
			}
			UpdateProjectiles();
			ProcessHits();
			ProcessCloneHits();
			UpdatePushes();
			UpdateAttachedSwords();
			UpdateAttachedModels();
			UpdateMoves();
			UpdateStorms();
			UpdateSpiral();
			if (g_volleys.empty()) {
				return;
			}
			auto*                       player = RE::PlayerCharacter::GetSingleton();
			RE::Actor*                  target = TDM::GetTarget();
			std::optional<RE::NiPoint3> aim;  // computed once per frame, only while a volley hovers
			std::erase_if(g_volleys, [&](Volley& v) {
				if (v.removeAt >= 0.0) {
					if (g_time < v.removeAt) {
						return false;
					}
					for (const auto& handle : v.swords) {
						if (auto sword = handle.get()) {
							Delete(sword.get());
						}
					}
					for (const auto& handle : v.aimMarkers) {
						if (auto marker = handle.get()) {
							Delete(marker.get());
						}
					}
					return true;
				}
				if (v.soundAt >= 0.0 && g_time >= v.soundAt) {
					v.soundAt = -1.0;
					if (v.kind == Kind::HeavyRain && !v.swords.empty()) {
						if (static_cast<int>(v.swords.size()) > kRainManySwords) {
							PlaySound(g_forms.bladeWorksShot, player);
						} else {
							PlaySoundAt(g_forms.shotSound, player->GetPosition());
						}
					}
				}
				if (v.fireAt >= 0.0 && g_time >= v.fireAt) {
					FireVolley(v);
				} else if (v.fireAt < 0.0) {
					if (v.kind == Kind::BladeWorks) {
						UpdateBladeWorks(v);
					} else if (v.kind == Kind::HeavyRain) {
						UpdateHeavyRain(v);
						return false;  // rain swords keep pointing down
					}
					if (!aim) {
						aim = target ? TorsoOf(target) : CrosshairPoint(player);
					}
					Track(v, *aim, !target);
				}
				return false;
			});
		}

		// PlayerCharacter::Update (vtable slot 0xAD) = the per-frame driver; the game doesn't call it while paused
		struct PlayerUpdateHook
		{
			static void thunk(RE::PlayerCharacter* a_this, float a_delta)
			{
				func(a_this, a_delta);
				Update();
			}
			static inline REL::Relocation<decltype(thunk)> func;

			static void Install()
			{
				REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[0] };
				func = vtbl.write_vfunc(0xAD, thunk);
			}
		};
	}

	void Install()
	{
		auto& f = g_forms;
		bool  ok = true;
		for (std::size_t i = 0; i < ID::kSlots.size(); ++i) {
			f.slots[i] = Lookup<RE::TESObjectACTI>(ID::kSlots[i]);
			ok &= f.slots[i] != nullptr;
		}
		f.bladeWorksSword = Lookup<RE::TESObjectACTI>(ID::BladeWorksSword);
		f.spell = Lookup<RE::SpellItem>(ID::MirageBladeSpell);
		for (std::size_t i = 0; i < ID::kSpellCopies.size(); ++i) {
			f.spells[i] = Lookup<RE::SpellItem>(ID::kSpellCopies[i]);
		}
		f.explosion = Lookup<RE::BGSExplosion>(ID::SummonExplosion);
		f.blisteringSound = Lookup<RE::TESSound>(ID::BlisteringSound);
		f.shotSound = Lookup<RE::BGSSoundDescriptorForm>(ID::ShotSound);
		f.bladeWorksShot = Lookup<RE::TESSound>(ID::BladeWorksShot);
		f.marker = RE::TESForm::LookupByID<RE::TESObjectSTAT>(ID::XMarker);
		if (!f.marker) {
			REX::ERROR("swords: Skyrim.esm XMarker {:X} not found; free-aim swords won't fire", ID::XMarker);
		}
		f.rainSword = Lookup<RE::TESObjectACTI>(ID::RainSword);
		for (std::size_t i = 0; i < ID::kRainSpells.size(); ++i) {
			f.rainSpells[i] = Lookup<RE::SpellItem>(ID::kRainSpells[i]);
		}
		f.rainSpell = Lookup<RE::SpellItem>(ID::RainSpell);
		f.rainSound = Lookup<RE::TESSound>(ID::RainSound);
		f.stormSpell = Lookup<RE::SpellItem>(ID::StormSpell);
		f.stormArt = Lookup<RE::BGSArtObject>(ID::StormArt);
		f.stormSound = Lookup<RE::TESSound>(ID::StormSound);
		f.stormShot = Lookup<RE::TESSound>(ID::StormShot);
		f.spiralArt = Lookup<RE::BGSArtObject>(ID::SpiralArt);
		f.spiralOrbitHit = Lookup<RE::SpellItem>(ID::SpiralOrbitHit);
		f.spiralShotArt = Lookup<RE::BGSArtObject>(ID::SpiralShotArt);
		f.spiralFinish = Lookup<RE::SpellItem>(ID::SpiralFinish);
		f.spiralSound = Lookup<RE::TESSound>(ID::SpiralSound);
		f.spiralShotSound = Lookup<RE::TESSound>(ID::SpiralShotSound);
		f.swordProjectile = Lookup<RE::BGSProjectile>(ID::SwordProjectile);
		f.stuckExplosion = Lookup<RE::BGSExplosion>(ID::StuckExplosion);
		f.slowTime = Lookup<RE::SpellItem>(ID::SlowTime);
		f.hitSound = Lookup<RE::TESSound>(ID::HitSound);
		for (std::size_t i = 0; i < ID::kHitVfx.size(); ++i) {
			f.hitVfx[i] = Lookup<RE::BGSReferenceEffect>(ID::kHitVfx[i]);
		}
		f.trickUpFlag = Lookup<RE::SpellItem>(ID::TrickUpFlag);
		f.trickGrabFlag = Lookup<RE::SpellItem>(ID::TrickGrabFlag);
		f.trickShader = Lookup<RE::TESEffectShader>(ID::TrickShader);
		f.trickUpSound = Lookup<RE::TESSound>(ID::TrickUpSound);
		f.trickInvis = Lookup<RE::SpellItem>(ID::TrickInvis);
		f.trickWarpVfx = Lookup<RE::BGSReferenceEffect>(ID::TrickWarpVfx);
		f.trickGrabSound = Lookup<RE::TESSound>(ID::TrickGrabSound);
		f.ok = ok && f.spell;

		PlayerUpdateHook::Install();
		if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
			events->AddEventSink<RE::TESHitEvent>(HitSink::GetSingleton());
		}
		REX::INFO("swords: {} (PlayerCharacter::Update hooked)",
			f.ok ? "ready (Mirage Blade, Blistering Blades, Blade Works, Heavy Rain Blades, Storm Blades, Spiral Blades)" : "forms missing, Mirage / Blistering swords disabled");
	}

	void Reset()
	{
		g_volleys.clear();
		g_storms.clear();
		StopEffect(g_spiral.orbit);
		StopEffect(g_spiral.finish);
		g_spiral = {};
		g_projectiles.clear();
		g_stuck.clear();
		{
			std::scoped_lock lock(g_hitLock);
			g_hits.clear();
		}
		g_pushes.clear();
		g_attachedSeen.clear();
		g_watch.clear();
		g_nextSweep = 0.0;
		g_attachedModels.clear();
		g_trick = {};
		g_trickJudge = false;
		if (g_judgeAddedFlag && g_forms.trickUpFlag) {
			RE::PlayerCharacter::GetSingleton()->RemoveSpell(g_forms.trickUpFlag);  // saved between a Judgement Cut and its sword firing
		}
		g_judgeAddedFlag = false;
		g_moves.clear();
		if (g_forms.trickInvis && RE::PlayerCharacter::GetSingleton()->HasSpell(g_forms.trickInvis)) {
			EndTrickFx();  // saved during a Trick Up dash
		}
		g_trickFxStart = -1.0;
		if (!g_forms.ok) {
			return;
		}
		// a save made while swords hovered (or right after firing) still has them; they belong to no volley any more
		std::size_t removed = 0;
		if (auto* tes = RE::TES::GetSingleton()) {
			tes->ForEachReference([&](RE::TESObjectREFR* a_ref) {
				const auto* base = a_ref->GetBaseObject();
				const bool  ours = base && (std::ranges::find(g_forms.slots, base) != g_forms.slots.end() || base == g_forms.bladeWorksSword ||
                                           base == g_forms.rainSword);
				if (ours && !a_ref->IsDeleted()) {
					Delete(a_ref);
					++removed;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}
		if (removed) {
			REX::INFO("swords: removed {} leftover swords", removed);
		}
	}

	void Spawn(Kind a_kind)
	{
		if (!g_forms.ok) {
			return;
		}
		auto*      player = RE::PlayerCharacter::GetSingleton();
		RE::Actor* target = TDM::GetTarget();
		const auto v = Settings::Get();
		Volley     volley{ a_kind };
		if (g_volleys.empty()) {
			g_last = std::chrono::steady_clock::now();
		}
		if (a_kind == Kind::HeavyRain) {
			if (!g_forms.rainSword || !g_forms.rainSpells[0] || !g_forms.marker) {
				return;
			}
			// rain centre: above the target, else ahead of and above the player (lower indoors)
			if (target) {
				volley.rainCentre = target->GetPosition();
				volley.rainCentre.z += target->GetHeight() + 100.0f;
			} else {
				const float z = player->GetAngle().z;
				auto*       cell = player->GetParentCell();
				volley.rainCentre = player->GetPosition() + RE::NiPoint3(std::sin(z) * 500.0f, std::cos(z) * 500.0f,
					cell && cell->IsInteriorCell() ? 250.0f : 500.0f);
			}
			if (v.rainBladesInstant) {
				auto*      av = static_cast<RE::ActorValueOwner*>(player);
				const auto affordable = v.mirageBladeCost > 0.0f ? static_cast<int>(av->GetActorValue(RE::ActorValue::kMagicka) / v.mirageBladeCost) :
				                                                   v.rainBladesMaxNumber;
				const int  count = std::max(0, std::min(v.rainBladesMaxNumber, affordable));
				while (static_cast<int>(volley.swords.size()) < count && SpawnRainSword(volley, 3 * count)) {}
				REX::INFO("swords: Heavy Rain {} swords", volley.swords.size());
			} else {
				volley.spawnAt = g_time;  // UpdateHeavyRain adds them while held
			}
			g_volleys.push_back(std::move(volley));
			return;
		}
		if (a_kind == Kind::BladeWorks) {
			if (!g_forms.bladeWorksSword) {
				return;
			}
			volley.spawnAt = g_time + kBladeWorksHold;  // swords (and their cost) only if Fire is still held then
			g_volleys.push_back(std::move(volley));
			return;
		}
		// Mirage: 1 random slot, Blistering: all 8
		const auto aim = target ? TorsoOf(target) : CrosshairPoint(player);
		const auto place = [&](std::size_t i) {
			const auto at = RowSlot(1, i);
			volley.swords.push_back(PlaceSword(at.xMove, at.zPos, g_forms.slots[i], player, target, aim, at.forward));
		};
		if (a_kind == Kind::Mirage) {
			place(std::uniform_int_distribution<std::size_t>(0, ID::kSlots.size() - 1)(g_rng));
		} else {
			PlaySound(g_forms.blisteringSound, player);
			for (std::size_t i = 0; i < ID::kSlots.size(); ++i) {
				place(i);
			}
		}
		const float cost = a_kind == Kind::Mirage ? v.mirageBladeCost : v.blisteringBladesCost;
		static_cast<RE::ActorValueOwner*>(player)->DamageActorValue(RE::ActorValue::kMagicka, cost);
		g_volleys.push_back(std::move(volley));
	}

	void Release()
	{
		g_spiral.chargeAt = -1.0;  // released before the hold time: no Spiral Blades
		for (auto& v : g_volleys) {
			if (v.fireAt < 0.0) {
				// fire delay: Mirage 0.2 s, Blistering 0.4 s, Blade Works at once (released before its hold time: no swords)
				v.fireAt = g_time + (v.kind == Kind::Mirage ? 0.2 : v.kind == Kind::Blistering ? 0.4 : 0.0);
				v.spawnAt = -1.0;
				if (v.kind == Kind::HeavyRain) {
					v.soundAt = g_time + kRainSoundDelay;
					v.fireAt = g_time + (static_cast<int>(v.swords.size()) > kRainManySwords ? kRainFireDelayMany : kRainSoundDelay);
				}
			}
		}
	}

	bool Storm()
	{
		auto*      player = RE::PlayerCharacter::GetSingleton();
		RE::Actor* target = TDM::GetTarget();
		if (!target || !g_forms.stormSpell || !g_forms.stormArt) {
			return false;
		}
		static_cast<RE::ActorValueOwner*>(player)->DamageActorValue(RE::ActorValue::kMagicka, Settings::Get().stormBladesCost);
		PlaySound(g_forms.stormSound, player);
		g_storms.push_back({ target->CreateRefHandle(), g_time + kStormVfxDelay, g_time + kStormVfxDelay + kStormHitTime });
		return true;
	}

	bool JudgeCut()
	{
		const auto v = Settings::Get();
		auto*      player = RE::PlayerCharacter::GetSingleton();
		if (!v.judgeCut || !g_forms.ok || !g_forms.trickUpFlag || !player || !player->Is3DLoaded() || player->IsDead()) {
			REX::INFO("swords: Judgement Cut not fired: {}", !v.judgeCut ? "disabled in the INI" : !g_forms.ok ? "sword forms missing" :
				!g_forms.trickUpFlag ? "Trick Up flag form missing" : "player not ready or dead");
			return false;
		}
		if (v.judgeRequireLockOn && !TDM::IsLockedOn()) {
			REX::INFO("swords: Judgement Cut not fired: RequireLockOn and no lock-on");
			return false;
		}
		if (g_judgeLast >= 0.0 && g_time - g_judgeLast < 0.5) {
			return false;  // one Judgement Cut sends the event once; this guards against a repeated one
		}
		auto*       av = static_cast<RE::ActorValueOwner*>(player);
		const float before = av->GetActorValue(RE::ActorValue::kMagicka);
		if (!v.judgeFree && before < v.mirageBladeCost) {
			REX::INFO("swords: Judgement Cut not fired: not enough magicka");
			return false;
		}
		const bool added = !player->HasSpell(g_forms.trickUpFlag);
		if (added) {
			player->AddSpell(g_forms.trickUpFlag);  // FireVolley turns a Mirage sword fired under this flag into a Trick Up sword
		}
		const auto before_count = g_volleys.size();
		Spawn(Kind::Mirage);
		if (g_volleys.size() != before_count + 1) {
			if (added) {
				player->RemoveSpell(g_forms.trickUpFlag);
			}
			REX::INFO("swords: Judgement Cut not fired: no sword could be spawned");
			return false;
		}
		g_judgeAddedFlag = added;
		g_judgeLast = g_time;
		auto& volley = g_volleys.back();
		volley.judge = true;
		volley.fireAt = g_time + 0.2;  // as Release() does for a Mirage sword; not Release() itself, that fires every hovering volley
		volley.spawnAt = -1.0;
		if (v.judgeFree) {
			if (const float after = av->GetActorValue(RE::ActorValue::kMagicka); after < before) {
				av->RestoreActorValue(RE::ActorValue::kMagicka, before - after);  // Spawn paid the sword
			}
		}
		REX::INFO("swords: Judgement Cut -> Trick Up sword ({}lock-on)", TDM::IsLockedOn() ? "" : "no ");
		return true;
	}

	void SpiralPress()
	{
		if (g_spiral.active) {
			FinishSpiral("input");  // the same input again ends it
		} else if (!g_spiral.finishing && g_forms.spiralArt) {
			g_spiral.chargeAt = g_time + kSpiralHold;
		}
	}
}
