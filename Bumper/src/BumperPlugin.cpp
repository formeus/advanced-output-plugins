#include "BumperPlugin.h"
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
// Flat, group-free parameter list in panel order -- see
// ../Chaser/src/ChaserPlugin.cpp for why SetParamGroup is deliberately
// never called.
// Panel order IS parameter order in FFGL, so Pattern sits at index 1 next to
// Scaling, shifting everything after it -- same trade-off as Chaser, see
// Chaser/CLAUDE.md.
// Project comes FIRST: you pick the wall, then everything else about how it
// plays. Panel order IS parameter order in FFGL, so that shifts every index
// after it -- an instance in an older composition comes back one slot out of
// place and needs setting once. The user's call, over appending Project to the
// bottom of the panel where it doesn't belong.
constexpr unsigned int PT_PROJECT      = 0;
constexpr unsigned int PT_SCALING      = 1;
constexpr unsigned int PT_PATTERN      = 2;
constexpr unsigned int PT_SEQUENCE     = 3;
constexpr unsigned int PT_NEXT         = 4;
constexpr unsigned int PT_PREVIOUS     = 5;
constexpr unsigned int PT_BLAST        = 6;
constexpr unsigned int PT_BLAST_SPEED  = 7;
constexpr unsigned int PT_AUTO_RESET   = 8;
constexpr unsigned int PT_RESET_DELAY  = 9;
constexpr unsigned int PT_FADE_SPEED   = 10;
constexpr unsigned int PT_ECHOES       = 11;
constexpr unsigned int PT_SUSTAIN      = 12;
constexpr unsigned int PT_RELEASE      = 13;

constexpr float kEchoesMin = 0.0f;
constexpr float kEchoesMax = 32.0f;

constexpr float kBlastSpeedMin = 0.5f;// steps/sec while Blast is held
constexpr float kBlastSpeedMax = 20.0f;
constexpr float kResetDelayMin = 0.5f;// seconds of inactivity before Auto Reset
constexpr float kResetDelayMax = 10.0f;
// Fade Speed denormalizes to a per-step envelope duration; inverted so a
// higher param value means a faster (shorter) fade.
constexpr float kFadeDurationMin = 0.1f;
constexpr float kFadeDurationMax = 4.0f;

constexpr size_t kMaxSlices  = 256;
constexpr size_t kHistoryCap = 40;// bounds memory/CPU over a long VJ set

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
int FloorModInt( int a, int m )
{
	if( m <= 0 )
		return 0;
	int r = a % m;
	return r < 0 ? r + m : r;
}

std::string LoadShaderFile( const char* filename )
{
	std::ostringstream path;
	path << BUMPER_SHADER_DIR << "/" << filename;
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
	PluginFactory< BumperPlugin >,
	"BUMP",                                                                              // Plugin unique ID (max 4 chars)
	"Bumper",                                                                            // Plugin name
	2,                                                                                    // API major version
	1,                                                                                    // API minor version
	2,                                                                                    // Plugin major version
	0,                                                                                    // Plugin minor version
	FF_EFFECT,                                                                            // Plugin type
	"Tap or blast through slice chase sequences by hand -- the percussive sibling of Chaser", // Description
	"github.com/gregorkunc/resolume_plugin"                                              // About
);

BumperPlugin::BumperPlugin()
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

	SetParamInfo( PT_SCALING, "Scaling", FF_TYPE_OPTION, static_cast< float >( scaling ) );
	SetParamElements( PT_SCALING, { "Mask", "Fill", "Stretch" }, { 0.0f, 1.0f, 2.0f }, false );

	// The editor's built-in patterns, in their own dropdown so they don't
	// bury the sequences the user authored. "Off" hands control back to
	// Sequence; anything else wins over it. Repopulated at runtime.
	SetParamInfo( PT_PATTERN, "Pattern", FF_TYPE_OPTION, static_cast< float >( patternIndex ) );
	SetParamElements( PT_PATTERN, { "Off" }, { 0.0f }, false );

	SetParamInfo( PT_SEQUENCE, "Sequence", FF_TYPE_OPTION, static_cast< float >( sequenceIndex ) );
	SetParamElements( PT_SEQUENCE, { "(none)" }, { 0.0f }, false );

	// Momentary buttons -- FF_TYPE_EVENT, mirroring the SDK's own pattern in
	// vendor/ffgl/source/plugins/Events/FFGLEvents.cpp:47,72-75.
	SetParamInfof( PT_NEXT, "Next", FF_TYPE_EVENT );
	SetParamInfof( PT_PREVIOUS, "Previous", FF_TYPE_EVENT );

	SetParamInfo( PT_BLAST, "Blast", FF_TYPE_BOOLEAN, blastHeld );
	SetParamInfo( PT_BLAST_SPEED, "Blast Speed", FF_TYPE_STANDARD, blastSpeed );
	SetParamInfo( PT_AUTO_RESET, "Auto Reset", FF_TYPE_BOOLEAN, autoReset );
	SetParamInfo( PT_RESET_DELAY, "Reset Delay", FF_TYPE_STANDARD, resetDelayParam );
	SetParamInfo( PT_FADE_SPEED, "Fade Speed", FF_TYPE_STANDARD, fadeSpeed );

	SetParamInfo( PT_ECHOES, "Echoes", FF_TYPE_INTEGER, Normalize( static_cast< float >( echoes ), kEchoesMin, kEchoesMax ) );
	SetParamRange( PT_ECHOES, kEchoesMin, kEchoesMax );

	SetParamInfo( PT_SUSTAIN, "Sustain", FF_TYPE_STANDARD, sustain );
	SetParamInfo( PT_RELEASE, "Release", FF_TYPE_STANDARD, release );

	// Load both files now rather than on first render -- see
	// ../Chaser/src/ChaserPlugin.cpp for the bug this avoids.
	ReloadScreensetupIfChanged();
	ReloadSequenceFileIfChanged();

	FFGLLog::LogToHost( "Created Bumper effect" );
}

BumperPlugin::~BumperPlugin()
{
}

std::string BumperPlugin::ResolveScreensetupPath()
{
	const char* home = std::getenv( "HOME" );
	return std::string( home ? home : "" ) + "/Documents/Resolume Arena/Preferences/AdvancedOutput.xml";
}

// Not static any more: which file this instance reads depends on the Project
// dropdown. The reload below already reparses whenever the resolved path
// changes, so switching project takes effect within a frame.
std::string BumperPlugin::ResolveSequenceFilePath() const
{
	return SequenceFilePathForProject( selectedProjectName );
}

// The Project dropdown follows the files on disk, so creating or deleting a
// project in the editor shows up here without a reload. Gated on the
// Preferences directory's mtime rather than re-listing it every frame --
// adding or removing a file moves it, which is exactly the event we care
// about.
void BumperPlugin::UpdateProjectDropdownIfChanged()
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
			FFGLLog::LogToHost( ( "Bumper: project '" + selectedProjectName + "' is gone, falling back to the editor's active project" ).c_str() );
			selectedProjectName.clear();
			projectIndex = 0;
		}
	}
	SetFloatParameter( PT_PROJECT, static_cast< float >( projectIndex ) );
}

void BumperPlugin::PushStepHistory( int stepIndex, std::chrono::steady_clock::time_point when )
{
	stepHistory.emplace_front( stepIndex, when );
	while( stepHistory.size() > kHistoryCap )
		stepHistory.pop_back();
}

void BumperPlugin::ReloadScreensetupIfChanged()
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
		FFGLLog::LogToHost( ( "Bumper: loaded " + std::to_string( allSlicesFromFile.size() ) + " slice(s) from " + geometryPath ).c_str() );
	}
	else if( !fileReadable && ( lastXmlReadable || !xmlCheckedOnce ) )
	{
		allSlicesFromFile.clear();
		FFGLLog::LogToHost( ( "Bumper: screensetup file NOT readable: " + resolvedPath ).c_str() );
	}

	lastResolvedXmlPath = resolvedPath;
	lastXmlReadable     = fileReadable;
	xmlCheckedOnce      = true;
}

void BumperPlugin::ReloadSequenceFileIfChanged()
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
		FFGLLog::LogToHost( ( "Bumper: loaded " + std::to_string( cachedSequences.size() ) + " sequence(s) from " + resolvedPath ).c_str() );
		UpdateSequenceDropdownIfChanged();
	}
	else if( !fileReadable && ( lastSequenceReadable || !sequenceCheckedOnce ) )
	{
		cachedSequences.clear();
		hiddenSliceNames.clear();
		FFGLLog::LogToHost( ( "Bumper: sequence file NOT readable: " + resolvedPath ).c_str() );
		UpdateSequenceDropdownIfChanged();
	}

	lastResolvedSequencePath = resolvedPath;
	lastSequenceReadable     = fileReadable;
	sequenceCheckedOnce      = true;
}

void BumperPlugin::UpdateSequenceDropdownIfChanged()
{
	// One file, two dropdowns: the editor's generated patterns (L-R,
	// PINGPONG, ...) kept apart from the sequences the user authored, split
	// by the "generated" flag rather than by name so renaming can't break
	// it. Same arrangement as Chaser.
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
	patternNames.insert( patternNames.begin(), "Off" );

	if( userNames != lastDropdownNames )
	{
		std::vector< float > values( userNames.size() );
		for( size_t i = 0; i < userNames.size(); ++i )
			values[ i ] = static_cast< float >( i );
		SetParamElements( PT_SEQUENCE, userNames, values, true );
		lastDropdownNames = userNames;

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

FFResult BumperPlugin::InitGL( const FFGLViewportStruct* vp )
{
	std::string vertexSource   = kGLSLVersion + LoadShaderFile( "bumper.vert" );
	std::string fragmentSource = kGLSLVersion + LoadShaderFile( "bumper.frag" );

	if( !shader.Compile( vertexSource.c_str(), fragmentSource.c_str() ) )
	{
		FFGLLog::LogToHost( "Bumper: InitGL FAILED -- shader compile/link" );
		DeInitGL();
		return FF_FAIL;
	}
	if( !quad.Initialise() )
	{
		FFGLLog::LogToHost( "Bumper: InitGL FAILED -- screen quad init" );
		DeInitGL();
		return FF_FAIL;
	}

	// Slice geometry/opacity travel in a texture, not uniform arrays -- see
	// ../Chaser/src/ChaserPlugin.cpp for the hardware limit that forced this.
	glGenTextures( 1, &sliceDataTexture );
	glActiveTexture( GL_TEXTURE1 );
	glBindTexture( GL_TEXTURE_2D, sliceDataTexture );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA32F, static_cast< GLsizei >( kMaxSlices ), 3, 0, GL_RGBA, GL_FLOAT, nullptr );
	glBindTexture( GL_TEXTURE_2D, 0 );
	glActiveTexture( GL_TEXTURE0 );

	FFGLLog::LogToHost( "Bumper: InitGL OK" );
	return CFFGLPlugin::InitGL( vp );
}

FFResult BumperPlugin::ProcessOpenGL( ProcessOpenGLStruct* pGL )
{
	ReloadScreensetupIfChanged();
	ReloadSequenceFileIfChanged();

	if( pGL->numInputTextures < 1 || pGL->inputTextures[ 0 ] == nullptr )
		return FF_FAIL;

	const FFGLTextureStruct& inputTexture = *pGL->inputTextures[ 0 ];

	// Slices hidden in the editor are filtered out entirely, which removes
	// them from the shader's hit test as well as from the sequence.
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

	// Pattern wins whenever it isn't Off -- the only interaction between the
	// two dropdowns.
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

	// ---- Transport: Auto Reset + Blast auto-advance. Next/Previous fire
	// directly in SetFloatParameter. ----
	const auto now = std::chrono::steady_clock::now();

	if( autoReset )
	{
		const double idleSeconds       = std::chrono::duration< double >( now - lastAdvanceTime ).count();
		const double resetDelaySeconds = Denormalize( resetDelayParam, kResetDelayMin, kResetDelayMax );
		if( idleSeconds >= resetDelaySeconds && FloorModInt( currentStepIndex, effectiveStepCount ) != 0 )
		{
			currentStepIndex = 0;
			lastAdvanceTime  = now;
			PushStepHistory( 0, now );
		}
	}

	if( blastHeld )
	{
		const double sinceLast      = std::chrono::duration< double >( now - lastAdvanceTime ).count();
		const double blastIntervalS = 1.0 / static_cast< double >( std::max( 0.1f, Denormalize( blastSpeed, kBlastSpeedMin, kBlastSpeedMax ) ) );
		if( sinceLast >= blastIntervalS )
		{
			currentStepIndex += 1;
			lastAdvanceTime = now;
			PushStepHistory( currentStepIndex, now );
		}
	}

	// ---- Fade Speed -> envelope duration; same Sustain/Release curve as
	// Chaser but driven by real elapsed time from stepHistory, since there
	// is no continuous Step parameter here. ----
	// Echoes HOLDS a hit fully visible for that many extra step-durations,
	// and only then does Sustain/Release fade it out over one final
	// step-duration -- same semantics as Chaser (see ChaserPlugin.cpp for
	// why stretching one envelope across the whole window is wrong).
	const double fadeStepDurationSeconds = Denormalize( 1.0f - fadeSpeed, kFadeDurationMin, kFadeDurationMax );
	const double holdSeconds             = fadeStepDurationSeconds * std::max( 0, echoes );
	const double envelopeWindowSeconds   = holdSeconds + fadeStepDurationSeconds;
	const float  clampedSustain          = std::min( std::max( sustain, 0.0f ), 1.0f );
	const float  clampedRelease          = std::max( clampedSustain, std::min( std::max( release, 0.0f ), 1.0f ) );

	std::vector< float > sliceOpacity( static_cast< size_t >( totalSlots ), 0.0f );
	for( int i = 0; i < totalSlots; ++i )
	{
		const std::string& sliceName = visibleSlices[ static_cast< size_t >( i ) ]->sliceName;

		float gate = 0.0f;
		if( chosen )
		{
			for( const auto& [ histStep, histTime ] : stepHistory )
			{
				const double age = std::chrono::duration< double >( now - histTime ).count();
				if( age > envelopeWindowSeconds )
					break;// most-recent-first, so age only grows from here
				if( !IsSliceActiveInStep( chosen->steps, FloorModInt( histStep, effectiveStepCount ), sliceName ) )
					continue;

				if( age < holdSeconds )
				{
					gate = 1.0f;// still inside the Echoes hold
				}
				else
				{
					const float t = static_cast< float >( ( age - holdSeconds ) / std::max( fadeStepDurationSeconds, 1e-5 ) );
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

	// ---- Upload slice data into the RGBA32F texture and draw. Uniform
	// arrays were tried and hard-failed the hardware's 4096
	// fragment-uniform-component limit -- see ChaserPlugin.cpp. ----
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

	quad.Draw();

	// Hand the context back in its default state.
	glActiveTexture( GL_TEXTURE1 );
	glBindTexture( GL_TEXTURE_2D, 0 );
	glActiveTexture( GL_TEXTURE0 );

	return FF_SUCCESS;
}

FFResult BumperPlugin::DeInitGL()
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

FFResult BumperPlugin::SetFloatParameter( unsigned int dwIndex, float value )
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
	case PT_NEXT:
		if( value != 0.0f )
		{
			currentStepIndex += 1;
			lastAdvanceTime = std::chrono::steady_clock::now();
			PushStepHistory( currentStepIndex, lastAdvanceTime );
		}
		break;
	case PT_PREVIOUS:
		if( value != 0.0f )
		{
			currentStepIndex -= 1;
			lastAdvanceTime = std::chrono::steady_clock::now();
			PushStepHistory( currentStepIndex, lastAdvanceTime );
		}
		break;
	case PT_BLAST:
		blastHeld = value != 0.0f;
		break;
	case PT_BLAST_SPEED:
		blastSpeed = value;
		break;
	case PT_AUTO_RESET:
		autoReset = value != 0.0f;
		break;
	case PT_RESET_DELAY:
		resetDelayParam = value;
		break;
	case PT_FADE_SPEED:
		fadeSpeed = value;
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
		// Never FF_FAIL: the SDK deletes the whole instance (and so never
		// calls InitGL) if any parameter setter fails -- see
		// ../Chaser/src/ChaserPlugin.cpp.
		char buf[ 128 ];
		std::snprintf( buf, sizeof( buf ), "Bumper: ignoring unknown float param index %u", dwIndex );
		FFGLLog::LogToHost( buf );
		break;
	}
	}

	return FF_SUCCESS;
}

float BumperPlugin::GetFloatParameter( unsigned int index )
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
	case PT_NEXT:
	case PT_PREVIOUS:
		return 0.0f;// momentary buttons carry no persistent state
	case PT_BLAST:
		return blastHeld ? 1.0f : 0.0f;
	case PT_BLAST_SPEED:
		return blastSpeed;
	case PT_AUTO_RESET:
		return autoReset ? 1.0f : 0.0f;
	case PT_RESET_DELAY:
		return resetDelayParam;
	case PT_FADE_SPEED:
		return fadeSpeed;
	case PT_ECHOES:
		return Normalize( static_cast< float >( echoes ), kEchoesMin, kEchoesMax );
	case PT_SUSTAIN:
		return sustain;
	case PT_RELEASE:
		return release;
	}

	return 0.0f;
}
