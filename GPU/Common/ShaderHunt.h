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

#pragma once

#include <cstdint>
#include <string>

namespace ShaderHunt {

// Key codes are NKCODE_* (Common/Input/KeyCodes.h). Call only on a key-down edge.
void Key(int keyCode);
// The readout to draw over the picture: which shader is selected, and the round it was reached in.
const std::string &Label();
bool Visible();
// Starts a new frame of the draw state walk. The walk list only holds draws made since the last call,
// so stepping onto one always holds something that is on screen.
void BeginFrame();
// True if this vertex shader is gated out of the stereo offset, so it is drawn at screen depth.
// Kept in <memstick>/PSP/hunt/<GAMEID>/gates.txt, one 16-digit hex ID per line.
bool GateVs(uint64_t vsId);
// True if this pixel shader opted in to the stereo offset. A software transform draw (the HUD, and the
// lighting some games draw in screen space with the very same vertex shader) gets no offset unless its
// pixel shader asks for one. Kept in <memstick>/PSP/hunt/<GAMEID>/ps_stereo.txt.
bool PsWantsStereo(uint64_t fsId);
// True if this vertex shader takes the stereo offset whatever its projection looks like. A light or a
// decal drawn with an orthographic matrix looks like a 2D pass, and this is the finer way to say it
// belongs in the scene. Kept in <memstick>/PSP/hunt/<GAMEID>/vs_stereo.txt.
bool VsWantsStereo(uint64_t vsId);
// True if this pixel shader must stay flat even when its vertex shader offsets. A vertex shader is
// often shared by draws that belong at different depths, so this holds one of them down.
// Kept in <memstick>/PSP/hunt/<GAMEID>/ps_flat.txt. Wins over every other rule.
bool PsWantsFlat(uint64_t fsId);
// True if this pixel shader was tagged flat for exactly this draw state. The next level down from the
// shader itself: text and particles often share a pixel shader and differ only in their draw state.
// Kept in <memstick>/PSP/hunt/<GAMEID>/ps_sig.txt as "<vertex shader> <pixel shader> <signature>".
bool PsSigFlat(uint64_t vsId, uint64_t fsId, uint32_t sig);
bool PsSigFlatAny(uint64_t fsId, uint32_t sig);
// True if this draw was tagged to take the stereo offset even though its shader pair alone would have
// left it flat: one light or decal pulled into the scene while the rest of that shader stays put.
// Kept in <memstick>/PSP/hunt/<GAMEID>/ps_sig_stereo.txt, same three columns as ps_sig.txt.
bool PsSigWantsStereo(uint64_t vsId, uint64_t fsId, uint32_t sig);
// The draw state of the draw being made right now: blend, depth, cull, texture format and the bound
// texture. Key 9 steps through the states this shader is drawn with, one of them held flat at a time.
uint32_t DrawStateSignature();
// True when the draw of this shader pair is the one being hunted, so it must not be drawn. The draw
// path tests Visible() first, as computing a draw's shader pair is not free.
bool Skip(uint64_t vs, uint64_t fs);
void Reset();

}  // namespace ShaderHunt