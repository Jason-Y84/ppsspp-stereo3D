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
// True if this draw follows the depth of the picture under it: it is offset by the parallax of the
// surface it covers, so a crosshair sits on whatever it is aimed at (an enemy, a wall, the sky)
// rather than at one fixed depth. Kept in <memstick>/PSP/hunt/<GAMEID>/ps_sig_depth.txt, same three
// columns as ps_sig.txt.
bool PsSigWantsDepth(uint64_t vsId, uint64_t fsId, uint32_t sig);
// True while some draw follows the depth, so the depth buffer is worth a sample once a frame.
bool WantsSceneDepth();
// The clip w of the surface in the middle of the picture, from the last depth sample: 0 without a
// usable one, in which case a following draw keeps the fixed far-plane offset.
float SceneDepthW();
// The clip w of the surface at (u, v), both 0..1 across the picture, from the last depth sample. This
// is what lets a nametag above a character's head follow that character: the depth it takes is the one
// under the tag, not the one in the middle of the screen. 0 where the sample had nothing.
float SceneDepthWAt(float u, float v);
// The projection and viewport z transform of the last perspective draw, which is what turns a depth
// buffer value back into the clip w the offset is computed from.
void NoteSceneProjection(const float *proj, float vpScaleZ, float vpOffsetZ);
// One depth sample of the whole picture, as a square grid of 24x24 depth buffer values. Zero depth (the
// far plane) and a readback that brought nothing are different things and the draw behaves the same
// for both, so the caller reports what it saw.
void SetSceneDepthGrid(const uint16_t *depths, int validTexels);
// Appends a line to <game hunt>/depth_probe.txt, throttled and capped: a sample that decodes to
// nothing and one that says "far" look identical from the picture.
void WriteDepthProbe(const std::string &line);
// Counts the draws that write and read depth. A clear counts as a write, so whether anything ever
// writes geometry depth is tracked separately: a buffer that only ever gets cleared reads back exactly
// like one that is read wrong.
void NoteDepthDraw(bool writing, bool clearing);
std::string TakeDepthDrawCounts();
// The draw state of the draw being made right now: blend, depth, cull, texture format and the bound
// texture. Key 9 steps through the states this shader is drawn with, one of them held flat at a time.
uint32_t DrawStateSignature();
// True when the draw of this shader pair is the one being hunted, so it must not be drawn. The draw
// path tests Visible() first, as computing a draw's shader pair is not free.
bool Skip(uint64_t vs, uint64_t fs);
void Reset();

}  // namespace ShaderHunt