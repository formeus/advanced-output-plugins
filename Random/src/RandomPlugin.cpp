#include "RandomPlugin.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

using namespace ffglex;

namespace
{
// Flat, group-free parameter list in panel order -- see
// ../Chaser/src/ChaserPlugin.cpp for why SetParamGroup is never called.
// Project comes FIRST: you pick the wall, then everything else about how it
// plays. Panel order IS parameter order in FFGL, so that shifts every index
// after it -- an instance in an older composition comes back one slot out of
// place and needs setting once. The user's call, over appending Project to the
// bottom of the panel where it doesn't belong.
constexpr unsigned int PT_PROJECT    = 0;
constexpr unsigned int PT_SCALING    = 1;
constexpr unsigned int PT_MAX_SLICES = 2;
constexpr unsigned int PT_SPEED      = 3;
constexpr unsigned int PT_ECHOES     = 4;
constexpr unsigned int PT_SUSTAIN    = 5;
constexpr unsigned int PT_RELEASE    = 6;

constexpr float kMaxSlicesMin = 1.0f;
constexpr float kMaxSlicesMax = 7.0f;// documented hard cap: "a maximum of 7"
constexpr float kEchoesMin    = 0.0f;
constexpr float kEchoesMax    = 32.0f;

// Speed denormalizes to a reshuffle interval in seconds, inverted so a
// higher param value means faster.
constexpr float kIntervalMin = 0.1f;
constexpr float kIntervalMax = 4.0f;

constexpr size_t kMaxSlicesCap = 256;// uniform array cap, unrelated to the Max Slices param
constexpr size_t kHistoryCap   = 40;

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

std::string LoadShaderFile( const char* filename )
{
	std::ostringstream path;
	path << RANDOM_SHADER_DIR << "/" << filename;
	std::ifstream      file( path.str() );
	std::ostringstream contents;
	contents << file.rdbuf();
	return contents.str();
}

const char kGLSLVersion[] = "#version 410 core\n";

}// namespace

static CFFGLPluginInfo PluginInfo(
	PluginFactory< RandomPlugin >,
	"RAND",                                                                          // Plugin unique ID (max 4 chars)
	"Random",                                                                        // Plugin name
	2,                                                                                // API major version
	1,                                                                                // API minor version
	2,                                                                                // Plugin major version
	0,                                                                                // Plugin minor version
	FF_EFFECT,                                                                        // Plugin type
	"Chases a randomly reshuffled subset of your Advanced Output slices",            // Description
	"github.com/gregorkunc/resolume_plugin"                                          // About
);

RandomPlugin::RandomPlugin()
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

	SetParamInfo( PT_MAX_SLICES, "Max Slices", FF_TYPE_INTEGER, Normalize( static_cast< float >( maxSlices ), kMaxSlicesMin, kMaxSlicesMax ) );
	SetParamRange( PT_MAX_SLICES, kMaxSlicesMin, kMaxSlicesMax );

	SetParamInfo( PT_SPEED, "Speed", FF_TYPE_STANDARD, speed );

	SetParamInfo( PT_ECHOES, "Echoes", FF_TYPE_INTEGER, Normalize( static_cast< float >( echoes ), kEchoesMin, kEchoesMax ) );
	SetParamRange( PT_ECHOES, kEchoesMin, kEchoesMax );

	SetParamInfo( PT_SUSTAIN, "Sustain", FF_TYPE_STANDARD, sustain );
	SetParamInfo( PT_RELEASE, "Release", FF_TYPE_STANDARD, release );

	// Load the slice list now rather than on first render -- see
	// ../Chaser/src/ChaserPlugin.cpp for the bug this avoids.
	ReloadScreensetupIfChanged();
	ReloadHiddenSlicesIfChanged();

	FFGLLog::LogToHost( "Created Random effect" );
}

RandomPlugin::~RandomPlugin()
{
}

std::string RandomPlugin::ResolveScreensetupPath()
{
	const char* home = std::getenv( "HOME" );
	return std::string( home ? home : "" ) + "/Documents/Resolume Arena/Preferences/AdvancedOutput.xml";
}

// Not static any more: which file this instance reads depends on the Project
// dropdown. The reload below already reparses whenever the resolved path
// changes, so switching project takes effect within a frame.
std::string RandomPlugin::ResolveSequenceFilePath() const
{
	return SequenceFilePathForProject( selectedProjectName );
}

// The Project dropdown follows the files on disk, so creating or deleting a
// project in the editor shows up here without a reload. Gated on the
// Preferences directory's mtime rather than re-listing it every frame --
// adding or removing a file moves it, which is exactly the event we care
// about.
void RandomPlugin::UpdateProjectDropdownIfChanged()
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
			FFGLLog::LogToHost( ( "Random: project '" + selectedProjectName + "' is gone, falling back to the editor's active project" ).c_str() );
			selectedProjectName.clear();
			projectIndex = 0;
		}
	}
	SetFloatParameter( PT_PROJECT, static_cast< float >( projectIndex ) );
}

void RandomPlugin::ReloadHiddenSlicesIfChanged()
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
		std::vector< ChaserSequence > ignoredSequences;
		if( !ParseSequenceFile( resolvedPath, ignoredSequences, hiddenSliceNames ) )
			hiddenSliceNames.clear();
		lastSequenceMTime = currentMTime;
		FFGLLog::LogToHost( ( "Random: " + std::to_string( hiddenSliceNames.size() ) + " hidden slice(s) from " + resolvedPath ).c_str() );
	}
	else if( !fileReadable && ( lastSequenceReadable || !sequenceCheckedOnce ) )
	{
		hiddenSliceNames.clear();
	}

	lastResolvedSequencePath = resolvedPath;
	lastSequenceReadable     = fileReadable;
	sequenceCheckedOnce      = true;
}

void RandomPlugin::PushSelectionHistory( std::vector< std::string > chosen, std::chrono::steady_clock::time_point when )
{
	selectionHistory.emplace_front( std::move( chosen ), when );
	while( selectionHistory.size() > kHistoryCap )
		selectionHistory.pop_back();
}

void RandomPlugin::ReloadScreensetupIfChanged()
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
		FFGLLog::LogToHost( ( "Random: loaded " + std::to_string( allSlicesFromFile.size() ) + " slice(s) from " + geometryPath ).c_str() );
	}
	else if( !fileReadable && ( lastXmlReadable || !xmlCheckedOnce ) )
	{
		allSlicesFromFile.clear();
		FFGLLog::LogToHost( ( "Random: screensetup file NOT readable: " + resolvedPath ).c_str() );
	}

	lastResolvedXmlPath = resolvedPath;
	lastXmlReadable     = fileReadable;
	xmlCheckedOnce      = true;
}

FFResult RandomPlugin::InitGL( const FFGLViewportStruct* vp )
{
	std::string vertexSource   = kGLSLVersion + LoadShaderFile( "random.vert" );
	std::string fragmentSource = kGLSLVersion + LoadShaderFile( "random.frag" );

	if( !shader.Compile( vertexSource.c_str(), fragmentSource.c_str() ) )
	{
		FFGLLog::LogToHost( "Random: InitGL FAILED -- shader compile/link" );
		DeInitGL();
		return FF_FAIL;
	}
	if( !quad.Initialise() )
	{
		FFGLLog::LogToHost( "Random: InitGL FAILED -- screen quad init" );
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
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA32F, static_cast< GLsizei >( kMaxSlicesCap ), 3, 0, GL_RGBA, GL_FLOAT, nullptr );
	glBindTexture( GL_TEXTURE_2D, 0 );
	glActiveTexture( GL_TEXTURE0 );

	FFGLLog::LogToHost( "Random: InitGL OK" );
	return CFFGLPlugin::InitGL( vp );
}

FFResult RandomPlugin::ProcessOpenGL( ProcessOpenGLStruct* pGL )
{
	ReloadScreensetupIfChanged();
	ReloadHiddenSlicesIfChanged();

	if( pGL->numInputTextures < 1 || pGL->inputTextures[ 0 ] == nullptr )
		return FF_FAIL;

	const FFGLTextureStruct& inputTexture = *pGL->inputTextures[ 0 ];

	// Slices hidden in the editor are dropped entirely: never picked by the
	// shuffle, and excluded from the shader's hit test too.
	std::vector< const SliceInfo* > visibleSlices;
	visibleSlices.reserve( allSlicesFromFile.size() );
	for( const SliceInfo& s : allSlicesFromFile )
	{
		if( std::find( hiddenSliceNames.begin(), hiddenSliceNames.end(), s.sliceName ) == hiddenSliceNames.end() )
			visibleSlices.push_back( &s );
	}
	if( visibleSlices.size() > kMaxSlicesCap )
		visibleSlices.resize( kMaxSlicesCap );

	const int totalSlots = static_cast< int >( visibleSlices.size() );

	// ---- Periodic reshuffle: a random count in [1, maxAllowed], then that
	// many distinct random slices. maxAllowed follows the documented rule:
	// "a maximum of 7, or half of the available slices, whichever is lower."
	const auto   now             = std::chrono::steady_clock::now();
	const double intervalSeconds = Denormalize( 1.0f - speed, kIntervalMin, kIntervalMax );

	if( totalSlots > 0 && std::chrono::duration< double >( now - lastShuffleTime ).count() >= intervalSeconds )
	{
		const int maxAllowed = std::max( 1, std::min( { maxSlices, 7, totalSlots / 2 } ) );
		std::uniform_int_distribution< int > countDist( 1, maxAllowed );
		const int                            n = countDist( rng );

		std::vector< int > indices( static_cast< size_t >( totalSlots ) );
		std::iota( indices.begin(), indices.end(), 0 );
		std::shuffle( indices.begin(), indices.end(), rng );

		std::vector< std::string > chosen;
		for( int k = 0; k < n && k < totalSlots; ++k )
			chosen.push_back( visibleSlices[ static_cast< size_t >( indices[ static_cast< size_t >( k ) ] ) ]->sliceName );

		PushSelectionHistory( std::move( chosen ), now );
		lastShuffleTime = now;
	}

	// ---- Echoes/Sustain/Release envelope over the reshuffle history ----
	// Echoes HOLDS a selection fully visible for that many extra reshuffle
	// intervals before Sustain/Release fade it over one final interval --
	// same semantics as Chaser/Bumper.
	const double holdSeconds           = intervalSeconds * std::max( 0, echoes );
	const double envelopeWindowSeconds = holdSeconds + intervalSeconds;
	const float  clampedSustain        = std::min( std::max( sustain, 0.0f ), 1.0f );
	const float  clampedRelease        = std::max( clampedSustain, std::min( std::max( release, 0.0f ), 1.0f ) );

	std::vector< float > sliceOpacity( static_cast< size_t >( totalSlots ), 0.0f );
	for( int i = 0; i < totalSlots; ++i )
	{
		const std::string& sliceName = visibleSlices[ static_cast< size_t >( i ) ]->sliceName;

		float gate = 0.0f;
		for( const auto& [ chosenNames, histTime ] : selectionHistory )
		{
			const double age = std::chrono::duration< double >( now - histTime ).count();
			if( age > envelopeWindowSeconds )
				break;
			if( std::find( chosenNames.begin(), chosenNames.end(), sliceName ) == chosenNames.end() )
				continue;
			if( age < holdSeconds )
			{
				gate = 1.0f;// still inside the Echoes hold
			}
			else
			{
				const float t = static_cast< float >( ( age - holdSeconds ) / std::max( intervalSeconds, 1e-5 ) );
				if( t < clampedSustain )
					gate = 1.0f;
				else if( t < clampedRelease )
					gate = 1.0f - ( t - clampedSustain ) / std::max( clampedRelease - clampedSustain, 1e-5f );
				else
					gate = 0.0f;
			}
			break;
		}

		sliceOpacity[ static_cast< size_t >( i ) ] = gate;
	}

	// ---- Upload slice data into the RGBA32F texture and draw. Uniform
	// arrays were tried and hard-failed the hardware's 4096
	// fragment-uniform-component limit -- see ../Chaser/src/ChaserPlugin.cpp. ----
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

FFResult RandomPlugin::DeInitGL()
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

FFResult RandomPlugin::SetFloatParameter( unsigned int dwIndex, float value )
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
	case PT_MAX_SLICES:
		maxSlices = std::max( 1, RoundToInt( Denormalize( value, kMaxSlicesMin, kMaxSlicesMax ) ) );
		break;
	case PT_SPEED:
		speed = value;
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
		// calls InitGL) if any parameter setter fails.
		char buf[ 128 ];
		std::snprintf( buf, sizeof( buf ), "Random: ignoring unknown float param index %u", dwIndex );
		FFGLLog::LogToHost( buf );
		break;
	}
	}

	return FF_SUCCESS;
}

float RandomPlugin::GetFloatParameter( unsigned int index )
{
	switch( index )
	{
	case PT_PROJECT:
		return static_cast< float >( projectIndex );
	case PT_SCALING:
		return static_cast< float >( scaling );
	case PT_MAX_SLICES:
		return Normalize( static_cast< float >( maxSlices ), kMaxSlicesMin, kMaxSlicesMax );
	case PT_SPEED:
		return speed;
	case PT_ECHOES:
		return Normalize( static_cast< float >( echoes ), kEchoesMin, kEchoesMax );
	case PT_SUSTAIN:
		return sustain;
	case PT_RELEASE:
		return release;
	}

	return 0.0f;
}
