// Dynamic Wards - SKSE plugin
// Copyright (C) 2026 izzydoingit
// GPL-3.0-or-later; see LICENSE and the notice at the top of main.cpp.

#include "Plugin.h"

#include <nlohmann/json.hpp>
#include <new>

namespace Plugin
{
	namespace
	{
		constexpr std::string_view kWardBody = "wardbodyfx";
		constexpr std::string_view kWardHand = "wardinhandfx";
		constexpr const char*      kEmptyModel = "Effects\\FXEmptyObject.nif";

		// 1.0's rows (wardgen.RUNTIME_TARGETS): hit and casting art, always
		struct TableRow
		{
			const char*   token;
			const char*   file;
			std::uint32_t id;
		};
		constexpr TableRow kTable[] = {
			{ "Novice", "Skyrim.esm", 0x00014C },
			{ "Apprentice", "Skyrim.esm", 0x05AD60 },
			{ "Adept", "Skyrim.esm", 0x05AD61 },
			{ "Spellbreaker", "Skyrim.esm", 0x07DCDB },
			{ "Novice", "MysticismMagic.esp", 0x78E9EA },
			{ "Novice", "MysticismMagic.esp", 0xD3BD22 },
			{ "Apprentice", "MysticismMagic.esp", 0x78E9ED },
			{ "Apprentice", "MysticismMagic.esp", 0xD40E23 },
			{ "Adept", "MysticismMagic.esp", 0x78E9EF },
			{ "Adept", "MysticismMagic.esp", 0xD40E24 },
			{ "Expert", "MysticismMagic.esp", 0x283347 },
			{ "Expert", "MysticismMagic.esp", 0x78E9F1 },
			{ "Expert", "MysticismMagic.esp", 0xD40E25 },
			{ "Master", "MysticismMagic.esp", 0x3DB99B },
			{ "Master", "MysticismMagic.esp", 0x78E9F3 },
			{ "Master", "MysticismMagic.esp", 0xD40E26 },
			{ "Expert", "Odin - Skyrim Magic Overhaul.esp", 0x134746 },
			{ "Adept", "ccbgssse045-hasedoki.esl", 0x000863 },
			{ "Crusader", "ccmtysse001-knightsofthenine.esl", 0x00081D },
			{ "Reman", "LegacyoftheDragonborn.esm", 0x124E5B },
			{ "Spellbreaker", "Artificer.esp", 0x00094C },
			{ "Spellbreaker", "Artificer.esp", 0x00094D },
			// Reliquary of Myth's Spellbreaker (its own ability ward, 100 Ward Power, the game's ward art) - as Artificer's
			{ "Spellbreaker", "Reliquary of Myth.esp", 0x051867 },
			{ "Vampire", "Better Vampires.esp", 0x47179D },
			{ "Vampire", "Better Vampires.esp", 0x4717A0 },
			{ "Vampire", "Better Vampire NPCs.esp", 0x074F60 },
			{ "Vampire", "Better Vampire NPCs.esp", 0x074F63 },
			{ "Vampire", "Better Vampire NPCs.esp", 0x074F64 },
			{ "Vampire", "Better Vampire NPCs.esp", 0x074F67 },
		};
		// ShieldConcSelf: the second effect of every vanilla ward spell; silent, or each ward would show two domes
		constexpr TableRow kSilent = { "silent", "Skyrim.esm", 0x0FCC62 };

		constexpr std::uint32_t kCrusaderShields[] = { 0x1662A6, 0x77AE52 };
		constexpr const char*   kLegacy = "LegacyoftheDragonborn.esm";
		constexpr const char*   kCrusaderHub = "DBM_CC_DivineCrusaderHOWPatch.esp";
		constexpr const char*   kKnights = "ccmtysse001-knightsofthenine.esl";
		constexpr std::uint32_t kCrusaderEnch = 0x000822;

		constexpr const char*   k360Plugin = "360 Ward.esp";
		constexpr const char*   k360Patch = "360WardUniversalPatchSKSE.dll";  // 360 Ward Universal Patch SKSE: the 360 dome needs both
		constexpr std::uint32_t k360Flash = 0x000803;                         // WardShieldHit

		constexpr const char*   kLookDir = "magic\\Dynamic Wards\\";
		constexpr const char*   kLightsGlobal = "DynamicWardsLights";    // the dome lights (Colored ward lights)
		constexpr const char*   kHandGlobal = "DynamicWardsHandLight";   // the hand light (Ward casting light)
		constexpr const char*   kPresentGlobal = "DynamicWardsPresent";  // always 1: the light mods' ward lights step down
		constexpr std::uint32_t kArtChanged = 'DWAC';                    // to RELight: casting art moved, find the hand lights again
		// the two applies made in the background (CheckArt), named once: ApplyAll keeps the hands' look for the menu
		constexpr const char* kWhyArtSwapped = "art swapped by another mod";
		constexpr const char* kWhyUnlock = "the 360 unlock changed";

		struct Art
		{
			RE::BGSArtObject*       hand = nullptr;
			RE::BGSArtObject*       dome = nullptr;  // the vanilla-shaped dome; also the 360 dome while it is locked
			RE::BGSArtObject*       dome360 = nullptr;
			RE::BGSReferenceEffect* flash = nullptr;
			// a rank row's looping copies (the build's `worn` meshes, on Magic\BeginLoopEnd.hkx) for an always-on ward: the cast
			// meshes' graph waits for a cast an item's constant effect never makes, so only the idle centre showed and the outer
			// layers were missing. The shield rows' own meshes
			// are already looping copies.
			RE::BGSArtObject* wornHand = nullptr;
			RE::BGSArtObject* wornDome = nullptr;
		};

		enum class How
		{
			kTable,
			kFound,  // only the slots that held a ward's art are replaced
			kSilent,
		};

		struct Target
		{
			RE::EffectSetting* effect{ nullptr };
			std::size_t        row{ 0 };
			How                how{};
			bool               castWard{ false }, hitWard{ false }, enchWard{ false };
			RE::BGSArtObject*  ownCast{ nullptr };
			RE::BGSArtObject*  ownHit{ nullptr };
			RE::BGSArtObject*  ownEnch{ nullptr };
			RE::TESObjectLIGH* ownLight{ nullptr };
			RE::TESObjectLIGH* takenLight = nullptr;  // what was there when the switch took it off (another mod's light survives)
			std::string        why;
			bool               constant = false;   // a constant effect (an item's ward while held or worn): never cast, so it wears the worn copies
			std::string        mod{};              // the plugin that added the effect, empty for the base game: the Other mods' wards list's name for it
			bool               leftAlone = false;  // its mod is ticked in that list: set at each apply (ApplyLocked), read by Worn
		};

		struct Changes
		{
			std::size_t art = 0, light = 0, shield = 0;
		};

		std::mutex              gLock;
		std::array<Art, kSlots> gArt{};  // 3.0: each row's ONE neutral set; Colors.cpp gives it the row's color
		RE::TESGlobal*          gLightsGlobal = nullptr;
		RE::TESGlobal*          gHandGlobal = nullptr;
		RE::TESGlobal*          gPresentGlobal = nullptr;
		bool                    gLightPlacer = false;
		RE::BGSArtObject*       gEmpty = nullptr;
		RE::BGSReferenceEffect* gNoFlash = nullptr;
		std::vector<Target>     gTargets;
		std::size_t             gSkipped = 0;
		std::atomic_bool        gHas360{ false };       // 360 Ward.esp loaded AND its Universal Patch
		bool                    gHas360Plugin = false;  // 360 Ward.esp alone (the menu says what is missing)
		// our 360 domes are installed (any row's): the installer puts them in only when 360 Ward.esp was in the plugin list, so a
		// player who adds 360 Ward later has the plugin and the patch but no 360 dome to wear: the menu then says
		// how to get them, and never offers a choice that changes nothing
		std::atomic_bool                                                 gHas360Meshes{ false };
		bool                                                             gUnlocked = true;
		std::size_t                                                      gDressed = 0;
		std::vector<std::pair<RE::TESObjectARMO*, RE::EnchantmentItem*>> gShields;
		RE::EnchantmentItem*                                             gCrusaderEnch = nullptr;
		std::string                                                      gLastApply = "never";
		std::string                                                      gFlashTemplate = "none";
		std::array<const Art*, kRows>                                    gRowArt{};  // what each row wears now, resolved once per apply
		std::unordered_map<const RE::EffectSetting*, std::size_t>        gTargetOf;  // effect -> gTargets index
		std::unordered_set<const RE::BGSArtObject*>                      gOurs;      // every art object made here: a slot holding one was dressed by us

		// Each shield ward has its own switch, and off means that shield raises no ward at all. A worn
		// shield raises its ward through its enchantment (Spellbreaker, the Crusader shields) or through an ability its equip
		// script adds (Reman's shield). Each such entry carries one more condition, this shield's hidden global, beside the game's own
		// IsBlocking: at 0 the game raises no ward there, and a ward that is up ends as one does when the block ends. The entry keeps its
		// ward, so a save made under either setting loads under the other with nothing left on or missing. The ward effect itself is left as
		// it is: the Creation Club Warlock ring wears Spellbreaker's effect through its own enchantment and keeps its ward.
		struct ShieldEntry
		{
			RE::Effect*        entry;
			RE::EffectSetting* ward;
			std::size_t        row;
			RE::MagicItem*     carrier;
			bool               ability;   // a spell the shield's script adds; else the shield's enchantment
			bool               switched;  // it has the condition
		};
		std::vector<ShieldEntry>                       gShieldEntries;
		std::array<RE::TESGlobal*, kShieldRows.size()> gShieldGlobals{};  // 1 = that shield raises its ward

		// the condition in front of the entry's own (first and no "or", so it holds beside whatever follows). false: none could be made
		[[nodiscard]] bool AddSwitch(RE::Effect& a_entry, RE::TESGlobal* a_global)
		{
			auto* item = a_global ? new RE::TESConditionItem() : nullptr;
			if (!item) {
				return false;
			}
			item->data.functionData.function = RE::FUNCTION_DATA::FunctionID::kGetGlobalValue;
			item->data.functionData.params[0] = a_global;
			item->data.comparisonValue.f = 1.0f;
			item->data.dataID = 0xFFFFFFFF;  // as a record's own: no alias
			item->next = a_entry.conditions.head;
			a_entry.conditions.head = item;
			return true;
		}

		// the 360 dome can be worn at all: 360 Ward, its Universal Patch and our 360 domes. gLock held
		bool Can360()
		{
			return gHas360 && gHas360Meshes;
		}

		// The dome a row wears now: the 360 dome where the player wants it (the Dome pick for the spell wards, each shield's own
		// pick for the shield rows) and 360 Ward + its Universal Patch are loaded and the 360 dome is unlocked; else the normal
		// dome. Either is our own art, so the Universal Patch never plays its pulse over it. gLock held.
		RE::BGSArtObject* DomeOf(std::size_t a_row, const Art* a_art)
		{
			const bool shield = std::ranges::find(kShieldRows, a_row) != kShieldRows.end();
			const bool want360 = shield ? ShieldDomeOf(a_row) == ShieldDome::k360 : Dome360();
			return (Can360() && want360 && gUnlocked && a_art->dome360) ? a_art->dome360 : a_art->dome;
		}

		// what one ward wears: with a_worn (WearsWorn) its row's looping copies where the row has them (the 360 dome loops
		// already)
		RE::BGSArtObject* HandOf(bool a_worn, const Art* a_art)
		{
			return a_worn && a_art->wornHand ? a_art->wornHand : a_art->hand;
		}

		// DomeOf, with a_worn its looping copy in place of the normal dome where the row has one
		RE::BGSArtObject* WornDomeOf(std::size_t a_row, bool a_worn, const Art* a_art)
		{
			auto* dome = DomeOf(a_row, a_art);
			return dome == a_art->dome && a_worn && a_art->wornDome ? a_art->wornDome : dome;
		}

		// an always-on ward of a rank row that wears ward art (one found by Ward Power alone is dressed with nothing): the
		// one test for wearing a row's worn copies (AlwaysOnWardRow's too)
		bool WearsWorn(const Target& a_t)
		{
			return a_t.constant && a_t.row < kRanks && (a_t.how == How::kTable || a_t.castWard || a_t.hitWard || a_t.enchWard);
		}

		// the art a dressed ward wears in each of its three slots (nullptr: that slot is not ours to dress) - ApplyAll puts it
		// on and CheckArt checks it, so the two never disagree
		struct Dress
		{
			RE::BGSArtObject* cast = nullptr;
			RE::BGSArtObject* hit = nullptr;
			RE::BGSArtObject* ench = nullptr;
		};

		Dress DressOf(const Target& a_t, const Art* a_art)
		{
			const bool  worn = WearsWorn(a_t);
			auto* const dome = WornDomeOf(a_t.row, worn, a_art);
			const bool  table = a_t.how == How::kTable;
			Dress       d;
			if (table || a_t.castWard) {
				d.cast = HandOf(worn, a_art);
			}
			if (table || a_t.hitWard) {
				d.hit = dome;
			}
			// the enchantment slot: where the hit slot already carries ours it keeps what it wore before 3.4 (the cast-graph dome,
			// or the 360 dome on that pick), so the worn copy never adds a second full dome; a ward whose only dome is this slot
			// wears the hit slot's choice
			if (!table && a_t.enchWard) {
				d.ench = a_t.hitWard ? DomeOf(a_t.row, a_art) : dome;
			}
			return d;
		}

		// the player and every actor near her, for the Legacy shields' switch
		std::vector<RE::Actor*> ShieldActors()
		{
			std::vector<RE::Actor*> out;
			auto*                   player = RE::PlayerCharacter::GetSingleton();
			if (player) {
				out.push_back(player);
			}
			// every process level: an NPC in a lower one keeps an effect too, and one switched under it never gives its Ward Power
			// back
			if (auto* lists = RE::ProcessLists::GetSingleton()) {
				for (auto* handles : { &lists->highActorHandles, &lists->middleHighActorHandles, &lists->middleLowActorHandles, &lists->lowActorHandles }) {
					for (auto& handle : *handles) {
						if (auto actor = handle.get(); actor && actor.get() != player) {
							out.push_back(actor.get());
						}
					}
				}
			}
			return out;
		}

		// loaded, not merely present: LookupModByName also finds a plugin that is installed but not enabled
		bool Loaded(RE::TESDataHandler* a_dh, std::string_view a_name)
		{
			return a_dh && (a_dh->LookupLoadedModByName(a_name) || a_dh->LookupLoadedLightModByName(a_name));
		}

		bool MeshExists(const std::string& a_rel)
		{
			RE::BSResourceNiBinaryStream s(std::string("meshes\\") + a_rel);
			return s.good();
		}

		RE::BGSArtObject* MakeArtObject(const std::string& a_model)
		{
			auto* art = NewForm<RE::BGSArtObject>();
			if (art) {
				art->SetModel(a_model.c_str());
				gOurs.insert(art);
			}
			return art;
		}

		std::string ModelOf(const RE::BGSArtObject* a_art)
		{
			return Lower(a_art && a_art->GetModel() ? a_art->GetModel() : "");
		}

		// an always-on ward ranked by its strength: a constant effect whose value is Ward Power (an item's ward while held or worn)
		bool AlwaysOnPower(const RE::EffectSetting& a_effect)
		{
			return a_effect.data.castingType == RE::MagicSystem::CastingType::kConstantEffect && a_effect.data.primaryAV == RE::ActorValue::kWardPower;
		}

		float StrongestWard(const RE::EffectSetting* a_effect, const std::unordered_map<const RE::EffectSetting*, float>& a_carriers)
		{
			const auto it = a_carriers.find(a_effect);
			return it == a_carriers.end() ? 0.0f : it->second;
		}

		bool Unlocked()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return true;
			}
			const auto rule = UnlockRule();
			if (rule == Unlock::kPerk) {
				auto* perk = ResolveForm(UnlockPerk());
				return perk && perk->Is(RE::FormType::Perk) && player->HasPerk(perk->As<RE::BGSPerk>());
			}
			// the skill level itself, as the game's own perk requirements read it: a skill raised or lowered by a modifier (a
			// mod's fortify-skill effect, modav) does not lock or unlock the dome
			const auto need = UnlockSkill(rule);
			return !need || player->AsActorValueOwner()->GetBaseActorValue(RE::ActorValue::kRestoration) >= *need;
		}

		template <class T>
		void Put(T*& a_slot, T* a_want, std::size_t& a_changed)
		{
			if (a_slot != a_want) {
				a_slot = a_want;
				++a_changed;
			}
		}

		// a ward we do not dress gets its own art back only where we put ours: art another mod set after load stays
		void Restore(RE::BGSArtObject*& a_slot, RE::BGSArtObject* a_own, std::size_t& a_changed)
		{
			if (a_slot != a_own && gOurs.contains(a_slot)) {
				a_slot = a_own;
				++a_changed;
			}
		}

		// one dark copy per light (the shared StrangeRunes.h way): the ward still finds a light to make and it lights nothing. Strange Runes'
		// menu sets a light only on a ward effect that has one, so its next pick still lands, and the art check notes it (gLock)
		std::unordered_map<const RE::TESObjectLIGH*, RE::TESObjectLIGH*> gDark;

		// Strange Runes' second light on every cast ward: a Light effect of its own on the caster, blue or amber whatever the ward's color,
		// up half a second before our dome's light and a moment after it. It wears its light's dark copy while Ward light is on (gLock)
		struct RunesWardGlow
		{
			RE::EffectSetting* effect{ nullptr };
			RE::TESObjectLIGH* light{ nullptr };  // the one it loaded with
		};
		std::vector<RunesWardGlow> gRunesWardGlows;
		bool                       gRunesGlowsOurs = false;  // our own ward lights run: before that, and after a load work that stopped, the glows stay as they are (gLock)
		std::atomic_bool           gWardLight{ false };      // Ward light as the last apply put it on

		// the Other mods' wards list, made once on the main thread when the wards are found (the menu draws on the render thread; gLock)
		std::vector<WardMod> gWardMods;
		std::vector<WardMod> ReadWardMods();

		bool IsDark(const RE::TESObjectLIGH* a_light)
		{
			return a_light && std::ranges::any_of(gDark, [&](const auto& a_p) { return a_p.second == a_light; });
		}

		// radius 1, never 0, so no attenuation divides by zero; made at data load for the lights known then (FindWards)
		RE::TESObjectLIGH* DarkOf(RE::TESObjectLIGH* a_light)
		{
			if (!a_light || IsDark(a_light)) {
				return a_light;
			}
			if (const auto it = gDark.find(a_light); it != gDark.end()) {
				return it->second;
			}
			// stored only once made: a failed creation returns null (the slot then carries no light, as a dark copy would) and is tried again
			auto* dark = NewForm<RE::TESObjectLIGH>();
			if (!dark) {
				return nullptr;
			}
			dark->data = a_light->data;
			dark->data.radius = 1;
			dark->fade = 0.0f;
			// a light that lights nothing never takes one of the few shadow slots
			dark->data.flags.reset(RE::TES_LIGHT_FLAGS::kSpotShadow, RE::TES_LIGHT_FLAGS::kHemiShadow, RE::TES_LIGHT_FLAGS::kOmniShadow);
			gDark.emplace(a_light, dark);
			return dark;
		}

		// off: take the light and remember it. on: give back what was taken, else the light it loaded with.
		void ApplyLight(Target& a_t, bool a_on, bool a_restoreOwn, std::size_t& a_changed)
		{
			auto& light = a_t.effect->data.light;
			if (!a_on) {
				if (light) {
					a_t.takenLight = light;
					light = nullptr;
					++a_changed;
				}
				return;
			}
			// a dark copy of ours (a ward that was left to Strange Runes) counts as no light
			if (!light || IsDark(light)) {
				auto* back = a_t.takenLight ? a_t.takenLight : (a_restoreOwn || light ? a_t.ownLight : nullptr);
				if (back != light) {
					light = back;
					++a_changed;
				}
			}
			a_t.takenLight = nullptr;
		}

		const RE::BGSReferenceEffect* FindFlashTemplate(RE::TESDataHandler* a_dh)
		{
			if (auto* fx = a_dh->LookupForm<RE::BGSReferenceEffect>(k360Flash, k360Plugin)) {
				return fx;
			}
			for (auto* fx : a_dh->GetFormArray<RE::BGSReferenceEffect>()) {
				if (fx && Contains(ModelOf(fx->data.artObject), "wardshieldhitfx")) {
					return fx;
				}
			}
			return nullptr;
		}
		// what a row wears now: its neutral art (Colors.cpp colors it), or nothing for a Vanilla row
		const Art* ArtFor(std::size_t a_row)
		{
			if (a_row >= kRows || !RowColor(a_row)) {
				return nullptr;
			}
			const auto& a = gArt[a_row];
			return a.hand && a.dome ? &a : nullptr;
		}

		// the hands and domes carry an ENB light sprite in the ENB set (`ENB\`), none in the other; the hit flash is one set
		std::string ModelName(std::string_view a_kind, std::size_t a_row)
		{
			const bool enbSet = a_kind != "wardshieldhitfx" && LightingPick() == Lighting::kEnb;
			return std::format("{}{}{} - {}.nif", kLookDir, enbSet ? "ENB\\" : "", a_kind, SlotToken(a_row));
		}

		// what a ward wears now: nothing for the silent effect or a Vanilla row.
		// Strange Runes restyles every ward spell's effect that carries the MagicWard keyword from its scripts (its MCM's
		// ward look, set again at each load); a rank the player left to Strange Runes keeps those, and we leave them
		bool RunesOwn(const Target& a_t)
		{
			return StrangeRunesRow(a_t.row) && a_t.effect->HasKeywordString("MagicWard");
		}

		// a ward of a plugin ticked in the Other mods' wards list keeps its own look, for every caster
		bool LeftAloneWard(const Target& a_t)
		{
			return a_t.leftAlone;
		}

		const Art* Worn(const Target& a_t)
		{
			if (a_t.how == How::kSilent || RunesOwn(a_t) || LeftAloneWard(a_t)) {
				return nullptr;
			}
			return gRowArt[a_t.row];
		}

		// Strange Runes' scripts set a light on every MagicWard effect: on a ward we leave to its look (or Vanilla) that light is put out and
		// DomeLights.cpp hangs our hand light in its color, so one light shows
		bool RunesLight(const Target& a_t)
		{
			return a_t.how != How::kSilent && !LeftAloneWard(a_t) && a_t.row < kRows && StrangeRunesLoaded() && a_t.effect->HasKeywordString("MagicWard");
		}

		// the wards whose record light the apply takes off: our casting art (DomeLights.cpp lights the hand), or Strange Runes' light above
		bool TakesLight(const Target& a_t)
		{
			if (a_t.how == How::kSilent) {
				return false;
			}
			const Art* a = Worn(a_t);
			return a ? (a_t.how == How::kTable || a_t.castWard) : RunesLight(a_t);
		}

		// the table entry of a ward we found, or nullptr (gLock held)
		const Target* TargetOf(const RE::EffectSetting* a_effect)
		{
			const auto it = gTargetOf.find(a_effect);
			return it == gTargetOf.end() ? nullptr : &gTargets[it->second];
		}

		RE::TESGlobal* MakeGlobal(const char* a_id)
		{
			if (auto* had = RE::TESForm::LookupByEditorID<RE::TESGlobal>(a_id)) {
				had->value = 1.0f;  // registered already (a reload, an old ESP's form of that name): its value is ours from here
				return had;
			}
			auto* g = NewForm<RE::TESGlobal>();
			if (!g) {
				return nullptr;
			}
			g->value = 1.0f;
			g->SetFormEditorID(a_id);
			const auto& [map, lock] = RE::TESForm::GetAllFormsByEditorID();
			{
				RE::BSWriteLockGuard guard{ lock };
				if (!map) {
					return nullptr;
				}
				map->insert({ RE::BSFixedString(a_id), g });
			}
			return RE::TESForm::LookupByEditorID<RE::TESGlobal>(a_id) == g ? g : nullptr;
		}

		// A ward held ready kept the hand art of the color picked BEFORE a menu change until another ward was equipped:
		// the art sits on the magic effect and the game attaches it to the hand when the spell is equipped. Measured
		// (devbench): Actor.UnequipSpell + EquipSpell on one hand changed that hand to the new color while the other kept
		// the old; the caster's own Deselect/Select did nothing. So each hand holding a dressed ward is re-equipped through
		// the game's calls those two Papyrus natives jump to.

		// Only a hand whose effect's casting art was swapped is re-equipped (a_castChanged - a row turned Vanilla or left to
		// another mod): each re-equip restarts the hand's casting art. A new color or Hand Brightness needs none - the copy in the hand is
		// repainted where it is (Colors.cpp ApplyColors). gLock held; SendHands makes the calls once it is released.
		struct HandCall
		{
			RE::SpellItem*                        spell{ nullptr };
			std::int32_t                          hand{ 0 };  // 0 left, 1 right
			std::vector<const RE::EffectSetting*> changed;    // its effects whose casting art moved
			// the effects its re-equip answers as a swap (gSwapSent once it is done); a menu or devbench refresh answers none
			std::vector<const RE::EffectSetting*> answers;
			std::uint32_t                         letGo{ 0 };        // the hand's let-go count when the call was made (gHandLetGo)
			bool                                  restore{ false };  // a refused equip left the hand empty: the next send equips it only
			RE::FormID                            spellId{ 0 };      // the spell looked up again before an empty hand's equip uses it
			std::uint8_t                          tries{ 0 };        // refused equips of ours that left this hand empty in a row
			bool                                  wait{ false };     // its refill waits for QueueRefill's later drain
			std::uint32_t                         triedAt{ 0 };      // her action count (gHerActions) at its last refused equip
		};

		// each hand's count of spells she let go (DeselectSpellImpl, Others.cpp; our own re-equip's not counted): an owed call made
		// before her hand let its spell go is owed nothing - equipping it again copied its art afresh
		std::array<std::atomic<std::uint32_t>, 2> gHandLetGo{};

		std::vector<HandCall> HandsToRefresh(const std::unordered_set<const RE::EffectSetting*>& a_castChanged)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->Get3D()) {
				return {};
			}
			std::vector<HandCall> out;
			for (const std::int32_t hand : { 0, 1 }) {
				auto* spell = skyrim_cast<RE::SpellItem*>(player->GetEquippedObject(hand == 0));
				if (!spell) {
					continue;
				}
				HandCall call{ spell, hand, {}, {}, gHandLetGo[static_cast<std::size_t>(hand)].load(std::memory_order_relaxed), false, spell->GetFormID() };
				for (const auto* e : spell->effects) {
					if (e && e->baseEffect && a_castChanged.contains(e->baseEffect)) {
						call.changed.push_back(e->baseEffect);
					}
				}
				if (!call.changed.empty()) {
					out.push_back(std::move(call));
				}
			}
			return out;
		}

		// the game's own equip calls by hand slot (0 left, 1 right): Papyrus' Actor.UnequipSpell / EquipSpell check their arguments and
		// jump straight to them (natives 54669 / 54666; 1.5.97 37947 / 37940, 1.6.1170 and 1.7.104 38903 / 38896, the manager
		// ActorEquipManager's singleton - read in all three exes; VR's Address Library maps the 1.5.97 ids from 0.288.0, EquipCallsReady)
		void EquipBySlot(RE::ActorEquipManager* a_manager, bool a_equip, RE::Actor* a_actor, RE::SpellItem* a_spell, std::uint32_t a_slot)
		{
			using func_t = void(RE::ActorEquipManager*, RE::Actor*, RE::SpellItem*, std::uint32_t);
			static REL::Relocation<func_t> unequip{ RELOCATION_ID(37947, 38903) };
			static REL::Relocation<func_t> equip{ RELOCATION_ID(37940, 38896) };
			(a_equip ? equip : unequip)(a_manager, a_actor, a_spell, a_slot);
		}

		// set while our own re-equip runs on this thread (SendHands), so the draw it may pass is never counted as hers
		std::atomic_bool gOwnEquip{ false };

		// hands an apply left out because they were casting, one entry per hand and spell with every ward it held: re-equipped
		// at the next art check that finds that hand free and still holding that spell - one queued as her cast ends (Others.cpp
		// FinishCastImpl) - so a ward held mid-cast is answered once the cast is over and a hand is never re-equipped twice (gLock)
		std::vector<HandCall> gSwapDeferred;
		// hands the next menu or devbench apply re-equips, one entry per hand and spell: held back by the swap gate, or holding a ward
		// whose casting art a background apply moved (another mod's swap, the unlock - it takes no hand looks). An entry is kept only
		// while that hand still holds that spell (a new equip copies the art afresh), and a refresh of that hand and spell takes it out
		// (gLock)
		std::vector<HandCall> gOwedHands;
		std::atomic_bool      gHandsOwed{ false };  // gSwapDeferred holds something: the cast-end hook's one test
		// an apply that moved casting art has not looked at the hands yet. Still set at the next apply, the last one was cut off
		// in between (no memory): every ward then counts as moved, so a hand left in its old art is refreshed (gLock)
		bool gHandsUnseen{ false };

		// gLock held: the armed word follows the two lists
		void ArmOwed()
		{
			gHandsOwed.store(!gSwapDeferred.empty(), std::memory_order_relaxed);
		}

		[[nodiscard]] bool HandCasting(std::int32_t a_hand);

		// what a send did with one hand (AfterSend acts on it)
		enum class Sent : std::uint8_t
		{
			kDone,     // re-equipped
			kGone,     // the hand holds another spell now: its equip copied that art afresh, nothing is owed
			kCasting,  // a cast started since the hand was picked: it waits for the cast's end
			kNotRun,   // no player or equip manager, or an unequip that failed with the spell still in the hand: the hand keeps its turn
			kNoCalls,  // VR with an Address Library older than the equip calls: the hand keeps its art until her next draw
			kEmptied,  // the equip after the unequip was refused and the hand is empty: it waits, and its next send equips the spell only
		};
		// one outcome per hand: a send holds at most one call per hand (left, right), so its outcomes need no allocation
		using Sents = std::array<Sent, 2>;

		// VR's Address Library maps the two equip ids from release 0.288.0 on; an id missing there stops the game at its first use
		[[nodiscard]] bool EquipCallsReady()
		{
#ifdef ENABLE_SKYRIM_VR
			static const bool ready = REL::IDDB::get().IsVRAddressLibraryAtLeastVersion("0.288.0");
			return ready;
#else
			return true;
#endif
		}

		// a waiting or owed call still applies: her hand let no spell go since it was made, and it holds that spell - or is still empty
		// after a refused equip of ours
		[[nodiscard]] bool StillOwed(RE::PlayerCharacter* a_player, const HandCall& a_c)
		{
			if (!a_player || (a_c.hand != 0 && a_c.hand != 1) || a_c.letGo != gHandLetGo[static_cast<std::size_t>(a_c.hand)].load(std::memory_order_relaxed)) {
				return false;
			}
			auto* held = a_player->GetEquippedObject(a_c.hand == 0);
			return held ? skyrim_cast<RE::SpellItem*>(held) == a_c.spell : a_c.restore;
		}

		// each hand by the game's own calls in this main-thread task, its outcome into a_out (kNotRun until sent). The hand is looked at
		// again here, as listeners and shield moves ran since it was picked: one holding another spell is left (the old spell never goes
		// over hers), one casting now waits
		void SendHands(const std::vector<HandCall>& a_hands, Sents& a_out)
		{
			std::ranges::fill(a_out, Sent::kNotRun);
			if (a_hands.size() > a_out.size()) {
				return;
			}
			// before the manager's singleton: on VR an Address Library too old for the calls is never asked for any of their ids
			if (!EquipCallsReady()) {
				static std::atomic_bool told{ false };
				if (!a_hands.empty() && !told.exchange(true)) {
					Guarded("hand refresh line", []() {
						SKSE::log::warn("hand refresh: VR's Address Library is older than 0.288.0 - a held ward keeps its art until the next draw (update it to have it at once)");
					});
				}
				std::ranges::fill(a_out, Sent::kNoCalls);
				return;
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* equipManager = RE::ActorEquipManager::GetSingleton();
			if (!player || !equipManager) {
				return;
			}
			for (std::size_t i = 0; i < a_hands.size(); ++i) {
				const auto& call = a_hands[i];
				const auto  spell = call.spell;
				const auto  hand = call.hand;
				const char* side = hand == 0 ? "left" : "right";
				// the spell is read only while the hand still holds it: a spell made at run time may be gone once the hand let it go; a hand
				// a refused equip of ours left empty has its spell looked up again by its id first
				auto* held = player->GetEquippedObject(hand == 0);
				// a hand that let its spell go since the call was made (a listener's own re-equip) copied the art afresh: owed nothing
				const bool letGoSince = (hand == 0 || hand == 1) && call.letGo != gHandLetGo[static_cast<std::size_t>(hand)].load(std::memory_order_relaxed);
				const bool holds = held && !letGoSince && skyrim_cast<RE::SpellItem*>(held) == spell;
				const bool refill = !held && !letGoSince && call.restore && RE::TESForm::LookupByID<RE::SpellItem>(call.spellId) == spell;
				a_out[i] = !holds && !refill ? Sent::kGone : HandCasting(hand) ? Sent::kCasting :
				                                                                 Sent::kDone;
				const auto* caster = player->GetActorRuntimeData().magicCasters[hand];
				Guarded("hand refresh line", [&]() {
					SKSE::log::info("hand refresh ({}): at the send the hand {} (caster state {}{})", side,
						!holds && !refill          ? std::string("no longer holds its spell") :
						refill                     ? std::format("is empty since a refused equip - {} goes back", spell->GetName()) :
						a_out[i] == Sent::kCasting ? std::format("holds {}, casting it - it waits for the cast's end", spell->GetName()) :
													 std::format("still holds {}", spell->GetName()),
						caster ? static_cast<int>(caster->state.get()) : -1, caster && caster->currentSpell ? ", a spell in it" : "");
				});
				if (a_out[i] != Sent::kDone) {
					continue;
				}
				// the unequip may let go of the hand's last hold on a spell made at run time: it is looked up again by its id before
				// the equip uses it, and only its id is named after the equip
				const auto id = call.spellId;
				gOwnEquip = true;
				// a listener's throw ends here: the hand is read below as after any refused equip, and gOwnEquip never stays set
				bool left = refill;
				if (!refill) {
					Guarded("hand refresh unequip", [&]() {
						EquipBySlot(equipManager, false, player, spell, static_cast<std::uint32_t>(hand));
						left = true;
					});
				}
				// a listener of the unequip that put something else in that hand meanwhile wins: it is newer than the spell this puts back
				const auto* newer = player->GetEquippedObject(hand == 0);
				// an unequip cut off before it changed the hand: the old art is still there, so an equip over it would refresh nothing
				if (!left && newer && skyrim_cast<const RE::SpellItem*>(newer) == spell) {
					gOwnEquip = false;
					a_out[i] = Sent::kNotRun;
					Guarded("hand refresh line", [&]() { SKSE::log::warn("hand refresh ({}): the unequip failed and the hand still holds its spell - tried again at the next art check", side); });
					continue;
				}
				if (newer && skyrim_cast<const RE::SpellItem*>(newer) != spell) {
					gOwnEquip = false;
					a_out[i] = Sent::kGone;
					Guarded("hand refresh line", [&]() { SKSE::log::info("hand refresh ({}): another object came into the hand as its spell left - left there", side); });
					continue;
				}
				const bool alive = RE::TESForm::LookupByID<RE::SpellItem>(id) == spell;
				if (alive) {
					Guarded("hand refresh equip", [&]() { EquipBySlot(equipManager, true, player, spell, static_cast<std::uint32_t>(hand)); });
				}
				gOwnEquip = false;
				if (!alive) {
					a_out[i] = Sent::kGone;
					Guarded("hand refresh line", [&]() { SKSE::log::warn("hand refresh ({}): its spell {:08X} was gone after the unequip - not equipped again", side, id); });
					continue;
				}
				// done only when the spell is back in that hand: a refused equip that left the hand empty waits to put it back, one that left
				// another object there is owed nothing
				if (auto* after = player->GetEquippedObject(hand == 0); skyrim_cast<RE::SpellItem*>(after) != spell) {
					a_out[i] = after ? Sent::kGone : Sent::kEmptied;
					Guarded("hand refresh line", [&]() { SKSE::log::warn("hand refresh ({}): spell {:08X} was not back in the hand after the equip ({})", side, id, after ? "another object is there" : "the hand is empty - it goes back at the next art check"); });
					continue;
				}
				Guarded("hand refresh line", [&]() { SKSE::log::info("hand refresh ({}): spell {:08X} re-equipped by the game's own calls", side, id); });
			}
		}
	}

	namespace
	{
		// Strange Wards' three picks are told apart by its dome's base color (read off its three meshes)
		enum class StrangePick : std::uint8_t
		{
			kNone,  // not installed
			kBlue,
			kAmber,
			kWhite,  // its Sswaye Special
			kUnknown
		};
		std::atomic<StrangePick> gStrangePick{ StrangePick::kNone };
		constexpr RE::NiColor    kStrangeBlue{ 0.098f, 0.592f, 0.902f };
		constexpr RE::NiColor    kStrangeAmber{ 0.886f, 0.345f, 0.133f };
		constexpr RE::NiColor    kStrangeWhite{ 0.935f, 0.869f, 0.843f };
		constexpr RE::FormID     kWardHandLight = 0x02F3EF;  // Skyrim.esm MagicLightWardHand01

		[[nodiscard]] bool NearColor(const RE::NiColor& a_a, const RE::NiColor& a_b)
		{
			return std::abs(a_a.red - a_b.red) < 0.02f && std::abs(a_a.green - a_b.green) < 0.02f && std::abs(a_a.blue - a_b.blue) < 0.02f;
		}

		[[nodiscard]] StrangePick PickOf(const RE::NiColor& a_base)
		{
			return NearColor(a_base, kStrangeBlue)  ? StrangePick::kBlue :
			       NearColor(a_base, kStrangeAmber) ? StrangePick::kAmber :
			       NearColor(a_base, kStrangeWhite) ? StrangePick::kWhite :
			                                          StrangePick::kUnknown;
		}

		[[nodiscard]] const char* PickName(StrangePick a_pick)
		{
			switch (a_pick) {
			case StrangePick::kNone:
				return "none";
			case StrangePick::kBlue:
				return "Blue";
			case StrangePick::kAmber:
				return "Amber";
			case StrangePick::kWhite:
				return "Sswaye Special";
			default:
				return "unknown";
			}
		}
	}

	// the dome at the game's own path is Strange Wards' when one of its textures lies under effects\po3_strangerunes\. The
	// model loader resolves on VR the way Colors.cpp's masters do
	void NoteStrangeWards()
	{
		RE::NiPointer<RE::NiNode> root;
		if (RE::BSModelDB::Demand("magic\\wardbodyfx.nif", root, RE::BSModelDB::DBTraits::ArgsType{}) != RE::BSResource::ErrorCode::kNone || !root) {
			SKSE::log::info("wards: Strange Wards not looked for (the game's ward dome did not load)");
			return;
		}
		bool                       installed = false;
		auto                       pick = StrangePick::kUnknown;
		std::optional<RE::NiColor> firstBase;  // named in the log when no block names a pick
		EachEffectBlock(root.get(), [&](RE::BSGeometry*, RE::BSEffectShaderProperty*, RE::BSEffectShaderMaterial* a_mat) {
			if (!StrangeWardsTexture(a_mat->sourceTexturePath.c_str(), a_mat->greyscaleTexturePath.c_str())) {
				return;  // only Strange Wards' own blocks tell its pick
			}
			installed = true;
			const RE::NiColor base{ a_mat->baseColor.red, a_mat->baseColor.green, a_mat->baseColor.blue };
			firstBase = firstBase.value_or(base);
			if (pick == StrangePick::kUnknown) {
				pick = PickOf(base);  // the first block that names a pick decides
			}
		});
		if (!installed) {
			gStrangePick = StrangePick::kNone;
			SKSE::log::info("wards: Strange Wards is not installed");
			return;
		}
		gStrangePick = pick;
		AdoptStrangeWards();
		const auto* color = pick == StrangePick::kAmber ? &kStrangeAmber : pick == StrangePick::kWhite ? &kStrangeWhite :
		                                                                                                 nullptr;
		auto*       light = color ? RE::TESForm::LookupByID<RE::TESObjectLIGH>(kWardHandLight) : nullptr;
		if (light) {
			const auto byte = [](float a_v) { return static_cast<std::uint8_t>(std::clamp(std::lround(a_v * 255.0f), 0L, 255L)); };
			light->data.color = RE::Color{ byte(color->red), byte(color->green), byte(color->blue), 0 };
		}
		const auto seen = firstBase.value_or(RE::NiColor{});
		SKSE::log::info("wards: Strange Wards is installed, its {} pick{} - the rank rows wear its look unless the player picked otherwise; the game's ward hand light {}",
			PickName(pick), pick == StrangePick::kUnknown ? std::format(" (dome color {:.3f} {:.3f} {:.3f})", seen.red, seen.green, seen.blue) : std::string(),
			light ? "takes its color" : color ? "was not found and keeps its own color" :
												"keeps its own color");
	}

	bool StrangeWardsInstalled()
	{
		return gStrangePick.load() != StrangePick::kNone;
	}

	void MakeArt()
	{
		std::scoped_lock l{ gLock };
		auto*            dh = RE::TESDataHandler::GetSingleton();
		const auto*      tmpl = dh ? FindFlashTemplate(dh) : nullptr;
		gFlashTemplate = tmpl ? std::format("{} (art {}, flags {})", Where(tmpl), ModelOf(tmpl->data.artObject), tmpl->data.flags.underlying()) :
		                        std::string("none, FaceTarget default");
		auto makeFlash = [&](RE::BGSArtObject* a_art) -> RE::BGSReferenceEffect* {
			auto* fx = NewForm<RE::BGSReferenceEffect>();
			if (fx) {
				if (tmpl) {
					fx->data = tmpl->data;
				} else {
					fx->data.flags = RE::BGSReferenceEffect::Flag::kFaceTarget;
				}
				fx->data.artObject = a_art;
				fx->data.effectShader = nullptr;
			}
			return fx;
		};
		gEmpty = MakeArtObject(kEmptyModel);
		gNoFlash = makeFlash(gEmpty);
		gHas360Plugin = Loaded(dh, k360Plugin);
		gHas360 = gHas360Plugin && REX::W32::GetModuleHandleA(k360Patch) != nullptr;
		gLightPlacer = REX::W32::GetModuleHandleA("po3_LightPlacer.dll") != nullptr;
		gLightsGlobal = MakeGlobal(kLightsGlobal);
		gHandGlobal = MakeGlobal(kHandGlobal);
		gPresentGlobal = MakeGlobal(kPresentGlobal);
		std::size_t made = 0, missing = 0, worn = 0, looks = 0;
		for (std::size_t row = 0; row < kSlots; ++row) {
			const auto hand = ModelName("wardinhandfx", row);
			const auto dome = ModelName("wardbodyfx", row);
			if (!MeshExists(hand) || !MeshExists(dome)) {
				if (row < kRows) {
					++missing;
				}
				continue;
			}
			Art                                                          a{ MakeArtObject(hand), MakeArtObject(dome) };
			std::vector<std::pair<const RE::BGSArtObject*, std::string>> arts{ { a.hand, hand }, { a.dome, dome } };
			if (const auto d360 = ModelName("wardbodyfx 360", row); MeshExists(d360)) {
				a.dome360 = MakeArtObject(d360);
				arts.emplace_back(a.dome360, d360);
			}
			// both looping copies or neither (each rank row's; the build writes them in pairs), colored with the row (ten small
			// meshes; the devbench preview plays them in the rank rows). Half a pair is named: the row's always-on wards would
			// fall back to the cast meshes and their missing outer layers
			const auto wh = ModelName("wardinhandfx worn", row), wd = ModelName("wardbodyfx worn", row);
			const bool rank = row < kRanks || row >= kRows;  // the build ships them for the five ranks and the looks
			const bool hasHand = rank && MeshExists(wh), hasDome = rank && MeshExists(wd);
			if (hasHand && hasDome) {
				a.wornHand = MakeArtObject(wh);
				a.wornDome = MakeArtObject(wd);
				arts.emplace_back(a.wornHand, wh);
				arts.emplace_back(a.wornDome, wd);
				++worn;
			} else if (hasHand != hasDome) {
				SKSE::log::warn("art: {} has only one of its worn copies ({} is missing) - its always-on wards wear the cast meshes", SlotToken(row),
					hasHand ? wd : wh);
			}
			if (const auto hit = ModelName("wardshieldhitfx", row); MeshExists(hit)) {
				auto* flashArt = MakeArtObject(hit);
				a.flash = makeFlash(flashArt);
				arts.emplace_back(flashArt, hit);
			}
			gArt[row] = a;
			NoteSlotArt(row, a.hand, a.dome, a.dome360, a.wornHand, a.wornDome);
			RegisterRowArt(row, std::move(arts));
			if (row >= kRows) {
				++looks;
				continue;
			}
			gHas360Meshes = gHas360Meshes || a.dome360;
			++made;
		}
		SKSE::log::info("art: {} row(s) made, {} missing, {} with worn copies, {} other casters' look(s); flash template {}; 360 Ward {}; Light Placer {}; globals {} {} {}", made,
			missing, worn, looks, gFlashTemplate,
			Can360()      ? "loaded" :
			gHas360       ? "loaded, but our 360 domes are not installed (installed only with 360 Ward.esp in the plugin list - 360 dome off)" :
			gHas360Plugin ? "loaded without its Universal Patch SKSE (360 dome off)" :
							"not loaded",
			gLightPlacer ? "loaded" : "not loaded", gLightsGlobal ? kLightsGlobal : "NOT made",
			gHandGlobal ? kHandGlobal : "NOT made", gPresentGlobal ? kPresentGlobal : "NOT made");
	}

	void FindWards()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!dh) {
			return;
		}
		std::unordered_map<RE::FormID, std::size_t> table;
		std::unordered_set<RE::FormID>              gameRankWards;  // the game's own rank wards in the table: their rank follows the record
		for (const auto& r : kTable) {
			if (const auto id = dh->LookupFormID(r.id, r.file)) {
				table[id] = RowOfToken(r.token);
				if (std::string_view(r.file) == "Skyrim.esm" && table[id] < kRanks) {
					gameRankWards.insert(id);
				}
			}
		}
		const auto          silentId = dh->LookupFormID(kSilent.id, kSilent.file);
		std::vector<Target> found;
		std::size_t         skipped = 0;
		// each always-on Ward Power effect's strongest magnitude on any spell or enchantment (its rank - PowerRow)
		std::unordered_map<const RE::EffectSetting*, float> carriers;
		auto                                                note = [&](RE::MagicItem* a_item) {
			for (auto* e : a_item->effects) {
				if (e && e->baseEffect && AlwaysOnPower(*e->baseEffect)) {
					auto& m = carriers[e->baseEffect];
					m = (std::max)(m, e->effectItem.magnitude);
				}
			}
		};
		for (auto* s : dh->GetFormArray<RE::SpellItem>()) {
			if (s) {
				note(s);
			}
		}
		for (auto* en : dh->GetFormArray<RE::EnchantmentItem>()) {
			if (en) {
				note(en);
			}
		}
		for (auto* eff : dh->GetFormArray<RE::EffectSetting>()) {
			if (!eff) {
				continue;
			}
			auto&  d = eff->data;
			Target t{ eff, kRows, How::kFound, Contains(ModelOf(d.castingArt), kWardHand), Contains(ModelOf(d.hitEffectArt), kWardBody),
				Contains(ModelOf(d.enchantEffectArt), kWardBody), d.castingArt, d.hitEffectArt, d.enchantEffectArt, d.light, nullptr, {}, {}, {}, false };
			// the plugin that added the effect: a patch that only edits the game's wards (the Unofficial Patch, a merge) is no ward's mod
			if (const auto* file = eff->GetFile(0); file && !BaseGameFile(file->GetFilename())) {
				t.mod = std::string(file->GetFilename());
			}
			const bool power = d.primaryAV == RE::ActorValue::kWardPower;
			t.constant = d.castingType == RE::MagicSystem::CastingType::kConstantEffect;
			if (eff->GetFormID() == silentId) {
				t.how = How::kSilent;
				t.why = "ShieldConcSelf, silent";
			} else if (auto it = table.find(eff->GetFormID()); it != table.end() && !t.castWard && !t.hitWard && !t.enchWard && !power) {
				// a table ward another mod made into something else - no ward art left, no Ward Power (Reliquary of Myth turns
				// vanilla Spellbreaker's ward into a script effect and raises the ward from its own ability, in the table too):
				// dressed, it would add a second dome over the real one
				++skipped;
				SKSE::log::info("[WARD] left alone: {} (in the table, but another mod took its art and Ward Power away)", Where(eff));
				continue;
			} else if (it != table.end()) {
				t.how = How::kTable;
				t.row = TableRank(it->second, gameRankWards.contains(eff->GetFormID()), d.minimumSkill);
				t.why = t.row == it->second ? std::format("1.0 table: {}", kTokens[t.row]) :
				                              std::format("1.0 table {}, moved to {} by its minimum skill {}", kTokens[it->second], kTokens[t.row], d.minimumSkill);
			} else if (!t.castWard && !t.hitWard && !t.enchWard && !power) {
				continue;
			} else if (!power && d.archetype == RE::EffectSetting::Archetype::kScript) {
				++skipped;
				SKSE::log::info("[WARD] left alone: {} (script effect wearing ward art, no Ward Power)", Where(eff));
				continue;
			} else if (!t.hitWard && !t.enchWard && !power) {
				++skipped;
				SKSE::log::info("[WARD] left alone: {} (casting art only, no dome, no Ward Power)", Where(eff));
				continue;
			} else {
				// an ALWAYS-ON ward (a constant effect: an item's ward while it is held or worn) is ranked by its Ward Power on the
				// vanilla wards' scale (PowerRow), never by its minimum skill - an item's effect says 0 there: Reliquary of Myth's
				// Staff of Magnus (999 Ward Power) wore the Novice row's white
				const char* by = (t.castWard || t.hitWard || t.enchWard) ? (power ? "art + Ward Power" : "art") : "Ward Power";
				// (its magnitude is Ward Power only when that is its value; one effect shared by a weak and a strong item takes the
				// strong one's rank - nothing says which carrier is up)
				const bool  always = AlwaysOnPower(*eff);
				const float most = always ? StrongestWard(eff, carriers) : 0.0f;
				t.row = always ? PowerRow(most) : RankRow(d.minimumSkill);
				t.why = always ? std::format("found by {}; always on, {:.0f} Ward Power = {}", by, most, kTokens[t.row]) :
				                 std::format("found by {}; minimum skill {} = {}", by, d.minimumSkill, kTokens[t.row]);
			}
			found.push_back(std::move(t));
		}
		std::vector<std::pair<RE::TESObjectARMO*, RE::EnchantmentItem*>> shields;
		RE::EnchantmentItem*                                             ench = nullptr;
		if (Loaded(dh, kCrusaderHub) && Loaded(dh, kKnights)) {
			if ((ench = dh->LookupForm<RE::EnchantmentItem>(kCrusaderEnch, kKnights))) {
				for (const auto id : kCrusaderShields) {
					if (auto* armo = dh->LookupForm<RE::TESObjectARMO>(id, kLegacy)) {
						shields.emplace_back(armo, armo->formEnchanting);
					}
				}
			}
		}
		// every entry through which a worn shield raises a shield-row ward (its enchantment), and every ability holding one
		// (Reman's shield adds its ward as an ability from its equip script)
		std::unordered_map<RE::EffectSetting*, std::size_t> shieldWard;
		for (const auto& t : found) {
			if (t.how == How::kTable && std::ranges::find(kShieldRows, t.row) != kShieldRows.end()) {
				shieldWard.emplace(t.effect, t.row);
			}
		}
		std::vector<ShieldEntry>              entries;
		std::unordered_set<const RE::Effect*> seen;
		auto                                  collect = [&](RE::MagicItem* a_carrier, bool a_ability) {
			for (auto* e : a_carrier->effects) {
				const auto it = e ? shieldWard.find(e->baseEffect) : shieldWard.end();
				if (it == shieldWard.end() || !seen.insert(e).second) {
					continue;
				}
				auto& global = gShieldGlobals[static_cast<std::size_t>(std::ranges::find(kShieldRows, it->second) - kShieldRows.begin())];
				if (!global) {
					global = MakeGlobal(std::format("DynamicWardsShield{}", kTokens[it->second]).c_str());
				}
				const bool switched = AddSwitch(*e, global);
				if (!switched) {
					SKSE::log::warn("[SHIELD] no switch could be made for {} - its shield's Off leaves that ward on", Where(it->first));
				}
				entries.push_back({ e, it->first, it->second, a_carrier, a_ability, switched });
			}
		};
		if (!shieldWard.empty()) {
			for (auto* armo : dh->GetFormArray<RE::TESObjectARMO>()) {
				if (armo && armo->IsShield() && armo->formEnchanting) {
					collect(armo->formEnchanting, false);
				}
			}
			if (ench) {  // the Crusader ward the Legacy shields can be given (the switch above), also on the Knights shield
				collect(ench, false);
			}
			for (auto* spell : dh->GetFormArray<RE::SpellItem>()) {
				if (spell && spell->GetSpellType() == RE::MagicSystem::SpellType::kAbility) {
					collect(spell, true);
				}
			}
		}
		for (const auto& s : entries) {
			SKSE::log::info("[SHIELD] {} raises the {} ward through {} ({})", Where(s.carrier), kTokens[s.row], Where(s.ward),
				s.ability ? "an ability" : "an enchantment");
		}
		// a shield's enchantment record worn by something that is not a shield follows that shield's switch too
		if (!entries.empty()) {
			std::unordered_set<const RE::MagicItem*> shieldEnchants;
			for (const auto& s : entries) {
				if (!s.ability) {
					shieldEnchants.insert(s.carrier);
				}
			}
			for (auto* armo : dh->GetFormArray<RE::TESObjectARMO>()) {
				if (armo && !armo->IsShield() && armo->formEnchanting && shieldEnchants.contains(armo->formEnchanting)) {
					SKSE::log::warn("[SHIELD] {} shares its enchantment with a shield: that shield's switch takes its ward too", Where(armo));
				}
			}
		}
		std::scoped_lock l{ gLock };
		// the dark copies made at data load, off any later thread: every ward's own light and Strange Runes' Amber light
		if (StrangeRunesLoaded()) {
			for (const auto& t : found) {
				if (t.effect && t.effect->HasKeywordString("MagicWard")) {
					DarkOf(t.ownLight);
				}
			}
			DarkOf(RE::TESForm::LookupByEditorID<RE::TESObjectLIGH>("MagicLightFireInHand"));
			gRunesWardGlows.clear();
			// by name first: where a patch made Strange Runes a light plugin, these ids run past its range into another mod's records
			constexpr std::array<std::pair<RE::FormID, const char*>, 4> kGlows{ { { 0x0F14B9, "po3_RUNE_WardBlueDummy" }, { 0x0FB6C5, "po3_RUNE_WardAmberDummy" },
				{ 0x1BBD74, "po3_RUNE_WardBlueDummyFF" }, { 0x1BBD73, "po3_RUNE_WardAmberDummyFF" } } };
			for (const auto& [id, name] : kGlows) {
				auto* effect = RE::TESForm::LookupByEditorID<RE::EffectSetting>(name);
				if (!effect && dh && !dh->LookupLoadedLightModByName("StrangeRunes.esp")) {
					effect = dh->LookupForm<RE::EffectSetting>(id, "StrangeRunes.esp");
				}
				auto* form = effect && effect->GetArchetype() == RE::EffectSetting::Archetype::kLight ? effect->data.associatedForm : nullptr;
				if (auto* light = form ? form->As<RE::TESObjectLIGH>() : nullptr; light && DarkOf(light)) {
					gRunesWardGlows.push_back({ effect, light });
				}
			}
			SKSE::log::info("wards: {} dark copies of Strange Runes' ward lights made, {} ward glow effects of its own found", gDark.size(), gRunesWardGlows.size());
		}
		gShieldEntries = std::move(entries);
		gTargets = std::move(found);
		gTargetOf.clear();
		for (std::size_t i = 0; i < gTargets.size(); ++i) {
			gTargetOf.emplace(gTargets[i].effect, i);
		}
		gSkipped = skipped;
		gWardMods = ReadWardMods();
		gShields = std::move(shields);
		gCrusaderEnch = ench;
		// (counted before ApplyAll decides who is dressed: a ward whose mod is unticked or whose row is Vanilla wears its own art;
		// one in a row without worn copies wears the cast meshes - MakeArt's line says how many rows have them)
		const auto always = std::ranges::count_if(gTargets, WearsWorn);
		const auto noCopy = std::ranges::count_if(gTargets, [](const Target& a) { return WearsWorn(a) && gArt[a.row].hand && !gArt[a.row].wornDome; });
		SKSE::log::info("wards: {} found ({} from the 1.0 table), {} left alone, {} always on with ward art ({} in a row without worn copies); Legacy Crusader shields {}",
			gTargets.size(), std::ranges::count_if(gTargets, [](const Target& a) { return a.how == How::kTable; }), gSkipped, always, noCopy,
			gShields.empty() ? "not in this load order" : std::format("{} found", gShields.size()));
	}

	std::size_t RunesLitRow(const RE::EffectSetting* a_effect)
	{
		std::scoped_lock l{ gLock };
		const auto*      t = a_effect ? TargetOf(a_effect) : nullptr;
		return t && !Worn(*t) && RunesLight(*t) ? t->row : kRows;
	}

	bool StrangeRunesLoaded()
	{
		static const bool loaded = [] {
			auto* dh = RE::TESDataHandler::GetSingleton();
			return dh && Loaded(dh, "StrangeRunes.esp");
		}();
		return loaded;
	}

	namespace
	{
		// the wards whose hand a re-dress after another mod's swap re-equipped, each with the count of her own draws and casts then
		// (gHerActions): answered again only for a swap seen after a later draw or cast of hers (WardMath.h SwapSendNow); cleared by a
		// load or a loading screen (gLock)
		std::unordered_map<const RE::EffectSetting*, std::uint32_t> gSwapSent;
		std::atomic<std::uint32_t>                                  gHerActions{ 0 };
		// adds each effect of a_from that a_to lacks
		void MergeEffects(std::vector<const RE::EffectSetting*>& a_to, const std::vector<const RE::EffectSetting*>& a_from)
		{
			for (const auto* e : a_from) {
				if (std::ranges::find(a_to, e) == a_to.end()) {
					a_to.push_back(e);
				}
			}
		}

		// one entry per hand and spell in a_list, the wards of a second merged into the first. Taken by value: a caller that moves its
		// record in (AfterSend, into room it made first) allocates nothing here when the entry is new or holds those wards already
		void AddCall(std::vector<HandCall>& a_list, HandCall a_call)
		{
			const auto it = std::ranges::find_if(a_list, [&](const HandCall& a_c) { return a_c.hand == a_call.hand && a_c.spell == a_call.spell; });
			if (it == a_list.end()) {
				a_list.push_back(std::move(a_call));
			} else if (it->letGo != a_call.letGo) {
				// her hand let the spell go between the two: the older is owed nothing, and its refused equips count for nothing
				if (it->letGo < a_call.letGo) {
					*it = std::move(a_call);
				}
			} else {
				MergeEffects(it->changed, a_call.changed);
				MergeEffects(it->answers, a_call.answers);
				it->restore = it->restore || a_call.restore;
				it->tries = (std::max)(it->tries, a_call.tries);
				it->triedAt = (std::max)(it->triedAt, a_call.triedAt);
				it->wait = it->wait || a_call.wait;
			}
		}

		// gLock held: a hand waits for its re-equip
		void Defer(HandCall a_call)
		{
			AddCall(gSwapDeferred, std::move(a_call));
			ArmOwed();
		}

		// gLock held, before a send: room for every hand of it in the waiting list, so AfterSend's records never need memory once a
		// hand may be empty
		void RoomForSend(std::size_t a_hands)
		{
			gSwapDeferred.reserve(gSwapDeferred.size() + a_hands);
		}

		// an emptied hand asks for its art check at once this many times in a row; after that it waits for her next action
		constexpr std::uint8_t kEmptiedTries = 3;

		// gLock held: a waiting entry of this hand and spell rides in this call, one re-equip for both. The entry stays in the list
		// until DropDeferred, once the whole batch is built
		void MergeDeferred(HandCall& a_call)
		{
			const auto it = std::ranges::find_if(gSwapDeferred, [&](const HandCall& a_d) { return a_d.hand == a_call.hand && a_d.spell == a_call.spell && a_d.letGo == a_call.letGo; });
			if (it == gSwapDeferred.end()) {
				return;
			}
			MergeEffects(a_call.changed, it->changed);
			MergeEffects(a_call.answers, it->answers);
		}

		// gLock held, after every allocation of a batch: the waiting entries its calls merged leave the list (no allocation)
		void DropDeferred(const std::vector<HandCall>& a_calls)
		{
			std::erase_if(gSwapDeferred, [&](const HandCall& a_d) {
				return std::ranges::any_of(a_calls, [&](const HandCall& a_c) { return a_c.hand == a_d.hand && a_c.spell == a_d.spell; });
			});
		}

		// gLock held, after a send: a hand that started a cast, or a send that could not run (no outcome in a_sent counts as one), waits for
		// the next art check that finds it free - merged into its waiting entry, which a settling send left in place, so nothing is lost if
		// that merge fails; a hand with a final outcome leaves the waiting list; a re-equipped hand marks the swaps it answered (with
		// a_action, her action count before the send) and leaves the owed list, so the next menu apply does not re-equip it again; a hand
		// holding another spell is owed nothing
		// true when a hand an equip of ours left empty should be filled again by an art check now (the caller queues it, outside gLock)
		void RecordAnswers(std::vector<HandCall>& a_hands, const Sents& a_sent, std::uint32_t a_action,
			const std::array<std::pair<std::int32_t, RE::SpellItem*>, 2>& a_who);

		bool AfterSend(std::vector<HandCall>& a_hands, const Sents& a_sent, std::uint32_t a_action)
		{
			const auto outcome = [&](std::size_t a_i) { return a_i < a_sent.size() ? a_sent[a_i] : Sent::kNotRun; };
			bool       refill = false;
			// the outcomes kept first: each hand's identity, before a record is moved out of the list
			std::array<std::pair<std::int32_t, RE::SpellItem*>, 2> who{};
			for (std::size_t i = 0; i < a_hands.size() && i < who.size(); ++i) {
				who[i] = { a_hands[i].hand, a_hands[i].spell };
			}
			for (std::size_t i = 0; i < a_hands.size(); ++i) {
				if (const auto o = outcome(i); o == Sent::kCasting || o == Sent::kNotRun) {
					Defer(std::move(a_hands[i]));
				} else if (o == Sent::kEmptied) {
					auto& back = a_hands[i];
					back.restore = true;
					back.tries = static_cast<std::uint8_t>((std::min)(back.tries + 1, kEmptiedTries + 1));  // held there, never round to 0
					back.wait = back.tries <= kEmptiedTries;
					back.triedAt = a_action;
					refill = refill || back.wait;
					Defer(std::move(back));
				}
			}
			// every hand that waits is in the list: the owed flag is armed now, before any answer is recorded
			ArmOwed();
			// the swap answers only keep a swap from being sent twice: a failure recording them never stops the refill asked for above
			try {
				RecordAnswers(a_hands, a_sent, a_action, who);
			} catch (...) {
			}
			ArmOwed();
			return refill;
		}

		void RecordAnswers(std::vector<HandCall>& a_hands, const Sents& a_sent, std::uint32_t a_action,
			const std::array<std::pair<std::int32_t, RE::SpellItem*>, 2>& a_who)
		{
			const auto outcome = [&](std::size_t a_i) { return a_i < a_sent.size() ? a_sent[a_i] : Sent::kNotRun; };
			// every finished hand leaves the lists first (no allocation), so an answer that cannot be kept leaves no hand owed twice
			for (std::size_t i = 0; i < a_hands.size() && i < a_who.size(); ++i) {
				const auto o = outcome(i);
				if (o == Sent::kCasting || o == Sent::kNotRun || o == Sent::kEmptied) {
					continue;
				}
				const auto same = [&who = a_who[i]](const HandCall& a_c) { return a_c.hand == who.first && a_c.spell == who.second; };
				std::erase_if(gSwapDeferred, same);
				if (o == Sent::kDone) {
					std::erase_if(gOwedHands, same);
				}
			}
			for (std::size_t i = 0; i < a_hands.size(); ++i) {
				if (outcome(i) == Sent::kDone) {
					for (const auto* e : a_hands[i].answers) {
						gSwapSent.insert_or_assign(e, a_action);
					}
				}
			}
		}

		// a refused equip's refill, in a later drain: SKSE runs a task added while its queue drains in that same drain (skse64
		// Hooks_Threads.cpp ProcessTasks pops until empty), so a retry queued straight from a main-thread task could spend every try on
		// the state that just refused it. It hops through one UI task first, which runs outside this drain; until then no art check
		// sends that hand
		void QueueRefill()
		{
			const auto release = []() {
				std::scoped_lock l{ gLock };
				for (auto& call : gSwapDeferred) {
					call.wait = false;
				}
			};
			const auto retry = [release]() {
				release();
				(void)QueueArtCheck("as an equip of ours left her hand empty");
			};
			bool hopped = false;
			try {
				// SKSE drops a UI task without a word while the game has no UI queue
				if (auto* tasks = RE::UIMessageQueue::GetSingleton() ? SKSE::GetTaskInterface() : nullptr) {
					tasks->AddUITask([retry]() { Guarded("emptied hand retry", retry); });
					hopped = true;
				}
			} catch (...) {
			}
			// no UI task: the hand is filled at the next art check an event brings (a menu closing, a draw, a cast), none queued here
			if (!hopped) {
				Guarded("emptied hand kept", release);
			}
		}

		// the deferred hands now free. Main thread, no lock
		// held on entry
		void SettleOwedHands()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player || !gHandsOwed.load(std::memory_order_relaxed)) {
				return;
			}
			std::vector<HandCall> now;
			Sents                 sent{ Sent::kNotRun, Sent::kNotRun };
			{
				std::scoped_lock l{ gLock };
				// the free hands are sent as copies: each waiting entry stays until AfterSend has its outcome
				now.reserve(gSwapDeferred.size());
				for (const auto& call : gSwapDeferred) {
					// past its tries a hand waits for an action of hers, not for the next art check of anyone's
					const bool spent = call.tries > kEmptiedTries && call.triedAt == gHerActions.load();
					if (!call.wait && !spent && StillOwed(player, call) && !HandCasting(call.hand)) {
						now.push_back(call);
					}
				}
				// a hand whose spell she changed or let go is owed nothing: the new equip copied its art afresh (no allocation)
				std::erase_if(gSwapDeferred, [&](const HandCall& a_d) { return !StillOwed(player, a_d); });
				ArmOwed();
			}
			if (now.empty()) {
				return;
			}
			const auto action = gHerActions.load();
			{
				std::scoped_lock l{ gLock };
				RoomForSend(now.size());
			}
			SendHands(now, sent);
			bool refill = false;
			{
				std::scoped_lock l{ gLock };
				refill = AfterSend(now, sent, action);
			}
			if (refill) {
				QueueRefill();
			}
		}
	}

	void NoteHerAction() noexcept
	{
		if (!gOwnEquip.load(std::memory_order_relaxed)) {
			gHerActions.fetch_add(1, std::memory_order_relaxed);
		}
	}

	void NoteHandLetGo(std::int32_t a_hand) noexcept
	{
		if ((a_hand == 0 || a_hand == 1) && !gOwnEquip.load(std::memory_order_relaxed)) {
			gHandLetGo[static_cast<std::size_t>(a_hand)].fetch_add(1, std::memory_order_relaxed);
		}
	}

	void ForgetOwedHands()
	{
		std::scoped_lock l{ gLock };
		gSwapDeferred.clear();
		gOwedHands.clear();
		gSwapSent.clear();
		ArmOwed();
	}

	bool HandsOwed() noexcept
	{
		return gHandsOwed.load(std::memory_order_relaxed);
	}

	// another mod's script can swap a dressed ward's art after we dressed it (Strange Runes does at every load and on its MCM):
	// looked at when that can happen - a menu closing, her drawing her hands, casting or blocking, any caster's ward starting - and a swapped
	// ward is dressed again; otherwise the 360 unlock is read again (one actor value, an apply
	// only when the answer changed). Main thread. Wards left to another mod (Worn null) are never touched, so two mods never
	// fight over one.
	void CheckArt(const char* a_why)
	{
		const FrameCost::Scope cost{ 1, "art check (on its events)" };
		std::size_t            swapped = 0;
		{
			std::scoped_lock l{ gLock };
			for (const auto& t : gTargets) {
				const auto& e = t.effect->data;
				// a light the apply took off (or darkened) and a script put back (Strange Runes' menu) would be a second light on the hand
				if (e.light && TakesLight(t) && (Worn(t) || !IsDark(e.light))) {
					++swapped;
					continue;
				}
				const Art* a = Worn(t);
				if (!a) {
					continue;
				}
				const auto w = DressOf(t, a);  // every slot ApplyAll dresses
				if ((w.cast && e.castingArt != w.cast) || (w.hit && e.hitEffectArt != w.hit) || (w.ench && e.enchantEffectArt != w.ench)) {
					++swapped;
				}
			}
		}
		if (swapped) {
			SKSE::log::info("[WARD] another mod swapped the art or light of {} ward(s) (seen {}); dressing them again", swapped, a_why);
			ApplyAll(kWhyArtSwapped);
		} else {
			CheckUnlock(kWhyUnlock);
		}
		// the hands owed last: after a swap seen now was dressed again, so a hand freed from its cast never copies a swapped record
		SettleOwedHands();
	}

	namespace
	{
		std::atomic_bool gArtQueued{ false };
	}

	bool QueueArtCheck(const char* a_why)
	{
		return LaterOnce(gArtQueued, a_why, [a_why]() { CheckArt(a_why); });
	}

	namespace
	{

		// a Legacy shield and the enchantment it wore: moved in an apply, its wearers followed once Dynamic Wards' own work is done and no lock
		// is held, as a dispel and the game's equip step each tell other mods at once
		using CrusaderMoves = std::vector<std::pair<RE::TESObjectARMO*, RE::EnchantmentItem*>>;

		struct Applied
		{
			bool                                         artChanged = false;
			std::unordered_set<const RE::EffectSetting*> castChanged{};  // the effects whose casting art moved in this apply
			CrusaderMoves                                crusader{};
			std::vector<HandCall>                        hands{};
			Changes                                      changes;
			std::string                                  why;
			std::size_t                                  targets = 0, dressed = 0;
			bool                                         light = false, use360 = false, unlocked = false;
		};

		// gLock held: Strange Runes' ward glows dark while Ward light is on, their own light else. -> how many changed. Nothing in it can
		// throw: a glow is in the list only once its dark copy is made (FindWards), so DarkOf only looks it up
		std::size_t DressRunesGlows(bool a_light)
		{
			std::size_t changed = 0;
			for (const auto& g : gRunesWardGlows) {
				RE::TESForm* const want = a_light && gRunesGlowsOurs ? DarkOf(g.light) : g.light;
				if (g.effect->data.associatedForm != want) {
					g.effect->data.associatedForm = want;
					++changed;
				}
			}
			return changed;
		}

		// gLock held: the art, the lights and the globals. Nothing here calls out of this plugin (other plugins' art listeners,
		// Papyrus, DevBench, the game's magic events): ApplyAll makes those calls once the lock is released - a listener that
		// took gLock again would deadlock
		Applied ApplyLocked(const char* a_why)
		{
			Applied out;
			gUnlocked = Unlocked();
			// the list changes only through a setting, and every setting change ends in an apply: read once here, not per ward
			const auto leaveAlone = LeftAloneMods();
			for (auto& t : gTargets) {
				t.leftAlone = !t.mod.empty() && std::ranges::any_of(leaveAlone, [&](const std::string& a_m) { return SameText(a_m, t.mod); });
			}
			for (std::size_t r = 0; r < kRows; ++r) {
				gRowArt[r] = ArtFor(r);
			}
			const bool                                   light = WardLightOn();
			const bool                                   use360 = Can360() && Dome360();
			Changes                                      c;
			std::size_t                                  dressed = 0;
			std::unordered_set<const RE::EffectSetting*> castChanged;  // the effects whose casting art moved in this apply
			const bool                                   cutOff = gHandsUnseen;
			for (auto& t : gTargets) {
				auto&       d = t.effect->data;
				auto* const castBefore = d.castingArt;
				if (t.how == How::kSilent) {
					if (gEmpty) {
						Put(d.hitEffectArt, gEmpty, c.art);
						Put(d.castingArt, gEmpty, c.art);
					}
				} else if (const Art* a = Worn(t); !a) {
					Restore(d.castingArt, t.ownCast, c.art);
					Restore(d.hitEffectArt, t.ownHit, c.art);
					Restore(d.enchantEffectArt, t.ownEnch, c.art);
					// a row the player set to Vanilla: its own art stays reachable, so another caster's look with its own color
					// still dresses it (a rank left to Strange Wards or Strange Runes stays theirs)
					if (t.row < kRows && !RowColor(t.row) && !StrangeWardsRow(t.row) && !RunesOwn(t) && !LeftAloneWard(t)) {
						const bool looping = WearsWorn(t) || std::ranges::find(kShieldRows, t.row) != kShieldRows.end();
						NoteGameArt(t.effect, t.ownCast, t.row, true, looping, false);
						NoteGameArt(t.effect, t.ownHit, t.row, false, looping, use360);
						NoteGameArt(t.effect, t.ownEnch, t.row, false, looping, use360);
					}
				} else {
					// another caster on the Vanilla look wears what the effect itself had: the empty art where it had none
					const auto w = DressOf(t, a);
					if (w.cast) {
						Put(d.castingArt, w.cast, c.art);
						NoteTheirArt(t.effect, w.cast, t.ownCast, gEmpty);
					}
					if (w.hit) {
						Put(d.hitEffectArt, w.hit, c.art);
						NoteTheirArt(t.effect, w.hit, t.ownHit, gEmpty);
					}
					if (w.ench) {
						Put(d.enchantEffectArt, w.ench, c.art);
						NoteTheirArt(t.effect, w.ench, t.ownEnch, gEmpty);
					}
					if (w.cast || w.hit || w.ench) {
						++dressed;
					}
				}
				if (cutOff || d.castingArt != castBefore) {
					gHandsUnseen = true;
					castChanged.insert(t.effect);
				}
			}
			out.artChanged = c.art != 0;
			out.castChanged = std::move(castChanged);
			for (auto& t : gTargets) {
				// The silent row fires with every vanilla ward: the game's white ward light on it would be a second light on the hand, so it never
				// has one. A dressed ward's own light goes too: this plugin hangs the hand light on every lighting pick (DomeLights.cpp). A Vanilla
				// row only gets back a light the switch took.
				auto&       slot = t.effect->data.light;
				auto* const before = slot;
				std::size_t quiet = 0;
				if (t.how == How::kSilent) {
					ApplyLight(t, false, false, quiet);
				} else {
					// a ward whose casting art is ours, or one Strange Runes lights, has its light decided here; one wearing another mod's
					// hand art keeps its own light
					if (TakesLight(t)) {
						if (slot && !IsDark(slot)) {
							t.takenLight = slot;  // back when the row turns Vanilla
						}
						// another caster on the Vanilla look, and a ward left to Strange Runes, gets a hand light in this light's color (DomeLights.cpp)
						auto* const theirs = t.takenLight ? t.takenLight : t.ownLight;
						NoteTheirLight(t.effect, theirs);
						// the game's casting light never reaches the land, so DomeLights.cpp hangs the hand light itself on every caster and the
						// effect carries none (a ward left to Strange Runes carries its light's dark copy): two lights on one hand would double it
						slot = Worn(t) ? nullptr : DarkOf(theirs);
					} else {
						// a Vanilla row (Strange Runes not loaded), or a ward wearing another mod's hand art, keeps (or gets back) its own light
						ApplyLight(t, true, Worn(t) != nullptr, quiet);
					}
				}
				if (slot != before) {
					++c.light;
				}
			}
			// these two with nothing between them that can throw: an apply that stops earlier leaves both as they were, so our hand light
			// never goes out with Strange Runes' glow still dark
			gWardLight.store(light, std::memory_order_relaxed);
			c.light += DressRunesGlows(light);
			PublishTheirs();
			for (auto& [armo, own] : gShields) {
				auto* want = (CrusaderOn() && gCrusaderEnch) ? gCrusaderEnch : own;
				if (armo->formEnchanting != want) {
					out.crusader.emplace_back(armo, armo->formEnchanting);
					armo->formEnchanting = want;
					++c.shield;
				}
			}
			// off: the game's next look at the ward's conditions (at once as a block begins or ends, else its own second) ends it or never raises it
			for (std::size_t i = 0; i < gShieldGlobals.size(); ++i) {
				const float on = ShieldWardOn(kShieldRows[i]) ? 1.0f : 0.0f;
				if (auto* global = gShieldGlobals[i]; global && global->value != on) {
					global->value = on;
					++c.shield;
				}
			}
			if (gLightsGlobal) {
				gLightsGlobal->value = ColoredLightsOn() ? 1.0f : 0.0f;
			}
			if (gHandGlobal) {
				gHandGlobal->value = light ? 1.0f : 0.0f;
			}
			if (gPresentGlobal) {
				gPresentGlobal->value = 1.0f;  // a leftover plugin's global of that name, restored to 0 by a save, reads 1 again
			}
			gDressed = dressed;
			gLastApply = a_why ? a_why : "?";
			out.changes = c;
			out.light = light;
			out.use360 = use360;
			out.unlocked = gUnlocked;
			out.why = gLastApply;
			out.targets = gTargets.size();
			out.dressed = dressed;
			return out;
		}

		// a hand in the middle of a cast: a re-equip would end the cast, so it waits for the next art check that finds it free (gSwapDeferred)
		[[nodiscard]] bool HandCasting(std::int32_t a_hand)
		{
			// a cast from its start to its hold: the start states (CommonLib's kUnk01 Start, kUnk02 StartCharge, kUnk04 PreStart) come first
			// in a raise, and the art check runs on her cast's own event, often while the caster is in one of them; the end states (kUnk07,
			// the interrupt ones kUnk08 / kUnk09) are a cast already over
			const auto casting = [](const RE::ActorMagicCaster* a_caster) {
				using S = RE::MagicCaster::State;
				if (!a_caster || !a_caster->currentSpell) {
					return false;
				}
				switch (a_caster->state.get()) {
				case S::kUnk01:
				case S::kUnk02:
				case S::kReady:
				case S::kUnk04:
				case S::kCharging:
				case S::kCasting:
					return true;
				default:
					return false;
				}
			};
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player || (a_hand != 0 && a_hand != 1)) {
				return false;
			}
			const auto* mine = player->GetActorRuntimeData().magicCasters[a_hand];
			const auto* other = player->GetActorRuntimeData().magicCasters[1 - a_hand];
			// a dual cast is one cast of both hands, whichever caster carries it: a re-equip of either would end it
			return casting(mine) || (casting(other) && (other->GetIsDualCasting() || (mine && mine->GetIsDualCasting())));
		}

		// a ward already in the hand takes its new art now, not at the next equip: the casting art a background apply swapped is
		// taken by a menu or devbench apply, which re-equips only the hands it changed, and dropped by a load, a new game or a
		// loading screen, which equip everything afresh. The re-dress after another mod swapped the art re-equips a hand that already
		// holds the swapped ward (it was drawn in the other mod's art), never mid-cast (a casting hand waits for the next art check that finds it free), and a ward once per draw or cast of hers. Every other apply (an
		// unlock check) keeps it for the next menu or devbench apply
		// gLock held, after the colors were applied
		std::vector<HandCall> HandsAfterColors(std::string_view a_why, std::unordered_set<const RE::EffectSetting*> a_castChanged)
		{
			const bool takesHands = a_why == "menu" || a_why == "devbench";
			const bool fresh = a_why == kWhyGameLoaded || a_why == kWhyNewGame || a_why == kWhyLoadingScreen || a_why == kWhyDataLoaded;
			if (takesHands) {
				// the batch is built with every source list left whole (the owed hands, the waiting entries); they are emptied only once
				// nothing left can throw, so a failed allocation loses no refresh
				auto       calls = HandsToRefresh(a_castChanged);
				auto*      player = RE::PlayerCharacter::GetSingleton();
				const auto holds = [&](const HandCall& a_c) { return StillOwed(player, a_c); };
				// an owed hand still holding its spell is re-equipped now, once with whatever else it is sent for
				for (const auto& owed : gOwedHands) {
					if (holds(owed)) {
						auto call = owed;
						call.answers.clear();  // a menu or devbench refresh answers no swap
						AddCall(calls, call);
					}
				}
				// a waiting hand whose cast is over rides in this apply too (its swap answers kept); one still casting keeps waiting
				// (so does an emptied hand whose refill waits for the later drain, QueueRefill)
				for (const auto& waiting : gSwapDeferred) {
					if (!waiting.wait && holds(waiting)) {
						AddCall(calls, waiting);
					}
				}
				std::vector<HandCall> send;
				send.reserve(calls.size());
				for (auto& call : calls) {
					// a menu or devbench apply never cuts a cast either: the hand waits for the cast's end as a swap's answer does (merged
					// into its waiting entry)
					if (HandCasting(call.hand)) {
						Defer(call);
						continue;
					}
					send.push_back(std::move(call));
				}
				// room for the batch's waiting entries first: a reservation that fails throws before any source list is emptied
				RoomForSend(send.size());
				gOwedHands.clear();
				DropDeferred(send);
				ArmOwed();
				return send;
			}
			if (a_why == kWhyArtSwapped) {
				const auto action = gHerActions.load();
				const auto sendNow = SwapSendNow(gSwapSent, a_castChanged, action);
				// every hand holding a changed ward, each with all of its changed effects: its wards are this answer's, never the next menu
				// apply's (that would re-equip a hand answered now a second time)
				auto        hands = HandsToRefresh(a_castChanged);
				std::size_t unanswered = 0;
				for (auto& call : hands) {
					// a hand re-equipped for this swap answers every ward its spell carries, changed or not (the re-equip copies them all): a
					// swap of any of them before her next draw or cast is the answer of a mod that swaps at every equip
					call.answers.clear();
					for (const auto* fx : call.spell->effects) {
						if (fx && fx->baseEffect && std::ranges::find(call.answers, fx->baseEffect) == call.answers.end()) {
							call.answers.push_back(fx->baseEffect);
						}
					}
					for (const auto* e : call.changed) {
						if (a_castChanged.erase(e) && !sendNow.contains(e)) {
							++unanswered;
						}
					}
				}
				// only a hand holding a ward to answer now; a casting hand waits by hand and spell (gSwapDeferred) for the next art check
				// that finds it free, as a re-equip would end its cast
				// a hand the swap gate holds back gets no automatic re-equip now; it waits by hand and spell (gOwedHands), so the next menu or
				// devbench apply re-equips that hand alone (AfterSend takes it out once the hand is refreshed)
				// an owed hand that let its spell go or holds another now is owed nothing: out before new work is added
				std::erase_if(gOwedHands, [player = RE::PlayerCharacter::GetSingleton()](const HandCall& a_c) { return !StillOwed(player, a_c); });
				std::erase_if(hands, [&](const HandCall& a_call) {
					if (std::ranges::none_of(a_call.changed, [&](const auto* e) { return sendNow.contains(e); })) {
						AddCall(gOwedHands, a_call);
						return true;
					}
					if (HandCasting(a_call.hand)) {
						Defer(a_call);
						return true;
					}
					return false;
				});
				// the wards answered are marked once their hand is re-equipped (AfterSend), never before the send; a changed ward no hand holds
				// is owed nothing (the next equip copies its art afresh)
				// a hand sent now takes its waiting entry with it, so the art check's settling never re-equips it a second time: every merge
				// first, the entries dropped after them - last, so nothing that can throw runs between the drop and the send (the line below
				// is guarded)
				// the waiting list's room for the send's outcomes is made first, as the menu's batch does: a failed reservation then throws
				// before any waiting entry is dropped, so no refresh owed is lost
				RoomForSend(hands.size());
				for (auto& call : hands) {
					MergeDeferred(call);
				}
				DropDeferred(hands);
				ArmOwed();
				// what each answer did, for the game leg that measures it: how often a swap comes back with no draw or cast of hers between
				// guarded: a failed line never stops the send of the hands picked above
				Guarded("swap answer line", [&]() {
					SKSE::log::info("swap answer: her action {}; {} hand(s) to re-equip, {} ward(s) left unanswered (no draw or cast of hers since their last answer), {} hand(s) waiting for a cast's end",
						action, hands.size(), unanswered, gSwapDeferred.size());
				});
				return hands;
			}
			if (fresh) {
				// every hand copies its art afresh: nothing is owed to a hand that still holds its spell. A loading screen within the same
				// game keeps a hand our refused equip left empty (a restore entry): no loading screen equips it again, so dropping it would
				// lose her spell from that hand; the next art check that finds the hand free fills it as before
				gSwapSent.clear();
				if (a_why == kWhyLoadingScreen) {
					std::erase_if(gSwapDeferred, [](const HandCall& a_c) { return !a_c.restore; });
					// what refused it may have ended with the place she left: its tries start over
					for (auto& call : gSwapDeferred) {
						call.tries = 0;
					}
					if (!gSwapDeferred.empty()) {
						(void)QueueArtCheck("as a loading screen closed on a hand an equip of ours left empty");
					}
				} else {
					gSwapDeferred.clear();
				}
				gOwedHands.clear();
				ArmOwed();
			} else {
				// a background apply takes no hand looks: each hand holding a ward whose art it moved is owed a re-equip at the next menu or
				// devbench apply, by hand and spell (an owed hand no longer owed leaves first)
				std::erase_if(gOwedHands, [player = RE::PlayerCharacter::GetSingleton()](const HandCall& a_c) { return !StillOwed(player, a_c); });
				for (const auto& call : HandsToRefresh(a_castChanged)) {
					AddCall(gOwedHands, call);
				}
			}
			return {};
		}

		// the effects an enchantment gave this actor through one armor, dispelled: only one still in her list (one dispel may
		// end another). An effect that names no armor is taken too - nothing else she wears carries a shield's enchantment
		std::size_t DispelFrom(RE::Actor* a_actor, const RE::MagicItem* a_ench, const RE::TESBoundObject* a_armor)
		{
			auto* list = a_actor->AsMagicTarget()->GetActiveEffectList();
			if (!list || !a_ench) {
				return 0;
			}
			std::vector<RE::ActiveEffect*> gave;
			for (auto* ae : *list) {
				if (ae && ae->spell == a_ench && (ae->source == a_armor || !ae->source)) {
					gave.push_back(ae);
				}
			}
			std::size_t dispelled = 0;
			for (auto* ae : gave) {
				if (std::find(list->begin(), list->end(), ae) != list->end() && ae->flags.none(RE::ActiveEffect::Flag::kDispelled)) {
					ae->Dispel(true);
					++dispelled;
				}
			}
			return dispelled;
		}

		// the game's own equip step for a worn shield, as it puts it on: gives what its enchantment now holds
		std::size_t GiveAgain(RE::Actor* a_actor, const RE::TESObjectARMO* a_shield)
		{
			std::size_t given = 0;
			for (auto& [obj, item] : a_actor->GetInventory()) {
				auto* armo = obj ? obj->As<RE::TESObjectARMO>() : nullptr;
				auto* entry = item.second.get();
				if (armo != a_shield || !entry || !entry->extraLists) {
					continue;
				}
				for (auto* xl : *entry->extraLists) {
					if (xl && (xl->HasType<RE::ExtraWorn>() || xl->HasType<RE::ExtraWornLeft>())) {
						a_actor->UpdateArmorAbility(armo, xl);
						++given;
					}
				}
			}
			return given;
		}

		// the Legacy shields whose enchantment moved (the Crusader switch), no lock held: each one worn loses what its old enchantment gave
		// and gets what the new one gives (measured on an NPC: without it he had no ward until the shield was equipped again)
		void MoveCrusaderShields(const CrusaderMoves& a_moves)
		{
			if (a_moves.empty()) {
				return;
			}
			const std::unordered_map<const RE::TESObjectARMO*, RE::EnchantmentItem*> moved(a_moves.begin(), a_moves.end());
			std::size_t                                                              given = 0, taken = 0;
			for (auto* actor : ShieldActors()) {
				const auto* shield = actor->GetWornArmor(RE::BGSBipedObjectForm::BipedObjectSlot::kShield);
				if (const auto m = shield ? moved.find(shield) : moved.end(); m != moved.end()) {
					taken += DispelFrom(actor, m->second, shield);
					given += GiveAgain(actor, shield);
				}
			}
			SKSE::log::info("Legacy Crusader shields: {} moved to the enchantment the switch gives them, {} effect(s) of the old one taken, {} worn shield(s) given theirs again",
				moved.size(), taken, given);
		}

		// a save just loaded: a worn Legacy shield's ward is the save's, and that save may have been made with the switch the other way. One
		// whose effects are the other enchantment's loses them and gets its own again; a shield whose effects fit is left alone
		void SettleCrusaderShields()
		{
			std::vector<std::pair<RE::TESObjectARMO*, RE::EnchantmentItem*>> shields;
			RE::EnchantmentItem*                                             ward = nullptr;
			{
				std::scoped_lock l{ gLock };
				shields = gShields;
				ward = gCrusaderEnch;
			}
			if (shields.empty() || !ward) {
				return;
			}
			std::size_t settled = 0;
			for (auto* actor : ShieldActors()) {
				const auto* worn = actor->GetWornArmor(RE::BGSBipedObjectForm::BipedObjectSlot::kShield);
				const auto  it = std::ranges::find(shields, worn, [](const auto& a_s) -> const RE::TESObjectARMO* { return a_s.first; });
				auto*       list = worn && it != shields.end() ? actor->AsMagicTarget()->GetActiveEffectList() : nullptr;
				if (!list) {
					continue;
				}
				const auto* now = worn->formEnchanting;
				const auto* other = now == ward ? it->second : ward;
				const auto  gives = [&](const RE::EnchantmentItem* a_ench) {
					return a_ench && std::any_of(list->begin(), list->end(), [&](const RE::ActiveEffect* a_e) {
						return a_e && a_e->spell == a_ench && (a_e->source == worn || !a_e->source) && a_e->flags.none(RE::ActiveEffect::Flag::kDispelled);
					});
				};
				if (other != now && gives(other)) {
					(void)DispelFrom(actor, other, worn);
				} else if (!now || gives(now)) {
					continue;
				}
				(void)GiveAgain(actor, worn);
				++settled;
			}
			if (settled) {
				SKSE::log::info("Legacy Crusader shields: {} worn one(s) of this save follow the switch as it is now", settled);
			}
		}
	}

	void TakeRunesGlows()
	{
		std::scoped_lock l{ gLock };
		gRunesGlowsOurs = true;
		(void)DressRunesGlows(WardLightApplied());
	}

	bool WardLightApplied() noexcept { return gWardLight.load(std::memory_order_relaxed); }

	bool ApplyAll(const char* a_why)
	{
		// DevBench is there before the data is: an apply then would close the models' first look before any art is made
		if (!gWardsFound.load(std::memory_order_acquire)) {
			SKSE::log::info("apply ({}): the wards are not found yet - the data load applies everything", a_why ? a_why : "?");
			return false;
		}
		Applied done;
		{
			std::scoped_lock l{ gLock };
			done = ApplyLocked(a_why);
		}
		// 3.0: the art is the same objects whatever the color - Colors.cpp recolors it (its own lock; the game's model and
		// texture calls made with none of ours held)
		ApplyColors();
		{
			std::scoped_lock l{ gLock };
			done.hands = HandsAfterColors(done.why, std::move(done.castChanged));
			gHandsUnseen = false;
		}
		// the hands picked above hold entries taken from the waiting list: nothing between here and AfterSend may throw past them
		// each step its own guard: a failed shield move or log line never keeps the art-change notice from the listeners
		Guarded("apply's shields", [&]() {
			MoveCrusaderShields(done.crusader);
			if (done.why == kWhyGameLoaded) {
				SettleCrusaderShields();
			}
		});
		Guarded("apply's art-change notice", [&]() {
			if (auto* messaging = done.artChanged ? SKSE::GetMessagingInterface() : nullptr) {
				messaging->Dispatch(kArtChanged, nullptr, 0, nullptr);
			}
		});
		Guarded("apply's line", [&]() {
			const auto& c = done.changes;
			SKSE::log::info("apply ({}): {} dressed; changed {} art, {} light, {} shield; {} hand(s) to re-equip; ward light {}, colored lights {}; dome {}",
				done.why, done.dressed, c.art, c.light, c.shield, done.hands.size(), done.light ? "on" : "off", ColoredLightsOn() ? "on" : "off",
				!done.use360 ? "normal" : done.unlocked ? "360 (unlocked)" :
														  "360 (locked)");
		});
		Sents      sent{ Sent::kNotRun, Sent::kNotRun };
		const auto action = gHerActions.load();
		{
			std::scoped_lock l{ gLock };
			RoomForSend(done.hands.size());
		}
		SendHands(done.hands, sent);
		bool refill = false;
		{
			std::scoped_lock l{ gLock };
			refill = AfterSend(done.hands, sent, action);
		}
		if (refill) {
			QueueRefill();
		}
		WardsApplied(done.why.c_str(), done.targets, done.dressed);
		return true;
	}

	void CheckUnlock(const char* a_why)
	{
		{
			std::scoped_lock l{ gLock };
			if (!Can360() || !Any360Wanted() || Unlocked() == gUnlocked) {
				return;
			}
		}
		ApplyAll(a_why);
	}

	bool Has360Ward()
	{
		return Can360();  // two flags set once at data load: no lock, so ApplyColors may ask it under the wards lock
	}

	bool Missing360Meshes()
	{
		std::scoped_lock l{ gLock };
		return gHas360 && !gHas360Meshes;
	}

	bool Missing360Patch()
	{
		std::scoped_lock l{ gLock };
		return gHas360Plugin && !gHas360;
	}

	bool Unlocked360()
	{
		std::scoped_lock l{ gLock };
		return gUnlocked;
	}

	bool CrusaderAvailable()
	{
		std::scoped_lock l{ gLock };
		return !gShields.empty() && gCrusaderEnch;
	}

	bool ShieldFound(std::size_t a_row)
	{
		std::scoped_lock l{ gLock };
		return std::ranges::any_of(gShieldEntries, [a_row](const ShieldEntry& s) { return s.row == a_row; });
	}

	RE::BGSReferenceEffect* FlashFor(RE::EffectSetting* a_effect, RE::Actor* a_caster)
	{
		if (!a_effect) {
			return nullptr;
		}
		std::size_t             row = kRows;
		RE::BGSReferenceEffect* own = nullptr;
		{
			std::scoped_lock l{ gLock };
			const Target*    t = TargetOf(a_effect);
			const Art*       a = t ? Worn(*t) : nullptr;
			if (!a) {
				return nullptr;  // 360 Ward's own flash plays
			}
			if (!a->dome360 || DomeOf(t->row, a) != a->dome360) {
				return gNoFlash;  // the vanilla-shaped dome never flashed
			}
			row = t->row;
			own = a->flash;
		}
		// another caster's ward flashes in his look, asked outside the lock (it reads his factions); the art objects never change
		// after data load. The game's art plays 360 Ward's own flash, a look's own color its own
		const auto slot = TheirSlot(a_caster, row);
		if (slot >= kSlots) {
			return nullptr;
		}
		auto* flash = slot >= kRows ? gArt[slot].flash : own;
		return flash ? flash : gNoFlash;
	}

	bool PreviewRow(std::size_t a_row, float a_seconds)
	{
		auto*             player = RE::PlayerCharacter::GetSingleton();
		RE::BGSArtObject* dome = nullptr;
		{
			std::scoped_lock l{ gLock };
			const Art*       a = a_row < kRows ? ArtFor(a_row) : nullptr;
			if (!player || !a) {
				return false;
			}
			// the looping copy where the row has one: put on as plain art, the cast dome waits in its idle state for a cast and
			// shows next to nothing (a preview had no dome while its light was lit)
			dome = WornDomeOf(a_row, a_row < kRanks, a);
		}
		// the game's art call made with no lock of ours held: it may tell other mods
		return player->ApplyArtObject(dome, a_seconds) != nullptr;
	}

	// The row of an always-on ward of ours that is up on the actor - what a drawn staff's hand light wears (DomeLights.cpp
	// CastingRow; Reliquary of Myth's Staff of Magnus raises its ward as an ability while held, so no cast names it). The
	// strongest of them; only the five rank rows (a shield's or the vampire ward never lights a staff hand) and only a ward that
	// wears ward art (one found by Ward Power alone shows nothing). Nothing links an ability to the staff that gave it, so a
	// ring's always-on ward lights a staff hand too.
	// LOCK ORDER: called with DomeLights.cpp's lock held; takes this file's lock, then Settings' (Worn -> RowModeOf). Nothing here
	// may call into DomeLights.cpp while holding this lock.
	std::size_t AlwaysOnWardRow(RE::Actor* a_actor)
	{
		auto* list = a_actor ? a_actor->AsMagicTarget()->GetActiveEffectList() : nullptr;
		if (!list) {
			return kRows;
		}
		std::scoped_lock l{ gLock };
		std::size_t      best = kRows;
		for (auto* ae : *list) {
			const auto* base = ae && ae->effect && !ae->flags.any(RE::ActiveEffect::Flag::kInactive, RE::ActiveEffect::Flag::kDispelled) ?
			                       ae->GetBaseObject() :
			                       nullptr;
			const auto  it = base && base->data.castingType == RE::MagicSystem::CastingType::kConstantEffect ?
			                     gTargetOf.find(base) :
			                     gTargetOf.end();
			if (it == gTargetOf.end()) {
				continue;
			}
			const auto& t = gTargets[it->second];
			if (WearsWorn(t) && Worn(t)) {
				best = best == kRows ? t.row : (std::max)(best, t.row);  // the strongest, whatever the list's order
				if (best == kRanks - 1) {
					break;
				}
			}
		}
		return best;
	}

	bool AlwaysOnDome(const RE::EffectSetting* a_effect)
	{
		std::scoped_lock l{ gLock };
		const Target*    t = TargetOf(a_effect);
		return t && t->constant && Worn(*t) && (t->how == How::kTable || t->hitWard || t->enchWard);
	}

	std::size_t WardRowOf(const RE::EffectSetting* a_effect)
	{
		std::scoped_lock l{ gLock };
		const Target*    t = TargetOf(a_effect);
		return t && Worn(*t) ? t->row : kRows;  // a ward left to another mod wears none of our rows
	}

	std::size_t RowOfModel(std::string_view a_model)
	{
		const auto key = ModelKey(a_model);
		if (!Contains(key, "dynamic wards\\")) {
			return kSlots;
		}
		const auto dash = key.rfind(" - ");
		const auto dot = key.rfind(".nif");
		if (dash == std::string::npos || dot == std::string::npos || dot < dash) {
			return kSlots;
		}
		const auto token = key.substr(dash + 3, dot - dash - 3);
		for (std::size_t i = 0; i < kSlots; ++i) {
			if (SameText(SlotToken(i), token)) {
				return i;
			}
		}
		return kSlots;
	}

	// built once, at data load (main.cpp), so the menu's render thread never walks the forms. The build never throws out: a throw
	// would leave the static unset and the menu's first call would walk the forms on the render thread
	const std::vector<std::pair<std::string, std::string>>& WardPerks()
	{
		static const auto perks = []() {
			std::vector<std::pair<std::string, std::string>> out;
			try {
				if (auto* dh = RE::TESDataHandler::GetSingleton()) {
					for (auto* perk : dh->GetFormArray<RE::BGSPerk>()) {
						const char* n = perk ? perk->GetFullName() : nullptr;
						if (n && *n && Contains(Lower(n), "ward")) {
							if (auto id = FormText(perk); !id.empty()) {  // a perk made at run time has no plugin to name it by
								out.emplace_back(std::move(id), n);
							}
						}
					}
				}
			} catch (const std::exception& e) {
				SKSE::log::warn("the 360 unlock's perk list stopped after {} perk(s): {} - the menu offers those", out.size(), e.what());
			}
			return out;
		}();
		return perks;
	}

	namespace
	{
		std::vector<WardMod> ReadWardMods()
		{
			std::vector<WardMod> out;
			for (const auto& t : gTargets) {
				if (t.mod.empty() || t.how == How::kSilent) {
					continue;
				}
				auto it = std::ranges::find_if(out, [&](const WardMod& a_m) { return SameText(a_m.plugin, t.mod); });
				if (it == out.end()) {
					out.push_back({ t.mod, {} });
					it = std::prev(out.end());
				}
				const char* name = t.effect->GetFullName();
				it->wards.emplace_back(name && *name ? name : Where(t.effect));
			}
			std::ranges::sort(out, {}, [](const WardMod& a_m) { return Lower(a_m.plugin); });
			return out;
		}
	}

	std::vector<WardMod> WardMods()
	{
		std::scoped_lock l{ gLock };
		return gWardMods;
	}

	nlohmann::json WardsReport()
	{
		std::scoped_lock l{ gLock };
		using json = nlohmann::json;
		auto lightId = [](const RE::TESObjectLIGH* a_l) { return a_l ? std::format("{:08X}", a_l->GetFormID()) : std::string(); };
		auto wards = json::array();
		for (const auto& t : gTargets) {
			const auto& d = t.effect->data;
			const char* name = t.effect->GetFullName();
			wards.push_back({ { "effect", Where(t.effect) }, { "name", name ? name : "" }, { "row", std::string(t.row < kRows ? kTokens[t.row] : "silent") },
				{ "how", t.how == How::kTable ? "table" : t.how == How::kFound ? "found" :
																				 "silent" },
				{ "why", t.why }, { "castingArt", ModelOf(d.castingArt) }, { "hitEffectArt", ModelOf(d.hitEffectArt) },
				{ "enchantEffectArt", ModelOf(d.enchantEffectArt) }, { "ownCastingArt", ModelOf(t.ownCast) }, { "ownHitEffectArt", ModelOf(t.ownHit) },
				{ "light", lightId(d.light) }, { "ownLight", lightId(t.ownLight) }, { "takenLight", lightId(t.takenLight) }, { "dressed", Worn(t) != nullptr },
				{ "mod", t.mod }, { "leftAlone", LeftAloneWard(t) } });
		}
		auto rows = json::object();
		for (std::size_t i = 0; i < kRows; ++i) {
			const auto col = RowColor(i);
			rows[std::string(kTokens[i])] = { { "mode", static_cast<int>(RowModeOf(i)) }, { "color", col ? HexColor(*col) : std::string("vanilla") }, { "installed", gArt[i].hand != nullptr } };
		}
		auto shields = json::array();
		for (const auto& [armo, own] : gShields) {
			shields.push_back({ { "shield", Where(armo) }, { "enchantment", Where(armo->formEnchanting) }, { "own", Where(own) } });
		}
		auto shieldWards = json::array();
		for (const auto& s : gShieldEntries) {
			// what the ward's condition asks in the game, which the menu's pick reaches only with the next apply
			const auto* global = s.switched ? gShieldGlobals[static_cast<std::size_t>(std::ranges::find(kShieldRows, s.row) - kShieldRows.begin())] : nullptr;
			shieldWards.push_back({ { "row", std::string(kTokens[s.row]) }, { "carrier", Where(s.carrier) }, { "ability", s.ability }, { "ward", Where(s.ward) },
				{ "on", ShieldWardOn(s.row) }, { "dome", static_cast<int>(ShieldDomeOf(s.row)) }, { "raisesWard", !global || global->value != 0.0f } });
		}
		return { { "found", gTargets.size() }, { "dressed", gDressed }, { "leftAlone", gSkipped }, { "lastApply", gLastApply },
			{ "looks", std::ranges::count_if(gArt, [](const Art& a) { return a.hand != nullptr; }) }, { "flashTemplate", gFlashTemplate },
			{ "has360Ward", gHas360.load() }, { "dome360Installed", gHas360Meshes.load() }, { "dome360", Dome360() }, { "unlocked360", gUnlocked },
			{ "unlockRule", static_cast<int>(UnlockRule()) }, { "unlockPerk", UnlockPerk() },
			{ "ladder", std::format("{} {}{} opacity {}", HexColor(LadderColor()), LadderStages(), LadderReversed() ? " reversed" : "", Opacity()) },
			{ "wardLight", WardLightOn() }, { "coloredLights", ColoredLightsOn() }, { "lightsGlobal", gLightsGlobal ? json(gLightsGlobal->value) : json(nullptr) },
			{ "lightPlacer", gLightPlacer }, { "crusader", CrusaderOn() }, { "alwaysOnBar", AlwaysOnBar() },
			{ "strangeWards", PickName(gStrangePick.load()) }, { "rows", std::move(rows) }, { "shields", std::move(shields) }, { "shieldWards", std::move(shieldWards) },
			{ "wards", std::move(wards) } };
	}

	// ------------------------------------------------------------------ the shield's ward at once
	// A shield raises its ward through its enchantment, whose effects ask IsBlocking; the game re-checks an active effect's
	// conditions only on its own timer, so the dome came up to a second after the block (and stayed as long after it). When the
	// actor's block starts or ends (his graph's own events, which come after the graph has marked the change), his effects are
	// checked at once. Nothing else changes. Were an end event missed, the game's own condition timer ends the ward as it did before.
	namespace
	{
		// the events a graph sends as a block begins and ends ("blockStart" is the input event and never reaches the graph)
		constexpr std::string_view kBlockTag = "blockStartOut";
		constexpr std::string_view kBlockEndTag = "blockStop";

		[[nodiscard]] bool AsksBlocking(const RE::TESCondition& a_conditions)
		{
			for (const auto* item = a_conditions.head; item; item = item->next) {
				if (item->data.functionData.function.get() == RE::FUNCTION_DATA::FunctionID::kIsBlocking) {
					return true;
				}
			}
			return false;
		}

		// an effect that asks IsBlocking, on the effect or on its magic effect: an enchantment's (the shield wards, the game's and
		// any mod's) or an ability's that raises Ward Power (a block perk's ward)
		[[nodiscard]] bool WaitsForBlock(const RE::ActiveEffect* a_effect)
		{
			if (!a_effect || !a_effect->effect || !a_effect->spell || a_effect->flags.any(RE::ActiveEffect::Flag::kDispelled)) {
				return false;
			}
			using Type = RE::MagicSystem::SpellType;
			const auto* base = a_effect->GetBaseObject();
			const auto  type = a_effect->spell->GetSpellType();
			const bool  ward = base && base->data.primaryAV == RE::ActorValue::kWardPower;
			if (type != Type::kEnchantment && !(type == Type::kAbility && ward)) {
				return false;
			}
			return AsksBlocking(a_effect->effect->conditions) || (base && AsksBlocking(base->conditions));
		}

		class ShieldWards : public RE::MagicTarget::ForEachActiveEffectVisitor
		{
		public:
			RE::BSContainer::ForEachResult Accept(RE::ActiveEffect* a_effect) override
			{
				if (WaitsForBlock(a_effect)) {
					found.push_back(a_effect);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			}

			std::vector<RE::ActiveEffect*> found;
		};

		// main thread. Collected first, then checked, so the list is never walked while an effect changes state
		void RecheckShieldWards(RE::Actor& a_actor)
		{
			auto* target = a_actor.AsMagicTarget();
			if (!target) {
				return;
			}
			ShieldWards wards;
			target->VisitEffects(wards);
			auto*      list = target->GetActiveEffectList();
			const auto inList = [list](RE::ActiveEffect* a_effect) { return list && std::find(list->begin(), list->end(), a_effect) != list->end(); };
			for (auto* effect : wards.found) {
				// one effect's change can end another: only one still in the list is checked
				if (inList(effect) && effect->flags.none(RE::ActiveEffect::Flag::kDispelled)) {
					effect->EvaluateConditions(0.0f, true);
				}
			}
		}

		// each graph sends each block event, so the checks are merged: one queued check at a time, for everyone named since the last
		std::atomic_bool        gCheckQueued{ false };
		std::mutex              gBlockersLock;
		std::vector<RE::FormID> gBlockers;

		void QueueCheck(const char* a_why, RE::FormID a_actor)
		{
			{
				std::scoped_lock l{ gBlockersLock };
				if (std::ranges::find(gBlockers, a_actor) == gBlockers.end()) {
					gBlockers.push_back(a_actor);
				}
			}
			(void)LaterOnce(gCheckQueued, a_why, []() {
				std::vector<RE::FormID> actors;
				{
					std::scoped_lock l{ gBlockersLock };
					actors.swap(gBlockers);
				}
				for (const auto id : actors) {
					if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(id)) {
						// a 360 unlock perk a script gave her since the last look: read first, so her shield's ward starts in the right dome
						if (actor->IsPlayerRef()) {
							CheckUnlock(kWhyUnlock);
						}
						RecheckShieldWards(*actor);
					}
				}
			});
		}

		// May run off the main thread: only notes. A dome light is dark while its wearer sneaks (DomeLights.cpp ReadDomes) and nothing announces sneaking:
		// his flag has flipped by the time his graph sends a posture event, so while a dome is lit such an event names him for a read
		void NoteAnimationEvent(const RE::BSAnimationGraphEvent* a_event)
		{
			Guarded("animation event", [a_event]() {
				if (!a_event) {
					return;
				}
				// the game's strings are pooled: a pointer compare per event
				static const RE::BSFixedString blockTag{ kBlockTag };
				static const RE::BSFixedString endTag{ kBlockEndTag };
				const bool                     start = a_event->tag == blockTag;
				const bool                     block = start || a_event->tag == endTag;
				if (!block && !(DomeLit() && PostureTag(a_event->tag.c_str()))) {
					return;
				}
				// past the idle test: only a block or a lit dome's posture event is timed (the meter counts real work only)
				const FrameCost::Scope cost{ 7, "an actor's animation events (each)" };
				const auto*            actor = a_event->holder ? a_event->holder->As<RE::Actor>() : nullptr;
				if (!actor) {
					return;
				}
				if (!block) {
					NoteHands(actor->GetFormID());
					return;
				}
				static std::atomic<bool> told{ false };
				if (!told.exchange(true)) {
					SKSE::log::info("[WARD] block events are followed - an actor's shield wards are checked as his block starts and ends");
				}
				QueueCheck(start ? "shield ward check" : "shield ward check (block ended)", actor->GetFormID());
				// a 360 unlock perk a script gave her is read before her shield's ward shows
				if (start && actor->IsPlayerRef()) {
					(void)QueueArtCheck("as she blocked");
				}
			});
		}

		// Every character's graph events pass his own sink: one hook, nothing to attach to each graph or attach again when one is rebuilt. The method is
		// the one valhallaCombat (D7ry, BSD-3-Clause) and TK Dodge RE (max-su-2019, MIT) use
		template <std::size_t N>
		struct AnimationHook
		{
			static RE::BSEventNotifyControl thunk(RE::BSTEventSink<RE::BSAnimationGraphEvent>* a_self, const RE::BSAnimationGraphEvent* a_event, RE::BSTEventSource<RE::BSAnimationGraphEvent>* a_source)
			{
				const auto result = func(a_self, a_event, a_source);
				NoteAnimationEvent(a_event);
				return result;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	void InstallAnimationHook()
	{
		REL::Relocation<std::uintptr_t> npc{ RE::VTABLE_Character[2] };
		AnimationHook<0>::func = npc.write_vfunc(0x1, AnimationHook<0>::thunk);
		REL::Relocation<std::uintptr_t> her{ RE::VTABLE_PlayerCharacter[2] };
		AnimationHook<1>::func = her.write_vfunc(0x1, AnimationHook<1>::thunk);
	}
}
