#pragma once
#include <FFGLSDK.h>
#include "ColorParam.h"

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

	ffglex::FFGLShader shader;
	ffglex::FFGLScreenQuad quad;

	// Stored in real-world units (pixels); FFGL always gets/sets these as
	// normalized [0,1] floats, mapped against each param's own display range.
	float edgeWidthPx = 6.0f;
	float offsetPx    = 0.0f;
	bool secondEdge    = false;

	RGBAColor edgeColor{ 1.0f, 1.0f, 1.0f, 1.0f };
	RGBAColor innerColor{ 0.0f, 0.0f, 0.0f, 0.0f };
	float innerOpacity = 1.0f;
};
