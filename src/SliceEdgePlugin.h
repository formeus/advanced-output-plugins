#pragma once
#include <FFGLSDK.h>
#include "ColorParam.h"

constexpr int kSliceSlotCount = 4;

struct SliceSlot
{
	bool enabled = false;
	// Composition-space fractions, origin at top-left (matches how the user
	// reads slice positions off Resolume's Advanced Output editor). X/Y may
	// go negative or past 1 so a slice can sit partly or fully outside the
	// visible canvas.
	float x = 0.0f, y = 0.0f, w = 0.5f, h = 0.5f;
};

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
	void RegisterSliceSlotParams( unsigned int baseIndex, int slotIndex, const SliceSlot& defaultValue );

	ffglex::FFGLShader shader;
	ffglex::FFGLScreenQuad quad;

	// Cached uniform locations for the per-slot arrays, looked up once in
	// InitGL so ProcessOpenGL never has to build a uniform name string or
	// call glGetUniformLocation every frame.
	GLint sliceEnabledLoc[ kSliceSlotCount ] = {};
	GLint sliceMinLoc[ kSliceSlotCount ]     = {};
	GLint sliceMaxLoc[ kSliceSlotCount ]     = {};

	// Stored in real-world units (pixels); FFGL always gets/sets these as
	// normalized [0,1] floats, mapped against each param's own display range.
	float edgeWidthPx = 6.0f;
	float offsetPx    = 0.0f;
	bool secondEdge    = false;

	HSBAColor edgeColor{ 0.0f, 0.0f, 1.0f, 1.0f };
	HSBAColor innerColor{ 0.0f, 0.0f, 0.0f, 0.0f };
	float innerOpacity = 1.0f;

	SliceSlot sliceSlots[ kSliceSlotCount ];

	// BlendMode controls how the edge/interior color combines with the
	// original clip pixel underneath: 0 Normal, 1 Add, 2 Multiply, 3 Screen,
	// 4 Difference, 5 Overlay.
	int blendMode = 0;

	// EffectType: 0 = None (flat Edge Color), 1 = Rotating Rays, 2 = Side To
	// Side, 3 = Up & Down, 4 = Chaser. Every non-None effect is masked to the
	// edge band only (same mask Edge Color itself uses) -- it replaces what
	// color the border draws with, it never fills the slice's interior.
	// Rotating Rays/Side To Side/Up & Down compute their coordinate from the
	// fragment's absolute composition-space position (not per-slice-
	// normalized), animated from the process-wide SharedClock, so every slice
	// on every layer running this effect advances the same pattern in
	// lockstep regardless of where each slice rectangle sits.
	int effectType = 0;
	bool symmetry   = false;
	HSBAColor effectColor1{ 0.0f, 0.0f, 1.0f, 1.0f };
	HSBAColor effectColor2{ 0.0f, 0.0f, 0.0f, 1.0f };
	float effectCycles     = 4.0f;
	float speed             = 1.0f;
	bool reverseRotation    = false;
};
