#include "ChaserPlugin.h"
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
// The complete parameter set, flat and in panel order -- no SetParamGroup
// calls anywhere on purpose. Groups render in Resolume as collapsed
// sections you have to click open before you can see anything, which is
// exactly what the user asked to get rid of; the real product's panel is
// one flat list too.
// Panel order IS parameter order in FFGL, so a control has to sit at the index
// matching where it belongs on the panel. That has now shifted every following
// index twice -- once when Pattern was added next to Scaling, and again for
// Project, which comes first because you pick the wall before you pick a
// Pattern or Sequence from it. Each time, a Chaser in an older composition
// comes back one slot out of place and needs setting once. Both were the
// user's call over the alternative of appending the control to the bottom of
// the panel, where it doesn't belong.
constexpr unsigned int PT_PROJECT  = 0;
constexpr unsigned int PT_SCALING  = 1;
constexpr unsigned int PT_PATTERN  = 2;
constexpr unsigned int PT_SEQUENCE = 3;
constexpr unsigned int PT_STEP     = 4;
constexpr unsigned int PT_ECHOES   = 5;
constexpr unsigned int PT_SUSTAIN  = 6;
constexpr unsigned int PT_RELEASE  = 7;

constexpr float kEchoesMin = 0.0f;
constexpr float kEchoesMax = 32.0f;

// Sized against the user's real LED wall (~80 slices) with headroom; also
// sizes the GLSL uniform arrays in chaser.frag (SliceVerts[1024] =
// kMaxSlices*4, SliceOpacity[256]).
constexpr size_t kMaxSlices = 256;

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

// Shader sources load from disk at InitGL for a fast dev loop. InitGL runs
// once per instance load, so a shader edit still needs the effect removed
// and re-added in Resolume.
std::string LoadShaderFile( const char* filename )
{
	std::ostringstream path;
	path << CHASER_SHADER_DIR << "/" << filename;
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
	PluginFactory< ChaserPlugin >,
	"CHSR",                                                                                       // Plugin unique ID (max 4 chars)
	"Chaser",                                                                                      // Plugin name
	2,                                                                                             // API major version
	1,                                                                                             // API minor version
	4,                                                                                             // Plugin major version
	0,                                                                                             // Plugin minor version
	FF_EFFECT,                                                                                     // Plugin type
	"Plays slice chase sequences built in the Chaser Sequence Editor across your Advanced Output slices", // Description
	"github.com/gregorkunc/resolume_plugin"                                                        // About
);

ChaserPlugin::ChaserPlugin()
{
	SetMinInputs( 1 );
	SetMaxInputs( 1 );

	// Which editor project this instance reads. Entry 0 is always "Active
	// (editor)" = ChaserSequences.json, i.e. whichever project the editor has
	// open -- the behaviour every instance had before this existed, so an
	// untouched dropdown changes nothing. Repopulated at runtime from the
	// files actually on disk (UpdateProjectDropdownIfChanged).
	SetParamInfo( PT_PROJECT, "Project", FF_TYPE_OPTION, static_cast< float >( projectIndex ) );
	SetParamElements( PT_PROJECT, { "Active (editor)" }, { 0.0f }, false );

	SetParamInfo( PT_SCALING, "Scaling", FF_TYPE_OPTION, static_cast< float >( scaling ) );
	SetParamElements( PT_SCALING, { "Mask", "Fill", "Stretch" }, { 0.0f, 1.0f, 2.0f }, false );

	// The built-in patterns the editor keeps up to date, in their own fixed
	// dropdown so they don't bury the handful of sequences the user actually
	// authored. "Off" hands control back to Sequence; anything else wins
	// over it. Also repopulated at runtime, since the pattern list follows
	// whatever the editor writes rather than being hard-coded here -- a
	// hard-coded list would silently stop matching the day one is renamed.
	SetParamInfo( PT_PATTERN, "Pattern", FF_TYPE_OPTION, static_cast< float >( patternIndex ) );
	SetParamElements( PT_PATTERN, { "Off" }, { 0.0f }, false );

	// Repopulated at runtime from the real sequence names (see
	// UpdateSequenceDropdownIfChanged). This placeholder is only what shows
	// if the sequence file is missing entirely.
	SetParamInfo( PT_SEQUENCE, "Sequence", FF_TYPE_OPTION, static_cast< float >( sequenceIndex ) );
	SetParamElements( PT_SEQUENCE, { "(none)" }, { 0.0f }, false );

	SetParamInfo( PT_STEP, "Step", FF_TYPE_STANDARD, step );

	SetParamInfo( PT_ECHOES, "Echoes", FF_TYPE_INTEGER, Normalize( static_cast< float >( echoes ), kEchoesMin, kEchoesMax ) );
	SetParamRange( PT_ECHOES, kEchoesMin, kEchoesMax );

	SetParamInfo( PT_SUSTAIN, "Sustain", FF_TYPE_STANDARD, sustain );
	SetParamInfo( PT_RELEASE, "Release", FF_TYPE_STANDARD, release );

	// Load BOTH files now, at construction, rather than waiting for the
	// first ProcessOpenGL call. Resolume only calls ProcessOpenGL while the
	// effect is actually rendering a frame, so loading there meant the
	// plugin knew about zero slices (and showed a "(none)" Sequence list)
	// from the moment it was added until something rendered -- which reads
	// as "the plugin does nothing at all." Must come after the
	// SetParamInfo/SetParamElements calls above, which the dropdown rebuild
	// depends on.
	ReloadScreensetupIfChanged();
	ReloadSequenceFileIfChanged();

	static int nextInstanceId = 1;
	instanceId                = nextInstanceId++;
	char buf[ 96 ];
	std::snprintf( buf, sizeof( buf ), "Chaser: created instance #%d", instanceId );
	FFGLLog::LogToHost( buf );
}

ChaserPlugin::~ChaserPlugin()
{
	// Paired with the creation log above: an instance that is created and
	// destroyed within the same instant never reached InitGL, which is what
	// the SDK does when a parameter setter returns FF_FAIL.
	char buf[ 96 ];
	std::snprintf( buf, sizeof( buf ), "Chaser: destroyed instance #%d", instanceId );
	FFGLLog::LogToHost( buf );
}

std::string ChaserPlugin::ResolveScreensetupPath()
{
	const char* home = std::getenv( "HOME" );
	return std::string( home ? home : "" ) + "/Documents/Resolume Arena/Preferences/AdvancedOutput.xml";
}

// No longer static: which file this is depends on the Project dropdown. The
// reload below already reparses whenever the resolved path changes, so
// switching project takes effect within a frame with no extra machinery.
std::string ChaserPlugin::ResolveSequenceFilePath() const
{
	return SequenceFilePathForProject( selectedProjectName );
}

// The Project dropdown follows the files on disk, so creating or deleting a
// project in the editor shows up here without a reload. Gated on the
// directory's mtime rather than re-listing every frame -- adding or removing
// a file moves it, which is exactly the event we care about.
void ChaserPlugin::UpdateProjectDropdownIfChanged()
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

	// Pinned by NAME across a rebuild, same as the Sequence dropdown: adding
	// a project must not silently repoint an instance at a different wall.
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
			// The project was renamed or deleted. Fall back to the editor's
			// active project rather than to some arbitrary neighbour.
			FFGLLog::LogToHost( ( "Chaser: project '" + selectedProjectName + "' is gone, falling back to the editor's active project" ).c_str() );
			selectedProjectName.clear();
			projectIndex = 0;
		}
	}
	SetFloatParameter( PT_PROJECT, static_cast< float >( projectIndex ) );
}

void ChaserPlugin::ReloadScreensetupIfChanged()
{
	const std::string resolvedPath = ResolveScreensetupPath();

	std::error_code ec;
	auto            currentMTime = std::filesystem::last_write_time( resolvedPath, ec );
	const bool      fileReadable = !ec;

	// When AdvancedOutput.xml is only a `presetFile` pointer, editing the
	// setup in Arena rewrites the *preset* and leaves the pointer alone --
	// so watching the pointer's mtime alone would never notice a change.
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

		std::string msg = "Chaser: loaded " + std::to_string( allSlicesFromFile.size() ) + " slice(s) from " + geometryPath;
		if( compWidth > 0.0f && compHeight > 0.0f )
			msg += " (XML composition " + std::to_string( static_cast< int >( compWidth ) ) + "x" + std::to_string( static_cast< int >( compHeight ) ) + ")";
		FFGLLog::LogToHost( msg.c_str() );

		// Every slice, not just the count. "The plugin plays the old
		// positions" and "the plugin plays the right positions but the
		// sequence orders them oddly" look identical on screen and need
		// completely different fixes; the only way to tell them apart from
		// outside is to see the rectangles the plugin actually holds and
		// compare them against Arena. Logged only on an actual reparse, so
		// it costs nothing per frame.
		for( size_t i = 0; i < allSlicesFromFile.size(); ++i )
		{
			const SliceInfo& s = allSlicesFromFile[ i ];
			char             line[ 320 ];
			std::snprintf( line, sizeof( line ),
			               "Chaser:   slice[%zu] '%s' centre(%.0f,%.0f) quad(%.0f,%.0f)(%.0f,%.0f)(%.0f,%.0f)(%.0f,%.0f)",
			               i, s.sliceName.c_str(),
			               ( s.x0 + s.x1 + s.x2 + s.x3 ) * 0.25f,
			               ( s.y0 + s.y1 + s.y2 + s.y3 ) * 0.25f,
			               s.x0, s.y0, s.x1, s.y1, s.x2, s.y2, s.x3, s.y3 );
			FFGLLog::LogToHost( line );
		}
	}
	else if( !fileReadable && ( lastXmlReadable || !xmlCheckedOnce ) )
	{
		// The !xmlCheckedOnce half matters: without it, a file that was
		// never readable logged absolutely nothing, so a bad path was
		// indistinguishable from "loaded fine, just empty." That silence
		// is what made this hard to diagnose the first time around.
		allSlicesFromFile.clear();
		FFGLLog::LogToHost( ( "Chaser: screensetup file NOT readable: " + resolvedPath ).c_str() );
	}

	lastResolvedXmlPath = resolvedPath;
	lastXmlReadable     = fileReadable;
	xmlCheckedOnce      = true;
}

void ChaserPlugin::ReloadSequenceFileIfChanged()
{
	// Before resolving the path: the Project dropdown decides which file that
	// is, and it follows the files the editor writes.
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
		FFGLLog::LogToHost( ( "Chaser: loaded " + std::to_string( cachedSequences.size() ) + " sequence(s) from " + resolvedPath ).c_str() );
		UpdateSequenceDropdownIfChanged();
	}
	else if( !fileReadable && ( lastSequenceReadable || !sequenceCheckedOnce ) )
	{
		cachedSequences.clear();
		hiddenSliceNames.clear();
		FFGLLog::LogToHost( ( "Chaser: sequence file NOT readable: " + resolvedPath ).c_str() );
		UpdateSequenceDropdownIfChanged();
	}

	lastResolvedSequencePath = resolvedPath;
	lastSequenceReadable     = fileReadable;
	sequenceCheckedOnce      = true;
}

void ChaserPlugin::UpdateSequenceDropdownIfChanged()
{
	// One file, two dropdowns. The generated patterns (L-R, PINGPONG, ...)
	// are regenerated by the editor on every save and would otherwise bury
	// the handful of sequences the user actually authored, which is exactly
	// what they asked to separate. The split is by the "generated" flag the
	// editor writes, not by name, so renaming a pattern can't break it.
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

	if( userNames.empty() )
		userNames.push_back( "(none)" );

	// "Off" is always first and always means "use Sequence instead", so the
	// two dropdowns never fight over which one is playing.
	patternNames.insert( patternNames.begin(), "Off" );

	// raiseEvent=true so Resolume refreshes the option list immediately,
	// matching the real product's "changes to sequence names or their order
	// show up automatically in the plugin."
	if( userNames != lastDropdownNames )
	{
		std::vector< float > values( userNames.size() );
		for( size_t i = 0; i < userNames.size(); ++i )
			values[ i ] = static_cast< float >( i );
		SetParamElements( PT_SEQUENCE, userNames, values, true );
		lastDropdownNames = userNames;

		// Keep the selection pinned by NAME across a rebuild, not by raw
		// index, so reordering sequences in the editor doesn't silently swap
		// which one is playing.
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

FFResult ChaserPlugin::InitGL( const FFGLViewportStruct* vp )
{
	std::string vertexSource   = kGLSLVersion + LoadShaderFile( "chaser.vert" );
	std::string fragmentSource = kGLSLVersion + LoadShaderFile( "chaser.frag" );

	// Logged unconditionally (once per instance load, so it costs nothing).
	// Without it, an InitGL failure is completely invisible: Resolume just
	// silently never calls ProcessOpenGL, and quad.Initialise() in
	// particular reports nothing at all on failure.
	{
		char buf[ 256 ];
		std::snprintf( buf, sizeof( buf ), "Chaser: InitGL -- vert %zu bytes, frag %zu bytes, viewport %ux%u",
		               vertexSource.size(), fragmentSource.size(),
		               vp ? vp->width : 0u, vp ? vp->height : 0u );
		FFGLLog::LogToHost( buf );
	}

	if( !shader.Compile( vertexSource.c_str(), fragmentSource.c_str() ) )
	{
		FFGLLog::LogToHost( "Chaser: InitGL FAILED -- shader compile/link" );
		DeInitGL();
		return FF_FAIL;
	}
	if( !quad.Initialise() )
	{
		FFGLLog::LogToHost( "Chaser: InitGL FAILED -- screen quad init" );
		DeInitGL();
		return FF_FAIL;
	}

	// One RGBA32F texture, kMaxSlices wide and 3 rows tall, holding all
	// slice geometry and opacity (see shaders/chaser.frag for the layout).
	// NEAREST filtering and texelFetch mean no interpolation ever touches
	// these values.
	glGenTextures( 1, &sliceDataTexture );
	glActiveTexture( GL_TEXTURE1 );
	glBindTexture( GL_TEXTURE_2D, sliceDataTexture );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA32F, static_cast< GLsizei >( kMaxSlices ), 3, 0, GL_RGBA, GL_FLOAT, nullptr );
	glBindTexture( GL_TEXTURE_2D, 0 );
	glActiveTexture( GL_TEXTURE0 );// hand the context back in its default state

	FFGLLog::LogToHost( "Chaser: InitGL OK" );
	return CFFGLPlugin::InitGL( vp );
}

FFResult ChaserPlugin::ProcessOpenGL( ProcessOpenGLStruct* pGL )
{
	if( !loggedProcessEntry )
	{
		loggedProcessEntry = true;
		char buf[ 256 ];
		std::snprintf( buf, sizeof( buf ), "Chaser: ProcessOpenGL entered -- numInputTextures %d, viewport %ux%u",
		               pGL ? static_cast< int >( pGL->numInputTextures ) : -1,
		               currentViewport.width, currentViewport.height );
		FFGLLog::LogToHost( buf );
	}

	// Both reloads run before the input-texture check on purpose: keeping
	// the plugin's view of these files live must not depend on there being
	// a frame to draw.
	ReloadScreensetupIfChanged();
	ReloadSequenceFileIfChanged();

	if( pGL->numInputTextures < 1 || pGL->inputTextures[ 0 ] == nullptr )
		return FF_FAIL;

	const FFGLTextureStruct& inputTexture = *pGL->inputTextures[ 0 ];

	// Slices are used in file order -- with sequences addressing slices by
	// name, their order carries no meaning, so there's no sort and no Sort
	// Direction param. Slices hidden in the editor are filtered out here,
	// which is what makes them invisible to the hit test as well as unlit.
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
	// Pattern wins whenever it isn't Off; that is the only interaction
	// between the two dropdowns, and it keeps "why is nothing I picked in
	// Sequence playing?" answerable by looking at one control.
	const ChaserSequence* chosen = nullptr;
	if( patternIndex > 0 && static_cast< size_t >( patternIndex - 1 ) < patternSequenceIndices.size() )
	{
		chosen = &cachedSequences[ patternSequenceIndices[ static_cast< size_t >( patternIndex - 1 ) ] ];
	}
	else if( !userSequenceIndices.empty() )
	{
		int clampedIndex = std::min( std::max( sequenceIndex, 0 ), static_cast< int >( userSequenceIndices.size() ) - 1 );
		chosen           = &cachedSequences[ userSequenceIndices[ static_cast< size_t >( clampedIndex ) ] ];
	}
	const int effectiveStepCount = chosen ? std::max( 1, static_cast< int >( chosen->steps.size() ) ) : 1;

	// ---- Step position: driven entirely by the Step param, which the user
	// animates with Resolume's own BPM Sync/Timeline/FFT. No internal clock. ----
	const double stepValue = FloorMod( static_cast< double >( step ) * effectiveStepCount, static_cast< double >( effectiveStepCount ) );
	const int    stepFloor = static_cast< int >( std::floor( stepValue ) );
	const float  stepFrac  = static_cast< float >( stepValue - stepFloor );

	// Capped at the sequence length so a look-back never wraps around and
	// re-matches the same slice from the previous cycle, which would report
	// a hit far older than it really is.
	const int   windowLength   = std::min( 1 + std::max( 0, echoes ), effectiveStepCount );
	const float clampedSustain = std::min( std::max( sustain, 0.0f ), 1.0f );
	const float clampedRelease = std::max( clampedSustain, std::min( std::max( release, 0.0f ), 1.0f ) );

	// ---- Per-slice Echoes/Sustain/Release envelope ----
	// Echoes HOLDS a hit fully visible for that many extra steps, and only
	// then does the Sustain/Release fade play out over one final step --
	// "each step will remain visible for 4 steps instead of 1, before it
	// fades out". An earlier version instead stretched the whole envelope
	// across a (1+Echoes)-step window, which just made everything slower
	// and dimmer with no visible trail at all (reported as "Echoes 1 looks
	// like no echo whatsoever"); don't go back to that.
	const float holdSteps = static_cast< float >( std::max( 0, echoes ) );

	std::vector< float > sliceOpacity( static_cast< size_t >( totalSlots ), 0.0f );
	for( int i = 0; i < totalSlots; ++i )
	{
		const std::string& sliceName = visibleSlices[ static_cast< size_t >( i ) ]->sliceName;

		float gate = 0.0f;
		if( chosen )
		{
			for( int k = 0; k < windowLength; ++k )
			{
				const int stepToCheck = FloorModInt( stepFloor - k, effectiveStepCount );
				if( !IsSliceActiveInStep( chosen->steps, stepToCheck, sliceName ) )
					continue;

				// How long ago this hit fired, measured in steps.
				const float ageSteps = static_cast< float >( k ) + stepFrac;
				if( ageSteps < holdSteps )
				{
					gate = 1.0f;// still inside the Echoes hold
				}
				else
				{
					// Position within the single final step, 0..1, where
					// Sustain/Release do their work exactly as with Echoes = 0.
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

		sliceOpacity[ static_cast< size_t >( i ) ] = gate;
	}

	// ---- Upload slice data into the RGBA32F texture (rows: v0/v1, v2/v3,
	// opacity) and draw ----
	ScopedShaderBinding shaderBinding( shader.GetGLID() );

	if( totalSlots > 0 )
	{
		std::vector< float > rowVerts01( static_cast< size_t >( totalSlots ) * 4 );
		std::vector< float > rowVerts23( static_cast< size_t >( totalSlots ) * 4 );
		std::vector< float > rowOpacity( static_cast< size_t >( totalSlots ) * 4, 0.0f );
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

			rowOpacity[ o + 0 ] = sliceOpacity[ static_cast< size_t >( i ) ];
		}

		glActiveTexture( GL_TEXTURE1 );
		glBindTexture( GL_TEXTURE_2D, sliceDataTexture );
		glTexSubImage2D( GL_TEXTURE_2D, 0, 0, 0, totalSlots, 1, GL_RGBA, GL_FLOAT, rowVerts01.data() );
		glTexSubImage2D( GL_TEXTURE_2D, 0, 0, 1, totalSlots, 1, GL_RGBA, GL_FLOAT, rowVerts23.data() );
		glTexSubImage2D( GL_TEXTURE_2D, 0, 0, 2, totalSlots, 1, GL_RGBA, GL_FLOAT, rowOpacity.data() );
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

	if( !loggedRenderDiagnostics )
	{
		loggedRenderDiagnostics = true;
		char        buf[ 640 ];
		const bool  haveSlice = totalSlots > 0;
		const auto& s0        = haveSlice ? *visibleSlices[ 0 ] : SliceInfo{};
		std::snprintf( buf, sizeof( buf ),
		               "Chaser: first render -- viewport %ux%u, tex %ux%u (hw %ux%u), maxUV %.3f,%.3f | slices %d, uniformLoc SliceData=%d | sequence '%s' steps %d step=%.3f | slice[0] '%s' v0(%.0f,%.0f) v2(%.0f,%.0f) gate %.2f",
		               currentViewport.width, currentViewport.height,
		               inputTexture.Width, inputTexture.Height, inputTexture.HardwareWidth, inputTexture.HardwareHeight,
		               maxUV.s, maxUV.t,
		               totalSlots,
		               shader.FindUniform( "SliceData" ),
		               chosen ? chosen->name.c_str() : "(none)", effectiveStepCount, step,
		               haveSlice ? s0.sliceName.c_str() : "-",
		               s0.x0, s0.y0, s0.x2, s0.y2,
		               haveSlice ? sliceOpacity[ 0 ] : -1.0f );
		FFGLLog::LogToHost( buf );
	}

	quad.Draw();

	// Leave the context as we found it: the slice-data texture is still
	// bound on unit 1 at this point, and the SDK expects the default state
	// back after ProcessOpenGL.
	glActiveTexture( GL_TEXTURE1 );
	glBindTexture( GL_TEXTURE_2D, 0 );
	glActiveTexture( GL_TEXTURE0 );

	return FF_SUCCESS;
}

FFResult ChaserPlugin::DeInitGL()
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

FFResult ChaserPlugin::SetFloatParameter( unsigned int dwIndex, float value )
{
	switch( dwIndex )
	{
	case PT_PROJECT:
		projectIndex = RoundToInt( value );
		// The NAME is what's kept: the index is only a position in a list
		// that the editor can reorder under us, so storing it alone would
		// silently repoint the instance at a different wall.
		selectedProjectName.clear();
		if( projectIndex > 0 && static_cast< size_t >( projectIndex - 1 ) < lastProjectNames.size() )
			selectedProjectName = lastProjectNames[ static_cast< size_t >( projectIndex - 1 ) ];
		break;
	case PT_SCALING:
		scaling = RoundToInt( value );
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
	default:
	{
		// NEVER return FF_FAIL for an unknown index. The SDK's
		// instantiateGL (vendor/ffgl/source/lib/ffgl/FFGL.cpp:288-332)
		// pushes every parameter's default into a freshly built instance
		// *before* calling InitGL, and deletes the whole instance the
		// moment any setter returns FF_FAIL -- so a single unexpected
		// index silently means the effect is never initialised and never
		// renders, with nothing logged anywhere. Log and carry on instead.
		char buf[ 128 ];
		std::snprintf( buf, sizeof( buf ), "Chaser: ignoring unknown float param index %u", dwIndex );
		FFGLLog::LogToHost( buf );
		break;
	}
	}

	return FF_SUCCESS;
}

FFResult ChaserPlugin::SetTextParameter( unsigned int index, const char* /*value*/ )
{
	// Chaser has no text parameters, but the host may still address one
	// (e.g. a stale index from a composition saved by an older build).
	// Same reasoning as above: never fail, or the instance gets deleted.
	char buf[ 128 ];
	std::snprintf( buf, sizeof( buf ), "Chaser: ignoring unknown text param index %u", index );
	FFGLLog::LogToHost( buf );
	return FF_SUCCESS;
}

float ChaserPlugin::GetFloatParameter( unsigned int index )
{
	switch( index )
	{
	case PT_PROJECT:
		return static_cast< float >( projectIndex );
	case PT_SCALING:
		return static_cast< float >( scaling );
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
	}

	return 0.0f;
}
