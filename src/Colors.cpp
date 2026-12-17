// Dynamic Wards - SKSE plugin
// Copyright (C) 2026 izzydoingit
// GPL-3.0-or-later; see LICENSE and the notice at the top of main.cpp.
//
// 3.0: ONE neutral set of meshes per row, and the color made here, in memory.
//
// A ward keeps its look in five places, and each is reached once per color change, never per frame:
//   1. its PALETTES (the greyscale-to-palette blocks). Each row's meshes name palette files of their own, so the texture
//      object behind a palette is that row's alone: its pixels are rebuilt from the neutral source in the ward's color (the
//      same curve the 2.x build baked - wardgen.pal_retint) and swapped in on the graphics card. Every live ward of the row
//      changes at once.
//   2. the GLOW of its other blocks (their emissive), on each COPY of a ward's model: its materials as the game makes it (CloneHook
//      below) and every copy on screen when the look changes; its colour and glow KEYS are the cached model's, shared by every copy
//      (the copies' interpolators share the model's key data), so they are painted on the main thread only, at each look change and
//      for a model the game loaded again (PaintKeys, WatchReload). A block whose emissive is a
//      color takes the ward's hue at its own brightness (wardgen.retint); a palette block's emissive is a coordinate into its
//      palette and keeps its number. The ENB light sprite takes the ward's color at full saturation. The cached MODEL the game
//      copies from (BSModelDB) has its MATERIALS painted once, at the first apply before anything copies it, and never again: a
//      loader thread copying it while its materials were replaced could read one being freed (its keys are float writes in place).
//   3. its OPACITY: every block's alpha, by the menu's slider (the lights dim with it, Lighting.cpp / DomeLights.cpp); a
//      palette block that reads no alpha from its emissive is dimmed through its glow strength instead (Block::alphaDead).
//   4. its BRIGHTNESS: every block's glow strength (emissive multiple), by Ward brightness (the ward in the hands: Hand
//      Brightness) - the lights follow it.
//   5. its TRANSPARENCY (domes only): a dome's FILL - a falloff block more opaque facing you than at its rim (the 360 dome's
//      cloud layer, 90% facing you) - loses that much of its facing opacity; the rim and the glow stay (tested on ENB,
//      Vanilla and Community Shaders).
// A colour controller writes its block's emissive from the keys of the model's sequences every frame (clearing kActive
// does not stop the sequence that drives it). A controller a sequence names never comes off the cached model: a copy's
// sequence then keeps the model's own controller and blend interpolator (NiControllerSequence::ProcessClone keeps a pointer
// it could not map), so every copy shares one, and two graph threads growing it at once crash the game. On a palette block
// that emissive is a row coordinate, so its keys are all written as the block's own coordinate once; a controller no
// sequence names comes off. On a plain block the keys ARE the fade in and the fade out - the 360 dome's three outer layers
// fade only by their color - so each key is written as the row's hue at that key's own brightness.

#include "Plugin.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace Plugin
{
	namespace
	{
		// (the palette recolor itself - wardgen.pal_retint's curve, the file checks - is game-free, in WardMath.h, and tested)
		constexpr const char* kPaletteDir = "Data/SKSE/Plugins/Dynamic Wards/Palettes/";
		// the ward in the hand, the normal dome, and every dome on the Vanilla pick: every texel tinted fully toward the ward's
		// color, so no white-hot core reads washed out beside the casting art (his calls; the 360 sphere keeps its white core)
		constexpr float kCore = 1.0f;

		struct Source
		{
			PaletteImage image;  // mip 0 only
			bool         ok = false;
			bool         failed = false;  // read once and refused: not read again
		};

		struct Palette
		{
			std::string                        path;  // as the material names it
			std::string                        stem;
			RE::NiPointer<RE::NiSourceTexture> tex;
			Color                              applied = 0xFFFFFFFF;
			float                              kept = -1.0f;        // the screen correction it was made with (DomeKept)
			int                                lighting = -1;       // the lighting it was made for: Swap's core follows it
			bool                               hand = false;        // named by the hand art (wardinhandfx): tinted to its core
			bool                               normalDome = false;  // named by the normal dome (wardbodyfx, not 360): tinted to its core
		};

		struct Block
		{
			RE::NiPointer<RE::BSEffectShaderProperty> prop;
			RE::NiColorA                              base;  // as the neutral mesh has it
			bool                                      palette = false;
			bool                                      sprite = false;
			bool                                      fill = false;        // a dome's fill: thinned by the transparency slider
			bool                                      startFaces = false;  // the start angle is the one facing you
			float                                     facing = 0.0f;       // the fill's own opacity facing you
			float                                     scale = 1.0f;        // the block's own glow strength (emissive multiple)
			float                                     bright = 0.0f;       // its loaded emissive's brightest channel: a plain block's glow keeps it
			float                                     loadStart = 1.0f;    // the falloff opacities as loaded: a repaint starts from them,
			float                                     loadStop = 1.0f;     // never from the last repaint's
			// a palette block whose emissive alpha is 0: the shader takes its alpha from the palette and the texture, never from
			// the emissive, so the opacity slider cannot reach it through alpha (the normal dome's vapour layers and flare - his
			// report 2026-10-05, "the actual flares and second layer both are the same throughout the entire spectrum").
			// Blended additively (every ward block is SrcAlpha + One), its glow strength scaled is the same thing as its alpha.
			bool alphaDead = false;
			bool additive = false;
			// the normal dome's vapour layer 1 (palette row 0.39, both greyscale bits): on Community Shaders a gold or orange ward
			// wears the baked plain-glow copy instead (kGoldVapour) - Community Shaders shades that block's spikes cream on those hues
			bool                               vapourOne = false;
			bool                               paletteAlpha = false;
			RE::NiPointer<RE::NiSourceTexture> source{};
			RE::BSFixedString                  sourcePath{};
			// a plain block's colour tracks: their place in the controller manager (a clone keeps the places) and each key's own
			// brightness as the neutral model has it
			struct Track
			{
				std::uint16_t      seq = 0;  // NiTArray's own index type
				std::uint32_t      item = 0;
				std::vector<float> grey;
				// a glow track's Bezier keys: each key's two slopes as the neutral model has them (empty for other key types)
				std::vector<std::array<float, 2>> slopes{};
				// a colour track's smooth keys: each key's slopes and curve terms as the neutral model has them (WardMath.h CurveOf; empty
				// for other key types)
				std::vector<std::array<float, 4>> curve{};
			};
			std::vector<Track> tracks{};
			float              full = 0.0f;  // the brightest key of its tracks
			// vapour layer 1's colour tracks: the loaded coordinate, or the gold copy's hue while it wears that (TintTracks)
			std::vector<Track> vapourTracks{};
			// its glow strength tracks (Emissive Multiple): each key as the neutral model has it
			std::vector<Track> glowTracks{};
			// a palette block's colour tracks, pinned to its row coordinate (their grey list holds one entry per key: the count read):
			// pinned again on a model the game loaded again (PinTracks)
			std::vector<Track> pinnedTracks{};
		};

		struct Master
		{
			std::string               model;
			RE::NiPointer<RE::NiNode> root;
			std::vector<Block>        blocks;
			std::size_t               controllersOff = 0;
			std::size_t               tracks = 0;
			std::size_t               pinned = 0;      // a palette block's colour tracks written as its own coordinate
			std::size_t               untinted = 0;    // a named colour track whose keys could not be read: left as the mesh has it
			std::size_t               curved = 0;      // colour tracks that curve between their keys (the 360 dome's rise and fall)
			std::size_t               glow = 0;        // glow strength tracks written per look (the raise's flare among them)
			std::size_t               glowUnread = 0;  // a glow strength track whose keys could not be read: left as the mesh has it
			bool                      hand = false;    // the casting art (wardinhandfx): the casting glow slider, never opacity or ward brightness
			// the key array its copies share (its first track's), recorded on the main thread at each key paint (gLock): a copy's
			// interpolators share the cached model's key data, so a new copy whose keys are elsewhere comes from a model the game
			// loaded again (WatchReload)
			const void* keysAt = nullptr;
			// a copy of the model the game loaded again: its tracks share that model's keys, so they are painted through it, beside
			// the first model's (whose older copies may still show); held until the next reload
			RE::NiPointer<RE::NiAVObject> keyHolder{};
			std::vector<const void*>      queuedKeys{};  // the key arrays of reloaded models whose main-thread paint waits (gLock)
		};

		// the settings one look of a row was made from
		struct Setting
		{
			Color c = 0xFFFFFFFF;
			int   opacity = -1, transparency = -1, brightness = -1, castingGlow = -1;
			float kept = -1.0f;
			int   lighting = -1;  // the lighting it was made for: the palettes' core and the gold vapour follow it
			bool  operator==(const Setting&) const = default;
		};

		struct Row
		{
			std::vector<std::string> models;
			std::vector<Master>      masters;
			std::vector<Palette>     palettes;
			bool                     loaded = false;
			Setting                  applied{};  // the look the last apply (not a color drag) settled on
			Setting                  live{};     // the look its copies wear: the applied one, or a color drag's
			// a reloaded model's paint could not be queued (WatchReload): the next apply paints its live copies' keys even with the look
			// unchanged (gLock)
			bool keysOwed = false;
		};

		struct Grave
		{
			REX::W32::ID3D11Resource*             tex{ nullptr };
			REX::W32::ID3D11ShaderResourceView*   srv{ nullptr };
			std::chrono::steady_clock::time_point at;
		};

		std::mutex                                            gLock;
		std::array<Row, kSlots>                               gRows;
		std::map<std::string, Source>                         gSources;
		std::vector<Grave>                                    gGrave;
		std::map<const RE::BSGraphics::Texture*, std::string> gTextureOf;  // the palette path that reached each texture first
		std::size_t                                           gSwaps = 0, gSwapFails = 0, gEdits = 0, gMissing = 0, gLiveDomes = 0, gNewCopies = 0;
		std::string                                           gLastProblem = "none";

		// each art object of ours and the slot and model it shows: written at data load (RegisterRowArt), read-only once gReady
		struct ArtOf
		{
			std::size_t slot{ kSlots };
			std::string model{};
		};
		std::unordered_map<const RE::BGSArtObject*, ArtOf> gArtOf;
		std::atomic_bool                                   gReady{ false };  // the first apply is done: the cached models are never painted again
		// a copy of one of our models and the look it wears (gLock). Its reference is taken by hand, so its address is never reused while
		// it is listed and no static destructor releases it at exit, after the engine is gone; ReleaseOld gives it back once nothing else
		// holds it and kCopyHeld has passed - the game takes its own reference only after the copy is made
		struct Copy
		{
			RE::NiAVObject*                       root{ nullptr };
			Setting                               with{};
			const ArtOf*                          art{ nullptr };
			std::chrono::steady_clock::time_point at{};
			std::size_t                           shared{ 0 };  // SharedTracks when noted: counted while only the copying thread holds it
		};
		constexpr auto    kCopyHeld = std::chrono::seconds(30);
		std::vector<Copy> gCopies;
		std::size_t       gCopiesLogged = 0;  // gNewCopies at the last apply's log line
		// every copy noted since the load, and the shared tracks they carried: the live sum drops to 0 once the copies age out
		std::size_t gCopiesNoted = 0, gSharedSeen = 0, gSharedMost = 0;
		// vapour layer 1's palette lookup baked into a plain texture (value in rgb, the palette's alpha in alpha), shipped with
		// every install; worn only on Community Shaders and only by a gold or orange ward (GoldVapour)
		constexpr const char*              kGoldVapour = "textures\\effects\\VaporTDWrdG.dds";
		RE::NiPointer<RE::NiSourceTexture> gGoldVapour;
		bool                               gGoldVapourTried = false;
		std::size_t                        gGoldVapourBlocks = 0;

		// the share of a color's saturation the domes are corrected for (WardMath.h TrueOnScreen); 0 = no correction: the menu's
		// Dome color boost, or the devbench test switch domeKept (percent, -1 = the boost), never saved
		std::atomic<int> gKeptTest{ -1 };

		float DomeKept()
		{
			const int test = gKeptTest.load();
			return test >= 0 ? test / 100.0f : KeptForBoost(DomeBoost());
		}

		// a gold or orange ward on Community Shaders (WardMath.h GoldHue): ENB and Vanilla show the palette layer in its true
		// color (measured 2026-10-06)
		bool GoldVapour(Color a_c)
		{
			return LightingPick() == Lighting::kShaders && GoldHue(a_c);
		}

		// main thread, gLock not held: a texture load may wait on the loader threads, and one of those may be waiting for gLock to paint a
		// copy. Once, at the first apply in which a ward wears such a color
		void LoadGoldVapour(const std::array<std::optional<Color>, kSlots>& a_colors)
		{
			{
				std::scoped_lock l{ gLock };
				if (gGoldVapourTried || std::ranges::none_of(a_colors, [](const std::optional<Color>& a_c) { return a_c && GoldVapour(*a_c); })) {
					return;
				}
			}
			RE::NiPointer<RE::NiTexture> t;
			RE::BSShaderManager::GetTexture(kGoldVapour, true, t, false);
			std::scoped_lock l{ gLock };
			gGoldVapourTried = true;
			gGoldVapour.reset(t ? netimmerse_cast<RE::NiSourceTexture*>(t.get()) : nullptr);
			if (!gGoldVapour) {
				gLastProblem = std::format("{} is missing - gold and orange domes keep the palette layer", kGoldVapour);
			}
		}

		Source& LoadSource(const std::string& a_stem)
		{
			auto& s = gSources[Lower(a_stem)];
			if (s.ok || s.failed) {
				return s;
			}
			std::ifstream             in(std::string(kPaletteDir) + a_stem + ".dds", std::ios::binary);
			std::vector<std::uint8_t> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			std::string               why;
			if (auto image = PaletteFromDds(raw, why)) {
				s.image = std::move(*image);
				s.ok = true;
			} else {
				s.failed = true;
				gLastProblem = std::format("palette source {}: {}", a_stem, why);
			}
			return s;
		}

		// the palette's texture on the graphics card, swapped for one in the ward's color (old objects released later)
		bool Swap(Palette& a_p, const Source& a_s, Color a_c)
		{
			auto* rt = a_p.tex ? a_p.tex->rendererTexture : nullptr;
			auto* dev = RE::BSGraphics::Renderer::GetDevice();
			if (!rt || !dev) {
				gLastProblem = std::format("{}: {}", a_p.path, rt ? "no graphics device" : "the texture is not loaded yet");
				return false;
			}
			// the mip chain, box-filtered down to 1x1
			const float                            core = a_p.hand || a_p.normalDome || LightingPick() == Lighting::kVanilla ? kCore : 0.0f;
			std::vector<std::vector<std::uint8_t>> mips{ Retint(a_s.image, a_c, core) };
			std::vector<std::pair<int, int>>       sizes{ { a_s.image.w, a_s.image.h } };
			while (sizes.back().first > 1 || sizes.back().second > 1) {
				const auto [pw, ph] = sizes.back();
				mips.push_back(NextMip(mips.back(), pw, ph));
				sizes.emplace_back((std::max)(1, pw / 2), (std::max)(1, ph / 2));
			}
			std::vector<REX::W32::D3D11_SUBRESOURCE_DATA> init(mips.size());
			for (std::size_t i = 0; i < mips.size(); ++i) {
				init[i].sysMem = mips[i].data();
				init[i].sysMemPitch = static_cast<std::uint32_t>(sizes[i].first) * 4;
				init[i].sysMemSlicePitch = 0;
			}
			const REX::W32::D3D11_TEXTURE2D_DESC d{ .width = static_cast<std::uint32_t>(a_s.image.w),
				.height = static_cast<std::uint32_t>(a_s.image.h),
				.mipLevels = static_cast<std::uint32_t>(mips.size()),
				.arraySize = 1,
				.format = REX::W32::DXGI_FORMAT_B8G8R8A8_UNORM,
				.sampleDesc = { .count = 1, .quality = 0 },
				.usage = REX::W32::D3D11_USAGE_IMMUTABLE,
				.bindFlags = REX::W32::D3D11_BIND_SHADER_RESOURCE,
				.cpuAccessFlags = 0,
				.miscFlags = 0 };
			// room for the old palette's grave entry first: once the new texture and view exist, nothing can throw before they are in.
			// Grown by doubling, so a colour drag that retires many palettes moves the list a few times, not once per palette
			if (gGrave.size() == gGrave.capacity()) {
				gGrave.reserve((std::max)(std::size_t{ 8 }, gGrave.capacity() * 2));
			}
			REX::W32::ID3D11Texture2D* tex = nullptr;
			if (dev->CreateTexture2D(&d, init.data(), &tex) < 0 || !tex) {
				gLastProblem = std::format("{}: the graphics card refused the texture", a_p.path);
				return false;
			}
			REX::W32::ID3D11ShaderResourceView* srv = nullptr;
			if (dev->CreateShaderResourceView(tex, nullptr, &srv) < 0 || !srv) {
				tex->Release();
				gLastProblem = std::format("{}: the graphics card refused the view", a_p.path);
				return false;
			}
			gGrave.push_back({ rt->texture, rt->resourceView, std::chrono::steady_clock::now() });
			rt->texture = tex;
			rt->resourceView = srv;
			rt->mips = static_cast<std::uint8_t>(mips.size());
			return true;
		}

		// the textures replaced a few seconds ago: nothing draws with them any more
		void Bury()
		{
			const auto now = std::chrono::steady_clock::now();
			std::erase_if(gGrave, [&](const Grave& a_g) {
				if (now - a_g.at < std::chrono::seconds(5)) {
					return false;
				}
				if (a_g.srv) {
					a_g.srv->Release();
				}
				if (a_g.tex) {
					a_g.tex->Release();
				}
				return true;
			});
		}

		bool IsColour(const RE::NiTimeController* a_c)
		{
			const auto* rtti = a_c ? a_c->GetRTTI() : nullptr;
			return rtti && rtti->name && std::string_view(rtti->name).find("ColorController") != std::string_view::npos;
		}

		std::size_t RemoveColour(RE::BSEffectShaderProperty* a_prop, const std::vector<RE::NiTimeController*>& a_keep = {})
		{
			std::vector<RE::NiTimeController*> colour;
			for (auto* c = a_prop->GetControllers(); c; c = c->GetNext()) {
				if (IsColour(c) && std::ranges::find(a_keep, c) == a_keep.end()) {
					colour.push_back(c);
				}
			}
			for (auto* c : colour) {
				c->IncRefCount();  // a manager below the root, which NamedColour does not read, may still name it
				a_prop->RemoveController(c);
			}
			return colour.size();
		}

		RE::NiControllerManager* ManagerOf(RE::NiAVObject* a_root)
		{
			for (auto* c = a_root ? a_root->GetControllers() : nullptr; c; c = c->GetNext()) {
				if (auto* m = netimmerse_cast<RE::NiControllerManager*>(c)) {
					return m;
				}
			}
			return nullptr;
		}

		// every colour controller a sequence of the model names: these stay on their blocks, so each copy clones its own
		std::vector<RE::NiTimeController*> NamedColour(RE::NiAVObject* a_root)
		{
			std::vector<RE::NiTimeController*> out;
			auto*                              mgr = ManagerOf(a_root);
			for (std::uint16_t s = 0; mgr && s < mgr->sequenceArray.capacity(); ++s) {
				auto* seq = mgr->sequenceArray[s].get();
				for (std::uint32_t i = 0; seq && i < seq->arraySize; ++i) {
					if (auto* c = seq->interpArray[i].interpCtlr.get(); c && IsColour(c) && std::ranges::find(out, c) == out.end()) {
						out.push_back(c);
					}
				}
			}
			return out;
		}

		// a copy's colour tracks whose controller drives a block outside the copy (the model's own): the shared state the
		// crash came from, 0 on every copy when each clones its own (devbench's colors report). Walks the copy: only where
		// nothing else holds it yet (NoteCopy from the copy hook)
		std::size_t SharedTracks(RE::NiAVObject* a_root)
		{
			std::vector<const RE::NiObjectNET*> own;
			EachEffectBlock(a_root, [&](RE::BSGeometry*, RE::BSEffectShaderProperty* a_prop, RE::BSEffectShaderMaterial*) { own.push_back(a_prop); });
			std::size_t n = 0;
			auto*       mgr = ManagerOf(a_root);
			for (std::uint16_t s = 0; mgr && s < mgr->sequenceArray.capacity(); ++s) {
				auto* seq = mgr->sequenceArray[s].get();
				for (std::uint32_t i = 0; seq && i < seq->arraySize; ++i) {
					const auto* c = seq->interpArray[i].interpCtlr.get();
					n += c && IsColour(c) && std::ranges::find(own, c->target) == own.end() ? 1 : 0;
				}
			}
			return n;
		}

		RE::NiKeyBasedInterpolator* ColourKeys(RE::NiInterpolator* a_interp)
		{
			auto* k = netimmerse_cast<RE::NiKeyBasedInterpolator*>(a_interp);
			if (!k || k->GetKeyChannelCount() != 1 || k->GetKeyContent(0) != RE::NiKeyBasedInterpolator::KeyContent::kPos || !k->GetKeyArray(0) ||
				k->GetKeyStride(0) < sizeof(float) + sizeof(RE::NiPoint3)) {
				return nullptr;
			}
			return k;
		}

		// a key is its time, then its value
		RE::NiPoint3& KeyValue(RE::NiKeyBasedInterpolator* a_keys, std::uint32_t a_index)
		{
			auto* at = static_cast<std::byte*>(a_keys->GetKeyArray(0)) + static_cast<std::size_t>(a_index) * a_keys->GetKeyStride(0) + sizeof(float);
			return *reinterpret_cast<RE::NiPoint3*>(at);
		}

		// a smooth colour key whole; nullptr for another key type
		using ColourKey = SmoothKey<RE::NiPoint3>;
		static_assert(sizeof(ColourKey) == 0x40);
		ColourKey* SmoothOf(RE::NiKeyBasedInterpolator* a_keys, std::uint32_t a_index)
		{
			if (a_keys->GetKeyType(0) != RE::NiKeyBasedInterpolator::KeyType::kBez || a_keys->GetKeyStride(0) != sizeof(ColourKey)) {
				return nullptr;
			}
			return reinterpret_cast<ColourKey*>(static_cast<std::byte*>(a_keys->GetKeyArray(0)) + static_cast<std::size_t>(a_index) * sizeof(ColourKey));
		}

		// keys that all hold one value: nothing between them either
		void FlattenKeys(RE::NiKeyBasedInterpolator* a_keys)
		{
			for (std::uint32_t n = 0; n < a_keys->GetKeyCount(0); ++n) {
				if (auto* smooth = SmoothOf(a_keys, n)) {
					TintCurve(*smooth, {}, RE::NiPoint3{}, 0.0f, 0.0f);
				}
			}
		}

		RE::NiKeyBasedInterpolator* FloatKeys(RE::NiInterpolator* a_interp)
		{
			auto* k = netimmerse_cast<RE::NiKeyBasedInterpolator*>(a_interp);
			if (!k || k->GetKeyChannelCount() != 1 || k->GetKeyContent(0) != RE::NiKeyBasedInterpolator::KeyContent::kFloat || !k->GetKeyArray(0) ||
				k->GetKeyStride(0) < 2 * sizeof(float)) {
				return nullptr;
			}
			return k;
		}

		float& FloatValue(RE::NiKeyBasedInterpolator* a_keys, std::uint32_t a_index)
		{
			auto* at = static_cast<std::byte*>(a_keys->GetKeyArray(0)) + static_cast<std::size_t>(a_index) * a_keys->GetKeyStride(0) + sizeof(float);
			return *reinterpret_cast<float*>(at);
		}

		// a Bezier float key's two slopes, after its time and its value
		float* SlopesOf(RE::NiKeyBasedInterpolator* a_keys, std::uint32_t a_index)
		{
			auto* at = static_cast<std::byte*>(a_keys->GetKeyArray(0)) + static_cast<std::size_t>(a_index) * a_keys->GetKeyStride(0) + 2 * sizeof(float);
			return reinterpret_cast<float*>(at);
		}

		// a glow strength track: the sequence's own tag names the effect shader's float controller and its variable, 0 = Emissive Multiple
		// (the controller id string is the variable's number)
		bool GlowTrack(const RE::NiControllerSequence* a_seq, std::uint32_t a_item)
		{
			if (a_item >= a_seq->idTagArray.size()) {
				return false;
			}
			const auto& tag = a_seq->idTagArray[a_item];
			return tag.ctlrType == "BSEffectShaderPropertyFloatController" && tag.ctlrID == "0";
		}

		void FindTracks(Master& a_m)
		{
			auto* mgr = ManagerOf(a_m.root.get());
			if (!mgr) {
				return;
			}
			for (std::uint16_t s = 0; s < mgr->sequenceArray.capacity(); ++s) {
				auto* seq = mgr->sequenceArray[s].get();
				for (std::uint32_t i = 0; seq && i < seq->arraySize; ++i) {
					const auto& item = seq->interpArray[i];
					if (item.interpCtlr && GlowTrack(seq, i)) {
						const auto glowBlk = std::ranges::find_if(a_m.blocks, [&](const Block& a_b) { return a_b.prop.get() == item.interpCtlr->target; });
						auto*      glowKeys = FloatKeys(item.interpolator.get());
						// a TCB key's slopes are worked out when the mesh loads, so new values would keep the old curve's shape: such a track
						// (none in our meshes) is left as loaded and counted with the unread ones
						if (glowKeys && glowKeys->GetKeyType(0) == RE::NiKeyBasedInterpolator::KeyType::kTCB) {
							glowKeys = nullptr;
						}
						if (glowBlk != a_m.blocks.end() && glowKeys) {
							Block::Track t{ s, i, {}, {} };
							const bool   bez = glowKeys->GetKeyType(0) == RE::NiKeyBasedInterpolator::KeyType::kBez &&
							                   glowKeys->GetKeyStride(0) >= 4 * sizeof(float);
							for (std::uint32_t n = 0; n < glowKeys->GetKeyCount(0); ++n) {
								t.grey.push_back(FloatValue(glowKeys, n));
								if (bez) {
									const auto* slope = SlopesOf(glowKeys, n);
									t.slopes.push_back({ slope[0], slope[1] });
								}
							}
							glowBlk->glowTracks.push_back(std::move(t));
							++a_m.glow;
						} else if (glowBlk != a_m.blocks.end()) {
							++a_m.glowUnread;
						}
						continue;
					}
					if (!item.interpCtlr || !IsColour(item.interpCtlr.get())) {
						continue;
					}
					const auto blk = std::ranges::find_if(a_m.blocks, [&](const Block& a_b) { return a_b.prop.get() == item.interpCtlr->target; });
					auto*      keys = ColourKeys(item.interpolator.get());
					if (blk == a_m.blocks.end()) {
						continue;
					}
					if (!keys) {
						++a_m.untinted;
						continue;
					}
					if (blk->palette) {
						// every key the block's own row coordinate: the controller stays and writes what the block was loaded with
						const RE::NiPoint3 base{ blk->base.red, blk->base.green, blk->base.blue };
						(void)PinKeys(keys->GetKeyCount(0), keys->GetKeyCount(0), [&](std::uint32_t a_n) -> RE::NiPoint3& { return KeyValue(keys, a_n); }, base);
						FlattenKeys(keys);
						blk->pinnedTracks.push_back({ s, i, std::vector<float>(keys->GetKeyCount(0), 0.0f) });
						if (blk->vapourOne) {
							blk->vapourTracks.push_back({ s, i, std::vector<float>(keys->GetKeyCount(0), 1.0f) });
						}
						++a_m.pinned;
						continue;
					}
					Block::Track t{ s, i, {} };
					for (std::uint32_t n = 0; n < keys->GetKeyCount(0); ++n) {
						const auto& v = KeyValue(keys, n);
						t.grey.push_back((std::max)({ v.x, v.y, v.z }));
						blk->full = (std::max)(blk->full, t.grey.back());
						if (const auto* smooth = SmoothOf(keys, n)) {
							t.curve.push_back(CurveOf(*smooth));
						}
					}
					a_m.curved += std::ranges::any_of(t.curve, [](const auto& a_c) { return a_c != std::array<float, 4>{}; }) ? 1 : 0;
					blk->tracks.push_back(std::move(t));
				}
			}
		}

		void LoadRow(Row& a_row)
		{
			a_row.loaded = true;
			std::set<std::string> paths, handPaths, normalDomePaths;
			for (const auto& model : a_row.models) {
				Master     m{ model, nullptr, {}, 0 };
				const auto lm = Lower(model);
				m.hand = lm.find("wardinhandfx") != std::string::npos;
				const bool                        dome = lm.find("wardbodyfx") != std::string::npos;
				const bool                        normalDome = dome && lm.find("360") == std::string::npos;
				RE::BSModelDB::DBTraits::ArgsType args{};
				if (RE::BSModelDB::Demand(model.c_str(), m.root, args) != RE::BSResource::ErrorCode::kNone || !m.root) {
					++gMissing;
					continue;  // a model this install does not carry (the 360 dome without 360 Ward's meshes, say)
				}
				const auto sequenced = NamedColour(m.root.get());
				EachEffectBlock(m.root.get(), [&](RE::BSGeometry* a_geometry, RE::BSEffectShaderProperty* a_prop, RE::BSEffectShaderMaterial* a_mat) {
					// a palette block both says so AND names a palette: the ENB build's hand wisps keep the flag with no palette
					// (Particle Patch's fix, so ENB does not make each wisp a light) and their color is still their emissive
					const bool        named = a_mat->greyscaleTexturePath.c_str() && *a_mat->greyscaleTexturePath.c_str();
					Block             b{ RE::NiPointer<RE::BSEffectShaderProperty>(a_prop), a_mat->baseColor,
						named && a_prop->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kGrayscaleToPaletteColor), false };
					const std::string src = Lower(a_mat->sourceTexturePath.c_str() ? a_mat->sourceTexturePath.c_str() : "");
					b.sprite = src.find("dwardglowenb") != std::string::npos;
					b.scale = a_mat->baseColorScale;
					b.bright = (std::max)({ a_mat->baseColor.red, a_mat->baseColor.green, a_mat->baseColor.blue });
					b.loadStart = a_mat->falloffStartOpacity;
					b.loadStop = a_mat->falloffStopOpacity;
					// layer 1 = the vapour block on the lower palette row (0.39; layer 2 sits at 0.74)
					b.vapourOne = normalDome && b.palette && src.find("vapor") != std::string::npos && a_mat->baseColor.red < 0.5f;
					if (b.vapourOne) {
						b.paletteAlpha = a_prop->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kGrayscaleToPaletteAlpha);
						b.source = a_mat->sourceTexture;
						b.sourcePath = a_mat->sourceTexturePath;
						++gGoldVapourBlocks;
					}
					b.alphaDead = b.palette && a_mat->baseColor.alpha < 0.01f;
					if (const auto& ap = a_geometry->GetGeometryRuntimeData().alphaProperty) {
						b.additive = ap->GetAlphaBlending() && ap->GetDestBlendMode() == RE::NiAlphaProperty::AlphaFunction::kOne;
					}
					// a dome's fill: falloff on, and more opaque facing you (the larger cos angle) than at the rim
					if (dome && a_prop->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kFalloff)) {
						b.startFaces = a_mat->falloffStartAngle >= a_mat->falloffStopAngle;
						b.facing = b.startFaces ? a_mat->falloffStartOpacity : a_mat->falloffStopOpacity;
						const float rim = b.startFaces ? a_mat->falloffStopOpacity : a_mat->falloffStartOpacity;
						b.fill = b.facing > rim;
					}
					if (b.palette && a_mat->greyscaleTexturePath.c_str() && *a_mat->greyscaleTexturePath.c_str()) {
						paths.insert(a_mat->greyscaleTexturePath.c_str());
						if (m.hand) {
							handPaths.insert(a_mat->greyscaleTexturePath.c_str());
						} else if (normalDome) {
							normalDomePaths.insert(a_mat->greyscaleTexturePath.c_str());
						}
					}
					m.controllersOff += RemoveColour(a_prop, sequenced);
					m.blocks.push_back(std::move(b));
				});
				FindTracks(m);
				for (auto& blk : m.blocks) {
					if (!blk.palette && !blk.tracks.empty() && blk.full <= 0.0f) {
						// keys that are all dark: every key at the block's own glow, the static color the copy is painted with
						for (auto& t : blk.tracks) {
							std::ranges::fill(t.grey, 1.0f);
							std::ranges::fill(t.curve, std::array<float, 4>{});
						}
						blk.full = 1.0f;
					}
					m.tracks += blk.tracks.size();
				}
				a_row.masters.push_back(std::move(m));
			}
			for (const auto& path : paths) {
				Palette p{ path, {}, nullptr };
				p.hand = handPaths.contains(path);
				p.normalDome = !p.hand && normalDomePaths.contains(path);
				const auto name = std::filesystem::path(path).filename().string();
				// "<stem><look code, 4><row digit>.dds": the stem names the neutral source the DLL recolors from
				p.stem = name.size() > 9 ? name.substr(0, name.size() - 9) : name;
				RE::NiPointer<RE::NiTexture> t;
				RE::BSShaderManager::GetTexture(path.c_str(), true, t, false);
				p.tex.reset(t ? netimmerse_cast<RE::NiSourceTexture*>(t.get()) : nullptr);
				a_row.palettes.push_back(std::move(p));
			}
		}

		// one row's look: what a copy of its models (and the cached models, once) is painted in
		struct Look
		{
			Color                c = 0;
			float                wardGlow = 1.0f, wardAlpha = 1.0f, clear = 1.0f, castingGlow = 1.0f, kept = 0.0f;
			std::array<float, 3> sprite{};
			bool                 goldVapour = false;
			int                  lighting = -1;
		};

		Look LookOf(const Setting& a_s)
		{
			return { a_s.c, a_s.brightness / 100.0f, a_s.opacity / 100.0f, 1.0f - a_s.transparency / 100.0f, a_s.castingGlow / 100.0f, a_s.kept,
				SpriteRgb(a_s.c, gTuning.spriteSat), GoldVapour(a_s.c) && gGoldVapour, a_s.lighting };
		}

		// two palette paths on one texture object: the engine's stand-in for a missing file (a partial install), never recolored
		bool SharedTexture(const Palette& a_p)
		{
			const auto* rt = a_p.tex ? a_p.tex->rendererTexture : nullptr;
			if (!rt) {
				return false;
			}
			const auto [it, fresh] = gTextureOf.try_emplace(rt, a_p.path);
			if (fresh || SameText(it->second, a_p.path)) {
				return false;
			}
			gLastProblem = std::format("{}: the same texture as {} (a missing file?) - left as it is", a_p.path, it->second);
			return true;
		}

		void PaintPalettes(Row& a_row, const Look& a_look)
		{
			for (auto& p : a_row.palettes) {
				const float want = p.hand ? 0.0f : a_look.kept;  // the hand art is the casting art's look, not a dome's
				if (p.applied == a_look.c && p.kept == want && p.lighting == a_look.lighting) {
					continue;
				}
				auto& s = LoadSource(p.stem);
				if (!s.ok || SharedTexture(p)) {
					// a missing source never comes back, nor a texture another path reached: tried once per color, so it does not
					// force a repaint on every apply
					++gSwapFails;
					p.applied = a_look.c;
					p.kept = want;
					p.lighting = a_look.lighting;
					continue;
				}
				if (Swap(p, s, TrueOnScreen(a_look.c, want))) {
					p.applied = a_look.c;
					p.kept = want;
					p.lighting = a_look.lighting;
					++gSwaps;
				} else {
					++gSwapFails;
				}
			}
		}

		// the look's hue at full brightness (with the domes' screen correction; the hand art takes none)
		RE::NiPoint3 PlainHue(bool a_hand, const Look& a_look)
		{
			const auto [r, g, b] = LightRgb(TrueOnScreen(a_look.c, a_hand ? 0.0f : a_look.kept), false);
			const float m = (std::max)({ r, g, b, 0.001f });
			return { r / m, g / m, b / m };
		}

		// the hue a block's color and its colour keys scale, at full brightness; nothing for a palette block (its emissive is a
		// row coordinate)
		std::optional<RE::NiPoint3> UnitHue(const Block& a_blk, bool a_hand, const Look& a_look)
		{
			if (a_blk.sprite) {
				const float alpha = a_hand ? 1.0f : a_look.wardAlpha;
				return RE::NiPoint3{ a_look.sprite[0] * alpha, a_look.sprite[1] * alpha, a_look.sprite[2] * alpha };
			}
			if (a_blk.palette) {
				return std::nullopt;
			}
			return PlainHue(a_hand, a_look);
		}

		// a block's glow strength in a look: the casting glow on the hand, ward brightness on a dome; a palette block with no alpha of its
		// own (additive) is dimmed through it too. Its material takes it, and its glow strength keys rest at it (TintTracks)
		float LookGlow(const Block& a_blk, bool a_hand, const Look& a_look)
		{
			const bool  plainVapour = a_blk.vapourOne && a_look.goldVapour;
			const float glow = a_hand ? a_look.castingGlow : a_look.wardGlow;
			const float alpha = a_hand ? 1.0f : a_look.wardAlpha;
			return glow * (a_blk.alphaDead && a_blk.additive && !plainVapour ? alpha : 1.0f);
		}

		float RestGlow(const Block& a_blk, bool a_hand, const Look& a_look)
		{
			return a_blk.scale * LookGlow(a_blk, a_hand, a_look);
		}

		// a curved key's slopes follow its value: scaled with the look's factor where no stretch beside it can reach the cap, and flat at a
		// key at or over the cap or where the slopes could bulge to it (every glow track of our ward meshes has
		// Bezier keys, 224 slopes not zero; WardMath.h SlopeKept). A Bezier float key is its time, its value and its two slopes
		void WriteSlopes(RE::NiKeyBasedInterpolator* a_keys, const Block::Track& a_t, float a_cap, float a_factor)
		{
			if (a_t.slopes.size() != a_t.grey.size() || a_keys->GetKeyType(0) != RE::NiKeyBasedInterpolator::KeyType::kBez ||
				a_keys->GetKeyStride(0) < 4 * sizeof(float)) {
				return;
			}
			for (std::uint32_t n = 0; n < a_t.grey.size(); ++n) {
				const float k = SlopeKept(a_t.grey, a_t.slopes, n, a_cap) ? a_factor : 0.0f;
				auto* const slope = SlopesOf(a_keys, n);
				slope[0] = a_t.slopes[n][0] * k;
				slope[1] = a_t.slopes[n][1] * k;
			}
		}

		// a block's material in a look, built aside from the block's own (read only, never changed here); a_plainVapour says
		// whether vapour layer 1 wears the baked gold copy, so the caller sets that block's palette bits. nullptr: none made
		RE::BSEffectShaderMaterial* Fresh(const Block& a_blk, bool a_hand, const Look& a_look, bool& a_plainVapour)
		{
			auto* mat = static_cast<RE::BSEffectShaderMaterial*>(a_blk.prop->GetMaterial());
			auto* fresh = mat ? static_cast<RE::BSEffectShaderMaterial*>(mat->Create()) : nullptr;
			if (!fresh) {
				return nullptr;
			}
			fresh->CopyMembers(mat);
			// the ward in the hands answers to the casting glow slider alone (RestGlow); opacity is the wards' own
			const float alpha = a_hand ? 1.0f : a_look.wardAlpha;
			a_plainVapour = a_blk.vapourOne && a_look.goldVapour;
			if (a_blk.vapourOne) {
				// the baked copy carries the palette's value and alpha itself, so the block becomes a plain glow in the ward's
				// color; any other hue (or lighting) gets the palette layer back exactly as loaded
				fresh->sourceTexture = a_plainVapour ? RE::NiPointer<RE::NiSourceTexture>(gGoldVapour) : a_blk.source;
				fresh->sourceTexturePath = a_plainVapour ? RE::BSFixedString(kGoldVapour) : a_blk.sourcePath;
			}
			const auto put = [&](const RE::NiPoint3& a_rgb) {
				fresh->baseColor.red = a_rgb.x;
				fresh->baseColor.green = a_rgb.y;
				fresh->baseColor.blue = a_rgb.z;
			};
			if (a_plainVapour) {
				put(PlainHue(a_hand, a_look));
			} else if (a_blk.vapourOne) {
				put({ a_blk.base.red, a_blk.base.green, a_blk.base.blue });  // the palette row coordinate, as loaded
			} else if (const auto hue = UnitHue(a_blk, a_hand, a_look); hue && (a_blk.sprite || a_blk.bright > 0.0001f)) {
				put(*hue * (a_blk.sprite ? 1.0f : a_blk.bright));
			}
			fresh->baseColor.alpha = a_plainVapour ? alpha : a_blk.base.alpha * (a_blk.sprite ? 1.0f : alpha);
			fresh->baseColorScale = RestGlow(a_blk, a_hand, a_look);
			fresh->falloffStartOpacity = a_blk.loadStart;
			fresh->falloffStopOpacity = a_blk.loadStop;
			if (a_blk.fill) {
				(a_blk.startFaces ? fresh->falloffStartOpacity : fresh->falloffStopOpacity) = a_blk.facing * a_look.clear;
			}
			if (a_blk.alphaDead && !a_blk.additive) {  // not seen in our meshes; the falloff is the alpha the shader does read
				fresh->falloffStartOpacity *= alpha;
				fresh->falloffStopOpacity *= alpha;
			}
			return fresh;
		}

		// the key array of a model's (or a copy's) first track: a pointer read off the root's own interpolator, never a key. The pinned
		// palette tracks are looked at only after every block's other tracks, so a model whose only colour tracks are pinned is still
		// recognised and every other model keeps the array it records first
		const void* KeysAt(RE::NiAVObject* a_root, const Master& a_m)
		{
			auto*      mgr = ManagerOf(a_root);
			const auto first = [&](const std::vector<Block::Track>& a_list) -> const void* {
				for (const auto& t : a_list) {
					auto* seq = mgr && t.seq < mgr->sequenceArray.capacity() ? mgr->sequenceArray[t.seq].get() : nullptr;
					if (!seq || t.item >= seq->arraySize) {
						continue;
					}
					auto* keys = netimmerse_cast<RE::NiKeyBasedInterpolator*>(seq->interpArray[t.item].interpolator.get());
					if (keys && keys->GetKeyChannelCount() == 1 && keys->GetKeyArray(0)) {
						return keys->GetKeyArray(0);
					}
				}
				return nullptr;
			};
			for (const auto& blk : a_m.blocks) {
				for (const auto* list : { &blk.glowTracks, &blk.tracks, &blk.vapourTracks }) {
					if (const void* at = first(*list)) {
						return at;
					}
				}
			}
			for (const auto& blk : a_m.blocks) {
				if (const void* at = first(blk.pinnedTracks)) {
					return at;
				}
			}
			return nullptr;
		}

		// a model's or a live clone's colour keys in a look (a_props: its blocks in the model's order)
		void TintTracks(RE::NiAVObject* a_root, const Master& a_m, const std::vector<RE::BSEffectShaderProperty*>& a_props, const Look& a_look)
		{
			auto* mgr = ManagerOf(a_root);
			if (!mgr || a_props.size() != a_m.blocks.size()) {
				return;
			}
			for (std::size_t b = 0; b < a_m.blocks.size(); ++b) {
				const auto& blk = a_m.blocks[b];
				// the kept controller writes these every frame: what Fresh gave the block, or it would undo the gold copy's hue
				const RE::NiPoint3 vapour = a_look.goldVapour ? PlainHue(a_m.hand, a_look) : RE::NiPoint3{ blk.base.red, blk.base.green, blk.base.blue };
				for (const auto& t : blk.vapourTracks) {
					auto* seq = t.seq < mgr->sequenceArray.capacity() ? mgr->sequenceArray[t.seq].get() : nullptr;
					if (!seq || t.item >= seq->arraySize) {
						continue;
					}
					const auto& item = seq->interpArray[t.item];
					auto*       keys = item.interpCtlr && item.interpCtlr->target == a_props[b] ? ColourKeys(item.interpolator.get()) : nullptr;
					for (std::uint32_t n = 0; keys && keys->GetKeyCount(0) == t.grey.size() && n < t.grey.size(); ++n) {
						KeyValue(keys, n) = vapour;
					}
					if (keys && keys->GetKeyCount(0) == t.grey.size()) {
						FlattenKeys(keys);
					}
				}
				// the glow strength keys: the controller writes them over the material's glow every frame, so each takes the look's factor
				// and never rises above the block's own strength (the raise's x3 flare pushed the ward's color into white)
				const float factor = LookGlow(blk, a_m.hand, a_look);
				for (const auto& t : blk.glowTracks) {
					auto* seq = t.seq < mgr->sequenceArray.capacity() ? mgr->sequenceArray[t.seq].get() : nullptr;
					if (!seq || t.item >= seq->arraySize) {
						continue;
					}
					const auto& item = seq->interpArray[t.item];
					auto*       keys = item.interpCtlr && item.interpCtlr->target == a_props[b] ? FloatKeys(item.interpolator.get()) : nullptr;
					if (!keys || keys->GetKeyCount(0) != t.grey.size()) {
						continue;
					}
					for (std::uint32_t n = 0; n < t.grey.size(); ++n) {
						FloatValue(keys, n) = GlowKey(t.grey[n], blk.scale, factor);
					}
					WriteSlopes(keys, t, blk.scale, factor);
				}
				const auto hue = blk.tracks.empty() ? std::nullopt : UnitHue(blk, a_m.hand, a_look);
				if (!hue) {
					continue;
				}
				// the brightest key wears the glow the block was painted with statically: its loaded emissive (a sprite: full)
				const float level = blk.sprite ? 1.0f : blk.bright;
				for (const auto& t : blk.tracks) {
					auto* seq = t.seq < mgr->sequenceArray.capacity() ? mgr->sequenceArray[t.seq].get() : nullptr;
					if (!seq || t.item >= seq->arraySize) {
						continue;
					}
					const auto& item = seq->interpArray[t.item];
					auto*       keys = item.interpCtlr && item.interpCtlr->target == a_props[b] ? ColourKeys(item.interpolator.get()) : nullptr;
					if (!keys || keys->GetKeyCount(0) != t.grey.size()) {
						continue;  // not the shape the model was read from
					}
					for (std::uint32_t n = 0; n < t.grey.size(); ++n) {
						KeyValue(keys, n) = *hue * TrackKey(t.grey[n], blk.full, level);
						if (auto* smooth = n < t.curve.size() ? SmoothOf(keys, n) : nullptr) {
							TintCurve(*smooth, t.curve[n], *hue, blk.full, level);
						}
					}
				}
			}
		}

		std::vector<RE::BSEffectShaderProperty*> PropsOf(const Master& a_m)
		{
			std::vector<RE::BSEffectShaderProperty*> out;
			for (const auto& blk : a_m.blocks) {
				out.push_back(blk.prop.get());
			}
			return out;
		}

		// a copy's blocks in the model's order (a copy walks its geometry as the model does)
		std::vector<RE::BSEffectShaderProperty*> CopyProps(RE::NiAVObject* a_root)
		{
			std::vector<RE::BSEffectShaderProperty*> out;
			EachEffectBlock(a_root, [&](RE::BSGeometry*, RE::BSEffectShaderProperty* a_prop, RE::BSEffectShaderMaterial*) { out.push_back(a_prop); });
			return out;
		}

		// main thread, gLock held: a palette block's colour keys on a model the game loaded again (reached through a copy that shares them),
		// pinned to the block's row coordinate as FindTracks pinned the first model's - else they fade along the palette again
		void PinTracks(RE::NiAVObject* a_root, const Master& a_m, const std::vector<RE::BSEffectShaderProperty*>& a_props)
		{
			auto* mgr = ManagerOf(a_root);
			if (!mgr || a_props.size() != a_m.blocks.size()) {
				return;
			}
			for (std::size_t b = 0; b < a_m.blocks.size(); ++b) {
				const auto&        blk = a_m.blocks[b];
				const RE::NiPoint3 base{ blk.base.red, blk.base.green, blk.base.blue };
				for (const auto& t : blk.pinnedTracks) {
					auto* seq = t.seq < mgr->sequenceArray.capacity() ? mgr->sequenceArray[t.seq].get() : nullptr;
					if (!seq || t.item >= seq->arraySize) {
						continue;
					}
					const auto& item = seq->interpArray[t.item];
					auto*       keys = item.interpCtlr && item.interpCtlr->target == a_props[b] ? ColourKeys(item.interpolator.get()) : nullptr;
					if (keys && PinKeys(keys->GetKeyCount(0), t.grey.size(), [&](std::uint32_t a_n) -> RE::NiPoint3& { return KeyValue(keys, a_n); }, base)) {
						FlattenKeys(keys);
					}
				}
			}
		}

		// main thread, gLock held: a model's colour and glow keys in a look, and through them every copy of it (copies share the model's key
		// data), then the keys painted recorded. A reloaded model's keys go through the copy held for it, beside the first model's
		void PaintKeys(Master& a_m, const Look& a_look)
		{
			TintTracks(a_m.root.get(), a_m, PropsOf(a_m), a_look);
			a_m.keysAt = KeysAt(a_m.root.get(), a_m);
			if (a_m.keyHolder) {
				if (const auto props = CopyProps(a_m.keyHolder.get()); props.size() == a_m.blocks.size()) {
					// pinned before the tint: a reload task that stopped before its own pin leaves the holder's palette tracks as loaded,
					// and these keys are then recorded as painted (pinning again changes nothing on keys already pinned)
					PinTracks(a_m.keyHolder.get(), a_m, props);
					TintTracks(a_m.keyHolder.get(), a_m, props, a_look);
					a_m.keysAt = KeysAt(a_m.keyHolder.get(), a_m);
				}
			}
		}

		// main thread, gLock held: a key array neither the model nor its held copy reaches - copies of a model the game loaded again more than
		// once, or while the row wore no color of ours - is painted once through a live copy that shares it (gCopies), so every copy on
		// screen takes the look, keys included
		void PaintLiveKeys(std::size_t a_slot, const Row& a_row, const Look& a_look)
		{
			for (const auto& master : a_row.masters) {
				std::vector<const void*> painted{ KeysAt(master.root.get(), master), master.keysAt };
				for (const auto& c : gCopies) {
					if (!c.art || c.art->slot != a_slot || c.art->model != master.model) {
						continue;
					}
					const void* at = KeysAt(c.root, master);
					const auto  props = at && std::ranges::find(painted, at) == painted.end() ? CopyProps(c.root) : std::vector<RE::BSEffectShaderProperty*>{};
					if (props.size() == master.blocks.size() && !props.empty()) {
						PinTracks(c.root, master, props);
						TintTracks(c.root, master, props, a_look);
						painted.push_back(at);
					}
				}
			}
		}

		// vapour layer 1's palette bits: off while it wears the baked gold copy, as loaded otherwise
		void VapourBits(RE::BSEffectShaderProperty* a_prop, const Block& a_blk, bool a_plain)
		{
			using F = RE::BSShaderProperty::EShaderPropertyFlag;
			if (a_plain) {
				a_prop->flags.reset(F::kGrayscaleToPaletteColor, F::kGrayscaleToPaletteAlpha);
				return;
			}
			a_prop->flags.set(F::kGrayscaleToPaletteColor);
			if (a_blk.paletteAlpha) {
				a_prop->flags.set(F::kGrayscaleToPaletteAlpha);
			}
		}

		void PutMaterial(RE::BSEffectShaderProperty* a_prop, RE::BSEffectShaderMaterial* a_fresh)
		{
			a_prop->SetMaterial(a_fresh, true);
			if (a_prop->GetMaterial() != a_fresh) {
				a_fresh->~BSEffectShaderMaterial();
				RE::free(a_fresh);
			}
		}

		// the cached models' one paint, at the first apply (data load): nothing copies them yet. A copy that shows before its own
		// paint then wears the look the session started with, never the neutral mesh
		void FirstLook(Row& a_row, const Setting& a_s)
		{
			const auto look = LookOf(a_s);
			for (auto& master : a_row.masters) {
				for (auto& blk : master.blocks) {
					bool  plain = false;
					auto* fresh = Fresh(blk, master.hand, look, plain);
					if (!fresh) {
						continue;
					}
					if (blk.vapourOne) {
						VapourBits(blk.prop.get(), blk, plain);
					}
					PutMaterial(blk.prop.get(), fresh);
					++gEdits;
				}
				PaintKeys(master, look);
			}
		}

		// one copy of a cached model in a look, block for block (a copy walks its geometry in the model's order); false when it
		// is not the shape the model was read from. Its blocks get materials of their own. Its colour and glow keys are the model's
		// (NiColorInterpolator / NiFloatInterpolator CreateClone share the source's key data: the Signatures rows 72723 and the
		// float one, `ghidra evidence\float interp clone 1211.py`), so they are never written here: the main thread paints the model's
		// keys at each look change (PaintKeys), and a copy of a model the game loaded again has them painted there (WatchReload)
		bool PaintCopy(RE::NiAVObject* a_root, const Master& a_m, const Look& a_look)
		{
			std::vector<RE::BSEffectShaderProperty*> props;
			EachEffectBlock(a_root, [&](RE::BSGeometry*, RE::BSEffectShaderProperty* a_prop, RE::BSEffectShaderMaterial*) { props.push_back(a_prop); });
			if (props.size() != a_m.blocks.size()) {
				return false;
			}
			for (std::size_t i = 0; i < props.size(); ++i) {
				const auto& blk = a_m.blocks[i];
				bool        plain = false;
				auto*       fresh = Fresh(blk, a_m.hand, a_look, plain);
				if (!fresh) {
					continue;
				}
				if (blk.vapourOne) {
					VapourBits(props[i], blk, plain);
				}
				PutMaterial(props[i], fresh);
			}
			return true;
		}

		const Master* MasterOf(const ArtOf& a_art)
		{
			const auto& masters = gRows[a_art.slot].masters;
			const auto  it = std::ranges::find(masters, a_art.model, &Master::model);
			return it != masters.end() ? &*it : nullptr;
		}

		// the copy's record: the look it wears now
		void NoteCopy(RE::NiAVObject* a_root, const Setting& a_with, const ArtOf& a_art)
		{
			if (const auto it = std::ranges::find(gCopies, a_root, &Copy::root); it != gCopies.end()) {
				it->with = a_with;
				return;
			}
			// the record first, the reference last: a failure making the record never leaves a reference nothing gives back
			const auto shared = SharedTracks(a_root);
			gCopies.push_back({ a_root, a_with, &a_art, std::chrono::steady_clock::now(), shared });
			a_root->IncRefCount();
			++gCopiesNoted;
			gSharedSeen += shared;
			gSharedMost = std::max(gSharedMost, shared);
		}

		// a copy of ours that wears another look than its row's: painted and noted (gLock held). True when painted. A row never colored
		// this session (Vanilla) leaves the copy as built, noted for the day its row takes a color
		bool PaintStale(RE::NiAVObject* a_root, const ArtOf& a_art)
		{
			const auto& row = gRows[a_art.slot];
			const auto  had = std::ranges::find(gCopies, a_root, &Copy::root);
			if (had != gCopies.end() && had->with == row.live) {
				return false;
			}
			const auto* master = row.live.c == 0xFFFFFFFF ? nullptr : MasterOf(a_art);
			const bool  painted = master && PaintCopy(a_root, *master, LookOf(row.live));
			NoteCopy(a_root, row.live, a_art);
			return painted;
		}

		// a test switch (devbench only, never saved): a palette whose texture was not loaded when the colors were applied stays neutral
		// (white) until the next apply; with this on, a copy made while its row holds such a palette asks for one apply on the main thread
		std::atomic_bool         gPaletteRetryTest{ false };
		std::atomic_bool         gPaletteRetryQueued{ false };
		std::atomic<std::size_t> gPaletteRetriesQueued{ 0 };
		// a palette left behind by the row's live look: its color, its screen correction or its lighting (PaintPalettes' own test)
		bool StalePalette(const Row& a_row)
		{
			if (a_row.live.c == 0xFFFFFFFF) {
				return false;
			}
			return std::ranges::any_of(a_row.palettes, [&](const Palette& a_p) {
				const float want = a_p.hand ? 0.0f : a_row.live.kept;
				return a_p.applied != a_row.live.c || a_p.kept != want || a_p.lighting != a_row.live.lighting;
			});
		}

		std::size_t gReloads = 0;  // cached models the game loaded again since the data load, painted on the main thread (devbench)

		// main thread: a model the game loaded again has its keys painted through the copy that showed it, and every copy of it with them
		// (they share the keys). Held until here, so the keys stay; a second copy queued nothing
		void PaintReloaded(std::size_t a_slot, const std::string& a_model, const RE::NiPointer<RE::NiAVObject>& a_copy)
		{
			std::scoped_lock l{ gLock };
			auto&            row = gRows[a_slot];
			const auto       it = std::ranges::find(row.masters, a_model, &Master::model);
			if (it == row.masters.end()) {
				return;
			}
			const void* seen = KeysAt(a_copy.get(), *it);
			std::erase(it->queuedKeys, seen);
			if (WatchKeys(it->keysAt, seen, false) != KeyWatch::kQueue || row.live.c == 0xFFFFFFFF) {
				return;
			}
			// a paint that fails part way is owed to the next apply (keysOwed), and the error goes on to the task's guard
			try {
				it->keyHolder = a_copy;
				PinTracks(a_copy.get(), *it, CopyProps(a_copy.get()));
				PaintKeys(*it, LookOf(row.live));
			} catch (...) {
				row.keysOwed = true;
				throw;
			}
			++gReloads;
			SKSE::log::info("colors: the game loaded {} again; its keys painted on the main thread", a_model);
		}

		// a new copy (gLock held, on the copying thread): its keys are only compared by their array's address, never read; a copy of a
		// model the game loaded again queues one main-thread paint for each key array not queued yet (a model loaded again twice before
		// the first paint runs gets its own). Until it runs (the next task pass, one frame at most) that copy shows the reloaded model's
		// keys as loaded: the mesh's own glow and its neutral colour keys
		void WatchReload(const ArtOf& a_art, RE::NiAVObject* a_copy)
		{
			auto&      row = gRows[a_art.slot];
			const auto it = std::ranges::find(row.masters, a_art.model, &Master::model);
			if (it == row.masters.end() || row.live.c == 0xFFFFFFFF) {
				return;
			}
			const void* seen = KeysAt(a_copy, *it);
			if (WatchKeys(it->keysAt, seen, std::ranges::find(it->queuedKeys, seen) != it->queuedKeys.end()) != KeyWatch::kQueue) {
				return;
			}
			// the task is built first: a failure to build it never leaves the array marked queued with nothing queued, and any failure
			// here leaves the paint owed to the next apply, never lost
			try {
				const RE::NiPointer<RE::NiAVObject> held(a_copy);
				auto                                task = [held, slot = a_art.slot, model = a_art.model]() { PaintReloaded(slot, model, held); };
				it->queuedKeys.push_back(seen);
				if (!Later("reloaded ward model", std::move(task))) {
					it->queuedKeys.pop_back();
					row.keysOwed = true;
				}
			} catch (...) {
				std::erase(it->queuedKeys, seen);
				row.keysOwed = true;
			}
		}

		// Every art object's model is copied through this call, an art effect's and a ward in the hand alike (the game's BGSArtObjectCloneTask): the
		// copy of an art of ours is painted once here, before the game shows it. On whichever thread the game makes it; only this thread holds it yet
		struct CloneHook
		{
			static RE::NiAVObject* thunk(RE::BGSArtObject* a_self, RE::TESObjectREFR* a_ref, std::uintptr_t a_arg)
			{
				auto* copy = func(a_self, a_ref, a_arg);
				// the idle test first: every art copy of every mod passes here, and only ours is timed or guarded
				const auto art = copy && gReady ? gArtOf.find(a_self) : gArtOf.end();
				if (art != gArtOf.end()) {
					const FrameCost::Scope cost{ 2, "a model copied (each art object of ours copied)" };
					Guarded("a new ward copy", [copy, art]() {
						bool stale = false;
						{
							std::scoped_lock l{ gLock };
							// painted and noted first: NoteCopy takes the copy's reference (the game takes its own only after this call), so
							// the reload watch's hold of it can never be its last
							gNewCopies += PaintStale(copy, art->second) ? 1 : 0;
							WatchReload(art->second, copy);
							stale = gPaletteRetryTest.load(std::memory_order_relaxed) && StalePalette(gRows[art->second.slot]);
						}
						// one apply waits at a time; only a newly sent one is counted (CodeRabbit on #42)
						if (stale && !gPaletteRetryQueued.exchange(true)) {
							if (Later("palette retry", []() {
									gPaletteRetryQueued = false;
									ApplyColors(false);
								})) {
								gPaletteRetriesQueued.fetch_add(1, std::memory_order_relaxed);
							} else {
								gPaletteRetryQueued = false;
							}
						}
					});
				}
				return copy;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		std::atomic_bool                      gLiveQueued{ false };
		std::atomic_bool                      gLivePending{ false };  // a throttled recolor the menu still owes
		std::chrono::steady_clock::time_point gLiveLast{};
	}

	void LiveRecolor()
	{
		// the menu's render thread, once per frame while a color is dragged: at most ~15 recolors a second, one queued at a
		// time - colors only (no save, no re-equip of a ward in the hands; both happen once the mouse is let go)
		const auto now = std::chrono::steady_clock::now();
		if (now - gLiveLast < std::chrono::milliseconds(66) || gLiveQueued) {
			gLivePending = true;
			return;
		}
		gLiveLast = now;
		gLivePending = !LaterOnce(gLiveQueued, "live recolor", []() { ApplyColors(true); });
	}

	bool LivePending()
	{
		return gLivePending;
	}

	void RegisterRowArt(std::size_t a_slot, std::vector<std::pair<const RE::BGSArtObject*, std::string>> a_arts)
	{
		std::scoped_lock l{ gLock };
		if (a_slot >= kSlots) {
			return;
		}
		for (auto& [art, model] : a_arts) {
			gRows[a_slot].models.push_back(model);
			if (art) {
				gArtOf.insert_or_assign(art, ArtOf{ a_slot, std::move(model) });
			}
		}
	}

	bool ApplyColors(bool a_quiet)
	{
		WakeLights();  // the lights take the new look, and the palettes it retires are given back by a later round
		ArcBarStale();
		const int opacity = Opacity();
		const int transparency = Has360Ward() ? Transparency() : 0;  // the menu greys it out otherwise
		const int brightness = Brightness();
		const int castingGlow = CastingGlow();
		bool      changed = false;
		// every row's color read once: the menu may change one meanwhile, and a row painted gold needs the texture this apply asked for
		std::array<std::optional<Color>, kSlots> colors{};
		for (std::size_t i = 0; i < kSlots; ++i) {
			colors[i] = SlotColor(i);
		}
		LoadGoldVapour(colors);
		std::unique_lock l{ gLock };
		Bury();
		const auto swaps = gSwaps, fails = gSwapFails, edits = gEdits;  // the log counts this call
		const bool first = !gReady;
		for (std::size_t i = 0; i < kSlots; ++i) {
			auto& row = gRows[i];
			// every row's models load at the first apply, colored or not: one loaded later would be edited while it may be copied
			if (first && !row.models.empty()) {
				LoadRow(row);
			}
			const auto& c = colors[i];
			if (!c || !row.loaded) {
				continue;  // a Vanilla row wears no art of ours
			}
			const Setting want{ *c, opacity, transparency, brightness, castingGlow, DomeKept(), static_cast<int>(LightingPick()) };
			if (first) {
				FirstLook(row, want);
			}
			// a color drag (~15 a second) recolors only what moved; an apply also tries again a texture that was not loaded yet
			if (!a_quiet || row.live != want) {
				PaintPalettes(row, LookOf(want));
			}
			if (row.live != want) {
				// the models' keys, and with them every copy's (shared): on the main thread only, never from a copy
				if (!first) {
					for (auto& master : row.masters) {
						PaintKeys(master, LookOf(want));
					}
					PaintLiveKeys(i, row, LookOf(want));
					row.keysOwed = false;
				}
				row.live = want;
				changed = true;
			} else if (row.keysOwed && !first) {
				// a reload whose paint was not queued: its copies' keys take the look they should already wear
				PaintLiveKeys(i, row, LookOf(row.live));
				row.keysOwed = false;
			}
			if (!a_quiet) {
				row.applied = want;
			}
		}
		gReady = true;
		// every copy on screen whose row's look moved, painted at once: a color drag shows on the ward while the menu is open. A call that
		// changed nothing repainted nothing
		gLiveDomes = 0;
		if (changed) {
			for (std::size_t i = 0; i < gCopies.size(); ++i) {
				const auto c = gCopies[i];
				gLiveDomes += PaintStale(c.root, *c.art) ? 1 : 0;
			}
		}
		if (!a_quiet) {
			SKSE::log::info("colors: {} palette(s) swapped, {} failed, {} glow block(s) set, {} live dome(s) repainted, {} new cop(ies) painted since the last apply{}",
				gSwaps - swaps, gSwapFails - fails, gEdits - edits, gLiveDomes, gNewCopies - gCopiesLogged, gSwapFails > fails ? " - " + gLastProblem : "");
			gCopiesLogged = gNewCopies;
		}
		return changed;
	}

	void InstallCopyPaint()
	{
		REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_BGSArtObject[0] };
		CloneHook::func = vtbl.write_vfunc(0x40, CloneHook::thunk);
		SKSE::log::info("colors: a ward copy is painted as the game makes it (the art object's copy hook is in)");
	}

	void SetPaletteRetryTest(bool a_on)
	{
		gPaletteRetryTest = a_on;
		SKSE::log::info("colors: the palette retry test switch {}", a_on ? "on" : "off");
	}

	nlohmann::json ColorsReport()
	{
		std::scoped_lock l{ gLock };
		auto             rows = nlohmann::json::object();
		for (std::size_t i = 0; i < kSlots; ++i) {
			const auto& r = gRows[i];
			std::size_t blocks = 0, off = 0, fills = 0, tracks = 0, curved = 0, pinned = 0, untinted = 0, glow = 0, glowUnread = 0;
			for (const auto& m : r.masters) {
				blocks += m.blocks.size();
				off += m.controllersOff;
				tracks += m.tracks;
				curved += m.curved;
				pinned += m.pinned;
				untinted += m.untinted;
				glow += m.glow;
				glowUnread += m.glowUnread;
				fills += static_cast<std::size_t>(std::ranges::count_if(m.blocks, [](const Block& a_b) { return a_b.fill; }));
			}
			auto pals = nlohmann::json::array();
			for (const auto& p : r.palettes) {
				pals.push_back({ { "path", p.path }, { "stem", p.stem }, { "loaded", p.tex && p.tex->rendererTexture },
					{ "applied", p.applied == 0xFFFFFFFF ? std::string() : HexColor(p.applied) } });
			}
			rows[std::string(SlotToken(i))] = { { "models", r.models.size() }, { "masters", r.masters.size() }, { "blocks", blocks }, { "fills", fills },
				{ "colourControllersOff", off }, { "colourTracks", tracks }, { "colourTracksCurved", curved }, { "paletteTracksPinned", pinned }, { "colourTracksUntinted", untinted }, { "glowTracks", glow }, { "glowTracksUnread", glowUnread }, { "applied", r.applied.c == 0xFFFFFFFF ? std::string() : HexColor(r.applied.c) },
				{ "palettes", std::move(pals) } };
		}
		std::size_t shared = 0;
		for (const auto& c : gCopies) {
			shared += c.shared;
		}
		return { { "paletteRetryTest", gPaletteRetryTest.load() }, { "paletteRetriesQueued", gPaletteRetriesQueued.load() }, { "sharedColourTracks", shared },
			{ "copiesNotedSinceLoad", gCopiesNoted }, { "sharedColourTracksSinceLoad", gSharedSeen },
			{ "sharedColourTracksMostOnACopy", gSharedMost }, { "swaps", gSwaps }, { "swapFails", gSwapFails }, { "glowEdits", gEdits }, { "modelsReloaded", gReloads }, { "liveDomes", gLiveDomes }, { "newCopies", gNewCopies },
			{ "copies", gCopies.size() }, { "missingModels", gMissing }, { "domeKept", DomeKept() },
			{ "goldVapour", { { "blocks", gGoldVapourBlocks }, { "texture", gGoldVapour != nullptr } } }, { "lastProblem", gLastProblem }, { "rows", std::move(rows) } };
	}

	void SetDomeKeptTest(int a_percent)
	{
		gKeptTest = std::clamp(a_percent, -1, 100);
	}

	// each round of the lights (a main-thread task, outside the game's effect updates): the palettes a recolor replaced, and the copies nothing
	// else holds - given back here only, never from the copy hook, so no copy is destroyed during the game's update pass
	void ReleaseOld()
	{
		std::scoped_lock l{ gLock };
		Bury();
		const auto now = std::chrono::steady_clock::now();
		std::erase_if(gCopies, [now](const Copy& a_c) {
			// too young, or held by more than our two holds at most: passed over before any master is looked through
			const auto count = a_c.root->GetRefCount();
			if (now - a_c.at < kCopyHeld || count > 2u) {
				return false;
			}
			// a copy a master holds for a reloaded model's keys (keyHolder) is held twice by us: let go once nothing else holds it, its
			// keys read again off the master
			Master* holder = nullptr;
			for (auto& row : gRows) {
				for (auto& m : row.masters) {
					if (m.keyHolder.get() == a_c.root) {
						holder = &m;
					}
				}
			}
			if (count > (holder ? 2u : 1u)) {
				return false;
			}
			if (holder) {
				holder->keyHolder.reset();
				holder->keysAt = KeysAt(holder->root.get(), *holder);
			}
			a_c.root->DecRefCount();
			return true;
		});
	}

	bool OurArt(const RE::BGSArtObject* a_art)
	{
		return gReady && gArtOf.contains(a_art);
	}
}
