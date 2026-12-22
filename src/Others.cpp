// Dynamic Wards - SKSE plugin
// Copyright (C) 2026 izzydoingit
// GPL-3.0-or-later; see LICENSE and the notice at the top of main.cpp.
//
// Other casters' own wards. A ward's art is set on its effect record, so every caster wears the same art. An art effect is
// made per caster (ModelReferenceEffect), and its Init loads the art's model - so a caster who is not the player is given
// the art of his look there, before the model is loaded. Nothing is swapped on screen.
// CREDIT: hooking an art effect's Init to act before its model loads is Light Placer's way (powerofthree,
// github.com/powerof3/LightPlacer, GPL-3.0; used with his permission).
// His look: a follower always the Followers look; else the first faction group he is in that has a pick; else Enemies
// (hostile to the player) or Neutral. A look keeps the player's art, wears its own color, or the game's own art.

#include "Plugin.h"

#include <nlohmann/json.hpp>

namespace Plugin
{
	namespace
	{
		enum class Kind : std::size_t
		{
			kHand,
			kDome,
			kDome360,
			kWornHand,
			kWornDome,
			kCount
		};
		constexpr auto kKinds = static_cast<std::size_t>(Kind::kCount);

		struct Ours
		{
			std::size_t row{ kRows };
			Kind        kind{ Kind::kHand };
		};

		struct FactionGroup
		{
			RE::FormID       id{ 0 };
			std::string_view plugin;
		};
		// the faction looks (kLookTokens from kGroups on, their names in Menu.cpp), in tie-break order: a caster in two follows the
		// first one with a pick
		constexpr std::array<FactionGroup, kLooks - kGroups> kFactionGroups{ {
			{ 0x01F259, "Skyrim.esm" },
			{ 0x039F26, "Skyrim.esm" },
			{ 0x02584B, "Skyrim.esm" },
			{ 0x0B3292, "Skyrim.esm" },
			{ 0x02BF9A, "Skyrim.esm" },
			{ 0x02BF9B, "Skyrim.esm" },
			{ 0x034FBC, "Dragonborn.esm" },
			{ 0x106643, "Skyrim.esm" },
			{ 0x043AB7, "Skyrim.esm" },
			{ 0x02EB13, "Skyrim.esm" },
			{ 0x043599, "Skyrim.esm" },
			{ 0x04359E, "Skyrim.esm" },
			{ 0x034B74, "Skyrim.esm" },
			{ 0x043597, "Skyrim.esm" },
			{ 0x02997E, "Skyrim.esm" },
			{ 0x02430D, "Skyrim.esm" },
			{ 0x01BCC0, "Skyrim.esm" },
			{ 0x026724, "Skyrim.esm" },
		} };

		using ArtPair = std::pair<const RE::BGSArtObject*, RE::BGSArtObject*>;

		// built at data load (MakeArt), read-only after: no lock per art effect
		std::unordered_map<const RE::BGSArtObject*, Ours>         gOurs;
		std::array<std::array<RE::BGSArtObject*, kKinds>, kLooks> gLookArt{};
		std::array<RE::TESFaction*, kLooks>                       gFactions{};
		// what the game had: every apply (Wards.cpp ApplyLocked, one writer) fills gNext and swaps it in whole under gLock, a leaf
		// lock - an art effect made meanwhile reads the last apply's, never a half-filled one
		struct Theirs
		{
			std::unordered_map<const RE::EffectSetting*, std::vector<ArtPair>>                                  of;     // our art -> the effect's own (the empty art for none)
			std::unordered_map<const RE::BGSArtObject*, RE::BGSArtObject*>                                      first;  // the same, the first effect's: no effect known
			std::unordered_map<const RE::EffectSetting*, std::vector<std::pair<const RE::BGSArtObject*, Ours>>> game;   // a Vanilla row's own art, per ward
			std::unordered_map<const RE::EffectSetting*, Color>                                                 light;  // the light the effect's own record carried
		};
		std::mutex               gLock;
		Theirs                   gTheirs;
		Theirs                   gNext;
		std::atomic_bool         gAnyGame{ false };
		std::atomic_int          gTest{ 0 };  // devbench's others: 1 = every other caster wears the game's art
		std::atomic<std::size_t> gSwapped{ 0 };
		std::atomic<std::size_t> gHandSwapped{ 0 };

		// the ward an art effect belongs to, through its active effect; a hand's casting art never comes here (HandCloneHook)
		const RE::EffectSetting* EffectOf(const RE::ModelReferenceEffect* a_self)
		{
			const auto* c = skyrim_cast<RE::ActiveEffectReferenceEffectController*>(a_self->controller);
			return c && c->effect && c->effect->effect ? c->effect->effect->baseEffect : nullptr;
		}

		RE::BGSArtObject* GameArt(const RE::EffectSetting* a_effect, const RE::BGSArtObject* a_art)
		{
			std::scoped_lock l{ gLock };
			if (const auto mine = gTheirs.of.find(a_effect); mine != gTheirs.of.end()) {
				if (const auto it = std::ranges::find(mine->second, a_art, &ArtPair::first); it != mine->second.end()) {
					return it->second;
				}
			}
			const auto it = gTheirs.first.find(a_art);
			return it != gTheirs.first.end() ? it->second : nullptr;
		}

		// a Vanilla row's own art of this very ward (the game's ward art is shared: only the effect tells whose it is)
		std::optional<Ours> GameOurs(const RE::EffectSetting* a_effect, const RE::BGSArtObject* a_art)
		{
			std::scoped_lock l{ gLock };
			const auto       mine = gTheirs.game.find(a_effect);
			if (mine == gTheirs.game.end()) {
				return std::nullopt;
			}
			const auto it = std::ranges::find(mine->second, a_art, &std::pair<const RE::BGSArtObject*, Ours>::first);
			return it != mine->second.end() ? std::optional(it->second) : std::nullopt;
		}

		// a look the build shipped whole: its hand, its dome and both looping copies (the always-on wards wear those - the cast
		// meshes in their place show only the idle centre). A part-made look is not worn; ResolveFactions names it
		bool LookInstalled(std::size_t a_look)
		{
			if (a_look >= kLooks) {
				return false;
			}
			const auto& a = gLookArt[a_look];
			return std::ranges::all_of(std::array{ Kind::kHand, Kind::kDome, Kind::kWornHand, Kind::kWornDome },
				[&](Kind a_kind) { return a[static_cast<std::size_t>(a_kind)] != nullptr; });
		}

		// a look's art of a kind: the 360 dome falls back to its dome
		RE::BGSArtObject* LookArt(std::size_t a_look, Kind a_kind)
		{
			const auto& a = gLookArt[a_look];
			if (auto* art = a[static_cast<std::size_t>(a_kind)]) {
				return art;
			}
			return a_kind == Kind::kDome360 ? a[static_cast<std::size_t>(Kind::kDome)] : nullptr;
		}

		std::size_t LookOfCaster(RE::Actor* a_actor, const std::array<LookPick, kLooks>& a_looks)
		{
			std::size_t faction = kLooks;
			for (std::size_t i = kGroups; i < kLooks && faction == kLooks; ++i) {
				if (gFactions[i] && a_looks[i].mode != LookMode::kDefault && a_actor->IsInFaction(gFactions[i])) {
					faction = i;
				}
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			return LookFor(a_actor->IsPlayerTeammate(), player && a_actor->IsHostileToActor(player), faction);
		}

		struct InitHook
		{
			static bool thunk(RE::ModelReferenceEffect* a_self)
			{
				// the caster's look is read here, on whichever thread the engine starts an art effect
				bool       started = false;
				RE::FormID wearer = 0;
				// the idle test first: the game's other art effects, most of them, stop here before any meter or guard
				if (a_self->artObject && (gAnyGame || gOurs.find(a_self->artObject) != gOurs.end())) {
					const FrameCost::Scope cost{ 5, "an art effect starts (each, before it)" };
					Guarded("other casters' art", [a_self, &started, &wearer]() {
						if (!a_self->artObject) {
							return;
						}
						// the game's other art effects, most of them, stop here
						const auto it = gOurs.find(a_self->artObject);
						if (it == gOurs.end() && !gAnyGame) {
							return;
						}
						const auto               ref = a_self->target.get();
						const RE::EffectSetting* effect = nullptr;
						std::optional<Ours>      ours;
						if (it != gOurs.end()) {
							ours = it->second;
						} else if (ref && ref.get() != RE::PlayerCharacter::GetSingleton()) {
							effect = EffectOf(a_self);
							ours = effect ? GameOurs(effect, a_self->artObject) : std::nullopt;
						}
						if (!ours) {
							return;
						}
						started = true;
						wearer = ref ? ref->GetFormID() : 0;
						// art another mod swapped since her last draw or cast is dressed again before his ward shows long
						(void)QueueArtCheck("as another caster's ward started");
						const auto        slot = TheirSlot(ref.get(), ours->row);
						RE::BGSArtObject* swap = nullptr;
						if (slot >= kSlots) {
							swap = GameArt(effect ? effect : EffectOf(a_self), a_self->artObject);
						} else if (slot >= kRows) {
							swap = LookArt(slot - kRows, ours->kind);
						}
						if (swap && swap != a_self->artObject) {
							a_self->artObject = swap;
							if (gSwapped.fetch_add(1) < 20) {
								SKSE::log::info("other casters: {:08X} wears {}", ref->GetFormID(), slot >= kSlots ? std::string_view("the game's own ward art") : SlotToken(slot));
							}
						}
					});
				}
				const bool kept = func(a_self);
				// a ward of ours started: its dome light and its caster's hand lights, once the game has the effect
				if (started && kept) {
					NoteDomeStart(a_self);
					if (wearer) {
						NoteHands(wearer);
					}
				}
				return kept;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// a ward's end names its wearer: a drawn staff's hand light hangs on an always-on ward, and no cast or equip says it ended
		void NoteWearer(const RE::ModelReferenceEffect* a_effect) noexcept
		{
			if (const auto ref = a_effect->target.get()) {
				NoteHands(ref->GetFormID());
			}
		}

		// an art effect of ours is gone any other way (a cell left, its wearer's 3D): the round drops its dome light
		struct DetachHook
		{
			static void thunk(RE::ModelReferenceEffect* a_self)
			{
				if (OurArt(a_self->artObject)) {
					NoteDomeGone(a_self);
					NoteWearer(a_self);
				}
				func(a_self);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// an art effect of ours is told to stop: ActiveEffect::StopHitEffects walks a finishing effect's art with this visitor, which sets finished and
		// lets the controller go. The dome fades out from here while the effect lives on ~0.6 s, so the round drops the dome's light now
		struct StopHook
		{
			static RE::BSContainer::ForEachResult thunk(void* a_self, RE::ReferenceEffect* a_effect)
			{
				const auto result = func(a_self, a_effect);
				if (a_effect && a_effect->GetType() == RE::TEMP_EFFECT_TYPE::kRefModel && OurArt(static_cast<RE::ModelReferenceEffect*>(a_effect)->artObject)) {
					NoteDome();
					NoteWearer(static_cast<RE::ModelReferenceEffect*>(a_effect));
				}
				return result;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// A caster's cast ends, or his spell is selected or let go: no SKSE action says so (a ward released or interrupted with the hands still out, the AI
		// changing spells), and his hand lights follow what he holds. Every end passes FinishCastImpl (7); the game uses nothing these slots return
		// each caster slot's calls since start, for devbench: which route made a caster's casting light
		std::array<std::atomic<std::uint32_t>, 0x20> gSlotCalls{};

		template <std::size_t Slot, class... Args>
		struct CasterHook
		{
			static void thunk(RE::ActorMagicCaster* a_self, Args... a_args)
			{
				func(a_self, a_args...);
				gSlotCalls[Slot & 0x1F].fetch_add(1, std::memory_order_relaxed);
				if (a_self->actor) {
					const FrameCost::Scope cost{ 3, "a caster's cast ends or his spell changes (each)" };
					NoteHands(a_self->actor->GetFormID());
					// a spell selected with her hands out sends no SKSE draw: art a script swapped since her last look is dressed now
					if constexpr (Slot == 0x11) {
						if (a_self->actor->IsPlayerRef()) {
							// her selection copies the hand's art again, as a draw does: her action (our own re-equip's is not counted)
							NoteHerAction();
							Guarded("her caster", []() { (void)QueueArtCheck("as her spell was selected"); });
						}
					}
					// her hand let its spell go (another spell, a weapon, an empty hand): a refresh it was owed is owed no more - the next equip
					// copies the art afresh. Not the select slot: on VR it also runs inside a draw, which keeps the copy it had
					if constexpr (Slot == 0x12) {
						if (a_self->actor->IsPlayerRef()) {
							NoteHandLetGo(static_cast<std::int32_t>(a_self->castingSource));
						}
					}
					// her cast is over: a hand a swap's answer left out while it cast is re-equipped now (one armed word when none waits)
					if constexpr (Slot == 0x7) {
						if (HandsOwed() && a_self->actor->IsPlayerRef()) {
							Guarded("her cast ended", []() { (void)QueueArtCheck("as her cast ended"); });
						}
					}
				}
			}
			static inline REL::Relocation<decltype(thunk)> func;

			static void Install()
			{
				REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_ActorMagicCaster[0] };
				func = vtbl.write_vfunc(Slot, thunk);
			}
		};

		// Her hands start to come out: every draw passes this slot, and a spell's sends no SKSE draw. Art a script swapped since her last look is dressed
		// before the game reads it for her hands. Not on VR, whose slot is not read here: the select slot above does it there, later in the draw
		struct HerDraw
		{
			static void thunk(RE::PlayerCharacter* a_self, bool a_draw)
			{
				func(a_self, a_draw);
				if (a_draw) {
					NoteHerAction();
					Guarded("her draw", []() { (void)QueueArtCheck("as her hands came out"); });
				}
			}
			static inline REL::Relocation<decltype(thunk)> func;

			static void Install()
			{
				REL::Relocation<std::uintptr_t> vtbl{ RE::PlayerCharacter::VTABLE[0] };
				func = vtbl.write_vfunc(0xA6, thunk);
			}
		};

		// The one call that starts a magic caster's art copy (ActorMagicCaster::CheckAttachCastingArt, once per art it attaches). Found by what it
		// passes, not by an offset, so it holds on any game version; another mod's hook on that call, or another layout, leaves the hand as the
		// game has it (logged). A credit: Light Placer (powerofthree, GPL-3.0, his permission) showed these caster calls can be taken one by one
		struct HandCloneHook
		{
			static std::uint64_t thunk(void* a_task, RE::BGSArtObject* a_art)
			{
				auto* art = a_art;
				Guarded("a ward about to load in a hand", [a_task, &art]() {
					// our art, or (with a rank on Vanilla) the game's own: LookHandArt sorts out which
					const bool our = art && OurArt(art);
					if (!art || (!our && !gAnyGame)) {
						return;
					}
					auto*      caster = reinterpret_cast<RE::ActorMagicCaster*>(static_cast<std::byte*>(a_task) - kCloneTaskAt);
					const bool ward = LookHandArt(caster);
					art = caster->castingArt;
					// any other spell's art copy wakes nothing
					if (caster->actor && (our || ward)) {
						NoteHands(caster->actor->GetFormID());
					}
				});
				// the art he wears is none: no copy, as the game does for a caster that holds no art
				return art ? func(a_task, art) : 0;
			}
			static inline REL::Relocation<decltype(thunk)> func;

			static void Install()
			{
				const auto                 fn = REL::Relocation<std::uintptr_t>{ RELOCATION_ID(33403, 34185) }.address();
				const auto*                code = reinterpret_cast<const std::uint8_t*>(fn);
				std::optional<std::size_t> at;
				for (std::size_t i = kCloneArgBytes; i < kCloneScan && !at; ++i) {
					if (code[i] == 0xE8 && PassesCloneArgs(std::span<const std::uint8_t, kCloneArgBytes>(code + i - kCloneArgBytes, kCloneArgBytes))) {
						at = i;
					}
				}
				if (!at) {
					SKSE::log::warn("other casters: the hand's art copy call was not found - another caster's ward in the hand wears the player's look");
					return;
				}
				func = SKSE::GetTrampoline().write_call<5>(fn + *at, thunk);
				SKSE::log::info("other casters: the hand art hook is in (+0x{:X})", *at);
			}
		};

		// RE::Light keys a casting light by its record's id masked to the low 24 bits; a dark copy of ours (a generated id) would share that key
		// with other records, and with disableGameLights off RE::Light files the dark light's settings under it for every later light. So
		// while ReLight.dll runs, a dark light goes to the game's own call at the sites RE::Light hooks (RELight's way, its MakeMagicLight)
		using MakeLightFn = RE::NiPointLight*(RE::TESObjectLIGH*, RE::TESObjectREFR*, RE::NiNode*, bool, bool, bool);
		template <std::size_t N>
		struct ReLightSite
		{
			static RE::NiPointLight* thunk(RE::TESObjectLIGH* a_light, RE::TESObjectREFR* a_ref, RE::NiNode* a_node, bool a_forceDynamic,
				bool a_useLightRadius, bool a_affectRequesterOnly)
			{
				// a dark copy is an in-memory record that lights nothing (Wards.cpp DarkOf, the shared StrangeRunes.h): its own fields, no list
				const bool dark = a_light && a_light->IsDynamicForm() && a_light->data.radius == 1 && a_light->fade == 0.0f;
				return dark ? netimmerse_cast<RE::NiPointLight*>(a_light->GenDynamic(a_ref, a_node, a_forceDynamic, a_useLightRadius, a_affectRequesterOnly)) :
				              func(a_light, a_ref, a_node, a_forceDynamic, a_useLightRadius, a_affectRequesterOnly);
			}
			static inline REL::Relocation<MakeLightFn> func;
		};

		// post-load, after RE::Light wrote its hooks at its own load; only with ReLight.dll loaded, never on VR (its sites never read here)
		void InstallReLightSites()
		{
			if (REL::Module::IsVR() || !REX::W32::GetModuleHandleA("ReLight.dll")) {
				return;
			}
			const auto  game = REL::Relocation<std::uintptr_t>{ RELOCATION_ID(17208, 17610) }.address();
			std::size_t hooked = 0;
			const auto  wrap = [&](std::uintptr_t a_site, auto& a_next, auto a_thunk) {
				if (*reinterpret_cast<const std::uint8_t*>(a_site) != 0xE8) {
					return;
				}
				// the game's own light function, or a hook of it outside the exe (RE::Light's): a call to anything else of the game's is not the
				// one that was read
				std::int32_t rel = 0;
				std::memcpy(&rel, reinterpret_cast<const void*>(a_site + 1), sizeof(rel));
				const auto to = a_site + 5 + static_cast<std::uintptr_t>(static_cast<std::intptr_t>(rel));
				if (const auto text = REL::Module::get().segment(REL::Segment::textx); to != game && to >= text.address() && to < text.address() + text.size()) {
					return;
				}
				// trampoline sites: 3
				a_next = SKSE::GetTrampoline().write_call<5>(a_site, a_thunk);
				++hooked;
			};
			using Site = REL::Relocation<std::uintptr_t>;
			wrap(Site{ RELOCATION_ID(33603, 34381), REL::VariantOffset(0xAC, 0xE2, 0xAC) }.address(), ReLightSite<0>::func, ReLightSite<0>::thunk);
			wrap(Site{ RELOCATION_ID(33391, 34151), REL::VariantOffset(0x86, 0xCD, 0x86) }.address(), ReLightSite<1>::func, ReLightSite<1>::thunk);
			if (REL::Module::IsAE()) {
				wrap(Site{ RELOCATION_ID(33403, 34185), 0x407 }.address(), ReLightSite<2>::func, ReLightSite<2>::thunk);
			}
			SKSE::log::info("RE::Light runs: {} casting light call(s) wrapped - a dark ward light is made past it", hooked);
		}

		// The third way to the function that makes a caster's casting light (38784 -> 34151, the Signatures rows): the queued task a spell
		// select sends with the hands out calls it directly at 36991 +0x17A5. A note after it, as the caster slots do; 1.6.1170 only,
		// the call's bytes read first, so another version or another mod's hook there leaves it out (logged); not on VR
		std::atomic<std::uint32_t> gLightTaskCalls{ 0 };
		struct CasterLightTask
		{
			static std::uint64_t thunk(RE::Actor* a_actor, std::int32_t a_source, bool a_first, bool a_second)
			{
				const auto result = func(a_actor, a_source, a_first, a_second);
				gLightTaskCalls.fetch_add(1, std::memory_order_relaxed);
				if (a_actor) {
					NoteHands(a_actor->GetFormID());
				}
				return result;
			}
			static inline REL::Relocation<decltype(thunk)> func;

			static void Install()
			{
				if (REL::Module::IsVR() || REL::Module::get().version() != REL::Version{ 1, 6, 1170, 0 }) {
					SKSE::log::info("other casters: the light task note is for Skyrim 1.6.1170 only - left out here");
					return;
				}
				const auto   site = REL::Relocation<std::uintptr_t>{ REL::ID(36991) }.address() + 0x17A5;
				const auto   target = REL::Relocation<std::uintptr_t>{ REL::ID(38784) }.address();
				const auto*  code = reinterpret_cast<const std::uint8_t*>(site);
				std::int32_t rel = 0;
				std::memcpy(&rel, code + 1, sizeof(rel));
				if (code[0] != 0xE8 || site + 5 + static_cast<std::intptr_t>(rel) != target) {
					SKSE::log::warn("other casters: the light task call is not as read (another hook there?) - left out");
					return;
				}
				func = SKSE::GetTrampoline().write_call<5>(site, thunk);
				SKSE::log::info("other casters: the light task note is in");
			}
		};
	}

	// The one place a caster's ward is decided: the art hook above and the hand lights (DomeLights.cpp) both ask it, so the two
	// never disagree. The player's row for the player and for a look that keeps the player's look; kRows + the look for a look
	// with its own color (when its meshes are installed); kSlots for the game's own art.
	std::size_t TheirSlot(RE::TESObjectREFR* a_caster, std::size_t a_row)
	{
		if (!a_caster || a_caster == RE::PlayerCharacter::GetSingleton() || a_row >= kRows) {
			return a_row;
		}
		if (gTest.load() == 1) {
			return kSlots;
		}
		auto* actor = a_caster->As<RE::Actor>();
		if (!actor) {
			return a_row;
		}
		const auto looks = Looks();
		const auto look = LookOfCaster(actor, looks);
		switch (looks[look].mode) {
		case LookMode::kVanilla:
			return kSlots;
		case LookMode::kCustom:
			return LookInstalled(look) ? kRows + look : a_row;
		default:
			return a_row;
		}
	}

	// Another caster's ward IN THE HAND wears his look from the start. His magic caster attaches its casting art itself (never an art effect, so
	// InitHook never sees it), from a copy it starts once per art (HandCloneHook): right before that, the caster is handed the art his look wears.
	// No allocation; the tables are read-only after data load, GameArt takes gLock
	bool LookHandArt(RE::ActorMagicCaster* a_caster)
	{
		auto* art = a_caster ? a_caster->castingArt : nullptr;
		if (!art || a_caster->castingArtData.attachedArt) {
			return false;
		}
		auto* actor = a_caster->actor;
		if (!actor || actor->IsPlayerRef()) {
			return false;
		}
		// his cast has not started, so currentSpell is empty here: the game's own copy reads the spell he selected
		const auto effectOfArt = [&]() -> const RE::EffectSetting* {
			const auto  source = static_cast<std::size_t>(a_caster->castingSource);
			const auto* spell = source < RE::Actor::SlotTypes::kTotal ? actor->GetActorRuntimeData().selectedSpells[source] : nullptr;
			if (!spell) {
				return nullptr;
			}
			for (const auto* e : spell->effects) {
				if (e && e->baseEffect && e->baseEffect->data.castingArt == art) {
					return e->baseEffect;
				}
			}
			return nullptr;
		};
		// our art, or the game's own art of a Vanilla rank (as the art hook finds it): his look's hand then matches his dome
		const RE::EffectSetting* gameEffect = nullptr;
		std::optional<Ours>      ours;
		if (const auto it = gOurs.find(art); it != gOurs.end()) {
			ours = it->second;
		} else if (gAnyGame) {
			gameEffect = effectOfArt();
			ours = gameEffect ? GameOurs(gameEffect, art) : std::nullopt;
		}
		if (!ours) {
			return false;
		}
		// the player's look keeps the art he holds; a look of its own wears its art when installed; Vanilla the game's
		const auto        slot = TheirSlot(actor, ours->row);
		RE::BGSArtObject* look = slot >= kRows && slot < kSlots ? LookArt(slot - kRows, ours->kind) : nullptr;
		if (slot < kSlots && !look) {
			return true;
		}
		RE::BGSArtObject* swap = look;
		if (!look) {
			if (gameEffect) {
				return true;  // already the game's own art
			}
			const RE::EffectSetting* effect = effectOfArt();
			auto*                    game = effect ? GameArt(effect, art) : nullptr;
			if (!game || game == art) {
				return true;
			}
			const char* model = game->GetModel();
			swap = model && *model ? game : nullptr;  // the effect had no art of its own: none, as the game draws it
		}
		a_caster->castingArt = swap;
		if (gHandSwapped.fetch_add(1) < 20) {
			SKSE::log::info("other casters: {:08X}'s ward in the hand wears {}", actor->GetFormID(), look ? "his look's art" : "the game's own casting art");
		}
		return true;
	}

	void InstallOthers()
	{
		REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_ModelReferenceEffect[0] };
		InitHook::func = vtbl.write_vfunc(0x36, InitHook::thunk);
		DetachHook::func = vtbl.write_vfunc(0x27, DetachHook::thunk);
		REL::Relocation<std::uintptr_t> stop{ RE::VTABLE___StopHitEffectsVisitor[0] };
		StopHook::func = stop.write_vfunc(0x1, StopHook::thunk);
		CasterHook<0x7>::Install();
		CasterHook<0x11>::Install();
		CasterHook<0x12>::Install();
		// slot 0x1A reaches 0x1406c4cb0 too (34165), which makes the caster's casting light: a round after it culls that light
		CasterHook<0x1A, RE::BGSLoadGameBuffer*>::Install();
		if (!REL::Module::IsVR()) {
			HerDraw::Install();
		}
		SKSE::log::info("other casters: the art effect hooks are in");
		HandCloneHook::Install();
		CasterLightTask::Install();
		InstallReLightSites();
	}

	void NoteSlotArt(std::size_t a_slot, RE::BGSArtObject* a_hand, RE::BGSArtObject* a_dome, RE::BGSArtObject* a_dome360,
		RE::BGSArtObject* a_wornHand, RE::BGSArtObject* a_wornDome)
	{
		if (a_slot >= kRows && a_slot < kSlots) {
			gLookArt[a_slot - kRows] = { a_hand, a_dome, a_dome360, a_wornHand, a_wornDome };
			return;
		}
		if (a_slot >= kRows) {
			return;
		}
		// a shield row's meshes are looping copies already: another caster's shield ward wears his look's worn pair
		const bool                               looping = std::ranges::find(kShieldRows, a_slot) != kShieldRows.end();
		const std::pair<RE::BGSArtObject*, Kind> arts[] = { { a_hand, looping ? Kind::kWornHand : Kind::kHand },
			{ a_dome, looping ? Kind::kWornDome : Kind::kDome }, { a_dome360, Kind::kDome360 }, { a_wornHand, Kind::kWornHand },
			{ a_wornDome, Kind::kWornDome } };
		for (const auto& [art, kind] : arts) {
			if (art) {
				gOurs.try_emplace(art, Ours{ a_slot, kind });
			}
		}
	}

	void ResolveFactions()
	{
		auto*       dh = RE::TESDataHandler::GetSingleton();
		std::size_t found = 0;
		for (std::size_t i = 0; i < kFactionGroups.size() && dh; ++i) {
			gFactions[kGroups + i] = dh->LookupForm<RE::TESFaction>(kFactionGroups[i].id, kFactionGroups[i].plugin);
			if (gFactions[kGroups + i]) {
				++found;
			}
		}
		std::size_t installed = 0;
		for (std::size_t i = 0; i < kLooks; ++i) {
			if (LookInstalled(i)) {
				++installed;
			} else if (std::ranges::any_of(gLookArt[i], [](const auto* a_art) { return a_art != nullptr; })) {
				SKSE::log::warn("other casters: the {} look is missing some of its meshes - its casters wear the player's look", kLookTokens[i]);
			}
		}
		SKSE::log::info("other casters: {} of {} faction group(s) found, {} of {} look(s) installed", found, kFactionGroups.size(), installed, kLooks);
	}

	bool FactionLoaded(std::size_t a_look)
	{
		return a_look < kGroups || (a_look < kLooks && gFactions[a_look]);
	}

	bool LookArtInstalled(std::size_t a_look)
	{
		return LookInstalled(a_look);
	}

	void NoteTheirArt(const RE::EffectSetting* a_effect, const RE::BGSArtObject* a_ours, RE::BGSArtObject* a_theirs, RE::BGSArtObject* a_empty)
	{
		auto* had = a_theirs ? a_theirs : a_empty;
		if (!a_effect || !a_ours || !had || a_ours == had) {
			return;
		}
		auto& mine = gNext.of[a_effect];
		if (std::ranges::find(mine, a_ours, &ArtPair::first) == mine.end()) {
			mine.emplace_back(a_ours, had);
		}
		// no effect known (the hand's casting art): only real art, so one effect that had none never empties every caster's hands
		if (a_theirs) {
			gNext.first.try_emplace(a_ours, a_theirs);
		}
	}

	void NoteGameArt(const RE::EffectSetting* a_effect, const RE::BGSArtObject* a_theirs, std::size_t a_row, bool a_hand, bool a_looping, bool a_360)
	{
		if (a_effect && a_theirs && a_row < kRows && !gOurs.contains(a_theirs)) {
			const Kind kind = a_hand    ? (a_looping ? Kind::kWornHand : Kind::kHand) :
			                  a_looping ? Kind::kWornDome :
			                  a_360     ? Kind::kDome360 :
			                              Kind::kDome;
			gNext.game[a_effect].emplace_back(a_theirs, Ours{ a_row, kind });
		}
	}

	std::size_t GameRankRow(const RE::EffectSetting* a_effect, const RE::BGSArtObject* a_art)
	{
		const auto ours = gAnyGame && a_effect && a_art ? GameOurs(a_effect, a_art) : std::nullopt;
		return ours ? ours->row : kRows;
	}

	void NoteTheirLight(const RE::EffectSetting* a_effect, const RE::TESObjectLIGH* a_light)
	{
		if (a_effect && a_light) {
			const auto& c = a_light->data.color;
			gNext.light[a_effect] = (static_cast<Color>(c.red) << 16) | (static_cast<Color>(c.green) << 8) | c.blue;
		}
	}

	void PublishTheirs()
	{
		std::scoped_lock l{ gLock };
		gAnyGame = !gNext.game.empty();
		gTheirs = std::exchange(gNext, {});
	}

	std::optional<Color> GameLightColor(const RE::EffectSetting* a_effect)
	{
		std::scoped_lock l{ gLock };
		const auto       it = gTheirs.light.find(a_effect);
		return it != gTheirs.light.end() ? std::optional(it->second) : std::nullopt;
	}

	void SetOthersTest(int a_value)
	{
		gTest = a_value;
		WakeLights();
	}

	nlohmann::json OthersReport()
	{
		const auto looks = Looks();
		auto       out = nlohmann::json::object();
		for (std::size_t i = 0; i < kLooks; ++i) {
			const auto& p = looks[i];
			const char* mode = p.mode == LookMode::kCustom ? "custom" : p.mode == LookMode::kVanilla ? "vanilla" :
			                                                        p.mode == LookMode::kDefault     ? "default" :
			                                                                                           "mine";
			out[std::string(kLookTokens[i])] = { { "mode", mode }, { "color", HexColor(p.color) }, { "installed", LookInstalled(i) }, { "loaded", FactionLoaded(i) } };
		}
		auto slots = nlohmann::json::object();
		for (const auto s : { 0x7, 0x11, 0x12, 0x1A }) {
			slots[std::format("0x{:X}", s)] = gSlotCalls[s].load(std::memory_order_relaxed);
		}
		return { { "test", gTest.load() }, { "swapped", gSwapped.load() }, { "handSwapped", gHandSwapped.load() }, { "casterSlotCalls", std::move(slots) }, { "lightTaskCalls", gLightTaskCalls.load() },
			{ "looks", std::move(out) } };
	}
}
