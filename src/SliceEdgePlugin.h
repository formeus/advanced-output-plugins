#pragma once
#include <FFGLSDK.h>
#include "ColorParam.h"

constexpr int kSliceSlotCount = 4;

struct SliceSlot
{
	bool enabled = false;
	// Normalized composition-space fractions, origin at top-left (matches how
	// the user reads slice positions off Resolume's Advanced Output editor).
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
	void RegisterColorParam( unsigned int baseIndex, const char* label, const RGBAColor& defaultValue );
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

	RGBAColor edgeColor{ 1.0f, 1.0f, 1.0f, 1.0f };
	RGBAColor innerColor{ 0.0f, 0.0f, 0.0f, 0.0f };
	float innerOpacity = 1.0f;

	SliceSlot sliceSlots[ kSliceSlotCount ];
};
