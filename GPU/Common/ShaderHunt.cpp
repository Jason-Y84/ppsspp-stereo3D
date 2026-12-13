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
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "Common/File/FileUtil.h"
#include "Common/Input/KeyCodes.h"
#include "Common/Log.h"
#include "Common/StringUtils.h"
#include "Core/Util/PathUtil.h"
#include "GPU/Common/ShaderCommon.h"
#include "GPU/Common/ShaderHunt.h"
#include "GPU/Common/ShaderId.h"
#include "GPU/GPU.h"
#include "GPU/GPUCommon.h"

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

static const char *TypePrefix() {
	return type == SHADER_TYPE_FRAGMENT ? "PS" : "VS";
}

static Path GatesDir() {
	return GetSysDirectory(DIRECTORY_DUMP) / "hunt";
}

static Path GatesPath() {
	return GatesDir() / "gates.txt";
}

static Path PsStereoPath() {
	return GatesDir() / "ps_stereo.txt";
}

static Path VsStereoPath() {
	return GatesDir() / "vs_stereo.txt";
}

static Path PsFlatPath() {
	return GatesDir() / "ps_flat.txt";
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
	File::CreateFullPath(GatesDir());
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
	LoadIds(GatesPath(), &gatesLoaded, &gates, "gated vertex shaders");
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
	LoadIds(PsStereoPath(), &psStereoLoaded, &psStereo, "pixel shaders wanting the stereo offset");
	return std::find(psStereo.begin(), psStereo.end(), PortableFSKey(fsId)) != psStereo.end();
}

bool VsWantsStereo(uint64_t vsId) {
	LoadIds(VsStereoPath(), &vsStereoLoaded, &vsStereo, "vertex shaders forced into the stereo offset");
	return std::find(vsStereo.begin(), vsStereo.end(), PortableVSKey(vsId)) != vsStereo.end();
}

bool PsWantsFlat(uint64_t fsId) {
	LoadIds(PsFlatPath(), &psFlatLoaded, &psFlat, "pixel shaders kept out of the stereo offset");
	return std::find(psFlat.begin(), psFlat.end(), PortableFSKey(fsId)) != psFlat.end();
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
		return;
	}
	const uint64_t value = IdValue(ids[index]);
	const bool gated = type == SHADER_TYPE_VERTEX && GateVs(value);
	const bool wantsStereo = type == SHADER_TYPE_FRAGMENT ? PsWantsStereo(value) : VsWantsStereo(value);
	const bool flat = type == SHADER_TYPE_FRAGMENT && PsWantsFlat(value);
	label = StringFromFormat("HUNT %s %d/%d R%d id=%s%s%s%s SKIP", TypePrefix(), index + 1, (int)ids.size(), round, IdToHex(ids[index]).c_str(), gated ? " GATE" : "", wantsStereo ? " STEREO" : "", flat ? " FLAT" : "");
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

	const Path dir = GetSysDirectory(DIRECTORY_DUMP) / "hunt";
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
			Step(-1);
		}
		break;
	case NKCODE_2:
		if (visible) {
			Step(1);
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
			Refresh();
			BuildLabel();
		}
		break;
	case NKCODE_5:
		if (!visible) {
			break;
		}
		if (type != SHADER_TYPE_VERTEX || index < 0 || index >= (int)ids.size()) {
			// The offset only exists in the vertex shader, so gating a pixel shader would do nothing.
			WARN_LOG(Log::G3D, "Shader hunt: gating needs a vertex shader, press 4 to switch");
			break;
		}
		{
			LoadIds(GatesPath(), &gatesLoaded, &gates, "gated vertex shaders");
			const bool added = ToggleId(&gates, PortableVSKey(IdValue(ids[index])));
			SaveIds(GatesPath(), gates);
			INFO_LOG(Log::G3D, "Shader hunt: %d gated vertex shaders (%s)", (int)gates.size(), added ? "added" : "removed");
			BuildLabel();
		}
		break;
	case NKCODE_6:
		if (!visible) {
			break;
		}
		if (type != SHADER_TYPE_FRAGMENT || index < 0 || index >= (int)ids.size()) {
			// Software transform draws get no offset unless their pixel shader asks for it, so this key
			// is the way to ask. It needs a pixel shader selected.
			WARN_LOG(Log::G3D, "Shader hunt: the stereo offset is opted in per pixel shader, press 4 to switch");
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
			BuildLabel();
		}
		break;
	case NKCODE_8:
		if (!visible) {
			break;
		}
		if (type != SHADER_TYPE_FRAGMENT || index < 0 || index >= (int)ids.size()) {
			// Holding one pixel shader flat while its vertex shader offsets the rest of them needs a
			// pixel shader selected.
			WARN_LOG(Log::G3D, "Shader hunt: keeping a draw flat is per pixel shader, press 4 to switch");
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
			BuildLabel();
		}
		break;
	case NKCODE_7:
		if (!visible) {
			break;
		}
		if (type != SHADER_TYPE_VERTEX || index < 0 || index >= (int)ids.size()) {
			// The offset is decided per draw, and this key forces it for every draw of this vertex
			// shader. It needs a vertex shader selected.
			WARN_LOG(Log::G3D, "Shader hunt: forcing the stereo offset is per vertex shader, press 4 to switch");
			break;
		}
		if (GateVs(IdValue(ids[index]))) {
			// A gated vertex shader is compiled without the offset code, so forcing it would do nothing.
			WARN_LOG(Log::G3D, "Shader hunt: this vertex shader is gated, press 5 to ungate it first");
			break;
		}
		{
			LoadIds(VsStereoPath(), &vsStereoLoaded, &vsStereo, "vertex shaders forced into the stereo offset");
			const bool added = ToggleId(&vsStereo, PortableVSKey(IdValue(ids[index])));
			SaveIds(VsStereoPath(), vsStereo);
			INFO_LOG(Log::G3D, "Shader hunt: %d vertex shaders forced into the stereo offset (%s)", (int)vsStereo.size(), added ? "added" : "removed");
			BuildLabel();
		}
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
	const uint64_t selected = IdValue(ids[index]);
	if (type == SHADER_TYPE_FRAGMENT) {
		return fs == selected;
	}
	// A gated shader is compiled without the stereo bit, so the readout's ID has one more bit set.
	return (vs & ~(1ull << VS_BIT_SIMPLE_STEREO)) == (selected & ~(1ull << VS_BIT_SIMPLE_STEREO));
}

void Reset() {
	visible = false;
	type = SHADER_TYPE_FRAGMENT;
	index = -1;
	round = 0;
	hits = 0;
	ids.clear();
	gates.clear();
	gatesLoaded = false;
	psStereo.clear();
	psStereoLoaded = false;
	label.clear();
}

}  // namespace ShaderHunt