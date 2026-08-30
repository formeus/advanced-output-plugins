#include "SliceEdgePlugin.h"
#include <fstream>
#include <sstream>
#include <algorithm>

using namespace ffglex;

namespace
{
enum ParamType : FFUInt32
{
	PT_EDGE_WIDTH,
	PT_OFFSET,
	PT_SECOND_EDGE,
	PT_EDGE_R,
	PT_EDGE_G,
	PT_EDGE_B,
	PT_EDGE_A,
	PT_INNER_R,
	PT_INNER_G,
	PT_INNER_B,
	PT_INNER_A,
	PT_INNER_OPACITY,
};

constexpr float kEdgeWidthMinPx = 0.0f;
constexpr float kEdgeWidthMaxPx = 64.0f;
constexpr float kOffsetMinPx    = -32.0f;
constexpr float kOffsetMaxPx    = 32.0f;

float Normalize( float value, float lo, float hi )
{
	return ( value - lo ) / ( hi - lo );
}
float Denormalize( float t, float lo, float hi )
{
	return lo + t * ( hi - lo );
}

// Shader sources are loaded from disk at InitGL time so edits are picked up on
// rebuild without needing to re-embed strings during development (Phase D
// switches this to compiled-in string literals for distribution builds).
std::string LoadShaderFile( const char* filename )
{
	std::ostringstream path;
	path << SLICEEDGE_SHADER_DIR << "/" << filename;
	std::ifstream file( path.str() );
	std::ostringstream contents;
	contents << file.rdbuf();
	return contents.str();
}

const char kGLSLVersion[] = "#version 410 core\n";

}// namespace

static CFFGLPluginInfo PluginInfo(
	PluginFactory< SliceEdgePlugin >,
	"SLED",                                                          // Plugin unique ID (max 4 chars)
	"Slice Edge",                                                    // Plugin name
	2,                                                                // API major version
	1,                                                                // API minor version
	1,                                                                // Plugin major version
	0,                                                                // Plugin minor version
	FF_EFFECT,                                                       // Plugin type
	"Colors and animates the alpha-boundary edge of a sliced layer", // Description
	"github.com/gregorkunc/resolume_plugin"                         // About
);

SliceEdgePlugin::SliceEdgePlugin()
{
	SetMinInputs( 1 );
	SetMaxInputs( 1 );

	SetParamInfo( PT_EDGE_WIDTH, "Edge Width", FF_TYPE_STANDARD, Normalize( edgeWidthPx, kEdgeWidthMinPx, kEdgeWidthMaxPx ) );
	SetParamRange( PT_EDGE_WIDTH, kEdgeWidthMinPx, kEdgeWidthMaxPx );

	SetParamInfo( PT_OFFSET, "Offset", FF_TYPE_STANDARD, Normalize( offsetPx, kOffsetMinPx, kOffsetMaxPx ) );
	SetParamRange( PT_OFFSET, kOffsetMinPx, kOffsetMaxPx );

	SetParamInfo( PT_SECOND_EDGE, "2nd Edge", FF_TYPE_BOOLEAN, secondEdge );

	RegisterColorParam( PT_EDGE_R, "Edge Color", edgeColor );
	RegisterColorParam( PT_INNER_R, "Inner Color", innerColor );

	SetParamInfo( PT_INNER_OPACITY, "Inner Opacity", FF_TYPE_STANDARD, innerOpacity );

	FFGLLog::LogToHost( "Created Slice Edge effect" );
}

SliceEdgePlugin::~SliceEdgePlugin()
{
}

void SliceEdgePlugin::RegisterColorParam( unsigned int baseIndex, const char* label, const RGBAColor& defaultValue )
{
	std::string red   = std::string( label ) + " Red";
	std::string green = std::string( label ) + " Green";
	std::string blue  = std::string( label ) + " Blue";
	std::string alpha = std::string( label ) + " Alpha";

	SetParamInfo( baseIndex + 0, red.c_str(), FF_TYPE_RED, defaultValue.r );
	SetParamInfo( baseIndex + 1, green.c_str(), FF_TYPE_GREEN, defaultValue.g );
	SetParamInfo( baseIndex + 2, blue.c_str(), FF_TYPE_BLUE, defaultValue.b );
	SetParamInfo( baseIndex + 3, alpha.c_str(), FF_TYPE_ALPHA, defaultValue.a );
}

FFResult SliceEdgePlugin::InitGL( const FFGLViewportStruct* vp )
{
	std::string vertexSource   = kGLSLVersion + LoadShaderFile( "edge.vert" );
	std::string fragmentSource = kGLSLVersion + LoadShaderFile( "common.glsl" ) + LoadShaderFile( "edge.frag" );

	if( !shader.Compile( vertexSource.c_str(), fragmentSource.c_str() ) )
	{
		DeInitGL();
		return FF_FAIL;
	}
	if( !quad.Initialise() )
	{
		DeInitGL();
		return FF_FAIL;
	}

	return CFFGLPlugin::InitGL( vp );
}

FFResult SliceEdgePlugin::ProcessOpenGL( ProcessOpenGLStruct* pGL )
{
	if( pGL->numInputTextures < 1 || pGL->inputTextures[ 0 ] == nullptr )
		return FF_FAIL;

	const FFGLTextureStruct& inputTexture = *pGL->inputTextures[ 0 ];

	ScopedShaderBinding shaderBinding( shader.GetGLID() );
	ScopedSamplerActivation activateSampler( 0 );
	Scoped2DTextureBinding textureBinding( inputTexture.Handle );

	shader.Set( "InputTexture", 0 );

	FFGLTexCoords maxUV = GetMaxGLTexCoords( inputTexture );
	shader.Set( "MaxUV", maxUV.s, maxUV.t );

	shader.Set( "TexelSize", 1.0f / static_cast< float >( inputTexture.HardwareWidth ), 1.0f / static_cast< float >( inputTexture.HardwareHeight ) );

	shader.Set( "EdgeWidthPx", edgeWidthPx );
	shader.Set( "OffsetPx", offsetPx );
	shader.Set( "SecondEdge", secondEdge ? 1.0f : 0.0f );

	// Ray-march distance is capped independent of the param range: an
	// unbounded march at large Edge Width/Offset values would cost hundreds
	// of texture fetches per pixel. Phase D swaps this for a proper
	// distance-field prepass; this cap keeps Phase A real-time on 4K.
	float maxSampleDist = std::min( edgeWidthPx * 0.5f + std::fabs( offsetPx ) + edgeWidthPx + 4.0f, 48.0f );
	shader.Set( "MaxSampleDist", maxSampleDist );

	shader.Set( "EdgeColor", edgeColor.r, edgeColor.g, edgeColor.b, edgeColor.a );
	shader.Set( "InnerColor", innerColor.r, innerColor.g, innerColor.b, innerColor.a );
	shader.Set( "InnerOpacity", innerOpacity );

	quad.Draw();

	return FF_SUCCESS;
}

FFResult SliceEdgePlugin::DeInitGL()
{
	shader.FreeGLResources();
	quad.Release();

	return FF_SUCCESS;
}

FFResult SliceEdgePlugin::SetFloatParameter( unsigned int dwIndex, float value )
{
	switch( dwIndex )
	{
	case PT_EDGE_WIDTH:
		edgeWidthPx = Denormalize( value, kEdgeWidthMinPx, kEdgeWidthMaxPx );
		break;
	case PT_OFFSET:
		offsetPx = Denormalize( value, kOffsetMinPx, kOffsetMaxPx );
		break;
	case PT_SECOND_EDGE:
		secondEdge = value != 0.0f;
		break;
	case PT_EDGE_R:
		edgeColor.r = value;
		break;
	case PT_EDGE_G:
		edgeColor.g = value;
		break;
	case PT_EDGE_B:
		edgeColor.b = value;
		break;
	case PT_EDGE_A:
		edgeColor.a = value;
		break;
	case PT_INNER_R:
		innerColor.r = value;
		break;
	case PT_INNER_G:
		innerColor.g = value;
		break;
	case PT_INNER_B:
		innerColor.b = value;
		break;
	case PT_INNER_A:
		innerColor.a = value;
		break;
	case PT_INNER_OPACITY:
		innerOpacity = value;
		break;
	default:
		return FF_FAIL;
	}

	return FF_SUCCESS;
}

float SliceEdgePlugin::GetFloatParameter( unsigned int index )
{
	switch( index )
	{
	case PT_EDGE_WIDTH:
		return Normalize( edgeWidthPx, kEdgeWidthMinPx, kEdgeWidthMaxPx );
	case PT_OFFSET:
		return Normalize( offsetPx, kOffsetMinPx, kOffsetMaxPx );
	case PT_SECOND_EDGE:
		return secondEdge ? 1.0f : 0.0f;
	case PT_EDGE_R:
		return edgeColor.r;
	case PT_EDGE_G:
		return edgeColor.g;
	case PT_EDGE_B:
		return edgeColor.b;
	case PT_EDGE_A:
		return edgeColor.a;
	case PT_INNER_R:
		return innerColor.r;
	case PT_INNER_G:
		return innerColor.g;
	case PT_INNER_B:
		return innerColor.b;
	case PT_INNER_A:
		return innerColor.a;
	case PT_INNER_OPACITY:
		return innerOpacity;
	}

	return 0.0f;
}
