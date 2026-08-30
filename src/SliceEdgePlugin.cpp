#include "SliceEdgePlugin.h"
#include "SharedClock.h"
#include <fstream>
#include <sstream>
#include <string>
#include <cmath>

using namespace ffglex;

namespace
{
constexpr unsigned int PT_EDGE_WIDTH    = 0;
constexpr unsigned int PT_OFFSET        = 1;
constexpr unsigned int PT_SECOND_EDGE   = 2;
constexpr unsigned int PT_EDGE_H        = 3;
constexpr unsigned int PT_EDGE_S        = 4;
constexpr unsigned int PT_EDGE_B        = 5;
constexpr unsigned int PT_EDGE_A        = 6;
constexpr unsigned int PT_INNER_H       = 7;
constexpr unsigned int PT_INNER_S       = 8;
constexpr unsigned int PT_INNER_B       = 9;
constexpr unsigned int PT_INNER_A       = 10;
constexpr unsigned int PT_INNER_OPACITY = 11;
constexpr unsigned int PT_BLEND_MODE    = 12;

constexpr unsigned int PT_SLICE_BASE = 13;// slot i occupies [PT_SLICE_BASE + i*5, +5)
constexpr unsigned int PT_SLICE_END  = PT_SLICE_BASE + kSliceSlotCount * 5;// exclusive

constexpr unsigned int PT_EFFECT_TYPE       = PT_SLICE_END + 0;
constexpr unsigned int PT_SYMMETRY          = PT_SLICE_END + 1;
constexpr unsigned int PT_EFFECT1_H         = PT_SLICE_END + 2;
constexpr unsigned int PT_EFFECT1_S         = PT_SLICE_END + 3;
constexpr unsigned int PT_EFFECT1_B         = PT_SLICE_END + 4;
constexpr unsigned int PT_EFFECT1_A         = PT_SLICE_END + 5;
constexpr unsigned int PT_EFFECT2_H         = PT_SLICE_END + 6;
constexpr unsigned int PT_EFFECT2_S         = PT_SLICE_END + 7;
constexpr unsigned int PT_EFFECT2_B         = PT_SLICE_END + 8;
constexpr unsigned int PT_EFFECT2_A         = PT_SLICE_END + 9;
constexpr unsigned int PT_EFFECT_CYCLES     = PT_SLICE_END + 10;
constexpr unsigned int PT_SPEED             = PT_SLICE_END + 11;
constexpr unsigned int PT_REVERSE_ROTATION  = PT_SLICE_END + 12;

constexpr float kEdgeWidthMinPx = 0.0f;
constexpr float kEdgeWidthMaxPx = 64.0f;
constexpr float kOffsetMinPx    = -32.0f;
constexpr float kOffsetMaxPx    = 32.0f;
constexpr float kEffectCyclesMin = 1.0f;
constexpr float kEffectCyclesMax = 16.0f;
constexpr float kSpeedMin        = 0.0f;
constexpr float kSpeedMax        = 4.0f;
constexpr float kSliceXYMin      = -2.0f;
constexpr float kSliceXYMax      = 2.0f;
constexpr float kSliceWHMin      = 0.0f;
constexpr float kSliceWHMax      = 2.0f;

float Normalize( float value, float lo, float hi )
{
	return ( value - lo ) / ( hi - lo );
}
float Denormalize( float t, float lo, float hi )
{
	return lo + t * ( hi - lo );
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
	"Masks a layer to slice rectangles and colors/animates their border",     // Description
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

	RegisterColorParam( PT_EDGE_H, "Edge Color", edgeColor );
	SetParamGroup( PT_EDGE_H, "Edge" );
	SetParamGroup( PT_EDGE_S, "Edge" );
	SetParamGroup( PT_EDGE_B, "Edge" );
	SetParamGroup( PT_EDGE_A, "Edge" );

	RegisterColorParam( PT_INNER_H, "Inner Color", innerColor );
	SetParamGroup( PT_INNER_H, "Inner" );
	SetParamGroup( PT_INNER_S, "Inner" );
	SetParamGroup( PT_INNER_B, "Inner" );
	SetParamGroup( PT_INNER_A, "Inner" );

	SetParamInfo( PT_INNER_OPACITY, "Inner Opacity", FF_TYPE_STANDARD, innerOpacity );
	SetParamGroup( PT_INNER_OPACITY, "Inner" );

	SetParamInfo( PT_BLEND_MODE, "Blend Mode", FF_TYPE_OPTION, static_cast< float >( blendMode ) );
	SetParamElements( PT_BLEND_MODE, { "Normal", "Add", "Multiply", "Screen", "Difference", "Overlay" }, { 0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f }, false );
	SetParamGroup( PT_BLEND_MODE, "Edge" );

	// Reasonable non-overlapping defaults so the effect shows something
	// sensible (a left/right split) before the user dials in their own rects.
	sliceSlots[ 0 ] = { true, 0.0f, 0.0f, 0.5f, 1.0f };
	sliceSlots[ 1 ] = { true, 0.5f, 0.0f, 0.5f, 1.0f };
	sliceSlots[ 2 ] = { false, 0.0f, 0.5f, 0.5f, 0.5f };
	sliceSlots[ 3 ] = { false, 0.5f, 0.5f, 0.5f, 0.5f };

	for( int i = 0; i < kSliceSlotCount; ++i )
		RegisterSliceSlotParams( PT_SLICE_BASE, i, sliceSlots[ i ] );

	SetParamInfo( PT_EFFECT_TYPE, "Effect", FF_TYPE_OPTION, static_cast< float >( effectType ) );
	SetParamElements( PT_EFFECT_TYPE, { "None", "Rotating Rays", "Side To Side", "Up & Down", "Chaser" }, { 0.0f, 1.0f, 2.0f, 3.0f, 4.0f }, false );
	SetParamGroup( PT_EFFECT_TYPE, "Effect" );

	SetParamInfo( PT_SYMMETRY, "Symmetry", FF_TYPE_BOOLEAN, symmetry );
	SetParamGroup( PT_SYMMETRY, "Effect" );

	RegisterColorParam( PT_EFFECT1_H, "Effect Color 1", effectColor1 );
	SetParamGroup( PT_EFFECT1_H, "Effect" );
	SetParamGroup( PT_EFFECT1_S, "Effect" );
	SetParamGroup( PT_EFFECT1_B, "Effect" );
	SetParamGroup( PT_EFFECT1_A, "Effect" );

	RegisterColorParam( PT_EFFECT2_H, "Effect Color 2", effectColor2 );
	SetParamGroup( PT_EFFECT2_H, "Effect" );
	SetParamGroup( PT_EFFECT2_S, "Effect" );
	SetParamGroup( PT_EFFECT2_B, "Effect" );
	SetParamGroup( PT_EFFECT2_A, "Effect" );

	SetParamInfo( PT_EFFECT_CYCLES, "Effect Cycles", FF_TYPE_INTEGER, Normalize( effectCycles, kEffectCyclesMin, kEffectCyclesMax ) );
	SetParamRange( PT_EFFECT_CYCLES, kEffectCyclesMin, kEffectCyclesMax );
	SetParamGroup( PT_EFFECT_CYCLES, "Effect" );

	SetParamInfo( PT_SPEED, "Speed", FF_TYPE_STANDARD, Normalize( speed, kSpeedMin, kSpeedMax ) );
	SetParamRange( PT_SPEED, kSpeedMin, kSpeedMax );
	SetParamGroup( PT_SPEED, "Effect" );

	SetParamInfo( PT_REVERSE_ROTATION, "Reverse Rotation", FF_TYPE_BOOLEAN, reverseRotation );
	SetParamGroup( PT_REVERSE_ROTATION, "Effect" );

	FFGLLog::LogToHost( "Created Slice Edge effect" );
}

SliceEdgePlugin::~SliceEdgePlugin()
{
}

void SliceEdgePlugin::RegisterColorParam( unsigned int baseIndex, const char* label, const HSBAColor& defaultValue )
{
	// Resolume only renders its native single-swatch color picker for four
	// consecutive Hue/Saturation/Brightness/Alpha params -- see ColorParam.h.
	std::string hue = std::string( label ) + " Hue";
	std::string sat = std::string( label ) + " Saturation";
	std::string bri = std::string( label ) + " Brightness";
	std::string alp = std::string( label ) + " Alpha";

	SetParamInfo( baseIndex + 0, hue.c_str(), FF_TYPE_HUE, defaultValue.h );
	SetParamInfo( baseIndex + 1, sat.c_str(), FF_TYPE_SATURATION, defaultValue.s );
	SetParamInfo( baseIndex + 2, bri.c_str(), FF_TYPE_BRIGHTNESS, defaultValue.b );
	SetParamInfo( baseIndex + 3, alp.c_str(), FF_TYPE_ALPHA, defaultValue.a );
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
	SetParamInfo( xIdx, ( prefix + "X" ).c_str(), FF_TYPE_STANDARD, Normalize( defaultValue.x, kSliceXYMin, kSliceXYMax ) );
	SetParamRange( xIdx, kSliceXYMin, kSliceXYMax );
	SetParamInfo( yIdx, ( prefix + "Y" ).c_str(), FF_TYPE_STANDARD, Normalize( defaultValue.y, kSliceXYMin, kSliceXYMax ) );
	SetParamRange( yIdx, kSliceXYMin, kSliceXYMax );
	SetParamInfo( wIdx, ( prefix + "Width" ).c_str(), FF_TYPE_STANDARD, Normalize( defaultValue.w, kSliceWHMin, kSliceWHMax ) );
	SetParamRange( wIdx, kSliceWHMin, kSliceWHMax );
	SetParamInfo( hIdx, ( prefix + "Height" ).c_str(), FF_TYPE_STANDARD, Normalize( defaultValue.h, kSliceWHMin, kSliceWHMax ) );
	SetParamRange( hIdx, kSliceWHMin, kSliceWHMax );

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

	const FFGLTextureStruct& inputTexture = *pGL->inputTextures[ 0 ];

	ScopedShaderBinding shaderBinding( shader.GetGLID() );
	ScopedSamplerActivation activateSampler( 0 );
	Scoped2DTextureBinding textureBinding( inputTexture.Handle );

	shader.Set( "InputTexture", 0 );
	FFGLTexCoords maxUV = GetMaxGLTexCoords( inputTexture );
	shader.Set( "MaxUV", maxUV.s, maxUV.t );

	float canvasWidthPx  = static_cast< float >( currentViewport.width );
	float canvasHeightPx = static_cast< float >( currentViewport.height );

	shader.Set( "CanvasSizePx", canvasWidthPx, canvasHeightPx );
	shader.Set( "EdgeWidthPx", edgeWidthPx );
	shader.Set( "OffsetPx", offsetPx );
	shader.Set( "SecondEdge", secondEdge ? 1.0f : 0.0f );

	float edgeR, edgeG, edgeB;
	HSVtoRGB( edgeColor.h, edgeColor.s, edgeColor.b, edgeR, edgeG, edgeB );
	shader.Set( "EdgeColor", edgeR, edgeG, edgeB, edgeColor.a );

	float innerR, innerG, innerB;
	HSVtoRGB( innerColor.h, innerColor.s, innerColor.b, innerR, innerG, innerB );
	shader.Set( "InnerColor", innerR, innerG, innerB, innerColor.a );

	shader.Set( "InnerOpacity", innerOpacity );
	shader.Set( "BlendMode", blendMode );

	shader.Set( "EffectType", effectType );
	shader.Set( "Symmetry", symmetry ? 1.0f : 0.0f );

	float effect1R, effect1G, effect1B;
	HSVtoRGB( effectColor1.h, effectColor1.s, effectColor1.b, effect1R, effect1G, effect1B );
	shader.Set( "EffectColor1", effect1R, effect1G, effect1B, effectColor1.a );

	float effect2R, effect2G, effect2B;
	HSVtoRGB( effectColor2.h, effectColor2.s, effectColor2.b, effect2R, effect2G, effect2B );
	shader.Set( "EffectColor2", effect2R, effect2G, effect2B, effectColor2.a );

	shader.Set( "EffectCycles", effectCycles );
	shader.Set( "EffectSpeed", speed * ( reverseRotation ? -1.0f : 1.0f ) );
	// Wrapped so the float uniform keeps enough precision over a long VJ set;
	// every effect turns this back into a phase via fract(time * speed).
	shader.Set( "SharedTime", static_cast< float >( std::fmod( GetSharedClockSeconds(), 10000.0 ) ) );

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
	if( dwIndex >= PT_SLICE_BASE && dwIndex < PT_SLICE_END )
	{
		unsigned int local = dwIndex - PT_SLICE_BASE;
		int slotIndex       = static_cast< int >( local / 5 );
		int field            = static_cast< int >( local % 5 );

		SliceSlot& slot = sliceSlots[ slotIndex ];
		switch( field )
		{
		case SF_ENABLED:
			slot.enabled = value != 0.0f;
			break;
		case SF_X:
			slot.x = Denormalize( value, kSliceXYMin, kSliceXYMax );
			break;
		case SF_Y:
			slot.y = Denormalize( value, kSliceXYMin, kSliceXYMax );
			break;
		case SF_W:
			slot.w = Denormalize( value, kSliceWHMin, kSliceWHMax );
			break;
		case SF_H:
			slot.h = Denormalize( value, kSliceWHMin, kSliceWHMax );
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
	case PT_EDGE_H:
		edgeColor.h = value;
		break;
	case PT_EDGE_S:
		edgeColor.s = value;
		break;
	case PT_EDGE_B:
		edgeColor.b = value;
		break;
	case PT_EDGE_A:
		edgeColor.a = value;
		break;
	case PT_INNER_H:
		innerColor.h = value;
		break;
	case PT_INNER_S:
		innerColor.s = value;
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
	case PT_BLEND_MODE:
		blendMode = static_cast< int >( value + 0.5f );
		break;
	case PT_EFFECT_TYPE:
		effectType = static_cast< int >( value + 0.5f );
		break;
	case PT_SYMMETRY:
		symmetry = value != 0.0f;
		break;
	case PT_EFFECT1_H:
		effectColor1.h = value;
		break;
	case PT_EFFECT1_S:
		effectColor1.s = value;
		break;
	case PT_EFFECT1_B:
		effectColor1.b = value;
		break;
	case PT_EFFECT1_A:
		effectColor1.a = value;
		break;
	case PT_EFFECT2_H:
		effectColor2.h = value;
		break;
	case PT_EFFECT2_S:
		effectColor2.s = value;
		break;
	case PT_EFFECT2_B:
		effectColor2.b = value;
		break;
	case PT_EFFECT2_A:
		effectColor2.a = value;
		break;
	case PT_EFFECT_CYCLES:
		effectCycles = Denormalize( value, kEffectCyclesMin, kEffectCyclesMax );
		break;
	case PT_SPEED:
		speed = Denormalize( value, kSpeedMin, kSpeedMax );
		break;
	case PT_REVERSE_ROTATION:
		reverseRotation = value != 0.0f;
		break;
	default:
		return FF_FAIL;
	}

	return FF_SUCCESS;
}

float SliceEdgePlugin::GetFloatParameter( unsigned int index )
{
	if( index >= PT_SLICE_BASE && index < PT_SLICE_END )
	{
		unsigned int local = index - PT_SLICE_BASE;
		int slotIndex       = static_cast< int >( local / 5 );
		int field            = static_cast< int >( local % 5 );

		const SliceSlot& slot = sliceSlots[ slotIndex ];
		switch( field )
		{
		case SF_ENABLED:
			return slot.enabled ? 1.0f : 0.0f;
		case SF_X:
			return Normalize( slot.x, kSliceXYMin, kSliceXYMax );
		case SF_Y:
			return Normalize( slot.y, kSliceXYMin, kSliceXYMax );
		case SF_W:
			return Normalize( slot.w, kSliceWHMin, kSliceWHMax );
		case SF_H:
			return Normalize( slot.h, kSliceWHMin, kSliceWHMax );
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
	case PT_EDGE_H:
		return edgeColor.h;
	case PT_EDGE_S:
		return edgeColor.s;
	case PT_EDGE_B:
		return edgeColor.b;
	case PT_EDGE_A:
		return edgeColor.a;
	case PT_INNER_H:
		return innerColor.h;
	case PT_INNER_S:
		return innerColor.s;
	case PT_INNER_B:
		return innerColor.b;
	case PT_INNER_A:
		return innerColor.a;
	case PT_INNER_OPACITY:
		return innerOpacity;
	case PT_BLEND_MODE:
		return static_cast< float >( blendMode );
	case PT_EFFECT_TYPE:
		return static_cast< float >( effectType );
	case PT_SYMMETRY:
		return symmetry ? 1.0f : 0.0f;
	case PT_EFFECT1_H:
		return effectColor1.h;
	case PT_EFFECT1_S:
		return effectColor1.s;
	case PT_EFFECT1_B:
		return effectColor1.b;
	case PT_EFFECT1_A:
		return effectColor1.a;
	case PT_EFFECT2_H:
		return effectColor2.h;
	case PT_EFFECT2_S:
		return effectColor2.s;
	case PT_EFFECT2_B:
		return effectColor2.b;
	case PT_EFFECT2_A:
		return effectColor2.a;
	case PT_EFFECT_CYCLES:
		return Normalize( effectCycles, kEffectCyclesMin, kEffectCyclesMax );
	case PT_SPEED:
		return Normalize( speed, kSpeedMin, kSpeedMax );
	case PT_REVERSE_ROTATION:
		return reverseRotation ? 1.0f : 0.0f;
	}

	return 0.0f;
}
