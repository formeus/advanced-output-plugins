#include "OutlinerPlugin.h"
#include "SharedClock.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace ffglex;

namespace
{
// Flat, group-free parameter list in panel order -- no SetParamGroup calls
// anywhere, on purpose. Groups render in Resolume as collapsed sections you
// have to click open before you can see anything, which the user asked to get
// rid of in Chaser; the real product's Outliner panel is one flat list too.
// Project comes FIRST: you pick the wall, then everything else about how it
// plays. Panel order IS parameter order in FFGL, so that shifts every index
// after it -- an instance in an older composition comes back one slot out of
// place and needs setting once. The user's call, over appending Project to the
// bottom of the panel where it doesn't belong.
constexpr unsigned int PT_PROJECT  = 0;
constexpr unsigned int PT_PATTERN  = 1;
constexpr unsigned int PT_SEQUENCE = 2;
constexpr unsigned int PT_STEP     = 3;
constexpr unsigned int PT_ECHOES   = 4;
constexpr unsigned int PT_SUSTAIN  = 5;
constexpr unsigned int PT_RELEASE  = 6;

constexpr unsigned int PT_WIDTH         = 7;
constexpr unsigned int PT_COLOR_H       = 8;// +1 S, +2 B, +3 A
constexpr unsigned int PT_FEATHER       = 12;
constexpr unsigned int PT_GLOW          = 13;
constexpr unsigned int PT_SECOND_EDGE   = 14;
constexpr unsigned int PT_INNER_H       = 15;// +1 S, +2 B, +3 A
constexpr unsigned int PT_INNER_OPACITY = 19;

constexpr unsigned int PT_ANIMATE        = 20;
constexpr unsigned int PT_PHASE          = 21;
constexpr unsigned int PT_ANIM_SPEED     = 22;
constexpr unsigned int PT_FAN            = 23;
constexpr unsigned int PT_RANDOMISE      = 24;
constexpr unsigned int PT_LENGTH         = 25;
constexpr unsigned int PT_COUNT          = 26;
constexpr unsigned int PT_ODD_EVEN       = 27;
constexpr unsigned int PT_FLIP_DIRECTION = 28;

constexpr unsigned int PT_SHOW_ORIGINAL = 29;

constexpr unsigned int PT_EFFECT_TYPE   = 30;
constexpr unsigned int PT_SYMMETRY      = 31;
constexpr unsigned int PT_EFFECT1_H     = 32;// +1 S, +2 B, +3 A
constexpr unsigned int PT_EFFECT2_H     = 36;// +1 S, +2 B, +3 A
constexpr unsigned int PT_EFFECT_CYCLES = 40;
constexpr unsigned int PT_EFFECT_SPEED  = 41;

constexpr float kEchoesMin = 0.0f;
constexpr float kEchoesMax = 32.0f;

constexpr float kWidthMinPx   = 0.0f;
constexpr float kWidthMaxPx   = 64.0f;
// Capped at the same 64 px as Width. It used to run to 256 px, which on a
// 10 px stroke washes the outline out completely long before the slider is
// half way -- all the usable travel was crammed into the first couple of
// percent, reported as "prevelik range".
constexpr float kFeatherMinPx = 0.0f;
constexpr float kFeatherMaxPx = 64.0f;

constexpr float kCountMin = 1.0f;
constexpr float kCountMax = 8.0f;

// Speed is a FREE-RUNNING rate in loops per second, read off SharedClock --
// it is NOT a multiplier on Phase. As a multiplier it did nothing at all
// unless Phase was animated, and any non-integer value made the animation
// visibly jump every time the host's timeline looped back to zero, because
// Phase*Speed wrapped to a fraction instead of a whole loop. A clock that
// never resets cannot do that. See Outliner/CLAUDE.md.
constexpr float kAnimSpeedMin = 0.0f;
constexpr float kAnimSpeedMax = 4.0f;

constexpr float kEffectCyclesMin = 1.0f;
constexpr float kEffectCyclesMax = 16.0f;
constexpr float kEffectSpeedMin  = 0.0f;
constexpr float kEffectSpeedMax  = 4.0f;

// Sized against the user's real LED wall (~80 slices) with headroom; also
// sizes the SliceData texture.
constexpr size_t kMaxSlices = 256;

// A slice whose centre is within this many pixels of the wall's centre X
// counts as "exactly in the center" and gets the documented mirrored
// treatment (both directions drawn) rather than an arbitrary left/right pick.
constexpr float kCentreEpsPx = 1.0f;

float Normalize( float value, float lo, float hi )
{
	return ( value - lo ) / ( hi - lo );
}
float Denormalize( float t, float lo, float hi )
{
	return lo + t * ( hi - lo );
}
int RoundToInt( float value )
{
	return static_cast< int >( value + 0.5f );
}

// Floored modulo (always in [0, m)), unlike fmod/% which can go negative.
double FloorMod( double a, double m )
{
	if( m <= 0.0 )
		return 0.0;
	double r = std::fmod( a, m );
	return r < 0.0 ? r + m : r;
}
int FloorModInt( int a, int m )
{
	if( m <= 0 )
		return 0;
	int r = a % m;
	return r < 0 ? r + m : r;
}

// Randomise offsets each slice's animation by a fixed pseudo-random amount.
// Deliberately a DETERMINISTIC hash of the slice index, not a real RNG: the
// same composition reopened later, and every instance of this plugin, must
// produce the identical scatter or a saved look doesn't come back. (The
// Random plugin has the opposite requirement and correctly uses a real
// mt19937 -- these are not the same case, don't unify them.)
float StableHash01( int i )
{
	uint32_t x = static_cast< uint32_t >( i ) * 2654435761u + 1013904223u;
	x ^= x >> 16;
	x *= 2246822519u;
	x ^= x >> 13;
	x *= 3266489917u;
	x ^= x >> 16;
	return static_cast< float >( x ) / 4294967296.0f;
}

// Shader sources load from disk at InitGL for a fast dev loop. InitGL runs
// once per instance load, so a shader edit still needs the effect removed and
// re-added in Resolume.
std::string LoadShaderFile( const char* filename )
{
	std::ostringstream path;
	path << OUTLINER_SHADER_DIR << "/" << filename;
	std::ifstream      file( path.str() );
	std::ostringstream contents;
	contents << file.rdbuf();
	return contents.str();
}

const char kGLSLVersion[] = "#version 410 core\n";

bool IsSliceActiveInStep( const std::vector< std::vector< std::string > >& stepList, int step, const std::string& sliceName )
{
	if( stepList.empty() || step < 0 || step >= static_cast< int >( stepList.size() ) )
		return false;
	for( const std::string& name : stepList[ step ] )
		if( name == sliceName )
			return true;
	return false;
}

}// namespace

static CFFGLPluginInfo PluginInfo(
	PluginFactory< OutlinerPlugin >,
	"OTLN",                                                                                  // Plugin unique ID (max 4 chars)
	"Outliner",                                                                              // Plugin name
	2,                                                                                       // API major version
	1,                                                                                       // API minor version
	1,                                                                                       // Plugin major version
	0,                                                                                       // Plugin minor version
	FF_EFFECT,                                                                               // Plugin type
	"Outlines your Advanced Output slices, with animated lines running around each perimeter",// Description
	"github.com/gregorkunc/resolume_plugin"                                                  // About
);

OutlinerPlugin::OutlinerPlugin()
{
	SetMinInputs( 1 );
	SetMaxInputs( 1 );

	// Which editor project this instance reads. Entry 0 is always
	// "Active (editor)" = ChaserSequences.json, i.e. whichever project the
	// editor has open -- the behaviour every instance had before projects
	// were selectable, so an untouched dropdown changes nothing.
	// Repopulated at runtime from the files actually on disk.
	SetParamInfo( PT_PROJECT, "Project", FF_TYPE_OPTION, static_cast< float >( projectIndex ) );
	SetParamElements( PT_PROJECT, { "Active (editor)" }, { 0.0f }, false );

	// -- Sequence gating, same two-dropdown split as Chaser --
	SetParamInfo( PT_PATTERN, "Pattern", FF_TYPE_OPTION, static_cast< float >( patternIndex ) );
	SetParamElements( PT_PATTERN, { "Off" }, { 0.0f }, false );

	SetParamInfo( PT_SEQUENCE, "Sequence", FF_TYPE_OPTION, static_cast< float >( sequenceIndex ) );
	SetParamElements( PT_SEQUENCE, { "All Slices" }, { 0.0f }, false );

	SetParamInfo( PT_STEP, "Step", FF_TYPE_STANDARD, step );

	SetParamInfo( PT_ECHOES, "Echoes", FF_TYPE_INTEGER, Normalize( static_cast< float >( echoes ), kEchoesMin, kEchoesMax ) );
	SetParamRange( PT_ECHOES, kEchoesMin, kEchoesMax );

	SetParamInfo( PT_SUSTAIN, "Sustain", FF_TYPE_STANDARD, sustain );
	SetParamInfo( PT_RELEASE, "Release", FF_TYPE_STANDARD, release );

	// -- Outline look --
	SetParamInfo( PT_WIDTH, "Width", FF_TYPE_STANDARD, Normalize( widthPx, kWidthMinPx, kWidthMaxPx ) );
	SetParamRange( PT_WIDTH, kWidthMinPx, kWidthMaxPx );

	RegisterColorParam( PT_COLOR_H, "Color", outlineColor );

	SetParamInfo( PT_FEATHER, "Feather", FF_TYPE_STANDARD, Normalize( featherPx, kFeatherMinPx, kFeatherMaxPx ) );
	SetParamRange( PT_FEATHER, kFeatherMinPx, kFeatherMaxPx );

	SetParamInfo( PT_GLOW, "Glow", FF_TYPE_STANDARD, glow );
	SetParamInfo( PT_SECOND_EDGE, "2nd Edge", FF_TYPE_BOOLEAN, secondEdge ? 1.0f : 0.0f );

	RegisterColorParam( PT_INNER_H, "Inner Color", innerColor );
	SetParamInfo( PT_INNER_OPACITY, "Inner Opacity", FF_TYPE_STANDARD, innerOpacity );

	// -- Animate block --
	SetParamInfo( PT_ANIMATE, "Animate", FF_TYPE_BOOLEAN, animate ? 1.0f : 0.0f );
	SetParamInfo( PT_PHASE, "Phase", FF_TYPE_STANDARD, phase );

	SetParamInfo( PT_ANIM_SPEED, "Speed", FF_TYPE_STANDARD, Normalize( animSpeed, kAnimSpeedMin, kAnimSpeedMax ) );
	SetParamRange( PT_ANIM_SPEED, kAnimSpeedMin, kAnimSpeedMax );

	SetParamInfo( PT_FAN, "Fan", FF_TYPE_STANDARD, fan );
	SetParamInfo( PT_RANDOMISE, "Randomise", FF_TYPE_STANDARD, randomise );
	SetParamInfo( PT_LENGTH, "Length", FF_TYPE_STANDARD, lineLength );

	SetParamInfo( PT_COUNT, "Count", FF_TYPE_INTEGER, Normalize( static_cast< float >( lineCount ), kCountMin, kCountMax ) );
	SetParamRange( PT_COUNT, kCountMin, kCountMax );

	SetParamInfo( PT_ODD_EVEN, "Odd/Even", FF_TYPE_BOOLEAN, oddEven ? 1.0f : 0.0f );
	SetParamInfo( PT_FLIP_DIRECTION, "Flip Direction", FF_TYPE_BOOLEAN, flipDirection ? 1.0f : 0.0f );

	SetParamInfo( PT_SHOW_ORIGINAL, "Show Original", FF_TYPE_BOOLEAN, showOriginal ? 1.0f : 0.0f );

	// -- Effect block, ported from SliceEdge --
	SetParamInfo( PT_EFFECT_TYPE, "Effect", FF_TYPE_OPTION, static_cast< float >( effectType ) );
	SetParamElements( PT_EFFECT_TYPE, { "None", "Rotating Rays", "Side To Side", "Up & Down", "Chaser", "Rainbow" }, { 0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f }, false );

	SetParamInfo( PT_SYMMETRY, "Symmetry", FF_TYPE_BOOLEAN, symmetry ? 1.0f : 0.0f );

	RegisterColorParam( PT_EFFECT1_H, "Effect Color 1", effectColor1 );
	RegisterColorParam( PT_EFFECT2_H, "Effect Color 2", effectColor2 );

	SetParamInfo( PT_EFFECT_CYCLES, "Effect Cycles", FF_TYPE_INTEGER, Normalize( effectCycles, kEffectCyclesMin, kEffectCyclesMax ) );
	SetParamRange( PT_EFFECT_CYCLES, kEffectCyclesMin, kEffectCyclesMax );

	SetParamInfo( PT_EFFECT_SPEED, "Effect Speed", FF_TYPE_STANDARD, Normalize( effectSpeed, kEffectSpeedMin, kEffectSpeedMax ) );
	SetParamRange( PT_EFFECT_SPEED, kEffectSpeedMin, kEffectSpeedMax );

	// Load BOTH files now, at construction, rather than waiting for the first
	// ProcessOpenGL call -- Resolume only calls ProcessOpenGL while the effect
	// is actually rendering, so loading there meant the plugin knew about zero
	// slices from the moment it was added until something rendered, which
	// reads as "the plugin does nothing at all." Must come after the
	// SetParamInfo/SetParamElements calls above, which the dropdown rebuild
	// depends on.
	ReloadScreensetupIfChanged();
	ReloadSequenceFileIfChanged();

	static int nextInstanceId = 1;
	instanceId                = nextInstanceId++;
	char buf[ 96 ];
	std::snprintf( buf, sizeof( buf ), "Outliner: created instance #%d", instanceId );
	FFGLLog::LogToHost( buf );
}

OutlinerPlugin::~OutlinerPlugin()
{
	// Paired with the creation log above: an instance created and destroyed in
	// the same instant never reached InitGL, which is what the SDK does when a
	// parameter setter returns FF_FAIL.
	char buf[ 96 ];
	std::snprintf( buf, sizeof( buf ), "Outliner: destroyed instance #%d", instanceId );
	FFGLLog::LogToHost( buf );
}

void OutlinerPlugin::RegisterColorParam( unsigned int baseIndex, const char* label, const HSBAColor& defaultValue )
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

std::string OutlinerPlugin::ResolveScreensetupPath()
{
	const char* home = std::getenv( "HOME" );
	return std::string( home ? home : "" ) + "/Documents/Resolume Arena/Preferences/AdvancedOutput.xml";
}

// Not static any more: which file this instance reads depends on the Project
// dropdown. The reload below already reparses whenever the resolved path
// changes, so switching project takes effect within a frame.
std::string OutlinerPlugin::ResolveSequenceFilePath() const
{
	return SequenceFilePathForProject( selectedProjectName );
}

// The Project dropdown follows the files on disk, so creating or deleting a
// project in the editor shows up here without a reload. Gated on the
// Preferences directory's mtime rather than re-listing it every frame --
// adding or removing a file moves it, which is exactly the event we care
// about.
void OutlinerPlugin::UpdateProjectDropdownIfChanged()
{
	const long long stamp = SequenceDirStamp();
	if( stamp == lastProjectDirStamp && projectDirCheckedOnce )
		return;
	lastProjectDirStamp   = stamp;
	projectDirCheckedOnce = true;

	std::vector< std::string > names = ListSequenceProjects();
	if( names == lastProjectNames )
		return;
	lastProjectNames = names;

	// Entry 0 is the editor's active project and always exists, so the
	// dropdown is never empty and index 0 always means the old behaviour.
	std::vector< std::string > labels;
	std::vector< float >       values;
	labels.push_back( "Active (editor)" );
	values.push_back( 0.0f );
	for( size_t i = 0; i < names.size(); ++i )
	{
		labels.push_back( names[ i ] );
		values.push_back( static_cast< float >( i + 1 ) );
	}
	SetParamElements( PT_PROJECT, labels, values, true );

	// Pinned by NAME across a rebuild, same as the Sequence dropdown: adding a
	// project must not silently repoint an instance at a different wall.
	if( selectedProjectName.empty() )
	{
		projectIndex = 0;
	}
	else
	{
		auto hit = std::find( names.begin(), names.end(), selectedProjectName );
		if( hit != names.end() )
		{
			projectIndex = static_cast< int >( std::distance( names.begin(), hit ) ) + 1;
		}
		else
		{
			// Renamed or deleted. Fall back to the editor's active project
			// rather than to some arbitrary neighbour.
			FFGLLog::LogToHost( ( "Outliner: project '" + selectedProjectName + "' is gone, falling back to the editor's active project" ).c_str() );
			selectedProjectName.clear();
			projectIndex = 0;
		}
	}
	SetFloatParameter( PT_PROJECT, static_cast< float >( projectIndex ) );
}

void OutlinerPlugin::ReloadScreensetupIfChanged()
{
	const std::string resolvedPath = ResolveScreensetupPath();

	std::error_code ec;
	auto            currentMTime = std::filesystem::last_write_time( resolvedPath, ec );
	const bool      fileReadable = !ec;

	// When AdvancedOutput.xml is only a `presetFile` pointer, editing the
	// setup in Arena rewrites the *preset* and leaves the pointer alone -- so
	// watching the pointer's mtime alone would never notice a change.
	bool geometryChanged = false;
	if( !lastGeometryPath.empty() && lastGeometryPath != resolvedPath )
	{
		std::error_code geomEc;
		auto            geomMTime = std::filesystem::last_write_time( lastGeometryPath, geomEc );
		geometryChanged           = geomEc || geomMTime != lastGeometryMTime;
	}

	const bool needsReparse = ( resolvedPath != lastResolvedXmlPath ) || geometryChanged ||
	                          ( fileReadable && ( !lastXmlReadable || currentMTime != lastXmlMTime ) );

	if( fileReadable && needsReparse )
	{
		float       compWidth = 0.0f, compHeight = 0.0f;
		std::string geometryPath;
		if( !ParseScreenSetupXml( resolvedPath, allSlicesFromFile, compWidth, compHeight, &geometryPath ) )
			allSlicesFromFile.clear();
		lastXmlMTime = currentMTime;

		lastGeometryPath = geometryPath;
		std::error_code geomEc;
		lastGeometryMTime = std::filesystem::last_write_time( lastGeometryPath, geomEc );

		std::string msg = "Outliner: loaded " + std::to_string( allSlicesFromFile.size() ) + " slice(s) from " + geometryPath;
		if( compWidth > 0.0f && compHeight > 0.0f )
			msg += " (XML composition " + std::to_string( static_cast< int >( compWidth ) ) + "x" + std::to_string( static_cast< int >( compHeight ) ) + ")";
		FFGLLog::LogToHost( msg.c_str() );

		// Every slice, not just the count. The repo's own debugging rule
		// (see ../CLAUDE.md) is to compare these lines against Arena and look
		// for a Y mirror BEFORE suspecting sequences or the parser -- that
		// rule exists because a mirrored shader cost Chaser a full round of
		// work aimed at the wrong layer. Logged only on an actual reparse, so
		// it costs nothing per frame.
		for( size_t i = 0; i < allSlicesFromFile.size(); ++i )
		{
			const SliceInfo& s = allSlicesFromFile[ i ];
			char             line[ 320 ];
			std::snprintf( line, sizeof( line ),
			               "Outliner:   slice[%zu] '%s' centre(%.0f,%.0f) quad(%.0f,%.0f)(%.0f,%.0f)(%.0f,%.0f)(%.0f,%.0f)",
			               i, s.sliceName.c_str(),
			               ( s.x0 + s.x1 + s.x2 + s.x3 ) * 0.25f,
			               ( s.y0 + s.y1 + s.y2 + s.y3 ) * 0.25f,
			               s.x0, s.y0, s.x1, s.y1, s.x2, s.y2, s.x3, s.y3 );
			FFGLLog::LogToHost( line );
		}
	}
	else if( !fileReadable && ( lastXmlReadable || !xmlCheckedOnce ) )
	{
		// The !xmlCheckedOnce half matters: without it, a file that was never
		// readable logs absolutely nothing, making a bad path indistinguishable
		// from "loaded fine, just empty."
		allSlicesFromFile.clear();
		FFGLLog::LogToHost( ( "Outliner: screensetup file NOT readable: " + resolvedPath ).c_str() );
	}

	lastResolvedXmlPath = resolvedPath;
	lastXmlReadable     = fileReadable;
	xmlCheckedOnce      = true;
}

void OutlinerPlugin::ReloadSequenceFileIfChanged()
{
	// Before resolving the path: the Project dropdown decides which file
	// that is, and it follows the files the editor writes.
	UpdateProjectDropdownIfChanged();

	const std::string resolvedPath = ResolveSequenceFilePath();

	std::error_code ec;
	auto            currentMTime = std::filesystem::last_write_time( resolvedPath, ec );
	const bool      fileReadable = !ec;

	const bool needsReparse = ( resolvedPath != lastResolvedSequencePath ) ||
	                          ( fileReadable && ( !lastSequenceReadable || currentMTime != lastSequenceMTime ) );

	if( fileReadable && needsReparse )
	{
		if( !ParseSequenceFile( resolvedPath, cachedSequences, hiddenSliceNames ) )
		{
			cachedSequences.clear();
			hiddenSliceNames.clear();
		}
		lastSequenceMTime = currentMTime;
		FFGLLog::LogToHost( ( "Outliner: loaded " + std::to_string( cachedSequences.size() ) + " sequence(s) from " + resolvedPath ).c_str() );
		UpdateSequenceDropdownIfChanged();
	}
	else if( !fileReadable && ( lastSequenceReadable || !sequenceCheckedOnce ) )
	{
		cachedSequences.clear();
		hiddenSliceNames.clear();
		FFGLLog::LogToHost( ( "Outliner: sequence file NOT readable: " + resolvedPath ).c_str() );
		UpdateSequenceDropdownIfChanged();
	}

	lastResolvedSequencePath = resolvedPath;
	lastSequenceReadable     = fileReadable;
	sequenceCheckedOnce      = true;
}

void OutlinerPlugin::UpdateSequenceDropdownIfChanged()
{
	// One file, two dropdowns -- same split as Chaser, by the "generated" flag
	// the editor writes rather than by name, so renaming a pattern can't break
	// it.
	std::vector< std::string > userNames;
	std::vector< std::string > patternNames;
	userSequenceIndices.clear();
	patternSequenceIndices.clear();

	for( size_t i = 0; i < cachedSequences.size(); ++i )
	{
		if( cachedSequences[ i ].generated )
		{
			patternNames.push_back( cachedSequences[ i ].name );
			patternSequenceIndices.push_back( i );
		}
		else
		{
			userNames.push_back( cachedSequences[ i ].name );
			userSequenceIndices.push_back( i );
		}
	}

	// THE difference from Chaser. Chaser's Sequence list is only sequences, and
	// no selection means nothing lights up. An outliner with no sequence must
	// outline EVERYTHING (the real product's "View: All"), so entry 0 is a
	// permanent "All Slices" that means "no gating at all" and userSequence
	// indices are offset by one from here on.
	userNames.insert( userNames.begin(), "All Slices" );

	// "Off" is always first in Pattern and always means "use Sequence
	// instead", so the two dropdowns never fight over which one is playing.
	patternNames.insert( patternNames.begin(), "Off" );

	// raiseEvent=true so Resolume refreshes the option list immediately.
	if( userNames != lastDropdownNames )
	{
		std::vector< float > values( userNames.size() );
		for( size_t i = 0; i < userNames.size(); ++i )
			values[ i ] = static_cast< float >( i );
		SetParamElements( PT_SEQUENCE, userNames, values, true );
		lastDropdownNames = userNames;

		// Keep the selection pinned by NAME across a rebuild, not by raw index,
		// so reordering sequences in the editor doesn't silently swap which one
		// is playing.
		int newIndex = 0;
		for( size_t i = 0; i < userNames.size(); ++i )
		{
			if( userNames[ i ] == lastSelectedSequenceName )
			{
				newIndex = static_cast< int >( i );
				break;
			}
		}
		sequenceIndex            = newIndex;
		lastSelectedSequenceName = userNames[ static_cast< size_t >( newIndex ) ];
	}

	if( patternNames != lastPatternDropdownNames )
	{
		std::vector< float > values( patternNames.size() );
		for( size_t i = 0; i < patternNames.size(); ++i )
			values[ i ] = static_cast< float >( i );
		SetParamElements( PT_PATTERN, patternNames, values, true );
		lastPatternDropdownNames = patternNames;

		int newIndex = 0;
		for( size_t i = 0; i < patternNames.size(); ++i )
		{
			if( patternNames[ i ] == lastSelectedPatternName )
			{
				newIndex = static_cast< int >( i );
				break;
			}
		}
		patternIndex            = newIndex;
		lastSelectedPatternName = patternNames[ static_cast< size_t >( newIndex ) ];
	}
}

FFResult OutlinerPlugin::InitGL( const FFGLViewportStruct* vp )
{
	std::string vertexSource   = kGLSLVersion + LoadShaderFile( "outliner.vert" );
	std::string fragmentSource = kGLSLVersion + LoadShaderFile( "outliner.frag" );

	// Logged unconditionally (once per instance load, so it costs nothing).
	// Without it an InitGL failure is completely invisible: Resolume just
	// silently never calls ProcessOpenGL, and quad.Initialise() in particular
	// reports nothing at all on failure.
	{
		char buf[ 256 ];
		std::snprintf( buf, sizeof( buf ), "Outliner: InitGL -- vert %zu bytes, frag %zu bytes, viewport %ux%u",
		               vertexSource.size(), fragmentSource.size(),
		               vp ? vp->width : 0u, vp ? vp->height : 0u );
		FFGLLog::LogToHost( buf );
	}

	if( !shader.Compile( vertexSource.c_str(), fragmentSource.c_str() ) )
	{
		FFGLLog::LogToHost( "Outliner: InitGL FAILED -- shader compile/link" );
		DeInitGL();
		return FF_FAIL;
	}
	if( !quad.Initialise() )
	{
		FFGLLog::LogToHost( "Outliner: InitGL FAILED -- screen quad init" );
		DeInitGL();
		return FF_FAIL;
	}

	// One RGBA32F texture, kMaxSlices wide and 4 rows tall, holding all slice
	// geometry, the sequence gate and the per-slice animation offsets (see
	// shaders/outliner.frag for the layout). NEAREST filtering and texelFetch
	// mean no interpolation ever touches these values.
	glGenTextures( 1, &sliceDataTexture );
	glActiveTexture( GL_TEXTURE1 );
	glBindTexture( GL_TEXTURE_2D, sliceDataTexture );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA32F, static_cast< GLsizei >( kMaxSlices ), 4, 0, GL_RGBA, GL_FLOAT, nullptr );
	glBindTexture( GL_TEXTURE_2D, 0 );
	glActiveTexture( GL_TEXTURE0 );// hand the context back in its default state

	FFGLLog::LogToHost( "Outliner: InitGL OK" );
	return CFFGLPlugin::InitGL( vp );
}

FFResult OutlinerPlugin::ProcessOpenGL( ProcessOpenGLStruct* pGL )
{
	if( !loggedProcessEntry )
	{
		loggedProcessEntry = true;
		char buf[ 256 ];
		std::snprintf( buf, sizeof( buf ), "Outliner: ProcessOpenGL entered -- numInputTextures %d, viewport %ux%u",
		               pGL ? static_cast< int >( pGL->numInputTextures ) : -1,
		               currentViewport.width, currentViewport.height );
		FFGLLog::LogToHost( buf );
	}

	// Both reloads run before the input-texture check on purpose: keeping the
	// plugin's view of these files live must not depend on there being a frame
	// to draw.
	ReloadScreensetupIfChanged();
	ReloadSequenceFileIfChanged();

	if( pGL->numInputTextures < 1 || pGL->inputTextures[ 0 ] == nullptr )
		return FF_FAIL;

	const FFGLTextureStruct& inputTexture = *pGL->inputTextures[ 0 ];

	// Slices hidden in the Sequence Editor are dropped entirely: never
	// outlined, and excluded from the shader's hit test too, so an overlapping
	// slice underneath a hidden one becomes reachable.
	std::vector< const SliceInfo* > visibleSlices;
	visibleSlices.reserve( allSlicesFromFile.size() );
	for( const SliceInfo& s : allSlicesFromFile )
	{
		if( std::find( hiddenSliceNames.begin(), hiddenSliceNames.end(), s.sliceName ) == hiddenSliceNames.end() )
			visibleSlices.push_back( &s );
	}
	if( visibleSlices.size() > kMaxSlices )
		visibleSlices.resize( kMaxSlices );

	const int totalSlots = static_cast< int >( visibleSlices.size() );

	// ---- Resolve the selected sequence ----
	// Pattern wins whenever it isn't Off. Sequence index 0 is "All Slices",
	// which resolves to no sequence at all -- and that means gate 1.0, not 0.0.
	const ChaserSequence* chosen = nullptr;
	if( patternIndex > 0 && static_cast< size_t >( patternIndex - 1 ) < patternSequenceIndices.size() )
	{
		chosen = &cachedSequences[ patternSequenceIndices[ static_cast< size_t >( patternIndex - 1 ) ] ];
	}
	else if( sequenceIndex > 0 && static_cast< size_t >( sequenceIndex - 1 ) < userSequenceIndices.size() )
	{
		chosen = &cachedSequences[ userSequenceIndices[ static_cast< size_t >( sequenceIndex - 1 ) ] ];
	}
	const int effectiveStepCount = chosen ? std::max( 1, static_cast< int >( chosen->steps.size() ) ) : 1;

	// ---- Step position: driven entirely by the Step param, which the user
	// animates with Resolume's own BPM Sync/Timeline/FFT. No internal clock. ----
	const double stepValue = FloorMod( static_cast< double >( step ) * effectiveStepCount, static_cast< double >( effectiveStepCount ) );
	const int    stepFloor = static_cast< int >( std::floor( stepValue ) );
	const float  stepFrac  = static_cast< float >( stepValue - stepFloor );

	const int   windowLength   = std::min( 1 + std::max( 0, echoes ), effectiveStepCount );
	const float clampedSustain = std::min( std::max( sustain, 0.0f ), 1.0f );
	const float clampedRelease = std::max( clampedSustain, std::min( std::max( release, 0.0f ), 1.0f ) );
	const float holdSteps      = static_cast< float >( std::max( 0, echoes ) );

	// ---- Per-slice gate, and the per-slice animation constants the shader
	// would otherwise have to recompute for every pixel ----
	// The wall's centre is the MEAN of the visible slice centres, not the
	// bounding box centre, so one outlying slice can't drag "the middle"
	// somewhere the eye doesn't agree with.
	float wallCentreX = 0.0f, wallCentreY = 0.0f;
	for( int i = 0; i < totalSlots; ++i )
	{
		const SliceInfo& s = *visibleSlices[ static_cast< size_t >( i ) ];
		wallCentreX += ( s.x0 + s.x1 + s.x2 + s.x3 ) * 0.25f;
		wallCentreY += ( s.y0 + s.y1 + s.y2 + s.y3 ) * 0.25f;
	}
	if( totalSlots > 0 )
	{
		wallCentreX /= static_cast< float >( totalSlots );
		wallCentreY /= static_cast< float >( totalSlots );
	}

	float maxDistFromCentre = 1.0f;
	for( int i = 0; i < totalSlots; ++i )
	{
		const SliceInfo& s  = *visibleSlices[ static_cast< size_t >( i ) ];
		const float      cx = ( s.x0 + s.x1 + s.x2 + s.x3 ) * 0.25f;
		const float      cy = ( s.y0 + s.y1 + s.y2 + s.y3 ) * 0.25f;
		maxDistFromCentre   = std::max( maxDistFromCentre, std::hypot( cx - wallCentreX, cy - wallCentreY ) );
	}

	std::vector< float > sliceGate( static_cast< size_t >( totalSlots ), 1.0f );
	std::vector< float > sliceDir( static_cast< size_t >( totalSlots ), 1.0f );
	std::vector< float > sliceFan( static_cast< size_t >( totalSlots ), 0.0f );
	std::vector< float > sliceRand( static_cast< size_t >( totalSlots ), 0.0f );

	for( int i = 0; i < totalSlots; ++i )
	{
		const SliceInfo&   s         = *visibleSlices[ static_cast< size_t >( i ) ];
		const std::string& sliceName = s.sliceName;

		// -- Sequence gate. No sequence selected ("All Slices") means every
		// slice is fully on: that is what a plain Outliner does, and it is the
		// opposite of Chaser's default, deliberately. --
		float gate = 1.0f;
		if( chosen )
		{
			gate = 0.0f;
			for( int k = 0; k < windowLength; ++k )
			{
				const int stepToCheck = FloorModInt( stepFloor - k, effectiveStepCount );
				if( !IsSliceActiveInStep( chosen->steps, stepToCheck, sliceName ) )
					continue;

				// How long ago this hit fired, measured in steps. Echoes HOLDS
				// it fully visible for that many extra steps, and only then does
				// Sustain/Release fade it over one final step -- same semantics
				// as Chaser, where stretching the whole envelope instead was
				// reported as "Echoes 1 looks like no echo whatsoever."
				const float ageSteps = static_cast< float >( k ) + stepFrac;
				if( ageSteps < holdSteps )
				{
					gate = 1.0f;
				}
				else
				{
					const float t = ageSteps - holdSteps;
					if( t < clampedSustain )
						gate = 1.0f;
					else if( t < clampedRelease )
						gate = 1.0f - ( t - clampedSustain ) / std::max( clampedRelease - clampedSustain, 1e-5f );
					else
						gate = 0.0f;
				}
				break;// most recent matching hit wins
			}
		}
		sliceGate[ static_cast< size_t >( i ) ] = gate;

		// -- Travel direction, per the documented rule: "slices to the right of
		// the center will always animate clockwise, slices to the left of the
		// center will animate counter clockwise and slices exactly in the
		// center will be mirrored." dir == 0 encodes "mirrored"; the shader
		// draws both directions and takes the brighter. --
		const float cx = ( s.x0 + s.x1 + s.x2 + s.x3 ) * 0.25f;
		const float cy = ( s.y0 + s.y1 + s.y2 + s.y3 ) * 0.25f;
		const float dx = cx - wallCentreX;

		float dir = ( std::fabs( dx ) < kCentreEpsPx ) ? 0.0f : ( dx > 0.0f ? 1.0f : -1.0f );
		if( flipDirection )
			dir = -dir;
		if( oddEven && ( i & 1 ) )
			dir = -dir;
		sliceDir[ static_cast< size_t >( i ) ] = dir;

		// Fan offsets each slice's animation "from the center outward", so the
		// offset has to grow with distance from the wall's centre.
		sliceFan[ static_cast< size_t >( i ) ]  = std::hypot( cx - wallCentreX, cy - wallCentreY ) / maxDistFromCentre;
		sliceRand[ static_cast< size_t >( i ) ] = StableHash01( i );
	}

	// ---- Upload slice data into the RGBA32F texture and draw ----
	ScopedShaderBinding shaderBinding( shader.GetGLID() );

	if( totalSlots > 0 )
	{
		std::vector< float > rowVerts01( static_cast< size_t >( totalSlots ) * 4 );
		std::vector< float > rowVerts23( static_cast< size_t >( totalSlots ) * 4 );
		std::vector< float > rowAnim( static_cast< size_t >( totalSlots ) * 4 );
		std::vector< float > rowBounds( static_cast< size_t >( totalSlots ) * 4 );
		for( int i = 0; i < totalSlots; ++i )
		{
			const SliceInfo& s = *visibleSlices[ static_cast< size_t >( i ) ];
			const size_t     o = static_cast< size_t >( i ) * 4;

			rowVerts01[ o + 0 ] = s.x0;
			rowVerts01[ o + 1 ] = s.y0;
			rowVerts01[ o + 2 ] = s.x1;
			rowVerts01[ o + 3 ] = s.y1;

			rowVerts23[ o + 0 ] = s.x2;
			rowVerts23[ o + 1 ] = s.y2;
			rowVerts23[ o + 2 ] = s.x3;
			rowVerts23[ o + 3 ] = s.y3;

			rowAnim[ o + 0 ] = sliceGate[ static_cast< size_t >( i ) ];
			rowAnim[ o + 1 ] = sliceDir[ static_cast< size_t >( i ) ];
			rowAnim[ o + 2 ] = sliceFan[ static_cast< size_t >( i ) ];
			rowAnim[ o + 3 ] = sliceRand[ static_cast< size_t >( i ) ];

			// The parser already keeps a bounding box of the 4 vertices. It must
			// never be used as the hit test (rotated slices), but it is a very
			// cheap reject: 4 compares instead of 4 cross products, for every
			// slice the pixel isn't anywhere near -- which is nearly all of them
			// on an 80-slice wall.
			rowBounds[ o + 0 ] = s.minX;
			rowBounds[ o + 1 ] = s.minY;
			rowBounds[ o + 2 ] = s.maxX;
			rowBounds[ o + 3 ] = s.maxY;
		}

		glActiveTexture( GL_TEXTURE1 );
		glBindTexture( GL_TEXTURE_2D, sliceDataTexture );
		glTexSubImage2D( GL_TEXTURE_2D, 0, 0, 0, totalSlots, 1, GL_RGBA, GL_FLOAT, rowVerts01.data() );
		glTexSubImage2D( GL_TEXTURE_2D, 0, 0, 1, totalSlots, 1, GL_RGBA, GL_FLOAT, rowVerts23.data() );
		glTexSubImage2D( GL_TEXTURE_2D, 0, 0, 2, totalSlots, 1, GL_RGBA, GL_FLOAT, rowAnim.data() );
		glTexSubImage2D( GL_TEXTURE_2D, 0, 0, 3, totalSlots, 1, GL_RGBA, GL_FLOAT, rowBounds.data() );
		glActiveTexture( GL_TEXTURE0 );
	}

	ScopedSamplerActivation activateSampler( 0 );
	Scoped2DTextureBinding  textureBinding( inputTexture.Handle );

	shader.Set( "InputTexture", 0 );
	shader.Set( "SliceData", 1 );
	FFGLTexCoords maxUV = GetMaxGLTexCoords( inputTexture );
	shader.Set( "MaxUV", maxUV.s, maxUV.t );
	shader.Set( "CanvasSizePx", static_cast< float >( currentViewport.width ), static_cast< float >( currentViewport.height ) );
	shader.Set( "SliceCount", totalSlots );

	shader.Set( "WidthPx", widthPx );
	shader.Set( "FeatherPx", featherPx );
	shader.Set( "Glow", glow );
	shader.Set( "SecondEdge", secondEdge ? 1.0f : 0.0f );

	float colorR, colorG, colorB;
	HSVtoRGB( outlineColor.h, outlineColor.s, outlineColor.b, colorR, colorG, colorB );
	shader.Set( "OutlineColor", colorR, colorG, colorB, outlineColor.a );

	float innerR, innerG, innerB;
	HSVtoRGB( innerColor.h, innerColor.s, innerColor.b, innerR, innerG, innerB );
	shader.Set( "InnerColor", innerR, innerG, innerB, innerColor.a );
	shader.Set( "InnerOpacity", innerOpacity );

	shader.Set( "Animate", animate ? 1.0f : 0.0f );
	// Two independent ways to move the line, added together, and BOTH are
	// seamless at the loop point:
	//   * Phase  -- animate it with the host (timeline / BPM Sync / FFT). One
	//     full sweep of 0..1 is exactly one trip around the perimeter, so when
	//     the timeline snaps back to 0 the fract() in the shader lands on the
	//     identical value. This only holds because Speed no longer scales it.
	//   * Speed  -- a free-running rate in loops per second off the shared
	//     clock, which never resets and so can never jump. Phase can stay
	//     static, or be used as an offset on top.
	shader.Set( "Phase", phase + static_cast< float >( std::fmod( GetSharedClockSeconds() * animSpeed, 1.0 ) ) );
	shader.Set( "Fan", fan );
	shader.Set( "Randomise", randomise );
	shader.Set( "LineLength", lineLength );
	shader.Set( "LineCount", lineCount );
	shader.Set( "ShowOriginal", showOriginal ? 1.0f : 0.0f );

	shader.Set( "EffectType", effectType );
	shader.Set( "Symmetry", symmetry ? 1.0f : 0.0f );

	float effect1R, effect1G, effect1B;
	HSVtoRGB( effectColor1.h, effectColor1.s, effectColor1.b, effect1R, effect1G, effect1B );
	shader.Set( "EffectColor1", effect1R, effect1G, effect1B, effectColor1.a );

	float effect2R, effect2G, effect2B;
	HSVtoRGB( effectColor2.h, effectColor2.s, effectColor2.b, effect2R, effect2G, effect2B );
	shader.Set( "EffectColor2", effect2R, effect2G, effect2B, effectColor2.a );

	shader.Set( "EffectCycles", effectCycles );
	shader.Set( "EffectSpeed", effectSpeed );
	// Wrapped so the float uniform keeps enough precision over a long VJ set;
	// every effect turns this back into a phase via fract(time * speed).
	shader.Set( "SharedTime", static_cast< float >( std::fmod( GetSharedClockSeconds(), 10000.0 ) ) );

	if( !loggedRenderDiagnostics )
	{
		loggedRenderDiagnostics = true;
		char        buf[ 640 ];
		const bool  haveSlice = totalSlots > 0;
		const auto& s0        = haveSlice ? *visibleSlices[ 0 ] : SliceInfo{};
		std::snprintf( buf, sizeof( buf ),
		               "Outliner: first render -- viewport %ux%u, tex %ux%u (hw %ux%u), maxUV %.3f,%.3f | slices %d, uniformLoc SliceData=%d | sequence '%s' steps %d step=%.3f | wallCentre(%.0f,%.0f) | slice[0] '%s' v0(%.0f,%.0f) v2(%.0f,%.0f) gate %.2f dir %.0f",
		               currentViewport.width, currentViewport.height,
		               inputTexture.Width, inputTexture.Height, inputTexture.HardwareWidth, inputTexture.HardwareHeight,
		               maxUV.s, maxUV.t,
		               totalSlots,
		               shader.FindUniform( "SliceData" ),
		               chosen ? chosen->name.c_str() : "(All Slices)", effectiveStepCount, step,
		               wallCentreX, wallCentreY,
		               haveSlice ? s0.sliceName.c_str() : "-",
		               s0.x0, s0.y0, s0.x2, s0.y2,
		               haveSlice ? sliceGate[ 0 ] : -1.0f,
		               haveSlice ? sliceDir[ 0 ] : 0.0f );
		FFGLLog::LogToHost( buf );
	}

	quad.Draw();

	// Leave the context as we found it: the slice-data texture is still bound
	// on unit 1 at this point, and the SDK expects the default state back.
	glActiveTexture( GL_TEXTURE1 );
	glBindTexture( GL_TEXTURE_2D, 0 );
	glActiveTexture( GL_TEXTURE0 );

	return FF_SUCCESS;
}

FFResult OutlinerPlugin::DeInitGL()
{
	shader.FreeGLResources();
	quad.Release();
	if( sliceDataTexture != 0 )
	{
		glDeleteTextures( 1, &sliceDataTexture );
		sliceDataTexture = 0;
	}

	return FF_SUCCESS;
}

FFResult OutlinerPlugin::SetFloatParameter( unsigned int dwIndex, float value )
{
	switch( dwIndex )
	{
	case PT_PROJECT:
		projectIndex = RoundToInt( value );
		// The NAME is what's kept: the index is only a position in a list the
		// editor can reorder under us, so storing it alone would silently
		// repoint the instance at a different wall.
		selectedProjectName.clear();
		if( projectIndex > 0 && static_cast< size_t >( projectIndex - 1 ) < lastProjectNames.size() )
			selectedProjectName = lastProjectNames[ static_cast< size_t >( projectIndex - 1 ) ];
		break;
	case PT_PATTERN:
		patternIndex = RoundToInt( value );
		if( patternIndex >= 0 && patternIndex < static_cast< int >( lastPatternDropdownNames.size() ) )
			lastSelectedPatternName = lastPatternDropdownNames[ static_cast< size_t >( patternIndex ) ];
		break;
	case PT_SEQUENCE:
		sequenceIndex = RoundToInt( value );
		if( sequenceIndex >= 0 && sequenceIndex < static_cast< int >( lastDropdownNames.size() ) )
			lastSelectedSequenceName = lastDropdownNames[ static_cast< size_t >( sequenceIndex ) ];
		break;
	case PT_STEP:
		step = value;
		break;
	case PT_ECHOES:
		echoes = std::max( 0, RoundToInt( Denormalize( value, kEchoesMin, kEchoesMax ) ) );
		break;
	case PT_SUSTAIN:
		sustain = value;
		break;
	case PT_RELEASE:
		release = value;
		break;

	case PT_WIDTH:
		widthPx = Denormalize( value, kWidthMinPx, kWidthMaxPx );
		break;
	case PT_COLOR_H:
		outlineColor.h = value;
		break;
	case PT_COLOR_H + 1:
		outlineColor.s = value;
		break;
	case PT_COLOR_H + 2:
		outlineColor.b = value;
		break;
	case PT_COLOR_H + 3:
		outlineColor.a = value;
		break;
	case PT_FEATHER:
		featherPx = Denormalize( value, kFeatherMinPx, kFeatherMaxPx );
		break;
	case PT_GLOW:
		glow = value;
		break;
	case PT_SECOND_EDGE:
		secondEdge = value != 0.0f;
		break;
	case PT_INNER_H:
		innerColor.h = value;
		break;
	case PT_INNER_H + 1:
		innerColor.s = value;
		break;
	case PT_INNER_H + 2:
		innerColor.b = value;
		break;
	case PT_INNER_H + 3:
		innerColor.a = value;
		break;
	case PT_INNER_OPACITY:
		innerOpacity = value;
		break;

	case PT_ANIMATE:
		animate = value != 0.0f;
		break;
	case PT_PHASE:
		phase = value;
		break;
	case PT_ANIM_SPEED:
		animSpeed = Denormalize( value, kAnimSpeedMin, kAnimSpeedMax );
		break;
	case PT_FAN:
		fan = value;
		break;
	case PT_RANDOMISE:
		randomise = value;
		break;
	case PT_LENGTH:
		lineLength = value;
		break;
	case PT_COUNT:
		lineCount = std::max( 1, RoundToInt( Denormalize( value, kCountMin, kCountMax ) ) );
		break;
	case PT_ODD_EVEN:
		oddEven = value != 0.0f;
		break;
	case PT_FLIP_DIRECTION:
		flipDirection = value != 0.0f;
		break;

	case PT_SHOW_ORIGINAL:
		showOriginal = value != 0.0f;
		break;

	case PT_EFFECT_TYPE:
		effectType = RoundToInt( value );
		break;
	case PT_SYMMETRY:
		symmetry = value != 0.0f;
		break;
	case PT_EFFECT1_H:
		effectColor1.h = value;
		break;
	case PT_EFFECT1_H + 1:
		effectColor1.s = value;
		break;
	case PT_EFFECT1_H + 2:
		effectColor1.b = value;
		break;
	case PT_EFFECT1_H + 3:
		effectColor1.a = value;
		break;
	case PT_EFFECT2_H:
		effectColor2.h = value;
		break;
	case PT_EFFECT2_H + 1:
		effectColor2.s = value;
		break;
	case PT_EFFECT2_H + 2:
		effectColor2.b = value;
		break;
	case PT_EFFECT2_H + 3:
		effectColor2.a = value;
		break;
	case PT_EFFECT_CYCLES:
		effectCycles = Denormalize( value, kEffectCyclesMin, kEffectCyclesMax );
		break;
	case PT_EFFECT_SPEED:
		effectSpeed = Denormalize( value, kEffectSpeedMin, kEffectSpeedMax );
		break;

	default:
	{
		// NEVER return FF_FAIL for an unknown index. The SDK's instantiateGL
		// pushes every parameter's default into a freshly built instance
		// *before* calling InitGL, and deletes the whole instance the moment
		// any setter returns FF_FAIL -- so a single unexpected index silently
		// means the effect is never initialised and never renders, with nothing
		// logged anywhere. Log and carry on instead.
		char buf[ 128 ];
		std::snprintf( buf, sizeof( buf ), "Outliner: ignoring unknown float param index %u", dwIndex );
		FFGLLog::LogToHost( buf );
		break;
	}
	}

	return FF_SUCCESS;
}

FFResult OutlinerPlugin::SetTextParameter( unsigned int index, const char* /*value*/ )
{
	// Outliner has no text parameters, but the host may still address one
	// (e.g. a stale index from a composition saved by an older build). Same
	// reasoning as above: never fail, or the instance gets deleted.
	char buf[ 128 ];
	std::snprintf( buf, sizeof( buf ), "Outliner: ignoring unknown text param index %u", index );
	FFGLLog::LogToHost( buf );
	return FF_SUCCESS;
}

float OutlinerPlugin::GetFloatParameter( unsigned int index )
{
	switch( index )
	{
	case PT_PROJECT:
		return static_cast< float >( projectIndex );
	case PT_PATTERN:
		return static_cast< float >( patternIndex );
	case PT_SEQUENCE:
		return static_cast< float >( sequenceIndex );
	case PT_STEP:
		return step;
	case PT_ECHOES:
		return Normalize( static_cast< float >( echoes ), kEchoesMin, kEchoesMax );
	case PT_SUSTAIN:
		return sustain;
	case PT_RELEASE:
		return release;

	case PT_WIDTH:
		return Normalize( widthPx, kWidthMinPx, kWidthMaxPx );
	case PT_COLOR_H:
		return outlineColor.h;
	case PT_COLOR_H + 1:
		return outlineColor.s;
	case PT_COLOR_H + 2:
		return outlineColor.b;
	case PT_COLOR_H + 3:
		return outlineColor.a;
	case PT_FEATHER:
		return Normalize( featherPx, kFeatherMinPx, kFeatherMaxPx );
	case PT_GLOW:
		return glow;
	case PT_SECOND_EDGE:
		return secondEdge ? 1.0f : 0.0f;
	case PT_INNER_H:
		return innerColor.h;
	case PT_INNER_H + 1:
		return innerColor.s;
	case PT_INNER_H + 2:
		return innerColor.b;
	case PT_INNER_H + 3:
		return innerColor.a;
	case PT_INNER_OPACITY:
		return innerOpacity;

	case PT_ANIMATE:
		return animate ? 1.0f : 0.0f;
	case PT_PHASE:
		return phase;
	case PT_ANIM_SPEED:
		return Normalize( animSpeed, kAnimSpeedMin, kAnimSpeedMax );
	case PT_FAN:
		return fan;
	case PT_RANDOMISE:
		return randomise;
	case PT_LENGTH:
		return lineLength;
	case PT_COUNT:
		return Normalize( static_cast< float >( lineCount ), kCountMin, kCountMax );
	case PT_ODD_EVEN:
		return oddEven ? 1.0f : 0.0f;
	case PT_FLIP_DIRECTION:
		return flipDirection ? 1.0f : 0.0f;

	case PT_SHOW_ORIGINAL:
		return showOriginal ? 1.0f : 0.0f;

	case PT_EFFECT_TYPE:
		return static_cast< float >( effectType );
	case PT_SYMMETRY:
		return symmetry ? 1.0f : 0.0f;
	case PT_EFFECT1_H:
		return effectColor1.h;
	case PT_EFFECT1_H + 1:
		return effectColor1.s;
	case PT_EFFECT1_H + 2:
		return effectColor1.b;
	case PT_EFFECT1_H + 3:
		return effectColor1.a;
	case PT_EFFECT2_H:
		return effectColor2.h;
	case PT_EFFECT2_H + 1:
		return effectColor2.s;
	case PT_EFFECT2_H + 2:
		return effectColor2.b;
	case PT_EFFECT2_H + 3:
		return effectColor2.a;
	case PT_EFFECT_CYCLES:
		return Normalize( effectCycles, kEffectCyclesMin, kEffectCyclesMax );
	case PT_EFFECT_SPEED:
		return Normalize( effectSpeed, kEffectSpeedMin, kEffectSpeedMax );
	}

	return 0.0f;
}
