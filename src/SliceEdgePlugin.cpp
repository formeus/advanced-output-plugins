#include "SliceEdgePlugin.h"
#include <fstream>
#include <sstream>
#include <string>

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
	PT_SLICE_BASE,// slot i occupies [PT_SLICE_BASE + i*5, + 5)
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

unsigned int SliceParamIndex( int slotIndex, int fieldOffset )
{
	return PT_SLICE_BASE + static_cast< unsigned int >( slotIndex ) * 5 + static_cast< unsigned int >( fieldOffset );
}
enum SliceField
{
	SF_ENABLED,
	SF_X,
	SF_Y,
	SF_W,
	SF_H,
};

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
	"SLED",                                                                     // Plugin unique ID (max 4 chars)
	"Slice Edge",                                                               // Plugin name
	2,                                                                           // API major version
	1,                                                                           // API minor version
	1,                                                                           // Plugin major version
	0,                                                                           // Plugin minor version
	FF_EFFECT,                                                                  // Plugin type
	"Colors the border of up to 4 manually-positioned slice rectangles",       // Description
	"github.com/gregorkunc/resolume_plugin"                                    // About
);

SliceEdgePlugin::SliceEdgePlugin()
{
	SetMinInputs( 1 );
	SetMaxInputs( 1 );

	SetParamInfo( PT_EDGE_WIDTH, "Edge Width", FF_TYPE_STANDARD, Normalize( edgeWidthPx, kEdgeWidthMinPx, kEdgeWidthMaxPx ) );
	SetParamRange( PT_EDGE_WIDTH, kEdgeWidthMinPx, kEdgeWidthMaxPx );
	SetParamGroup( PT_EDGE_WIDTH, "Edge" );

	SetParamInfo( PT_OFFSET, "Offset", FF_TYPE_STANDARD, Normalize( offsetPx, kOffsetMinPx, kOffsetMaxPx ) );
	SetParamRange( PT_OFFSET, kOffsetMinPx, kOffsetMaxPx );
	SetParamGroup( PT_OFFSET, "Edge" );

	SetParamInfo( PT_SECOND_EDGE, "2nd Edge", FF_TYPE_BOOLEAN, secondEdge );
	SetParamGroup( PT_SECOND_EDGE, "Edge" );

	RegisterColorParam( PT_EDGE_R, "Edge Color", edgeColor );
	SetParamGroup( PT_EDGE_R, "Edge" );
	SetParamGroup( PT_EDGE_G, "Edge" );
	SetParamGroup( PT_EDGE_B, "Edge" );
	SetParamGroup( PT_EDGE_A, "Edge" );

	RegisterColorParam( PT_INNER_R, "Inner Color", innerColor );
	SetParamGroup( PT_INNER_R, "Inner" );
	SetParamGroup( PT_INNER_G, "Inner" );
	SetParamGroup( PT_INNER_B, "Inner" );
	SetParamGroup( PT_INNER_A, "Inner" );

	SetParamInfo( PT_INNER_OPACITY, "Inner Opacity", FF_TYPE_STANDARD, innerOpacity );
	SetParamGroup( PT_INNER_OPACITY, "Inner" );

	// Reasonable non-overlapping defaults so the effect shows something
	// sensible (a left/right split) before the user dials in their own rects.
	sliceSlots[ 0 ] = { true, 0.0f, 0.0f, 0.5f, 1.0f };
	sliceSlots[ 1 ] = { true, 0.5f, 0.0f, 0.5f, 1.0f };
	sliceSlots[ 2 ] = { false, 0.0f, 0.5f, 0.5f, 0.5f };
	sliceSlots[ 3 ] = { false, 0.5f, 0.5f, 0.5f, 0.5f };

	for( int i = 0; i < kSliceSlotCount; ++i )
		RegisterSliceSlotParams( PT_SLICE_BASE, i, sliceSlots[ i ] );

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

void SliceEdgePlugin::RegisterSliceSlotParams( unsigned int baseIndex, int slotIndex, const SliceSlot& defaultValue )
{
	std::string groupName = "Slice " + std::to_string( slotIndex + 1 );
	std::string prefix    = groupName + " ";

	unsigned int enabledIdx = baseIndex + slotIndex * 5 + SF_ENABLED;
	unsigned int xIdx       = baseIndex + slotIndex * 5 + SF_X;
	unsigned int yIdx       = baseIndex + slotIndex * 5 + SF_Y;
	unsigned int wIdx       = baseIndex + slotIndex * 5 + SF_W;
	unsigned int hIdx       = baseIndex + slotIndex * 5 + SF_H;

	SetParamInfo( enabledIdx, ( prefix + "Enabled" ).c_str(), FF_TYPE_BOOLEAN, defaultValue.enabled );
	SetParamInfo( xIdx, ( prefix + "X" ).c_str(), FF_TYPE_STANDARD, defaultValue.x );
	SetParamInfo( yIdx, ( prefix + "Y" ).c_str(), FF_TYPE_STANDARD, defaultValue.y );
	SetParamInfo( wIdx, ( prefix + "Width" ).c_str(), FF_TYPE_STANDARD, defaultValue.w );
	SetParamInfo( hIdx, ( prefix + "Height" ).c_str(), FF_TYPE_STANDARD, defaultValue.h );

	SetParamGroup( enabledIdx, groupName );
	SetParamGroup( xIdx, groupName );
	SetParamGroup( yIdx, groupName );
	SetParamGroup( wIdx, groupName );
	SetParamGroup( hIdx, groupName );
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

	ScopedShaderBinding shaderBinding( shader.GetGLID() );
	for( int i = 0; i < kSliceSlotCount; ++i )
	{
		std::string base   = "[" + std::to_string( i ) + "]";
		sliceEnabledLoc[ i ] = shader.FindUniform( ( "SliceEnabled" + base ).c_str() );
		sliceMinLoc[ i ]     = shader.FindUniform( ( "SliceMin" + base ).c_str() );
		sliceMaxLoc[ i ]     = shader.FindUniform( ( "SliceMax" + base ).c_str() );
	}

	return CFFGLPlugin::InitGL( vp );
}

FFResult SliceEdgePlugin::ProcessOpenGL( ProcessOpenGLStruct* pGL )
{
	if( pGL->numInputTextures < 1 || pGL->inputTextures[ 0 ] == nullptr )
		return FF_FAIL;

	ScopedShaderBinding shaderBinding( shader.GetGLID() );

	float canvasWidthPx  = static_cast< float >( currentViewport.width );
	float canvasHeightPx = static_cast< float >( currentViewport.height );

	shader.Set( "CanvasSizePx", canvasWidthPx, canvasHeightPx );
	shader.Set( "EdgeWidthPx", edgeWidthPx );
	shader.Set( "OffsetPx", offsetPx );
	shader.Set( "SecondEdge", secondEdge ? 1.0f : 0.0f );
	shader.Set( "EdgeColor", edgeColor.r, edgeColor.g, edgeColor.b, edgeColor.a );
	shader.Set( "InnerColor", innerColor.r, innerColor.g, innerColor.b, innerColor.a );
	shader.Set( "InnerOpacity", innerOpacity );

	for( int i = 0; i < kSliceSlotCount; ++i )
	{
		const SliceSlot& slot = sliceSlots[ i ];

		// Slot Y/Height are stored top-left-origin (how the user reads them
		// off Resolume's Advanced Output editor); flip to GL's bottom-left
		// origin here so the shader only ever deals with GL-native uv/pixels.
		float glYMin = 1.0f - ( slot.y + slot.h );
		float glYMax = 1.0f - slot.y;

		glUniform1f( sliceEnabledLoc[ i ], slot.enabled ? 1.0f : 0.0f );
		glUniform2f( sliceMinLoc[ i ], slot.x * canvasWidthPx, glYMin * canvasHeightPx );
		glUniform2f( sliceMaxLoc[ i ], ( slot.x + slot.w ) * canvasWidthPx, glYMax * canvasHeightPx );
	}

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
	if( dwIndex >= PT_SLICE_BASE )
	{
		unsigned int local = dwIndex - PT_SLICE_BASE;
		int slotIndex       = static_cast< int >( local / 5 );
		int field            = static_cast< int >( local % 5 );
		if( slotIndex < 0 || slotIndex >= kSliceSlotCount )
			return FF_FAIL;

		SliceSlot& slot = sliceSlots[ slotIndex ];
		switch( field )
		{
		case SF_ENABLED:
			slot.enabled = value != 0.0f;
			break;
		case SF_X:
			slot.x = value;
			break;
		case SF_Y:
			slot.y = value;
			break;
		case SF_W:
			slot.w = value;
			break;
		case SF_H:
			slot.h = value;
			break;
		default:
			return FF_FAIL;
		}
		return FF_SUCCESS;
	}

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
	if( index >= PT_SLICE_BASE )
	{
		unsigned int local = index - PT_SLICE_BASE;
		int slotIndex       = static_cast< int >( local / 5 );
		int field            = static_cast< int >( local % 5 );
		if( slotIndex < 0 || slotIndex >= kSliceSlotCount )
			return 0.0f;

		const SliceSlot& slot = sliceSlots[ slotIndex ];
		switch( field )
		{
		case SF_ENABLED:
			return slot.enabled ? 1.0f : 0.0f;
		case SF_X:
			return slot.x;
		case SF_Y:
			return slot.y;
		case SF_W:
			return slot.w;
		case SF_H:
			return slot.h;
		}
		return 0.0f;
	}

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
