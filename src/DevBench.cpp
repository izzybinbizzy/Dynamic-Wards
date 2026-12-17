// Dynamic Wards - SKSE plugin
// Copyright (C) 2026 izzydoingit
// GPL-3.0-or-later; see LICENSE and the notice at the top of main.cpp.
//
// DevBench, when it is in the load order (it is optional; nothing here runs without it):
//   inspect kind=dynamicwards    every ward found, what each row wears, the colors, the lights, the settings, Strange
//                                Wards' pick (strangeWards: none, Blue, Amber, Sswaye Special or unknown) and the others test
//                                switch (others, others.swapped: the art effects it gave the game's own art).
//   dynamicwards.control         action = set (setting + value / color: one menu setting changed the way the menu does -
//                                saved, then applied on the main thread; the reply is the wards' state after it) | apply
//                                (dress every ward again) | preview (row + value = seconds: plays that row's dome on the
//                                player). The test switches (domeLights, lighting, domeKept, domeShadow, others) are never saved.
//   menu invoke name=dynamicwards the older setter (set = <setting>, value, color), kept for scripts that already use it.
//   event dynamicwards.applied   {why, found, dressed} each time the wards are dressed (loads, menus, settings).

#include "Plugin.h"

#include "DevBenchGlue.h"

#include <cmath>

namespace Plugin
{
	namespace
	{
		using DevBenchGlue::json;

		constexpr const char* kKey = "dynamicwards";

		constexpr const char* kDescriptor =
			R"json({"description":"Dynamic Wards - every ward effect found, what each row wears now (its color), how the colors were applied (palettes swapped on the graphics card, glow blocks set), the lights, the settings, the others test switch with how many art effects it swapped (others, others.swapped), Reticle Arcs' ward bar (arcBar: registered, shown, percent), and what each of its passes costs (cost: microseconds, the average of about the last 20 runs and the worst since the load). Read only.","inputSchema":{"type":"object","properties":{}},"readOnly":true})json";

		constexpr const char* kTool =
			R"json({"description":"Dynamic Wards (every ward gets its own color and dome): change its settings and drive its preview. action=set changes one menu setting the way the menu does (applied, and saved with the change unless the settings file could not be read or written - the reply's saved says whether it was, the log why not) and replies with the wards' state after it; action=apply dresses every ward again; action=preview plays the dome a row wears now on the player for value seconds (a rank row's normal dome plays as its looping worn copy where the row has one: the cast dome put on as plain art shows only its idle centre; the 360 dome loops already). Settings: ladder (color RRGGBB), stages (3-5), reversed (0/1), row:<Row> (color RRGGBB, default, vanilla, strangewards or strangerunes - those two a rank only), opacity (25-100), transparency (0-90), brightness (25-175), castingglow (25-175, the menu's Hand Brightness), domeboost (0-100, the menu's Dome color boost; 0 off), dome (0 = 360, 1 = normal), unlock (0-4), wardLight, lights, crusader, alwaysonbar (0/1; alwaysonbar: Reticle Arcs' Ward strength bar for an always-on ward too), shield:<Row> (Spellbreaker, Crusader or Reman: 0 off - that shield raises no ward, 1 normal dome, 2 360 dome), perk:<0xID~Plugin>, and the test switches never saved: domeLights (0 auto, 2 off), lighting (0 Community Shaders, 1 ENB, 2 Vanilla), domeKept (the share of a color's saturation the screen keeps on a dome, percent, that the domes are corrected for; 0 none, -1 the default), domeShadow (0/1: the dome lights cast shadows - a trial), others (0/1: every caster who is not the player wears the game's own ward art, his hand light in the game's own light color), menuPage (-1 closed, 0 Colors, 1 Colors at its end, 2 Settings, 3 Colors at its end with Factions open, 4 Colors at its end with Other mods' wards open: that menu page in a window of its own, for a picture), paletteRetry (0/1: a ward copy made while its row's palette is still the neutral one asks for an apply); look:<Look> (color = mine, vanilla, default - a faction only - or RRGGBB; Looks: Followers, Enemies, Neutral and the faction tokens of the inspect report's others.looks keys), saved; and leavealone:<Plugin> (value 1: that plugin's wards keep their own look, 0: they take their rank's color; the plugin as the inspect report's wards[].mod names it), saved. Rows are the inspect report's rows keys. Read state with inspect kind=dynamicwards.","inputSchema":{"type":"object","properties":{"action":{"type":"string","enum":["set","apply","preview"]},"setting":{"type":"string","description":"set: the setting name, e.g. opacity, ladder, row:Adept"},"value":{"type":"number","description":"set: the number; preview: seconds"},"color":{"type":"string","description":"set: RRGGBB for ladder and row:<Row>; row:<Row> also takes default, vanilla, strangewards or strangerunes"},"row":{"type":"string","description":"preview: the row, e.g. Adept"}},"required":["action"]}})json";

		constexpr const char* kSetDescriptor =
			R"json({"description":"Dynamic Wards - change one menu setting the way the menu does (applied on the main thread, and saved with the change unless the settings file could not be read or written - the reply's saved says whether it was, the log why not). The same as the dynamicwards.control tool's action=set. args: set = ladder (color = RRGGBB) | stages (3-5) | reversed (0/1) | row:<Row> (color = RRGGBB, default, vanilla, strangewards or strangerunes) | opacity (25-100) | transparency (0-90, the domes' facing fill) | brightness (25-175, the wards' glow and lights; 100 = as built) | castingglow (25-175, the menu's Hand Brightness: the casting art and its light alone) | domeboost (0-100, the menu's Dome color boost; 0 off) | dome (0 360, 1 normal) | unlock (0-4) | wardLight | lights | crusader | alwaysonbar (0/1) | shield:<Row> (Spellbreaker / Crusader / Reman: 0 off = that shield raises no ward, 1 normal dome, 2 360 dome) | perk:<0xID~Plugin> | domeLights (0 auto, 2 off; not saved) | lighting (0 Community Shaders, 1 ENB, 2 Vanilla; a test, not saved) | domeKept (percent the domes are corrected for, 0 none, -1 the default; a test, not saved) | domeShadow (0/1, the dome lights cast shadows; a test, not saved) | others (0/1, every caster who is not the player wears the game's own ward art, his hand light in the game's own light color; a test, not saved) | menuPage (-1 closed, 0 Colors, 1 Colors at its end, 2 Settings, 3 Colors at its end with Factions open, 4 Colors at its end with Other mods' wards open: that page in a window of its own; a test, not saved) | paletteRetry (0/1, a ward copy made while its row's palette is still the neutral one asks for an apply; a test, not saved) | look:<Look> (color = mine, vanilla, default - a faction only - or RRGGBB; other casters' looks: Followers, Enemies, Neutral and the faction tokens) | leavealone:<Plugin> (value 1: that plugin's wards keep their own look, 0: they take their rank's color) | preview:<Row> (value = seconds; plays the dome that row wears now on the player - a rank row's normal dome as its looping worn copy where it has one), value = number.","inputSchema":{"type":"object","properties":{"set":{"type":"string"},"value":{"type":"number"},"color":{"type":"string"}}}})json";

		// the color grading the frame is drawn with: the place's own (base) and the blend with any modifiers on top (now) -
		// a dome's color read off a picture means something only beside these
		json ImageSpaceReport()
		{
			auto* is = RE::ImageSpaceManager::GetSingleton();
			if (!is) {
				return nullptr;
			}
			const auto grading = [](const RE::ImageSpaceBaseData& a_d) {
				return json{ { "saturation", a_d.cinematic.saturation }, { "brightness", a_d.cinematic.brightness }, { "contrast", a_d.cinematic.contrast },
					{ "tint", a_d.tint.amount }, { "tintColor", { a_d.tint.color.red, a_d.tint.color.green, a_d.tint.color.blue } } };
			};
			const auto* base = is->GetCurrentBaseData();
			return { { "base", base ? grading(*base) : json(nullptr) }, { "now", grading(is->GetImageSpaceData().baseData) } };
		}

		// each pass's time (FrameCost.h): the passes that ran since the load, about the last 20 runs as the average
		json CostReport()
		{
			auto out = json::array();
			for (const auto& s : FrameCost::Slots()) {
				if (const char* name = s.name.load(std::memory_order_relaxed)) {
					out.push_back({ { "pass", name }, { "usAvg", s.usAvg.load(std::memory_order_relaxed) }, { "usMax", s.usMax.load(std::memory_order_relaxed) },
						{ "calls", s.calls.load(std::memory_order_relaxed) } });
				}
			}
			return out;
		}

		// a catch's reply: a literal, since building a refusal can itself throw (out of memory); a plain string, as raw ones are
		// descriptors (glue check)
		void Refuse(void* a_sink, DevBenchAPI::WriteFn a_write, const char* a_reply = "{\"ok\":false,\"error\":\"Dynamic Wards could not handle that\"}") noexcept
		{
			if (!a_write) {
				return;
			}
			try {
				a_write(a_sink, a_reply);
			} catch (...) {
				return;  // the writer is called once: its throw ends here
			}
		}

		void Handler(void*, const char*, void* a_sink, DevBenchAPI::WriteFn a_write) noexcept
		{
			if (!a_write) {
				return;
			}
			// DevBench listener thread: the reports only read, each under its own lock, taken one after the other. Nothing thrown
			// may leave into DevBench (Control's rule)
			try {
				// the ward table (its effects' keywords) and the image space are game data, read on the main thread; not read when it
				// does not answer within 0.5 s (a loading screen, a pause, a slow frame)
				const auto game = DevBenchGlue::OnMainThread([]() { return json{ { "wards", WardsReport() }, { "image", ImageSpaceReport() }, { "casters", HandCastersNow() } }; },
					std::chrono::milliseconds(500));
				const bool refused = game && DevBenchGlue::Refused(*game);
				const bool read = game && !refused;
				auto       report = read    ? (*game)["wards"] :
				                    refused ? json{ { "wards", "not read: the main thread refused the task" }, { "refusal", *game } } :
				                              json{ { "wards", "not read: the main thread did not answer within 0.5 s (a loading screen, a pause or a slow frame)" } };
				report["domeLights"] = DomeLightsReport();
				// each lit hand's caster light read on the main thread, merged into its handLightsEach row (left out when not read)
				if (read && (*game).contains("casters")) {
					const auto& casters = (*game)["casters"];
					for (auto& row : report["domeLights"]["handLightsEach"]) {
						const auto key = row.value("actor", std::string()) + "/" + row.value("hand", std::string());
						if (casters.contains(key)) {
							row.update(casters[key]);
						}
					}
				}
				report["lighting"] = LightingReport();
				report["colors"] = ColorsReport();
				report["imageSpace"] = read ? (*game)["image"] : json(nullptr);
				report["others"] = OthersReport();
				report["arcBar"] = ArcBarReport();
				report["cost"] = CostReport();
				DevBenchGlue::Reply(a_sink, a_write, report);
			} catch (...) {
				Refuse(a_sink, a_write, "{\"ok\":false,\"error\":\"Dynamic Wards could not make its report\"}");
			}
		}

		// the plain number / on-off settings, each set the way the menu sets it; a test switch is never saved
		struct PlainSetting
		{
			std::string_view name;
			bool             saved = true;
			void (*set)(int) = nullptr;
		};
		constexpr std::array kPlain{
			PlainSetting{ "wardLight", true, [](int a_v) { SetWardLightOn(a_v != 0); } },
			PlainSetting{ "lights", true, [](int a_v) { SetColoredLightsOn(a_v != 0); } },
			PlainSetting{ "opacity", true, SetOpacity },
			PlainSetting{ "transparency", true, SetTransparency },
			PlainSetting{ "brightness", true, SetBrightness },
			PlainSetting{ "castingglow", true, SetCastingGlow },
			PlainSetting{ "domeboost", true, SetDomeBoost },
			PlainSetting{ "stages", true, SetLadderStages },
			PlainSetting{ "reversed", true, [](int a_v) { SetLadderReversed(a_v != 0); } },
			PlainSetting{ "dome", true, [](int a_v) { SetDome360(a_v == 0); } },
			PlainSetting{ "unlock", true, [](int a_v) { SetUnlockRule(static_cast<Unlock>(std::clamp(a_v, 0, 4))); } },
			PlainSetting{ "crusader", true, [](int a_v) { SetCrusaderOn(a_v != 0); } },
			PlainSetting{ "alwaysonbar", true, [](int a_v) { SetAlwaysOnBar(a_v != 0); } },
			PlainSetting{ "lighting", false, [](int a_v) { SetLightingPick(static_cast<Lighting>(std::clamp(a_v, 0, 2))); } },
			PlainSetting{ "domeLights", false, [](int a_v) { SetDomeMode(a_v == 2 ? DomeMode::kOff : DomeMode::kAuto); } },
			PlainSetting{ "domeKept", false, SetDomeKeptTest },
			PlainSetting{ "domeShadow", false, [](int a_v) { SetDomeShadowTest(a_v != 0); } },
			PlainSetting{ "others", false, [](int a_v) { SetOthersTest(std::clamp(a_v, 0, 1)); } },
			PlainSetting{ "menuPage", false, [](int a_v) { ShowTestPage(std::clamp(a_v, -1, 4)); } },
			PlainSetting{ "paletteRetry", false, [](int a_v) { SetPaletteRetryTest(a_v != 0); } },
		};

		json SettingNames()
		{
			json names = json::array({ "ladder", "row:<Row>", "shield:<Row>", "perk:<0xID~Plugin>", "look:<Look>", "leavealone:<Plugin>" });
			for (const auto& s : kPlain) {
				names.push_back(std::string(s.name));
			}
			return names;
		}

		json RowNames()
		{
			json rows = json::array();
			for (std::size_t i = 0; i < kRows; ++i) {
				rows.push_back(kTokens[i]);
			}
			return rows;
		}

		std::optional<std::size_t> RowIndex(std::string_view a_token)
		{
			const auto row = RowOfToken(a_token);  // WardMath.h, the ini reader's lookup: any case
			return row < kRows ? std::optional<std::size_t>(row) : std::nullopt;
		}

		// the part of the ward report a setting can move, read after the change was applied
		json StateNow()
		{
			const auto r = WardsReport();
			json       out = json::object();
			for (const char* k : { "found", "dressed", "lastApply", "ladder", "dome360", "unlocked360", "unlockRule", "unlockPerk", "wardLight",
					 "coloredLights", "crusader", "alwaysOnBar", "shieldWards", "rows" }) {
				if (r.contains(k)) {
					out[k] = r[k];
				}
			}
			return out;
		}

		// a perk key goes into DynamicWards.ini as written: a control character would add lines, a leading ';' or '#' would
		// read back as a comment, an '=' would split the key where the reader splits key from value
		bool IniSafe(std::string_view a_text)
		{
			return !a_text.empty() && a_text.front() != ';' && a_text.front() != '#' && !a_text.contains('=') &&
			       std::ranges::none_of(a_text, [](char a_c) { return static_cast<unsigned char>(a_c) < 0x20; });
		}

		// a value that was sent but is not a finite number is refused, never read as the default
		bool BadValue(const json& a_args)
		{
			return a_args.is_object() && a_args.contains("value") && !DevBenchGlue::Number(a_args, "value");
		}

		// one setting, exactly as the menu changes it; nullopt = unknown or a bad value. a_saved tells the caller whether
		// it is a saved setting (the test switches are not)
		std::optional<std::string> SetOne(const std::string& a_key, double a_number, const std::string& a_color, bool& a_saved)
		{
			if (!std::isfinite(a_number)) {
				return std::nullopt;  // NaN or infinity: no int it could become
			}
			const int value = static_cast<int>(std::clamp(a_number, -1.0e6, 1.0e6));
			a_saved = true;
			if (const auto plain = std::ranges::find(kPlain, std::string_view(a_key), &PlainSetting::name); plain != kPlain.end()) {
				plain->set(value);
				a_saved = plain->saved;
			} else if (a_key == "ladder") {
				const auto c = ParseColor(a_color);
				if (!c) {
					return std::nullopt;
				}
				SetLadderColor(*c);
			} else if (a_key.starts_with("shield:")) {
				const auto row = RowIndex(std::string_view(a_key).substr(7));
				if (!row || std::ranges::find(kShieldRows, *row) == kShieldRows.end()) {
					return std::nullopt;
				}
				SetShieldDome(*row, static_cast<ShieldDome>(std::clamp(value, 0, 2)));  // one shield's pick: 0 off, 1 normal dome, 2 360 dome
			} else if (a_key.starts_with("perk:")) {
				if (!IniSafe(std::string_view(a_key).substr(5))) {
					return std::nullopt;
				}
				SetUnlockPerk(a_key.substr(5));
			} else if (a_key.starts_with("look:")) {
				const auto look = LookOfToken(std::string_view(a_key).substr(5));
				const auto pick = look < kLooks ? ParseLook(a_color, look, LookOf(look).color) : std::nullopt;
				if (!pick) {
					return std::nullopt;
				}
				SetLook(look, *pick);
			} else if (a_key.starts_with("leavealone:")) {
				const auto plugin = std::string_view(a_key).substr(11);
				if (!IniSafe(plugin) || BaseGameFile(plugin)) {
					return std::nullopt;
				}
				SetLeftAlone(plugin, value != 0);  // 1: that plugin's wards keep their own look
			} else if (a_key.starts_with("row:")) {
				const auto row = RowIndex(std::string_view(a_key).substr(4));
				const auto want = Lower(a_color);
				if (!row) {
					return std::nullopt;
				}
				if (want == "vanilla") {
					SetRow(*row, RowMode::kVanilla, RowCustom(*row));
				} else if (want == "default") {
					SetRow(*row, RowMode::kDefault, RowCustom(*row));
				} else if (want == "strangewards" || want == "strangerunes") {
					if (*row >= kRanks) {
						return std::nullopt;  // the two looks of the rank wards
					}
					SetRow(*row, want == "strangewards" ? RowMode::kStrangeWards : RowMode::kStrangeRunes, RowCustom(*row));
				} else if (const auto c = ParseColor(want)) {
					SetRow(*row, RowMode::kCustom, *c);
				} else {
					return std::nullopt;
				}
			} else {
				return std::nullopt;
			}
			return a_key;
		}

		// no apply runs before the data load has found the wards, or in a session whose first apply failed
		json NotApplied() { return DevBenchGlue::Refusal("not applied: the wards are not found yet, or the first apply of this session failed (the log says which)"); }

		// the re-dress on the game's main thread; the callers save before it, so one that reads DynamicWards.ini next reads the new value
		json ApplyAndRead()
		{
			auto now = DevBenchGlue::OnMainThread([]() { return ApplyAll("devbench") ? StateNow() : NotApplied(); });
			if (!now) {
				return DevBenchGlue::NotRunYet();
			}
			if (DevBenchGlue::Refused(*now)) {
				return *now;  // nothing was queued, or the apply was refused: the setting is stored (and saved, when asked) but not applied
			}
			return json{ { "ok", true }, { "now", *now } };
		}

		json PreviewNow(const std::string& a_row, double a_seconds)
		{
			const auto row = RowIndex(a_row);
			if (!row) {
				return DevBenchGlue::Refusal("unknown row '" + a_row + "'", RowNames());
			}
			if (!std::isfinite(a_seconds)) {
				return DevBenchGlue::Refusal("the preview's seconds must be a number");
			}
			a_seconds = std::clamp(a_seconds, 0.1, 60.0);  // -1 would keep the dome on her for good
			if (!Later("devbench preview", [i = *row, a_seconds]() { PreviewRow(i, static_cast<float>(a_seconds)); })) {
				return DevBenchGlue::Refusal("the preview could not be queued on the main thread");
			}
			return json{ { "ok", true }, { "preview", a_row }, { "seconds", a_seconds } };
		}

		json Act(const json& a_args)
		{
			const auto action = DevBenchGlue::Text(a_args, "action");
			if (action == "apply") {
				return ApplyAndRead();
			}
			if (BadValue(a_args)) {
				return DevBenchGlue::Refusal("value must be a finite number");
			}
			if (action == "preview") {
				return PreviewNow(DevBenchGlue::Text(a_args, "row"), DevBenchGlue::Number(a_args, "value").value_or(10.0));
			}
			if (action == "set") {
				const auto key = DevBenchGlue::Text(a_args, "setting");
				bool       saved = true;
				if (!SetOne(key, DevBenchGlue::Number(a_args, "value").value_or(0.0), DevBenchGlue::Text(a_args, "color"), saved)) {
					return DevBenchGlue::Refusal("unknown setting or bad value for '" + key + "' (ladder and row:<Row> need color)", SettingNames());
				}
				saved = saved && SaveSettings();  // what the file holds, not what was asked
				auto out = ApplyAndRead();
				out["setting"] = key;
				out["saved"] = saved;
				return out;
			}
			return DevBenchGlue::Refusal("unknown action '" + action + "'", json::array({ "set", "apply", "preview" }));
		}

		void Control(void*, const char* a_args, void* a_sink, DevBenchAPI::WriteFn a_write) noexcept
		{
			try {
				DevBenchGlue::Reply(a_sink, a_write, Act(DevBenchGlue::Args(a_args)));
			} catch (...) {
				Refuse(a_sink, a_write);
			}
		}

		// the older `menu invoke name=dynamicwards set=<setting>` route, unchanged in what it accepts
		void SetHandler(void*, const char* a_args, void* a_sink, DevBenchAPI::WriteFn a_write) noexcept
		{
			try {
				const auto args = DevBenchGlue::Args(a_args);
				const auto key = DevBenchGlue::Text(args, "set");
				if (BadValue(args)) {
					DevBenchGlue::Reply(a_sink, a_write, DevBenchGlue::Refusal("value must be a finite number"));
					return;
				}
				const auto number = DevBenchGlue::Number(args, "value").value_or(0.0);
				if (key.starts_with("preview:")) {
					DevBenchGlue::Reply(a_sink, a_write, PreviewNow(key.substr(8), number));
					return;
				}
				bool saved = true;
				if (!SetOne(key, number, DevBenchGlue::Text(args, "color"), saved)) {
					DevBenchGlue::Reply(a_sink, a_write, DevBenchGlue::Refusal("unknown setting", SettingNames()));
					return;
				}
				saved = saved && SaveSettings();  // before the reply
				if (!gWardsFound.load(std::memory_order_acquire)) {
					auto refused = NotApplied();
					refused["saved"] = saved;
					DevBenchGlue::Reply(a_sink, a_write, refused);
					return;
				}
				if (!Later("devbench setter", []() { ApplyAll("devbench"); })) {
					auto refused = DevBenchGlue::NotQueued();
					refused["saved"] = saved;  // the value is stored (and saved) - only its re-apply could not be queued
					DevBenchGlue::Reply(a_sink, a_write, refused);
					return;
				}
				DevBenchGlue::Reply(a_sink, a_write, json{ { "ok", true }, { "queued", true }, { "saved", saved } });
			} catch (...) {
				Refuse(a_sink, a_write);
			}
		}
	}

	void WardsApplied(const char* a_why, std::size_t a_found, std::size_t a_dressed)
	{
		// the event's text is built here, before Emit's own guard
		Guarded("devbench event", [&]() {
			DevBenchGlue::Emit("dynamicwards.applied", [&] { return json{ { "why", a_why ? a_why : "" }, { "found", a_found }, { "dressed", a_dressed } }; });
		});
	}

	void OfferToDevBench()
	{
		auto* devbench = DevBenchGlue::Interface();
		if (!devbench) {
			SKSE::log::info("[DEVBENCH] DevBench is not in this load order - the report stays in the log");
			return;
		}

		const auto build = devbench->GetBuildNumber();
		if (build < DevBenchGlue::kNeedsBuild) {
			SKSE::log::warn("[DEVBENCH] DevBench build {} is older than {} and cannot take an inspect extension", build, DevBenchGlue::kNeedsBuild);
			return;
		}

		const bool fresh = devbench->RegisterToolExtension("inspect", kKey, kDescriptor, Handler, nullptr);
		devbench->RegisterTool("dynamicwards.control", kTool, Control, nullptr);
		devbench->RegisterMenuHandler(kKey, kSetDescriptor, SetHandler, nullptr);
		SKSE::log::info("[DEVBENCH] offered to DevBench build {}: inspect kind={} ({}), the tool dynamicwards.control, menu invoke name={}",
			build, kKey, fresh ? "a new entry" : "replacing one already registered", kKey);
	}
}
