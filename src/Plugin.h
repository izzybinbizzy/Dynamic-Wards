// Dynamic Wards - SKSE plugin
// Copyright (C) 2026 izzydoingit
// GPL-3.0-or-later; see LICENSE and the notice at the top of main.cpp.

#pragma once

#include "PCH.h"
#include "FrameCost.h"
#include "SettingsText.h"
#include "WardMath.h"

#include <nlohmann/json_fwd.hpp>

namespace Plugin
{
	template <class T>
	T* NewForm()
	{
		auto* factory = RE::IFormFactory::GetConcreteFormFactoryByType<T>();
		return factory ? factory->Create() : nullptr;
	}

	// the mod each rankless row comes from, named beside it in the menu; a rank has none
	inline constexpr const char* kRowFrom[] = { "", "", "", "", "", "Skyrim", "Knights of the Nine", "Legacy of the Dragonborn", "Better Vampires" };

	// a whole look at once, picked on the Colors page above the colors. Each sets the ladder color and
	// every row's color - colors only: the stages and Reverse stay as the player set them.
	struct Scheme
	{
		const char* name;
		const char* tip;
		Color       ladder;
		Color       rows[kRows];  // 0 = the row's default (a rank follows the ladder)
	};
	// as diverse as possible, so no two looks meet: the ladder hues sit about 30 degrees apart round
	// the wheel (crimson 350, ember 25, gold 45, green 135, teal 170, frost 190, the game's blue 220, violet 265, magenta 315);
	// Vanilla is the game's own ward blue (wardgen WARD_BLUE) on every ward, flat, the way the base game shows them.
	inline constexpr Scheme kSchemes[] = {
		{ "Vanilla", "Every ward in the game's own ward blue.", 0x2468FF,
			{ 0x2468FF, 0x2468FF, 0x2468FF, 0x2468FF, 0x2468FF, 0x2468FF, 0x2468FF, 0x2468FF, 0x2468FF } },
		{ "Daedric", "White to blood crimson.", 0xD0102E, {} },
		{ "Ember", "White to burning orange.", 0xFF6A10, {} },
		{ "Aedric", "White to sun gold.", 0xFFC420, {} },
		{ "Verdant", "White to leaf green.", 0x2ED452, {} },
		{ "Psijic", "White to deep teal.", 0x00D2B0, {} },
		{ "Frost", "White to glacier cyan.", 0x40DCFF, {} },
		{ "Nightingale", "White to shadow violet.", 0x7A3CFF, {} },
		{ "Sanguine", "White to wild magenta.", 0xFF2EC4, {} },
		{ "Schools", "Every rank its own color: blue, gold, white, violet, crimson.", 0x2468FF,
			{ 0x2468FF, 0xFFC420, 0xFFFFFF, 0x7A3CFF, 0xD0102E, 0, 0, 0, 0 } },
		{ "Rainbow", "Every rank a step round the rainbow: crimson, gold, green, blue, violet.", 0x2468FF,
			{ 0xD0102E, 0xFFC420, 0x2ED452, 0x2468FF, 0x7A3CFF, 0, 0, 0, 0 } },
	};
	void ApplyScheme(const Scheme& a_scheme);  // Settings.cpp; the caller saves and applies

	// ApplyAll's reasons after which the game equips everything afresh (main.cpp sends them; Wards.cpp drops what the hands owed)
	inline constexpr const char* kWhyDataLoaded = "data loaded";
	inline constexpr const char* kWhyGameLoaded = "game loaded";
	inline constexpr const char* kWhyNewGame = "new game";
	inline constexpr const char* kWhyLoadingScreen = "loading screen closed";

	// Wards.cpp: which effects are wards, and what each wears
	void                                                    MakeArt();                       // data load: each row's neutral art, in memory
	void                                                    FindWards();                     // data load: every ward, by the 1.0 table and by what it is
	bool                                                    ApplyAll(const char* a_why);     // every dressed ward to what the settings ask for (main thread); false: refused, nothing done
	void                                                    CheckUnlock(const char* a_why);  // re-reads the player's skill or perk; re-applies when it changed
	bool                                                    Has360Ward();                    // the 360 dome can be worn: 360 Ward.esp loaded, 360 Ward Universal Patch SKSE present AND our 360 domes installed
	bool                                                    Missing360Patch();               // 360 Ward.esp loaded, its Universal Patch not
	bool                                                    Missing360Meshes();              // 360 Ward and its patch loaded, but our 360 domes not installed (the installer puts them in only with 360 Ward.esp in the plugin list)
	bool                                                    Unlocked360();
	bool                                                    CrusaderAvailable();
	bool                                                    ShieldFound(std::size_t a_row);  // a shield in this load order raises that row's ward
	nlohmann::json                                          WardsReport();
	RE::BGSReferenceEffect*                                 FlashFor(RE::EffectSetting* a_effect, RE::Actor* a_caster);  // a_caster: his look's flash (none known: the player's)
	bool                                                    PreviewRow(std::size_t a_row, float a_seconds);              // devbench: the dome this row wears now, on the player (the normal dome of a rank row with worn copies: its looping copy - the cast dome idles as plain art; the 360 dome loops already)
	std::size_t                                             RowOfModel(std::string_view a_model);                        // a row's or a look's slot; kSlots when not ours
	std::size_t                                             AlwaysOnWardRow(RE::Actor* a_actor);                         // the row of an always-on ward of ours active on the actor (a held staff's), else kRows
	std::size_t                                             WardRowOf(const RE::EffectSetting* a_effect);                // the row a ward of ours wears, kRows when it is not one
	bool                                                    AlwaysOnDome(const RE::EffectSetting* a_effect);             // an always-on ward of ours that wears a dome (the Ward strength bar's switch)
	void                                                    InstallAnimationHook();                                      // SKSE's post-load: every character's graph events - a shield's ward at once, a dome's wearer sneaking
	const std::vector<std::pair<std::string, std::string>>& WardPerks();
	struct WardMod
	{
		std::string              plugin;
		std::vector<std::string> wards;  // each ward's name, as the menu's hover names them
	};
	std::vector<WardMod> WardMods();  // every plugin (not the base game) that added a ward effect found, A to Z

	// Settings.cpp: DynamicWards.ini, written by the menu
	void                      LoadSettings();
	void                      LoadAdvanced();              // the Advanced Settings file, once at data load, before any light (gTuning)
	bool                      SaveSettings();              // any thread; false when the file was not written (logged)
	[[nodiscard]] bool        SettingsUnread() noexcept;   // the settings file is there and was not read whole: nothing saved this session
	[[nodiscard]] bool        SettingsDamaged() noexcept;  // held unread only for a few letters that are not UTF-8: its values are used
	[[nodiscard]] std::string AdvancedUnread();            // the Advanced Settings files not read whole, by name, or empty: their values are not used
	[[nodiscard]] bool        AdvancedDamaged() noexcept;  // an Advanced Settings file read with a few letters that are not UTF-8: its readable values used
	RowMode                   RowModeOf(std::size_t a_row);
	Color                     RowCustom(std::size_t a_row);
	void                      SetRow(std::size_t a_row, RowMode a_mode, Color a_color);
	Color                     LadderColor();
	void                      SetLadderColor(Color a_color);
	int                       LadderStages();
	void                      SetLadderStages(int a_stages);
	bool                      LadderReversed();
	void                      SetLadderReversed(bool a_on);
	int                       Opacity();  // kOpacityMin-100, percent: the ward art AND its lights (not the casting art - CastingGlow)
	void                      SetOpacity(int a_percent);
	int                       Transparency();  // 0-kTransparencyMax, percent: how much of the domes' facing fill is taken away (0 = as built)
	void                      SetTransparency(int a_percent);
	int                       Brightness();  // kBrightnessMin-kBrightnessMax, percent: the wards' glow AND their lights (100 = as built)
	void                      SetBrightness(int a_percent);
	float                     LightDim();  // what a dome / hit light's strength is multiplied by: opacity x brightness
	// the casting art (the ward in the hands) and its light have their own slider and nothing else touches them: opacity and
	// ward brightness affect only the wards themselves
	int                      CastingGlow();  // the menu's Hand Brightness (ini key CastingGlow), kBrightnessMin-kBrightnessMax, percent (100 = as built)
	void                     SetCastingGlow(int a_percent);
	int                      DomeBoost();  // the menu's Dome color boost, 0-100 percent (0 = off): gold / yellow / green domes deepened
	void                     SetDomeBoost(int a_percent);
	float                    HandDim();  // what a hand light's strength (and the hand art's glow) is multiplied by: Hand Brightness alone
	bool                     Dome360();
	void                     SetDome360(bool a_on);
	bool                     WardLightOn();
	void                     SetWardLightOn(bool a_on);
	bool                     ColoredLightsOn();
	void                     SetColoredLightsOn(bool a_on);
	Unlock                   UnlockRule();
	void                     SetUnlockRule(Unlock a_rule);
	std::string              UnlockPerk();
	void                     SetUnlockPerk(std::string a_perk);
	bool                     CrusaderOn();
	void                     SetCrusaderOn(bool a_on);
	bool                     ShieldWardOn(std::size_t a_row);  // a kShieldRows row: off = the shield raises no ward at all
	ShieldDome               ShieldDomeOf(std::size_t a_row);  // a kShieldRows row: off, the normal dome or the 360 dome
	bool                     Any360Wanted();                   // the Dome pick or any shield's pick asks for the 360 dome (the unlock matters)
	void                     SetShieldDome(std::size_t a_row, ShieldDome a_dome);
	bool                     AlwaysOnBar();  // Reticle Arcs' Ward strength bar also for an always-on ward that wears a dome
	void                     SetAlwaysOnBar(bool a_on);
	bool                     LeftAlone(std::string_view a_plugin);  // the menu's Other mods' wards list: that plugin's wards keep their own look
	void                     SetLeftAlone(std::string_view a_plugin, bool a_on);
	std::vector<std::string> LeftAloneMods();
	bool                     StrangeRunesLoaded();
	std::size_t              RunesLitRow(const RE::EffectSetting* a_effect);  // a ward left to Strange Runes or Vanilla whose Strange Runes light we replace: its rank, else kRows
	void                     CheckArt(const char* a_why);                     // main thread: a ward whose art another mod swapped is dressed again, else the 360 unlock is re-read
	bool                     QueueArtCheck(const char* a_why);                // CheckArt on the main thread, one queued at a time (a menu closing, her draw or cast); false when nothing could be queued
	void                     NoteHerAction() noexcept;                        // any thread: her own draw or cast - a swapped ward may be answered again (WardMath.h SwapSendNow)
	void                     NoteHandLetGo(std::int32_t a_hand) noexcept;     // any thread: her hand (0 left, 1 right) let its spell go - what it was owed is dropped
	bool                     HandsOwed() noexcept;                            // any thread: a hand waits for its re-equip (a cast that held it)
	// a load or a new game: the hands the old game was owed are owed nothing
	void                         ForgetOwedHands();
	std::optional<Color>         RowColor(std::size_t a_row);    // what the row wears now; nothing = Vanilla
	std::optional<Color>         SlotColor(std::size_t a_slot);  // a row's (RowColor) or a look's own color; nothing = no art of ours
	LookPick                     LookOf(std::size_t a_look);
	std::array<LookPick, kLooks> Looks();
	void                         SetLook(std::size_t a_look, LookPick a_pick);
	// Strange Wards (a vanilla ward replacer, Nexus 139921) installed: the five rank rows act as Vanilla, so its dome and the
	// game's hand art (which reads the gradient its pick ships) show, and the game's ward hand light takes its pick's color
	void NoteStrangeWards();  // data load, main thread
	bool StrangeWardsInstalled();
	void AdoptStrangeWards();                 // Strange Wards found: the ranks wear its look until the player picks for them (his "step aside by itself")
	bool StrangeWardsRow(std::size_t a_row);  // a rank that wears Strange Wards' look now (its pick, or Vanilla, with it installed)
	bool StrangeRunesRow(std::size_t a_row);  // a rank left to Strange Runes' look now (its pick, with Strange Runes loaded)
	int  StopPercent(std::size_t a_rank);     // where a rank sits on the ladder, 0 white - 100 the color

	// Colors.cpp: the neutral art takes each row's color in memory - its palettes on the graphics card, its glow on each
	// copy of its model as the game makes it (the cached model is painted once, before anything copies it)
	void           RegisterRowArt(std::size_t a_slot, std::vector<std::pair<const RE::BGSArtObject*, std::string>> a_arts);  // data load, from MakeArt: a row's or a look's art and models
	void           InstallCopyPaint();                                                                                       // SKSE's post-load: the hook on an art object's copy
	bool           OurArt(const RE::BGSArtObject* a_art);                                                                    // an art object of ours (any thread)
	bool           ApplyColors(bool a_quiet = false);                                                                        // main thread; true when a row changed
	bool           LivePending();                                                                                            // a throttled live recolor the menu sends again while the color is held
	void           LiveRecolor();                                                                                            // the menu, while a color is dragged: the wards (and a dome on screen) follow it, throttled
	nlohmann::json ColorsReport();
	void           SetDomeKeptTest(int a_percent);  // devbench only, never saved: the domes' screen correction, -1 = the default
	void           SetPaletteRetryTest(bool a_on);  // devbench only, never saved: a copy made while its row's palette is still neutral asks for an apply
	void           ReleaseOld();                    // the palettes a recolor replaced and the copies nothing shows any more (each round of the lights)

	// every effect-shader block under a_root that has a material, in scene-graph order - one walk for every reader, so a
	// master's blocks and a live copy's pair up by index
	template <class F>
	void EachEffectBlock(RE::NiAVObject* a_root, F&& a_fn)
	{
		RE::BSVisit::TraverseScenegraphGeometries(a_root, [&](RE::BSGeometry* a_geometry) {
			auto* raw = a_geometry ? a_geometry->GetGeometryRuntimeData().shaderProperty.get() : nullptr;
			auto* prop = raw ? netimmerse_cast<RE::BSEffectShaderProperty*>(raw) : nullptr;
			if (auto* mat = prop ? static_cast<RE::BSEffectShaderMaterial*>(prop->GetMaterial()) : nullptr) {
				a_fn(a_geometry, prop, mat);
			}
			return RE::BSVisit::BSVisitControl::kContinue;
		});
	}

	// Lighting.cpp: which lighting runs (found by the plugin, never picked), and the lights this plugin makes
	enum class Lighting : int
	{
		kShaders = 0,  // Community Shaders (with or without Effects 11) or none: this plugin makes the lights
		kEnb = 1,      // an ENB light inside each ward mesh, and (since 2026-10-06) this plugin's lights as on Vanilla
		kVanilla = 2,  // this plugin makes the lights, in the game's own lighting
	};
	void           ReadLighting();  // data load, before MakeArt
	Lighting       LightingPick();
	void           SetLightingPick(Lighting a_pick);  // devbench only, never saved
	bool           InverseSquare();                   // CommunityShaders.dll is loaded and draws inverse square (its shader or Light Limit Fix's)
	bool           LightLimitFix();                   // CommunityShaders.dll is loaded: every light carries Light Limit Fix's words
	nlohmann::json LightingReport();
	std::string    ModelKey(std::string_view a_model);        // lower case, back slashes, under the meshes folder
	RE::NiColor    LightColor(Color a_color, bool a_linear);  // 0-1, sRGB or linear

	// DomeLights.cpp: the colored light on each dome, and the hand lights (every pick)
	enum class DomeMode : int
	{
		kAuto = 0,
		kOff = 2,
	};
	void                    StartDomeLights();                                                 // data load, after MakeArt
	void                    TakeRunesGlows();                                                  // data load, after StartDomeLights: our lights run, so Strange Runes' ward glow goes dark
	bool                    WardLightApplied() noexcept;                                       // any thread: Ward light as the last apply left it, so our hand light and Strange Runes' glow change together
	void                    HangLightsAgain() noexcept;                                        // any thread: a loading screen ended - every light of ours is made again
	void                    DropLightsForLoad(bool a_saveLoading) noexcept;                    // main thread, SKSE's pre-load (true) and new game: every hold let go in the old world
	void                    SaveLoaded() noexcept;                                             // main thread, SKSE's post-load (worked or not): rounds run again
	void                    WakeLights() noexcept;                                             // any thread: a load or a setting - one round reads every dome and everyone's hands
	void                    NoteDome() noexcept;                                               // any thread: a ward of ours is ending - one round reads the domes
	void                    NoteDomeStart(const RE::ModelReferenceEffect* a_effect) noexcept;  // any thread: that art effect of ours started
	void                    NoteDomeGone(const RE::ModelReferenceEffect* a_effect) noexcept;   // any thread: that art effect of ours ended
	bool                    DomeLit() noexcept;                                                // any thread: any dome light up - an event may be its wearer sneaking
	void                    InstallBodyWatch();                                                // SKSE's post-load: an actor's 3D let go or set names him
	[[nodiscard]] bool      StoreCallRead();                                                   // the game is one whose store call was read (asked before SKSE::Init)
	inline std::atomic_bool gWardsFound{ false };                                              // the data-load work found the wards: no apply runs before it
	void                    NoteHands(RE::FormID a_actor) noexcept;                            // any thread: his hands may have changed - one round reads him
	void                    SetDomeMode(DomeMode a_mode);
	void                    SetDomeShadowTest(bool a_on);  // devbench only, never saved: the dome lights hung as shadow lights (a trial)
	nlohmann::json          DomeLightsReport();
	nlohmann::json          HandCastersNow();  // main thread only: each lit hand's caster light now, keyed "<actor>/<hand>" (devbench)

	// Others.cpp: other casters' own wards - an art of ours another caster wears is swapped as its art effect is made
	void InstallOthers();  // SKSE's post-load: the hook on the art effect's Init
	// what the game had, noted by each apply (ApplyLocked, gLock held) and swapped in whole by PublishTheirs at its end
	void                 NoteTheirArt(const RE::EffectSetting* a_effect, const RE::BGSArtObject* a_ours, RE::BGSArtObject* a_theirs, RE::BGSArtObject* a_empty);
	void                 NoteGameArt(const RE::EffectSetting* a_effect, const RE::BGSArtObject* a_theirs, std::size_t a_row, bool a_hand, bool a_looping, bool a_360);  // a Vanilla row's own art
	void                 NoteTheirLight(const RE::EffectSetting* a_effect, const RE::TESObjectLIGH* a_light);
	void                 PublishTheirs();
	std::optional<Color> GameLightColor(const RE::EffectSetting* a_effect);          // the light the effect's own record carried
	std::size_t          TheirSlot(RE::TESObjectREFR* a_caster, std::size_t a_row);  // the slot a caster's ward of a_row wears; kSlots = the game's art
	// another caster's ward in the hand: his magic caster is handed his look's art (the game's for Vanilla) right before it copies one.
	// True when the art is a ward's: ours, or a Vanilla rank's game art
	bool           LookHandArt(RE::ActorMagicCaster* a_caster);
	std::size_t    GameRankRow(const RE::EffectSetting* a_effect, const RE::BGSArtObject* a_art);  // a Vanilla rank's game art: its row, else kRows
	void           NoteSlotArt(std::size_t a_slot, RE::BGSArtObject* a_hand, RE::BGSArtObject* a_dome, RE::BGSArtObject* a_dome360,
		RE::BGSArtObject* a_wornHand, RE::BGSArtObject* a_wornDome);  // MakeArt: a row's or a look's art objects
	void           ResolveFactions();                                 // data load, after MakeArt
	bool           FactionLoaded(std::size_t a_look);                 // a group look, or a faction look whose plugin is loaded
	bool           LookArtInstalled(std::size_t a_look);
	nlohmann::json OthersReport();
	void           SetOthersTest(int a_value);  // devbench only, never saved: 1 = other casters wear the game's own art

	void           RegisterArcBar();        // Arcs.cpp, SKSE's post-load (Reticle Arcs takes add-on bars only then): the ward's strength as its bar
	void           ArcBarStale() noexcept;  // a color or the bar's switch changed: the next frame reads them again
	bool           ArcBarRegistered();
	nlohmann::json ArcBarReport();

	void RegisterMenu();
	void FlushHeldColor();          // Menu.cpp: a menu closed - a color still held (changed live) is saved and applied
	void ShowTestPage(int a_page);  // devbench only, never saved: a menu page in its own window (DevBench.cpp's menuPage lists the pages)
	bool RegisterPapyrus(RE::BSScript::IVirtualMachine* a_vm);
	void OfferToDevBench();
	void WardsApplied(const char* a_why, std::size_t a_found, std::size_t a_dressed);  // DevBench.cpp: the dynamicwards.applied event

	// Text.cpp (the game-free text helpers - Lower, SameText, HexColor, ParseColor, Mix ... - are in WardMath.h)
	std::string  Where(const RE::TESForm* a_form);
	RE::TESForm* ResolveForm(std::string_view a_text);  // "0x1540E~Dawnguard.esm"
	std::string  FormText(const RE::TESForm* a_form);

	// Runs a_work and lets no exception out: inside a game callback, a task or one of our threads one would end the game (his
	// C++ rule; Illuminated's LightKit::Guarded, the same code). The first failure at each place is logged, later ones there
	// are skipped quietly. One flag per callable TYPE: a lambda is a type of its own, so each call site that passes one has its
	// own flag - a plain function pointer would share one with every other, so pass a lambda.
	template <class F>
	inline void Guarded(const char* a_where, F&& a_work) noexcept
	{
		static std::atomic<bool> told{ false };
		// the log line itself can throw (low memory, the very case that threw), and a throw out of this noexcept function ends the
		// game: each line is guarded too
		try {
			std::forward<F>(a_work)();
		} catch (const std::exception& e) {
			if (!told.exchange(true)) {
				try {
					SKSE::log::error("{}: stopped by an error ({}); later ones here are skipped quietly", a_where, e.what());
				} catch (...) {
				}
			}
		} catch (...) {
			if (!told.exchange(true)) {
				try {
					SKSE::log::error("{}: stopped by an unknown error; later ones here are skipped quietly", a_where);
				} catch (...) {
				}
			}
		}
	}

	// a_job onto the game's main thread (the menu draws off it; DevBench and our threads call from their own), run there
	// inside Guarded under a_where - one flag per caller when each caller's job is a lambda. False when nothing was queued
	// (no task interface, or no memory for the task): a caller that raised a "queued" flag lowers it again, or it would stay up,
	// and a caller that reports to someone (DevBench) says it did not happen - so the result is never dropped
	template <class F>
	[[nodiscard]] bool Later(const char* a_where, F&& a_job) noexcept
	{
		try {
			if (auto* tasks = SKSE::GetTaskInterface()) {
				tasks->AddTask([a_where, job = std::forward<F>(a_job)]() { Guarded(a_where, job); });
				return true;
			}
		} catch (...) {
		}
		return false;
	}

	// Later, but one job of this caller at a time (a_queued): the flag drops as the job starts, or at once when nothing could be
	// queued, so a slow frame never stacks copies. False only when nothing was queued; a job still waiting counts as queued
	template <class F>
	bool LaterOnce(std::atomic_bool& a_queued, const char* a_where, F&& a_job) noexcept
	{
		if (a_queued.exchange(true)) {
			return true;
		}
		if (Later(a_where, [&a_queued, job = std::forward<F>(a_job)]() {
				a_queued = false;
				job();
			})) {
			return true;
		}
		a_queued = false;
		return false;
	}
}
