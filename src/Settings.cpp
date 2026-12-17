// Dynamic Wards - SKSE plugin
// Copyright (C) 2026 izzydoingit
// GPL-3.0-or-later; see LICENSE and the notice at the top of main.cpp.
//
// DynamicWards.ini, written by the menu: the live settings table (SettingsText.h's SettingsValues - one table, read and
// written by the game-free reader and writer the off-game tests run) under one lock, and its accessors.

#include "Plugin.h"
#include "SettingsFile.h"

namespace Plugin
{
	namespace
	{
		constexpr const char* kPath = "Data/SKSE/Plugins/DynamicWards.ini";

		std::mutex       gLock;
		SettingsValues   gS;                         // under gLock
		std::atomic_bool gLoaded{ false };           // nothing is saved before the file was read whole: a save would write the defaults over it
		std::atomic_bool gAbsent{ false };           // this session's read found no file (a first start)
		std::atomic_bool gUnread{ false };           // the file is there and was not read whole: the menu says so
		std::atomic_bool gDamaged{ false };          // held unread only for a few letters that are not UTF-8: its values are used
		std::atomic_bool gAdvancedUnread{ false };   // set once, after gUnreadFiles: an Advanced Settings file was not read whole
		std::atomic_bool gAdvancedDamaged{ false };  // set once: an Advanced Settings file was read with a few letters that are not UTF-8
		std::string      gUnreadFiles;               // the files not read whole, by name, written once before gAdvancedUnread

		const char* ShieldDomeName(int a_dome)
		{
			return a_dome == static_cast<int>(ShieldDome::kOff) ? "off" : a_dome == static_cast<int>(ShieldDome::k360) ? "360 dome" :
			                                                                                                             "normal dome";
		}
	}

	// the Advanced Settings file (AdvancedSettings.h): the fine values the menu does not show, read once at data load before any light is made -
	// the shipped file, then the player's Custom file over it (no download carries that one, so an update never replaces a player's values)
	void LoadAdvanced()
	{
		bool       wrote = false;
		const auto folder = std::filesystem::path("Data/SKSE/Plugins/DynamicWards");
		const auto r = AdvancedSettings::Load(folder, kAdvancedTitle, kAdvancedKnobs, wrote);
		for (const auto& warning : r.warnings) {
			SKSE::log::warn("advanced settings: {}", warning);
		}
		if (r.failed) {
			for (const auto& file : r.unread) {
				gUnreadFiles += (gUnreadFiles.empty() ? "" : ", ") + file;
			}
			gAdvancedUnread.store(true, std::memory_order_release);
		}
		if (r.damaged) {
			gAdvancedDamaged.store(true, std::memory_order_release);
		}
		gTuning = TuningOf(r.values);
		SKSE::log::info("advanced settings: {} value(s) of {} read in {}{}", r.read, kAdvancedKnobs.size(), folder.string(),
			wrote ? "; there was no file, so one was written at the defaults" : "");
		SKSE::log::info("advanced settings: {}", AdvancedSettings::Changed(kAdvancedKnobs, r.values));
	}

	void LoadSettings()
	{
		// a file that is there and could not be read whole keeps the defaults for this session (a damaged one its own values) and is
		// never written over
		const auto file = SettingsFile::Whole(kPath);
		if (file.Unreadable()) {
			SKSE::log::warn("settings: {} is there but {}: {} this session and the file is left as it is", kPath, file.why,
				file.Damaged() ? "its values are used" : "the defaults are used");
		}
		gUnread = file.Unreadable();
		gAbsent = file.state == SettingsFile::State::kAbsent;
		gDamaged = file.Damaged();
		auto             in = SettingsFile::Lines(file.text);
		std::scoped_lock l{ gLock };
		const auto       read = ReadSettingsText(in, gS);
		gLoaded = !file.Unreadable();
		SKSE::log::info(
			"settings: ladder {} ({} stages{}), opacity {}%, transparency {}%, brightness {}%, hand brightness {}%, dome color boost {}%, dome {}, ward light {}, colored lights {}, 360 unlock rule {}{}, "
			"Crusader shields {}, shield wards Spellbreaker {} Crusader {} Reman {}, always-on ward bar {}, {} mod(s) whose wards keep their own look ({} line(s) read{})",
			HexColor(gS.ladder), gS.stages, gS.reversed ? ", reversed" : "", gS.opacity, gS.transparency, gS.brightness, gS.castingGlow, gS.domeBoost, gS.dome,
			gS.light ? "on" : "off", gS.coloredLights ? "on" : "off", static_cast<int>(gS.unlock), gS.perk.empty() ? "" : " " + gS.perk,
			gS.crusader ? "on" : "off", ShieldDomeName(SettingsText::ShieldPick(gS, 0)),
			ShieldDomeName(SettingsText::ShieldPick(gS, 1)), ShieldDomeName(SettingsText::ShieldPick(gS, 2)), gS.alwaysOnBar ? "on" : "off", gS.leaveAlone.size(), read.lines,
			read.old ? "; a 2.x file, carried over" : "");
	}

	bool SettingsUnread() noexcept { return gUnread.load(std::memory_order_relaxed); }

	bool SettingsDamaged() noexcept { return gDamaged.load(std::memory_order_relaxed); }

	std::string AdvancedUnread()
	{
		if (!gAdvancedUnread.load(std::memory_order_acquire)) {
			return {};
		}
		// a failed read that could store no file name (no memory then) still names the Advanced Settings, so the menu keeps its warning
		return gUnreadFiles.empty() ? std::string(kAdvancedTitle) + " - Advanced Settings" : gUnreadFiles;
	}
	bool AdvancedDamaged() noexcept { return gAdvancedDamaged.load(std::memory_order_acquire); }

	// Any thread (the menu queues it onto the main thread; DevBench saves on its own). Written beside the file and moved over
	// it, as RELight - Spell Addon and Illuminated save theirs: a crash or a full disk mid-write leaves the old file, never half
	// of one. One save at a time, and each takes its snapshot inside that turn, so the last file written holds the newest settings
	bool SaveSettings()
	{
		static std::mutex writing;
		std::scoped_lock  w{ writing };  // before the look: the save ahead of this one may have just found the file unread
		if (!gLoaded) {
			static std::atomic_bool told{ false };
			if (!told.exchange(true)) {
				SKSE::log::warn("settings: not saved - {} has not been read whole this session", kPath);
			}
			return false;
		}
		std::ostringstream out;
		{
			std::scoped_lock l{ gLock };
			WriteSettingsText(gS, out);
		}
		const int cause = SettingsFile::Save(kPath, out, gAbsent);
		if (cause == EEXIST) {
			gUnread = true;
			gLoaded = false;
			SKSE::log::warn("settings: {} was made after the game started and was never read - it is left as it is, nothing is saved this session", kPath);
		} else if (cause != 0) {
			SKSE::log::warn("settings: {} could not be written ({})", kPath, SettingsFile::Cause(cause));
		}
		return cause == 0;
	}

	namespace
	{
		template <class F>
		auto Read(F a_f)
		{
			std::scoped_lock l{ gLock };
			return a_f(std::as_const(gS));
		}

		// every change ends in Normalize: the ranges live in one place, shared with the ini reader
		template <class F>
		void Change(F a_f)
		{
			std::scoped_lock l{ gLock };
			a_f(gS);
			Normalize(gS);
		}
	}

	RowMode RowModeOf(std::size_t a_row)
	{
		return Read([&](const auto& s) { return a_row < kRows ? s.rows[a_row].mode : RowMode::kDefault; });
	}
	Color RowCustom(std::size_t a_row)
	{
		return Read([&](const auto& s) { return a_row < kRows ? s.rows[a_row].color : kWhite; });
	}
	void SetRow(std::size_t a_row, RowMode a_mode, Color a_color)
	{
		Change([&](auto& s) {
			if (a_row < kRows) {
				s.rows[a_row] = { a_mode, a_color };
				s.strangeChosen = s.strangeChosen || (a_row < kRanks && StrangeWardsInstalled());
			}
		});
	}
	void AdoptStrangeWards()
	{
		Change([](auto& s) { AdoptStrangeWardsIn(s); });
	}
	bool StrangeWardsRow(std::size_t a_row)
	{
		// a Vanilla rank is Strange Wards' look too: its art is the game's, which Strange Wards replaces
		const auto mode = RowModeOf(a_row);
		return a_row < kRanks && StrangeWardsInstalled() && (mode == RowMode::kStrangeWards || mode == RowMode::kVanilla);
	}
	bool StrangeRunesRow(std::size_t a_row)
	{
		return a_row < kRanks && StrangeRunesLoaded() && RowModeOf(a_row) == RowMode::kStrangeRunes;
	}
	LookPick LookOf(std::size_t a_look)
	{
		return Read([&](const auto& s) { return a_look < kLooks ? s.looks[a_look] : LookPick{}; });
	}
	std::array<LookPick, kLooks> Looks()
	{
		return Read([](const auto& s) { return s.looks; });
	}
	void SetLook(std::size_t a_look, LookPick a_pick)
	{
		Change([&](auto& s) {
			if (a_look < kLooks && (a_pick.mode != LookMode::kDefault || a_look >= kGroups)) {
				s.looks[a_look] = a_pick;
			}
		});
	}
	Color LadderColor()
	{
		return Read([](const auto& s) { return s.ladder; });
	}
	void SetLadderColor(Color a_color)
	{
		Change([&](auto& s) { s.ladder = a_color; });
	}
	int LadderStages()
	{
		return Read([](const auto& s) { return s.stages; });
	}
	void SetLadderStages(int a_stages)
	{
		Change([&](auto& s) { s.stages = a_stages; });
	}
	bool LadderReversed()
	{
		return Read([](const auto& s) { return s.reversed; });
	}
	void SetLadderReversed(bool a_on)
	{
		Change([&](auto& s) { s.reversed = a_on; });
	}
	int Opacity()
	{
		return Read([](const auto& s) { return s.opacity; });
	}
	void SetOpacity(int a_percent)
	{
		Change([&](auto& s) { s.opacity = a_percent; });
	}
	int Brightness()
	{
		return Read([](const auto& s) { return s.brightness; });
	}
	void SetBrightness(int a_percent)
	{
		Change([&](auto& s) { s.brightness = a_percent; });
	}
	float LightDim()
	{
		return Read([](const auto& s) { return s.opacity / 100.0f * s.brightness / 100.0f; });
	}
	int CastingGlow()
	{
		return Read([](const auto& s) { return s.castingGlow; });
	}
	void SetCastingGlow(int a_percent)
	{
		Change([&](auto& s) { s.castingGlow = a_percent; });
	}
	int DomeBoost()
	{
		return Read([](const auto& s) { return s.domeBoost; });
	}
	void SetDomeBoost(int a_percent)
	{
		Change([&](auto& s) { s.domeBoost = a_percent; });
	}
	float HandDim()
	{
		return Read([](const auto& s) { return s.castingGlow / 100.0f; });
	}
	int Transparency()
	{
		return Read([](const auto& s) { return s.transparency; });
	}
	void SetTransparency(int a_percent)
	{
		Change([&](auto& s) { s.transparency = a_percent; });
	}
	bool Dome360()
	{
		return Read([](const auto& s) { return s.dome == 0; });
	}
	void SetDome360(bool a_on)
	{
		Change([&](auto& s) { s.dome = a_on ? 0 : 1; });
	}
	bool WardLightOn()
	{
		return Read([](const auto& s) { return s.light; });
	}
	void SetWardLightOn(bool a_on)
	{
		Change([&](auto& s) { s.light = a_on; });
	}
	bool ColoredLightsOn()
	{
		return Read([](const auto& s) { return s.coloredLights; });
	}
	void SetColoredLightsOn(bool a_on)
	{
		Change([&](auto& s) { s.coloredLights = a_on; });
	}
	Unlock UnlockRule()
	{
		return Read([](const auto& s) { return s.unlock; });
	}
	void SetUnlockRule(Unlock a_rule)
	{
		Change([&](auto& s) { s.unlock = a_rule; });
	}
	std::string UnlockPerk()
	{
		return Read([](const auto& s) { return s.perk; });
	}
	void SetUnlockPerk(std::string a_perk)
	{
		Change([&](auto& s) { s.perk = std::move(a_perk); });
	}
	bool CrusaderOn()
	{
		return Read([](const auto& s) { return s.crusader; });
	}
	void SetCrusaderOn(bool a_on)
	{
		Change([&](auto& s) { s.crusader = a_on; });
	}
	ShieldDome ShieldDomeOf(std::size_t a_row)
	{
		return Read([&](const auto& s) {
			const auto i = SettingsText::ShieldIndex(a_row);
			return i < s.shieldDome.size() ? static_cast<ShieldDome>(SettingsText::ShieldPick(s, i)) : ShieldDome::kNormal;  // not a shield row: normal
		});
	}
	bool Any360Wanted()
	{
		return Dome360() || std::ranges::any_of(kShieldRows, [](std::size_t a_row) { return ShieldDomeOf(a_row) == ShieldDome::k360; });
	}
	bool ShieldWardOn(std::size_t a_row)
	{
		return ShieldDomeOf(a_row) != ShieldDome::kOff;
	}
	void SetShieldDome(std::size_t a_row, ShieldDome a_dome)
	{
		Change([&](auto& s) {
			if (const auto i = SettingsText::ShieldIndex(a_row); i < s.shieldDome.size()) {
				s.shieldDome[i] = static_cast<int>(a_dome);
			}
		});
	}
	bool AlwaysOnBar()
	{
		return Read([](const auto& s) { return s.alwaysOnBar; });
	}
	void SetAlwaysOnBar(bool a_on)
	{
		Change([&](auto& s) { s.alwaysOnBar = a_on; });
		ArcBarStale();
	}

	bool LeftAlone(std::string_view a_plugin)
	{
		return Read([&](const auto& s) { return LeftAloneIn(s, a_plugin); });
	}
	std::vector<std::string> LeftAloneMods()
	{
		return Read([](const auto& s) { return s.leaveAlone; });
	}
	void SetLeftAlone(std::string_view a_plugin, bool a_on)
	{
		Change([&](auto& s) { SetLeftAloneIn(s, a_plugin, a_on); });
	}

	void ApplyScheme(const Scheme& a_scheme)
	{
		std::scoped_lock l{ gLock };
		gS.ladder = a_scheme.ladder & 0xFFFFFF;  // colors only - stages and Reverse are the player's
		for (std::size_t i = 0; i < kRows; ++i) {
			const Color c = a_scheme.rows[i];
			if (const auto m = gS.rows[i].mode; m == RowMode::kVanilla || m == RowMode::kStrangeWards || m == RowMode::kStrangeRunes) {
				continue;  // a preset changes colors only; a row the player left to the game or another mod stays so
			}
			gS.rows[i] = c ? RowPick{ RowMode::kCustom, c & 0xFFFFFF } : RowPick{ RowMode::kDefault, gS.rows[i].color };
		}
	}

	int StopPercent(std::size_t a_rank)
	{
		std::scoped_lock l{ gLock };
		return StopPercentOf(gS.stages, gS.reversed, a_rank);
	}

	std::optional<Color> RowColor(std::size_t a_row)
	{
		if (StrangeWardsRow(a_row)) {
			return std::nullopt;
		}
		std::scoped_lock l{ gLock };
		return RowColorOf(gS, a_row);
	}

	std::optional<Color> SlotColor(std::size_t a_slot)
	{
		if (a_slot < kRows) {
			return RowColor(a_slot);
		}
		std::scoped_lock l{ gLock };
		if (a_slot < kSlots && gS.looks[a_slot - kRows].mode == LookMode::kCustom) {
			return gS.looks[a_slot - kRows].color;
		}
		return std::nullopt;
	}
}
