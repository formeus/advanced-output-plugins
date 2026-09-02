#pragma once
#include <FFGLSDK.h>
#include "ColorParam.h"

// One SliceEdge instance = one slice. The intended workflow: put a native
// Resolume "Slice Transform" effect on a (blank) clip first, dragging the
// desired Advanced Output Slice onto it -- that gives the clip's own alpha a
// real boundary shaped exactly like that slice (rect or polygon, live-
// updating if the slice geometry changes in Advanced Output). SliceEdge then
// just detects that alpha boundary; it needs no geometry parameters of its
// own. Multiple slices = multiple clips, each with its own Slice
// Transform + SliceEdge pair, typically on one layer reserved for this.
class SliceEdgePlugin : public CFFGLPlugin
{
public:
	SliceEdgePlugin();
	~SliceEdgePlugin();

	FFResult InitGL( const FFGLViewportStruct* vp ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;
	FFResult DeInitGL() override;

	FFResult SetFloatParameter( unsigned int dwIndex, float value ) override;
	float GetFloatParameter( unsigned int index ) override;

private:
	void RegisterColorParam( unsigned int baseIndex, const char* label, const HSBAColor& defaultValue );

	ffglex::FFGLShader shader;
	ffglex::FFGLScreenQuad quad;

	// Stored in real-world units (pixels); FFGL always gets/sets these as
	// normalized [0,1] floats, mapped against each param's own display range.
	float edgeWidthPx = 6.0f;
	float offsetPx    = 0.0f;
	bool secondEdge    = false;

	HSBAColor edgeColor{ 0.0f, 0.0f, 1.0f, 1.0f };
	HSBAColor innerColor{ 0.0f, 0.0f, 0.0f, 0.0f };
	float innerOpacity = 1.0f;
	// Single-pass approximate glow: widens the edge band's outer falloff
	// rather than a true blur pass (no extra FBOs/render passes needed).
	float glow = 0.0f;

	// EffectType: 0 = None (flat Edge Color), 1 = Rotating Rays, 2 = Side To
	// Side, 3 = Up & Down, 4 = Chaser, 5 = Rainbow. Every non-None effect is
	// masked to the edge band only -- it replaces what color the border
	// draws with, it never fills the slice's interior.
	// Rotating Rays/Side To Side/Up & Down compute their coordinate from the
	// fragment's absolute composition-space position (not per-slice-
	// normalized), animated from the process-wide SharedClock, so every
	// slice on every layer running this effect advances the same pattern in
	// lockstep regardless of where each slice sits or what shape it is.
	int effectType = 0;
	bool symmetry   = false;
	HSBAColor effectColor1{ 0.0f, 0.0f, 1.0f, 1.0f };
	HSBAColor effectColor2{ 0.0f, 0.0f, 0.0f, 1.0f };
	float effectCycles     = 4.0f;
	float speed             = 1.0f;
	bool reverseRotation    = false;
};
