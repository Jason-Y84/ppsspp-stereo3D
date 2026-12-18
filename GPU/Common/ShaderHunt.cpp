// Copyright (c) 2012- PPSSPP Project.

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License 2.0 for more details.

// A copy of the GPL 2.0 should have been included with the program.
// If not, see http://www.gnu.org/licenses/

// Official git repository and contact information can be found at
// https://github.com/hrydgard/ppsspp and http://www.ppsspp.org/.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "Common/File/FileUtil.h"
#include "Common/Input/KeyCodes.h"
#include "Common/Log.h"
#include "Common/StringUtils.h"
#include "Core/System.h"
#include "Core/ELF/ParamSFO.h"
#include "Core/Util/PathUtil.h"
#include "GPU/Common/ShaderCommon.h"
#include "GPU/Common/ShaderHunt.h"
#include "GPU/Common/ShaderId.h"
#include "GPU/GPU.h"
#include "GPU/GPUCommon.h"
#include "GPU/GPUState.h"

namespace ShaderHunt {

static bool visible = false;
// Pixel and vertex only: DebugShaderType has no compute entry, and the GE pipeline has no
// per-draw compute shaders.
static DebugShaderType type = SHADER_TYPE_FRAGMENT;
static int index = -1;
static int round = 0;
static int hits = 0;
static std::vector<std::string> ids;
static std::string label;
// What the last key did or why it could not, shown on the readout until the next key.
static std::string hint;
// Vertex shaders kept out of the stereo offset. Keyed by the ID as computed, with the
// SIMPLE_STEREO bit still in it, which is what the hunt readout shows.
static std::vector<uint64_t> gates;
static bool gatesLoaded = false;
// Pixel shaders drawn through the software transform path that want the stereo offset anyway.
// Its vertex shader is usually shared with the HUD, so the pixel shader is what tells them apart.
static std::vector<uint64_t> psStereo;
static bool psStereoLoaded = false;
// Vertex shaders that take the stereo offset whatever the matrix says. The projection test calls a
// draw 2D when the game draws it with an orthographic matrix, so this is how a light, a decal or a
// skybox that belongs in the scene gets one anyway. Finer than the pixel shader list, which would
// catch every other use of the same pixel shader.
static std::vector<uint64_t> vsStereo;
static bool vsStereoLoaded = false;
// Pixel shaders kept out of the offset even when their vertex shader asks for it. The vertex shader is
// often shared by things that belong at different depths, so this is the way to hold one of them flat.
static std::vector<uint64_t> psFlat;
static bool psFlatLoaded = false;
// One draw of the same shader pair, told apart by the state it is drawn with. Text and particles
// sharing a pixel shader is the case; the state is what separates them.
struct PsSigEntry {
	uint64_t vs;
	uint64_t fs;
	uint32_t sig;
};
static std::vector<PsSigEntry> psSig;
static bool psSigLoaded = false;
// The same key one level the other way: this draw takes the offset even where the shader pair alone
// would have left it flat, which is how one light or decal is pulled into the scene while the rest of
// the draws sharing its shaders stay where they are.
static std::vector<PsSigEntry> psSigStereo;
static bool psSigStereoLoaded = false;
// The same three columns again, for the draws whose parallax follows the depth of the picture under
// them: a crosshair, which has to sit on the surface it is aimed at.
static std::vector<PsSigEntry> psSigDepth;
static bool psSigDepthLoaded = false;
// The depth of the middle of the picture in clip w units, the term the offset formula works in. Zero
// until the first usable sample, and a following draw then keeps the fixed far-plane offset.
static float sceneDepthW = 0.0f;
// The same reading for the whole picture, as a square grid, so a draw can take the depth of the surface
// it covers instead of the middle of the screen. A nametag sits above a character's head, where the
// middle of the screen holds something else entirely. Sized to the grid the framebuffer manager reads.
static const int kDepthGrid = 24;
static float sceneDepthGrid[kDepthGrid * kDepthGrid];
static uint8_t sceneDepthGridMisses[kDepthGrid * kDepthGrid];
static bool sceneDepthGridValid = false;
static int sceneDepthGridMissCount = 0;
// The projection and viewport z transform of the last perspective draw, so a depth buffer value can
// be read back into that clip w. z_clip = z * proj[10] + proj[14], w_clip = z * proj[11] + proj[15].
static float sceneProjZ[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
static float sceneVpScaleZ = 0.0f;
static float sceneVpOffsetZ = 0.0f;
// The draw state of the last draw made with each pixel shader, so the readout can say whether the
// state in front of the user is the one held flat.
struct LastDrawState {
	uint64_t key;
	uint32_t sig;
};
static std::vector<LastDrawState> lastDraws;
static const size_t kMaxLastDraws = 64;
// The distinct draws made with the hunted pixel shader, collected in Skip(), which is the one place
// every draw passes through. A draw is checked before it is recorded, so the list this frame builds
// cannot be the one this frame decides on: it would never contain the draw at the moment it is
// checked, and nothing could ever be skipped. So decisions and the readout use the list the last
// frame finished (walkKinds), and the current frame collects into nextKinds, which becomes walkKinds
// at the start of the next one.
struct DrawKind {
	uint64_t vs;
	uint64_t fs;
	uint32_t sig;
};
static std::vector<DrawKind> walkKinds;
static std::vector<DrawKind> nextKinds;
static const size_t kMaxWalkKinds = 32;
static bool sigMode = false;
static int sigIndex = 0;
static bool walkFullLogged = false;
// What the walk sees, so a "the tagged draw vanished" report can be checked against the list and the
// one state that is dropped. Capped per walk session.
static int walkListLogsLeft = 0;
static int walkSkipLogsLeft = 0;

static void BuildLabel();
static uint64_t IdValue(const std::string &id);

// Each of these reads its list once; the queries below run for every draw, so they only ask whether it
// has been read yet rather than building the file's path.
static void LoadGates();
static void LoadPsStereoIds();
static void LoadVsStereoIds();
static void LoadPsFlatIds();
static void LoadFlatSigs();
static void LoadStereoSigs();
static void LoadDepthSigs();

uint32_t DrawStateSignature() {
	uint32_t sig = 0;
	sig |= (uint32_t)gstate.getBlendEq();
	sig |= (uint32_t)gstate.getBlendFuncA() << 3;
	sig |= (uint32_t)gstate.getBlendFuncB() << 7;
	sig |= (gstate.isDepthTestEnabled() ? 1u : 0u) << 11;
	sig |= (gstate.isDepthWriteEnabled() ? 1u : 0u) << 12;
	sig |= (uint32_t)gstate.getDepthTestFunction() << 13;
	sig |= (uint32_t)gstate.getCullMode() << 16;
	sig |= (uint32_t)gstate.getTextureFormat() << 17;
	sig |= (gstate.isAlphaTestEnabled() ? 1u : 0u) << 21;
	// Two materials can match on every piece of state above and still come from different textures,
	// which is exactly the case for text drawn over a particle effect. The bound texture is mixed in
	// rather than packed, since its address is 24 bits by itself.
	const uint32_t tex = (uint32_t)(gstate.getTextureAddress(0) >> 4) ^
		((uint32_t)gstate.getTextureWidth(0) << 8) ^ ((uint32_t)gstate.getTextureHeight(0) << 16);
	sig ^= tex * 2654435761u;
	return sig;
}

static const char *TypePrefix() {
	return type == SHADER_TYPE_FRAGMENT ? "PS" : "VS";
}

// One folder per game. A shader key is only meaningful for the game that produced it, and two games
// can easily use the same key: a shared file would let the second game's rule replace the first one's,
// or silently hold a draw flat in a game it was never meant for.
static std::string GameSuffix() {
	const std::string id = g_paramSFO.GetDiscID();
	return id.empty() ? std::string("none") : id;
}

static Path HuntDir() {
	return GetSysDirectory(DIRECTORY_PSP) / "hunt" / GameSuffix();
}

static Path GatesPath() {
	return HuntDir() / "gates.txt";
}

static Path PsStereoPath() {
	return HuntDir() / "ps_stereo.txt";
}

static Path VsStereoPath() {
	return HuntDir() / "vs_stereo.txt";
}

static Path PsFlatPath() {
	return HuntDir() / "ps_flat.txt";
}

static Path PsSigPath() {
	return HuntDir() / "ps_sig.txt";
}

static Path PsSigStereoPath() {
	return HuntDir() / "ps_sig_stereo.txt";
}

static Path PsSigDepthPath() {
	return HuntDir() / "ps_sig_depth.txt";
}

// One 16-digit hex ID per line. Read once, rewritten whenever a key toggles an entry.
static void LoadIds(const Path &path, bool *loaded, std::vector<uint64_t> *list, const char *what) {
	if (*loaded) {
		return;
	}
	*loaded = true;
	std::string text;
	if (!File::ReadTextFileToString(path, &text)) {
		return;
	}
	size_t pos = 0;
	while (pos < text.size()) {
		size_t end = text.find_first_of("\r\n", pos);
		if (end == std::string::npos) {
			end = text.size();
		}
		const std::string line = text.substr(pos, end - pos);
		pos = end + 1;
		if (!line.empty()) {
			list->push_back(strtoull(line.c_str(), nullptr, 16));
		}
	}
	INFO_LOG(Log::G3D, "Shader hunt: %d %s", (int)list->size(), what);
}

static void SaveIds(const Path &path, const std::vector<uint64_t> &list) {
	File::CreateFullPath(HuntDir());
	std::string text;
	for (uint64_t id : list) {
		text += StringFromFormat("%016llX\n", (unsigned long long)id);
	}
	if (!File::WriteStringToFile(true, text, path)) {
		WARN_LOG(Log::G3D, "Shader hunt: failed to write %s", path.ToCString().c_str());
	}
}

// Returns true if the ID was added, false if it was removed.
static bool ToggleId(std::vector<uint64_t> *list, uint64_t value) {
	auto it = std::find(list->begin(), list->end(), value);
	if (it == list->end()) {
		list->push_back(value);
		return true;
	}
	list->erase(it);
	return false;
}

static bool EraseId(std::vector<uint64_t> *list, uint64_t value) {
	auto it = std::find(list->begin(), list->end(), value);
	if (it == list->end()) {
		return false;
	}
	list->erase(it);
	return true;
}

bool GateVs(uint64_t vsId) {
	LoadGates();
	// The saved keys leave out the bits that describe the host GPU, so a rule recorded on one device
	// applies on another one with different capabilities.
	const uint64_t key = PortableVSKey(vsId);
	for (uint64_t id : gates) {
		if (id == key) {
			static uint64_t logged = 0;
			if (logged != vsId) {
				logged = vsId;
				INFO_LOG(Log::G3D, "Shader hunt: gating VS %016llX out of the stereo offset", (unsigned long long)vsId);
			}
			return true;
		}
	}
	return false;
}

bool PsWantsStereo(uint64_t fsId) {
	LoadPsStereoIds();
	return std::find(psStereo.begin(), psStereo.end(), PortableFSKey(fsId)) != psStereo.end();
}

bool VsWantsStereo(uint64_t vsId) {
	LoadVsStereoIds();
	return std::find(vsStereo.begin(), vsStereo.end(), PortableVSKey(vsId)) != vsStereo.end();
}

// Pulls the whole selected vertex shader into the offset, whatever the projection says about its draws.
// Key 6 does this whenever the readout is on the vertex list, and key 7 is the same rule on a key of its
// own, so both go through here.
static void ToggleWholeVsStereo() {
	if (index < 0 || index >= (int)ids.size()) {
		hint = "PICK A VERTEX SHADER: 4 THEN 1-2";
		WARN_LOG(Log::G3D, "Shader hunt: forcing the stereo offset is per vertex shader, press 4 to switch");
		return;
	}
	if (GateVs(IdValue(ids[index]))) {
		// A gated vertex shader is compiled without the offset code, so forcing it would do nothing.
		hint = "THIS VS IS GATED: PRESS 8";
		WARN_LOG(Log::G3D, "Shader hunt: this vertex shader is gated, press 8 to ungate it first");
		return;
	}
	LoadIds(VsStereoPath(), &vsStereoLoaded, &vsStereo, "vertex shaders forced into the stereo offset");
	const bool added = ToggleId(&vsStereo, PortableVSKey(IdValue(ids[index])));
	SaveIds(VsStereoPath(), vsStereo);
	INFO_LOG(Log::G3D, "Shader hunt: %d vertex shaders forced into the stereo offset (%s)", (int)vsStereo.size(), added ? "added" : "removed");
	hint = added ? "VS STEREO ON" : "VS STEREO OFF";
	BuildLabel();
}

bool PsWantsFlat(uint64_t fsId) {
	LoadPsFlatIds();
	return std::find(psFlat.begin(), psFlat.end(), PortableFSKey(fsId)) != psFlat.end();
}

// "<16 hex vs> <16 hex ps> <8 hex signature>" per line. Not the plain ID list: a rule is about one
// draw of one material, and the same pixel shader is drawn by both text and particles.
static void LoadPsSig(const Path &path, bool *loaded, std::vector<PsSigEntry> *list, const char *what) {
	if (*loaded) {
		return;
	}
	*loaded = true;
	std::string text;
	if (!File::ReadTextFileToString(path, &text)) {
		return;
	}
	size_t pos = 0;
	while (pos < text.size()) {
		size_t end = text.find_first_of("\r\n", pos);
		if (end == std::string::npos) {
			end = text.size();
		}
		const std::string line = text.substr(pos, end - pos);
		pos = end + 1;
		const char *p = line.c_str();
		char *keyEnd = nullptr;
		char *sigEnd = nullptr;
		const unsigned long long vs = strtoull(p, &keyEnd, 16);
		const unsigned long long fs = strtoull(keyEnd, &sigEnd, 16);
		const unsigned long long sig = strtoull(sigEnd, nullptr, 16);
		if (keyEnd && sigEnd && keyEnd != p && sigEnd != keyEnd) {
			list->push_back({ (uint64_t)vs, (uint64_t)fs, (uint32_t)sig });
		}
	}
	INFO_LOG(Log::G3D, "Shader hunt: %d draw states %s", (int)list->size(), what);
}

static void SavePsSig(const Path &path, const std::vector<PsSigEntry> &list) {
	File::CreateFullPath(HuntDir());
	std::string text;
	for (const PsSigEntry &entry : list) {
		text += StringFromFormat("%016llX %016llX %08llX\n", (unsigned long long)entry.vs, (unsigned long long)entry.fs, (unsigned long long)entry.sig);
	}
	if (!File::WriteStringToFile(true, text, path)) {
		WARN_LOG(Log::G3D, "Shader hunt: failed to write %s", path.ToCString().c_str());
	}
}

// The walk's selection: one draw of the same pixel shader, told apart by the state it is drawn with.
static void LoadFlatSigs() {
	if (psSigLoaded) {
		return;
	}
	LoadPsSig(PsSigPath(), &psSigLoaded, &psSig, "kept flat");
}

static void LoadStereoSigs() {
	if (psSigStereoLoaded) {
		return;
	}
	LoadPsSig(PsSigStereoPath(), &psSigStereoLoaded, &psSigStereo, "forced into the stereo offset");
}

static void LoadDepthSigs() {
	if (psSigDepthLoaded) {
		return;
	}
	LoadPsSig(PsSigDepthPath(), &psSigDepthLoaded, &psSigDepth, "following the depth");
}

static void LoadGates() {
	if (gatesLoaded) {
		return;
	}
	LoadIds(GatesPath(), &gatesLoaded, &gates, "gated vertex shaders");
}

static void LoadPsStereoIds() {
	if (psStereoLoaded) {
		return;
	}
	LoadIds(PsStereoPath(), &psStereoLoaded, &psStereo, "pixel shaders wanting the stereo offset");
}

static void LoadVsStereoIds() {
	if (vsStereoLoaded) {
		return;
	}
	LoadIds(VsStereoPath(), &vsStereoLoaded, &vsStereo, "vertex shaders forced into the stereo offset");
}

static void LoadPsFlatIds() {
	if (psFlatLoaded) {
		return;
	}
	LoadIds(PsFlatPath(), &psFlatLoaded, &psFlat, "pixel shaders kept out of the stereo offset");
}

void BeginFrame() {
	walkKinds.swap(nextKinds);
	nextKinds.clear();
	walkFullLogged = false;
}

static void RecordLastDraw(uint64_t fsKey, uint32_t sig) {
	for (LastDrawState &state : lastDraws) {
		if (state.key == fsKey) {
			state.sig = sig;
			return;
		}
	}
	if (lastDraws.size() < kMaxLastDraws) {
		lastDraws.push_back({ fsKey, sig });
	}
}

static void CycleSig(int delta) {
	if (walkKinds.empty()) {
		return;
	}
	sigIndex = (sigIndex + delta + (int)walkKinds.size()) % (int)walkKinds.size();
	BuildLabel();
}

// Whether a per-draw key (5, 6, 8) has a draw to name. The walk only lists the draws of the selected
// shader made since it was turned on, so an icon that is off screen at that moment leaves nothing to
// step onto, and the key would do nothing for a reason the user cannot see.
static bool WalkHasDraw() {
	if (!sigMode) {
		return false;
	}
	if (walkKinds.empty()) {
		hint = "WALK ON: NO DRAW YET, SHOW IT";
		return false;
	}
	if (sigIndex >= (int)walkKinds.size()) {
		sigIndex = 0;
	}
	return true;
}

// False when no draw with this shader has been seen yet, which is what key 9 needs to say.
static bool LastDrawStateOf(uint64_t fsId, uint32_t *sig) {
	const uint64_t key = PortableFSKey(fsId);
	for (const LastDrawState &state : lastDraws) {
		if (state.key == key) {
			*sig = state.sig;
			return true;
		}
	}
	return false;
}

bool PsSigFlat(uint64_t vsId, uint64_t fsId, uint32_t sig) {
	LoadFlatSigs();
	const uint64_t vs = PortableVSKey(vsId);
	const uint64_t key = PortableFSKey(fsId);
	for (const PsSigEntry &entry : psSig) {
		if (entry.vs == vs && entry.fs == key && entry.sig == sig) {
			return true;
		}
	}
	return false;
}

// The same check without the vertex shader, for the readout only: it has no draw to ask about.
bool PsSigFlatAny(uint64_t fsId, uint32_t sig) {
	LoadFlatSigs();
	const uint64_t key = PortableFSKey(fsId);
	for (const PsSigEntry &entry : psSig) {
		if (entry.fs == key && entry.sig == sig) {
			return true;
		}
	}
	return false;
}

bool PsSigWantsStereo(uint64_t vsId, uint64_t fsId, uint32_t sig) {
	LoadStereoSigs();
	const uint64_t vs = PortableVSKey(vsId);
	const uint64_t key = PortableFSKey(fsId);
	for (const PsSigEntry &entry : psSigStereo) {
		if (entry.vs == vs && entry.fs == key && entry.sig == sig) {
			return true;
		}
	}
	return false;
}

// The same check without the vertex shader, for the readout.
static bool PsSigStereoAny(uint64_t fsId, uint32_t sig) {
	LoadStereoSigs();
	const uint64_t key = PortableFSKey(fsId);
	for (const PsSigEntry &entry : psSigStereo) {
		if (entry.fs == key && entry.sig == sig) {
			return true;
		}
	}
	return false;
}

bool PsSigWantsDepth(uint64_t vsId, uint64_t fsId, uint32_t sig) {
	LoadDepthSigs();
	const uint64_t vs = PortableVSKey(vsId);
	const uint64_t key = PortableFSKey(fsId);
	for (const PsSigEntry &entry : psSigDepth) {
		if (entry.vs == vs && entry.fs == key && entry.sig == sig) {
			return true;
		}
	}
	return false;
}

static bool PsSigDepthAny(uint64_t fsId, uint32_t sig) {
	LoadDepthSigs();
	const uint64_t key = PortableFSKey(fsId);
	for (const PsSigEntry &entry : psSigDepth) {
		if (entry.fs == key && entry.sig == sig) {
			return true;
		}
	}
	return false;
}

bool WantsSceneDepth() {
	LoadDepthSigs();
	return !psSigDepth.empty();
}

float SceneDepthW() {
	return sceneDepthW;
}

float SceneDepthWAt(float u, float v) {
	if (!sceneDepthGridValid) {
		return 0.0f;
	}
	int gx = (int)(u * kDepthGrid);
	int gy = (int)(v * kDepthGrid);
	gx = std::min(std::max(gx, 0), kDepthGrid - 1);
	gy = std::min(std::max(gy, 0), kDepthGrid - 1);
	return sceneDepthGrid[gy * kDepthGrid + gx];
}

void NoteSceneProjection(const float *proj, float vpScaleZ, float vpOffsetZ) {
	sceneProjZ[0] = proj[10];
	sceneProjZ[1] = proj[11];
	sceneProjZ[2] = proj[14];
	sceneProjZ[3] = proj[15];
	sceneVpScaleZ = vpScaleZ;
	sceneVpOffsetZ = vpOffsetZ;
}

// What the last depth samples turned into. A tagged draw that does not visibly follow the depth and
// one whose sample decodes to nothing look the same from the picture, so the numbers go in the hunt
// folder where they can be read without a log.
static int depthProbeCountdown = 0;
static std::vector<std::string> depthProbeLines;

static int depthGeomWrites = 0;
static int depthClearWrites = 0;
static int depthReads = 0;

void NoteDepthDraw(bool writing, bool clearing) {
	if (writing) {
		if (clearing) {
			depthClearWrites++;
		} else {
			depthGeomWrites++;
		}
	} else {
		depthReads++;
	}
}

std::string TakeDepthDrawCounts() {
	// Counts, not flags: "write" alone cannot tell the one draw that sets a pass up from a frame full of
	// geometry, and a buffer that only ever gets cleared reads back exactly like one read wrong.
	std::string s = StringFromFormat("depth draws write %d clear %d read %d", depthGeomWrites, depthClearWrites, depthReads);
	depthGeomWrites = 0;
	depthClearWrites = 0;
	depthReads = 0;
	return s;
}

void WriteDepthProbe(const std::string &line) {
	depthProbeLines.push_back(line);
	if (depthProbeLines.size() > 12) {
		depthProbeLines.erase(depthProbeLines.begin());
	}
	File::CreateFullPath(HuntDir());
	std::string text;
	for (const std::string &entry : depthProbeLines) {
		text += entry;
		text += "\n";
	}
	File::WriteStringToFile(true, text, HuntDir() / "depth_probe.txt");
}

// The buffer holds the PSP's z: clip z through the viewport's z transform, in 0..65535. Undoing that
// and then the projection gives the clip w of the surface there.
static float DecodeDepthW(uint16_t depth) {
	if (sceneVpScaleZ == 0.0f || sceneProjZ[1] == 0.0f) {
		return 0.0f;
	}
	const float ndcZ = ((float)depth - sceneVpOffsetZ) / sceneVpScaleZ;
	const float denom = ndcZ * sceneProjZ[1] - sceneProjZ[0];
	if (fabsf(denom) < 1e-9f) {
		return 0.0f;
	}
	const float w = (sceneProjZ[2] * sceneProjZ[1] - sceneProjZ[3] * sceneProjZ[0]) / denom;
	return (w > 0.01f && w < 1e5f) ? w : 0.0f;
}

void SetSceneDepthGrid(const uint16_t *depths, int validTexels) {
	// A few frames of smoothing per texel: the offset is applied to a sprite, so a raw sample makes it
	// jitter sideways. A large jump is a camera cut rather than jitter and snaps instead. A texel that
	// stays empty (the sky, or a buffer nothing was written to) is let go after a while rather than
	// keeping a stale depth forever, which matters once characters move off it.
	for (int i = 0; i < kDepthGrid * kDepthGrid; i++) {
		const float w = DecodeDepthW(depths[i]);
		if (w <= 0.0f) {
			if (sceneDepthGrid[i] > 0.0f && ++sceneDepthGridMisses[i] > 20) {
				sceneDepthGrid[i] = 0.0f;
			}
			continue;
		}
		sceneDepthGridMisses[i] = 0;
		float &slot = sceneDepthGrid[i];
		const bool cut = slot <= 0.0f || w > slot * 2.0f || w < slot * 0.5f;
		slot = cut ? w : slot + (w - slot) * 0.2f;
	}

	// The middle four, and the second nearest of them: one texel of the aim point often holds a speck
	// of something nearer than what the draw is meant to sit on.
	const int mid = kDepthGrid / 2;
	const int centre[4] = { (mid - 1) * kDepthGrid + (mid - 1), (mid - 1) * kDepthGrid + mid, mid * kDepthGrid + (mid - 1), mid * kDepthGrid + mid };
	float centreW[4];
	int n = 0;
	for (int i = 0; i < 4; i++) {
		const float w = sceneDepthGrid[centre[i]];
		if (w > 0.0f) {
			centreW[n++] = w;
		}
	}

	if (validTexels > 0) {
		sceneDepthGridValid = true;
		sceneDepthGridMissCount = 0;
	} else if (++sceneDepthGridMissCount > 120) {
		// Long enough that a buffer only readable every so often still counts as readable.
		sceneDepthGridValid = false;
		sceneDepthGridMissCount = 0;
	}

	if (!sceneDepthGridValid) {
		sceneDepthW = 0.0f;
		return;
	}
	// The middle of the picture, for a draw whose scissor covers the whole screen: nothing says where
	// that one is, so it gets the same reading a crosshair would.
	sceneDepthW = 0.0f;
	if (n > 0) {
		const int at = std::min(1, n - 1);
		std::nth_element(centreW, centreW + at, centreW + n);
		sceneDepthW = centreW[at];
	}
}

// DebugGetShaderIDs returns the raw bytes of the 64-bit shader ID, not text.
static std::string IdToHex(const std::string &id) {
	uint64_t value = 0;
	memcpy(&value, id.data(), id.size() < sizeof(value) ? id.size() : sizeof(value));
	return StringFromFormat("%016llX", (unsigned long long)value);
}

// The game may have compiled more shaders since the last look, so re-fetch each time.
static void Refresh() {
	ids = gpu ? gpu->DebugGetShaderIDs(type) : std::vector<std::string>();
	if (index >= (int)ids.size()) {
		index = (int)ids.size() - 1;
	}
}

static uint64_t IdValue(const std::string &id) {
	uint64_t value = 0;
	memcpy(&value, id.data(), id.size() < sizeof(value) ? id.size() : sizeof(value));
	return value;
}

static void BuildLabel() {
	if (index < 0 || index >= (int)ids.size()) {
		label = StringFromFormat("HUNT %s -/- R%d PRESS 1-2", TypePrefix(), round);
		if (!hint.empty()) {
			label = hint + " | " + label;
		}
		return;
	}
	const uint64_t value = IdValue(ids[index]);
	const bool gated = type == SHADER_TYPE_VERTEX && GateVs(value);
	const bool wantsStereo = type == SHADER_TYPE_FRAGMENT ? PsWantsStereo(value) : VsWantsStereo(value);
	const bool flat = type == SHADER_TYPE_FRAGMENT && PsWantsFlat(value);
	// SIG means the state of the last draw with this shader is the one held flat, which is what key 9
	// records: not the whole shader, only the material in front of the user when the key was pressed.
	bool sigFlat = false;
	if (type == SHADER_TYPE_FRAGMENT) {
		uint32_t sig = 0;
		sigFlat = LastDrawStateOf(value, &sig) && PsSigFlatAny(value, sig);
	}
	// Outside the walk every draw of the selected pixel shader is dropped, so the readout says SKIP. In
	// the walk only the one state being stepped onto is dropped, which the WALK part shows.
	label = StringFromFormat("HUNT %s %d/%d R%d id=%s%s%s%s%s%s", TypePrefix(), index + 1, (int)ids.size(), round, IdToHex(ids[index]).c_str(), gated ? " GATE" : "", wantsStereo ? " STEREO" : "", flat ? " FLAT" : "", sigFlat ? " SIG" : "", sigMode ? "" : " SKIP");
	if (sigMode) {
		const int count = (int)walkKinds.size();
		const int at = count > 0 && sigIndex < count ? sigIndex : 0;
		const uint32_t shown = count > 0 ? walkKinds[at].sig : 0u;
		// The work of telling two draws apart is done by the pair, so the readout shows both halves of it:
		// whichever one was selected, the other is what the walk varies.
		const uint64_t fsShown = count > 0 ? walkKinds[at].fs : 0;
		const unsigned long long vsShown = count > 0 ? (unsigned long long)(walkKinds[at].vs & 0xFFFFull) : 0;
		// A following draw with no usable sample falls back to exactly what STEREO gives it, so the
		// readout says which of the two is happening rather than leaving the two keys looking the same.
		const bool hasDepth = count > 0 && PsSigDepthAny(fsShown, shown);
		const bool depthLive = SceneDepthW() > 0.0f || SceneDepthWAt(0.5f, 0.5f) > 0.0f;
		label += StringFromFormat(" | WALK %d/%d vs%04llX %08X%s%s%s", at + 1, count, vsShown, shown,
			count > 0 && PsSigFlatAny(fsShown, shown) ? " FLAT" : "",
			count > 0 && PsSigStereoAny(fsShown, shown) ? " STEREO" : "",
			hasDepth ? (depthLive ? " DEPTH" : " DEPTH-NOSAMPLE") : "");
		if (count == 0) {
			label += " | WAIT: THIS SHADER NOT DRAWN";
		}
	}
	// What the key did goes first: the line already runs long, and the end of it is what falls off the
	// screen.
	if (!hint.empty()) {
		label = hint + " | " + label;
	}
}

static void Step(int delta) {
	if (ids.empty()) {
		return;
	}
	if (index < 0) {
		index = delta > 0 ? 0 : (int)ids.size() - 1;
	} else {
		index += delta;
		if (index >= (int)ids.size()) {
			index = 0;
			round++;
		} else if (index < 0) {
			index = (int)ids.size() - 1;
			round++;
		}
	}
	Refresh();
	// A different pixel shader has a different set of draws, so the walk list starts again.
	walkKinds.clear();
	nextKinds.clear();
	sigIndex = 0;
	BuildLabel();
}

static void DumpSelected() {
	if (!gpu || index < 0 || index >= (int)ids.size()) {
		return;
	}
	const std::string id = ids[index];
	const std::string hex = IdToHex(id);
	const std::string source = gpu->DebugGetShaderString(id, type, SHADER_STRING_SOURCE_CODE);
	if (source.empty()) {
		WARN_LOG(Log::G3D, "Shader hunt: no source for %s", hex.c_str());
		return;
	}
	const std::string desc = gpu->DebugGetShaderString(id, type, SHADER_STRING_SHORT_DESC);

	const Path dir = HuntDir();
	File::CreateFullPath(dir);
	const char *prefix = type == SHADER_TYPE_FRAGMENT ? "ps" : "vs";
	const Path sourcePath = dir / StringFromFormat("%s_%s.glsl", prefix, hex.c_str());
	const Path descPath = dir / StringFromFormat("%s_%s.txt", prefix, hex.c_str());
	if (!File::WriteStringToFile(false, source, sourcePath) || !File::WriteStringToFile(false, desc, descPath)) {
		WARN_LOG(Log::G3D, "Shader hunt: failed to write %s", sourcePath.ToCString().c_str());
		return;
	}
	hits++;
	INFO_LOG(Log::G3D, "Shader hunt: wrote %s (HIT %d)", sourcePath.ToCString().c_str(), hits);
	label += StringFromFormat(" HIT %d", hits);
}

void Key(int keyCode) {
	// The number row and the numpad both work, so this does not depend on the keyboard.
	if (keyCode >= NKCODE_NUMPAD_0 && keyCode <= NKCODE_NUMPAD_9) {
		keyCode = NKCODE_0 + (keyCode - NKCODE_NUMPAD_0);
	}
	// A key that does nothing says why on the readout: the log is not visible while playing, and a key
	// that silently declines looks the same as one that is not wired up.
	hint.clear();
	switch (keyCode) {
	case NKCODE_0:
		visible = !visible;
		// Opening starts from nothing selected, so the picture only changes once a shader is picked.
		index = -1;
		round = 0;
		if (visible) {
			Refresh();
			BuildLabel();
		}
		break;
	case NKCODE_1:
		if (visible) {
			if (sigMode) {
				CycleSig(-1);
			} else {
				Step(-1);
			}
		}
		break;
	case NKCODE_2:
		if (visible) {
			if (sigMode) {
				CycleSig(1);
			} else {
				Step(1);
			}
		}
		break;
	case NKCODE_3:
		if (visible) {
			DumpSelected();
		}
		break;
	case NKCODE_4:
		if (visible) {
			type = type == SHADER_TYPE_FRAGMENT ? SHADER_TYPE_VERTEX : SHADER_TYPE_FRAGMENT;
			// The walk list belongs to one pixel shader, so it does not survive a change of selection.
			walkKinds.clear();
			nextKinds.clear();
			sigIndex = 0;
			Refresh();
			BuildLabel();
		}
		break;
	case NKCODE_5:
		if (!visible) {
			break;
		}
		if (WalkHasDraw()) {
			// Following the depth belongs to one draw, the way key 6 and key 8 pick one out. The rule
			// names the draw by its shader pair and its state, so it does not matter whether the draw was
			// found through its pixel shader or its vertex shader.
			LoadDepthSigs();
			const uint64_t vs = walkKinds[sigIndex].vs;
			const uint64_t key = walkKinds[sigIndex].fs;
			const uint32_t sig = walkKinds[sigIndex].sig;
			auto it = std::find_if(psSigDepth.begin(), psSigDepth.end(), [vs, key, sig](const PsSigEntry &entry) {
				return entry.vs == vs && entry.fs == key && entry.sig == sig;
			});
			const bool added = it == psSigDepth.end();
			if (added) {
				psSigDepth.push_back({ vs, key, sig });
				// One draw cannot have both a fixed offset and one that follows the picture; the
				// rule recorded last wins, so drop the other.
				LoadStereoSigs();
				auto stereo = std::find_if(psSigStereo.begin(), psSigStereo.end(), [vs, key, sig](const PsSigEntry &entry) {
					return entry.vs == vs && entry.fs == key && entry.sig == sig;
				});
				if (stereo != psSigStereo.end()) {
					psSigStereo.erase(stereo);
					SavePsSig(PsSigStereoPath(), psSigStereo);
				}
			} else {
				psSigDepth.erase(it);
			}
			SavePsSig(PsSigDepthPath(), psSigDepth);
			INFO_LOG(Log::G3D, "Shader hunt: %d draw states following the depth (%s, state %08X)", (int)psSigDepth.size(), added ? "added" : "removed", sig);
			hint = added ? "DEPTH ON" : "DEPTH OFF";
			BuildLabel();
			break;
		}
		if (!sigMode) {
			// Following the depth is the one per-draw key: it names a draw in the walk. Holding a whole
			// shader out of the offset is key 8, and pulling a whole one into it is key 6.
			hint = "NEED WALK: PRESS 9";
			WARN_LOG(Log::G3D, "Shader hunt: following the depth is per draw, press 9 for the draw walk");
		}
		break;
	case NKCODE_6:
		if (!visible) {
			break;
		}
		if (WalkHasDraw()) {
			// Inside the walk this forces one draw into the offset, the way key 8 holds one flat. The
			// shader pair on its own cannot say it: every draw of it would take the offset. Works
			// whichever shader the walk was entered through.
			{
				LoadStereoSigs();
				const uint64_t vs = walkKinds[sigIndex].vs;
				const uint64_t key = walkKinds[sigIndex].fs;
				const uint32_t sig = walkKinds[sigIndex].sig;
				auto it = std::find_if(psSigStereo.begin(), psSigStereo.end(), [vs, key, sig](const PsSigEntry &entry) {
					return entry.vs == vs && entry.fs == key && entry.sig == sig;
				});
				const bool added = it == psSigStereo.end();
				if (added) {
					psSigStereo.push_back({ vs, key, sig });
					// One draw cannot both take the offset and be held flat; the flat rule wins, so drop it.
					LoadFlatSigs();
					auto flat = std::find_if(psSig.begin(), psSig.end(), [vs, key, sig](const PsSigEntry &entry) {
						return entry.vs == vs && entry.fs == key && entry.sig == sig;
					});
					if (flat != psSig.end()) {
						psSig.erase(flat);
						SavePsSig(PsSigPath(), psSig);
					}
					// A fixed offset and one that follows the picture cannot both hold either.
					LoadDepthSigs();
					auto depth = std::find_if(psSigDepth.begin(), psSigDepth.end(), [vs, key, sig](const PsSigEntry &entry) {
						return entry.vs == vs && entry.fs == key && entry.sig == sig;
					});
					if (depth != psSigDepth.end()) {
						psSigDepth.erase(depth);
						SavePsSig(PsSigDepthPath(), psSigDepth);
					}
				} else {
					psSigStereo.erase(it);
				}
				SavePsSig(PsSigStereoPath(), psSigStereo);
				INFO_LOG(Log::G3D, "Shader hunt: %d draw states forced into the stereo offset (%s, state %08X)", (int)psSigStereo.size(), added ? "added" : "removed", sig);
				hint = added ? "STEREO ON" : "STEREO OFF";
				BuildLabel();
				break;
			}
		}
		if (sigMode) {
			// In the walk this key is about the one draw, so with nothing to name it does nothing rather
			// than quietly widening to the whole shader.
			break;
		}
		if (index < 0 || index >= (int)ids.size()) {
			// Outside the walk this pulls the whole selected shader into the offset.
			hint = "PICK A SHADER: 1 OR 2";
			WARN_LOG(Log::G3D, "Shader hunt: the whole-shader offset needs a shader selected, press 1 or 2");
			break;
		}
		if (type == SHADER_TYPE_VERTEX) {
			// The offset is compiled into the vertex shader anyway, so the whole-shader rule for it is
			// the same one key 7 writes.
			ToggleWholeVsStereo();
			break;
		}
		{
			LoadIds(PsStereoPath(), &psStereoLoaded, &psStereo, "pixel shaders wanting the stereo offset");
			const uint64_t key = PortableFSKey(IdValue(ids[index]));
			const bool added = ToggleId(&psStereo, key);
			if (added) {
				// Asking for the offset and refusing it cannot both hold; the refusal wins, so drop it.
				LoadIds(PsFlatPath(), &psFlatLoaded, &psFlat, "pixel shaders kept out of the stereo offset");
				if (EraseId(&psFlat, key)) {
					SaveIds(PsFlatPath(), psFlat);
				}
			}
			SaveIds(PsStereoPath(), psStereo);
			INFO_LOG(Log::G3D, "Shader hunt: %d pixel shaders wanting the stereo offset (%s)", (int)psStereo.size(), added ? "added" : "removed");
			hint = added ? "PS STEREO ON" : "PS STEREO OFF";
			BuildLabel();
		}
		break;
	case NKCODE_8:
		if (!visible) {
			break;
		}
		if (WalkHasDraw()) {
			// Inside the state walk this holds one draw flat, which is the only way to separate two
			// draws that share the whole shader pair. Works whichever shader the walk was entered
			// through.
			{
				LoadFlatSigs();
				const uint64_t vs = walkKinds[sigIndex].vs;
				const uint64_t key = walkKinds[sigIndex].fs;
				const uint32_t sig = walkKinds[sigIndex].sig;
				auto it = std::find_if(psSig.begin(), psSig.end(), [vs, key, sig](const PsSigEntry &entry) {
					return entry.vs == vs && entry.fs == key && entry.sig == sig;
				});
				const bool added = it == psSig.end();
				if (added) {
					psSig.push_back({ vs, key, sig });
					// Flat wins over the offset, so the opposite rule for this draw would never do anything.
					LoadStereoSigs();
					auto stereo = std::find_if(psSigStereo.begin(), psSigStereo.end(), [vs, key, sig](const PsSigEntry &entry) {
						return entry.vs == vs && entry.fs == key && entry.sig == sig;
					});
					if (stereo != psSigStereo.end()) {
						psSigStereo.erase(stereo);
						SavePsSig(PsSigStereoPath(), psSigStereo);
					}
				} else {
					psSig.erase(it);
				}
				SavePsSig(PsSigPath(), psSig);
				INFO_LOG(Log::G3D, "Shader hunt: %d draw states kept flat (%s, state %08X)", (int)psSig.size(), added ? "added" : "removed", sig);
				hint = added ? "FLAT ON" : "FLAT OFF";
				BuildLabel();
				break;
			}
		}
		if (sigMode) {
			// In the walk this key is about the one draw, so with nothing to name it does nothing rather
			// than quietly widening to the whole shader.
			break;
		}
		if (index < 0 || index >= (int)ids.size()) {
			// Outside the walk this holds the whole selected shader flat.
			hint = "PICK A SHADER: 1 OR 2";
			WARN_LOG(Log::G3D, "Shader hunt: holding a whole shader flat needs a shader selected, press 1 or 2");
			break;
		}
		if (type == SHADER_TYPE_VERTEX) {
			// A vertex shader holds flat by being compiled without the offset at all, which is the gate
			// list; a pixel shader one is a uniform, so it has a list of its own below.
			LoadIds(GatesPath(), &gatesLoaded, &gates, "gated vertex shaders");
			const bool added = ToggleId(&gates, PortableVSKey(IdValue(ids[index])));
			SaveIds(GatesPath(), gates);
			INFO_LOG(Log::G3D, "Shader hunt: %d gated vertex shaders (%s)", (int)gates.size(), added ? "added" : "removed");
			hint = added ? "GATE ON" : "GATE OFF";
			BuildLabel();
			break;
		}
		{
			LoadIds(PsFlatPath(), &psFlatLoaded, &psFlat, "pixel shaders kept out of the stereo offset");
			const uint64_t key = PortableFSKey(IdValue(ids[index]));
			const bool added = ToggleId(&psFlat, key);
			if (added) {
				LoadIds(PsStereoPath(), &psStereoLoaded, &psStereo, "pixel shaders wanting the stereo offset");
				if (EraseId(&psStereo, key)) {
					SaveIds(PsStereoPath(), psStereo);
				}
			}
			SaveIds(PsFlatPath(), psFlat);
			INFO_LOG(Log::G3D, "Shader hunt: %d pixel shaders kept out of the stereo offset (%s)", (int)psFlat.size(), added ? "added" : "removed");
			hint = added ? "PS FLAT ON" : "PS FLAT OFF";
			BuildLabel();
		}
		break;
	case NKCODE_7:
		if (!visible) {
			break;
		}
		if (type != SHADER_TYPE_VERTEX) {
			// The same rule key 6 applies to a selected vertex shader, on a key of its own: the offset is
			// decided per draw, and this forces it for every draw of the shader.
			hint = "PICK A VERTEX SHADER: 4 THEN 1-2";
			WARN_LOG(Log::G3D, "Shader hunt: forcing the stereo offset is per vertex shader, press 4 to switch");
			break;
		}
		ToggleWholeVsStereo();
		break;
	case NKCODE_9:
		if (!visible) {
			break;
		}
		if (index < 0 || index >= (int)ids.size()) {
			// Walking the draws of one shader needs a shader selected first.
			hint = "PICK A SHADER: 1 OR 2";
			WARN_LOG(Log::G3D, "Shader hunt: picking one draw apart needs a shader selected, press 1 or 2");
			break;
		}
		sigMode = !sigMode;
		sigIndex = 0;
		walkKinds.clear();
		nextKinds.clear();
		walkFullLogged = false;
		walkListLogsLeft = 64;
		walkSkipLogsLeft = 64;
		hint = sigMode ? "WALK ON" : "WALK OFF";
		// The list is rebuilt from the draws made after this point, so only the material on screen now
		// can be stepped onto.
		INFO_LOG(Log::G3D, "Shader hunt: draw state walk %s for %s %016llX", sigMode ? "on" : "off", TypePrefix(),
			(unsigned long long)(type == SHADER_TYPE_FRAGMENT ? PortableFSKey(IdValue(ids[index])) : PortableVSKey(IdValue(ids[index]))));
		BuildLabel();
		break;
	default:
		break;
	}
}

const std::string &Label() {
	return label;
}

bool Visible() {
	return visible;
}

bool Skip(uint64_t vs, uint64_t fs) {
	if (!visible || index < 0 || index >= (int)ids.size()) {
		return false;
	}
	const uint32_t sig = DrawStateSignature();
	const uint64_t fsKey = PortableFSKey(fs);
	const uint64_t vsKey = PortableVSKey(vs);
	// The readout's SIG flag names the state of the last draw with this shader, and while the overlay
	// is open every draw comes through here.
	RecordLastDraw(fsKey, sig);
	const uint64_t selected = IdValue(ids[index]);
	if (type != SHADER_TYPE_FRAGMENT) {
		// A gated shader is compiled without the stereo bit, so the readout's ID has one more bit set.
		const uint64_t mask = ~(1ull << VS_BIT_SIMPLE_STEREO);
		if ((vs & mask) != (selected & mask)) {
			return false;
		}
		if (!sigMode) {
			return true;
		}
	} else {
		if (!sigMode) {
			return fs == selected;
		}
		if (fsKey != PortableFSKey(selected)) {
			return false;
		}
	}
	// Only the selected draw is dropped, so the difference between two draws of the same shader shows.
	// The walk is the same whichever shader it was entered through: an icon is often told apart by its
	// vertex shader while sharing the pixel shader with the rest of the HUD, and the reverse happens too.
	const bool skip = sigIndex < (int)walkKinds.size() && walkKinds[sigIndex].vs == vsKey && walkKinds[sigIndex].fs == fsKey && walkKinds[sigIndex].sig == sig;
	if (skip && walkSkipLogsLeft > 0) {
		walkSkipLogsLeft--;
		INFO_LOG(Log::G3D, "Shader hunt: walk skips state %d (vs %016llX state %08X)", sigIndex + 1, (unsigned long long)vsKey, sig);
	}
	// Recorded even when it is being skipped: a draw that is left out of the list would shift every
	// later state onto a different entry, and the next frame would skip the wrong one (or none, which
	// made the element flicker).
	bool recorded = false;
	for (const DrawKind &kind : nextKinds) {
		if (kind.vs == vsKey && kind.fs == fsKey && kind.sig == sig) {
			recorded = true;
			break;
		}
	}
	if (!recorded) {
		if (nextKinds.size() < kMaxWalkKinds) {
			nextKinds.push_back({ vsKey, fsKey, sig });
			if (walkListLogsLeft > 0) {
				walkListLogsLeft--;
				INFO_LOG(Log::G3D, "Shader hunt: walk state %d is vs %016llX fs %016llX state %08X", (int)nextKinds.size(), (unsigned long long)vsKey, (unsigned long long)fsKey, sig);
			}
		} else if (!walkFullLogged) {
			walkFullLogged = true;
			WARN_LOG(Log::G3D, "Shader hunt: more than %d draws with this shader, the walk stops here", (int)kMaxWalkKinds);
		}
	}
	return skip;
}

void Reset() {
	visible = false;
	sigMode = false;
	sigIndex = 0;
	walkKinds.clear();
	nextKinds.clear();
	walkFullLogged = false;
	lastDraws.clear();
	type = SHADER_TYPE_FRAGMENT;
	index = -1;
	round = 0;
	hits = 0;
	ids.clear();
	gates.clear();
	gatesLoaded = false;
	psStereo.clear();
	psStereoLoaded = false;
	vsStereo.clear();
	vsStereoLoaded = false;
	psFlat.clear();
	psFlatLoaded = false;
	psSig.clear();
	psSigLoaded = false;
	psSigStereo.clear();
	psSigStereoLoaded = false;
	psSigDepth.clear();
	psSigDepthLoaded = false;
	sceneDepthW = 0.0f;
	sceneProjZ[0] = sceneProjZ[1] = sceneProjZ[2] = sceneProjZ[3] = 0.0f;
	sceneVpScaleZ = 0.0f;
	sceneVpOffsetZ = 0.0f;
	depthProbeLines.clear();
	depthProbeCountdown = 0;
	label.clear();
}

}  // namespace ShaderHunt