#include "SequenceFileParser.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

namespace
{

void SkipWhitespace( const std::string& s, size_t& pos )
{
	while( pos < s.size() && ( s[ pos ] == ' ' || s[ pos ] == '\t' || s[ pos ] == '\n' || s[ pos ] == '\r' ) )
		++pos;
}

bool Expect( const std::string& s, size_t& pos, char c )
{
	if( pos < s.size() && s[ pos ] == c )
	{
		++pos;
		return true;
	}
	return false;
}

bool ParseString( const std::string& s, size_t& pos, std::string& out )
{
	out.clear();
	if( !Expect( s, pos, '"' ) )
		return false;
	while( pos < s.size() && s[ pos ] != '"' )
	{
		char c = s[ pos ];
		if( c != '\\' )
		{
			out += c;
			++pos;
			continue;
		}
		++pos;
		if( pos >= s.size() )
			return false;
		char e = s[ pos ];
		switch( e )
		{
		case '"': out += '"'; break;
		case '\\': out += '\\'; break;
		case '/': out += '/'; break;
		case 'n': out += '\n'; break;
		case 't': out += '\t'; break;
		case 'r': out += '\r'; break;
		case 'b': out += '\b'; break;
		case 'f': out += '\f'; break;
		case 'u':
		{
			// Minimal \uXXXX support: only the ASCII (<0x80) range maps
			// cleanly to a single output byte. Slice names aren't expected
			// to need full UTF-16 surrogate-pair decoding; anything outside
			// ASCII is substituted rather than rejecting the whole file.
			if( pos + 4 >= s.size() )
				return false;
			unsigned int code = 0;
			for( size_t i = 1; i <= 4; ++i )
			{
				char hc = s[ pos + i ];
				code <<= 4;
				if( hc >= '0' && hc <= '9' )
					code |= static_cast< unsigned int >( hc - '0' );
				else if( hc >= 'a' && hc <= 'f' )
					code |= static_cast< unsigned int >( hc - 'a' + 10 );
				else if( hc >= 'A' && hc <= 'F' )
					code |= static_cast< unsigned int >( hc - 'A' + 10 );
				else
					return false;
			}
			pos += 4;
			out += ( code < 0x80 ) ? static_cast< char >( code ) : '?';
			break;
		}
		default:
			return false;
		}
		++pos;
	}
	return Expect( s, pos, '"' );
}

bool SkipValue( const std::string& s, size_t& pos );

bool SkipString( const std::string& s, size_t& pos )
{
	std::string dummy;
	return ParseString( s, pos, dummy );
}

bool SkipArray( const std::string& s, size_t& pos )
{
	if( !Expect( s, pos, '[' ) )
		return false;
	SkipWhitespace( s, pos );
	if( Expect( s, pos, ']' ) )
		return true;
	while( true )
	{
		SkipWhitespace( s, pos );
		if( !SkipValue( s, pos ) )
			return false;
		SkipWhitespace( s, pos );
		if( Expect( s, pos, ',' ) )
			continue;
		if( Expect( s, pos, ']' ) )
			return true;
		return false;
	}
}

bool SkipObject( const std::string& s, size_t& pos )
{
	if( !Expect( s, pos, '{' ) )
		return false;
	SkipWhitespace( s, pos );
	if( Expect( s, pos, '}' ) )
		return true;
	while( true )
	{
		SkipWhitespace( s, pos );
		if( !SkipString( s, pos ) )
			return false;
		SkipWhitespace( s, pos );
		if( !Expect( s, pos, ':' ) )
			return false;
		SkipWhitespace( s, pos );
		if( !SkipValue( s, pos ) )
			return false;
		SkipWhitespace( s, pos );
		if( Expect( s, pos, ',' ) )
			continue;
		if( Expect( s, pos, '}' ) )
			return true;
		return false;
	}
}

bool SkipValue( const std::string& s, size_t& pos )
{
	SkipWhitespace( s, pos );
	if( pos >= s.size() )
		return false;
	char c = s[ pos ];
	if( c == '"' )
		return SkipString( s, pos );
	if( c == '[' )
		return SkipArray( s, pos );
	if( c == '{' )
		return SkipObject( s, pos );
	if( c == 't' && s.compare( pos, 4, "true" ) == 0 )
	{
		pos += 4;
		return true;
	}
	if( c == 'f' && s.compare( pos, 5, "false" ) == 0 )
	{
		pos += 5;
		return true;
	}
	if( c == 'n' && s.compare( pos, 4, "null" ) == 0 )
	{
		pos += 4;
		return true;
	}
	// Number: consume a run of digit/sign/decimal/exponent characters.
	size_t start = pos;
	while( pos < s.size() && ( std::isdigit( static_cast< unsigned char >( s[ pos ] ) ) || s[ pos ] == '-' || s[ pos ] == '+' || s[ pos ] == '.' || s[ pos ] == 'e' || s[ pos ] == 'E' ) )
		++pos;
	return pos > start;
}

bool ParseArrayOfStrings( const std::string& s, size_t& pos, std::vector< std::string >& out )
{
	out.clear();
	if( !Expect( s, pos, '[' ) )
		return false;
	SkipWhitespace( s, pos );
	if( Expect( s, pos, ']' ) )
		return true;
	while( true )
	{
		SkipWhitespace( s, pos );
		std::string item;
		if( !ParseString( s, pos, item ) )
			return false;
		out.push_back( item );
		SkipWhitespace( s, pos );
		if( Expect( s, pos, ',' ) )
			continue;
		if( Expect( s, pos, ']' ) )
			return true;
		return false;
	}
}

bool ParseStepsArray( const std::string& s, size_t& pos, std::vector< std::vector< std::string > >& out )
{
	out.clear();
	if( !Expect( s, pos, '[' ) )
		return false;
	SkipWhitespace( s, pos );
	if( Expect( s, pos, ']' ) )
		return true;
	while( true )
	{
		SkipWhitespace( s, pos );
		std::vector< std::string > step;
		if( !ParseArrayOfStrings( s, pos, step ) )
			return false;
		out.push_back( step );
		SkipWhitespace( s, pos );
		if( Expect( s, pos, ',' ) )
			continue;
		if( Expect( s, pos, ']' ) )
			return true;
		return false;
	}
}

// Object keys other than "name"/"steps" are skipped, not rejected, so the
// file stays forward-compatible with fields a future editor version adds.
bool ParseBool( const std::string& s, size_t& pos, bool& out )
{
	if( s.compare( pos, 4, "true" ) == 0 )
	{
		pos += 4;
		out = true;
		return true;
	}
	if( s.compare( pos, 5, "false" ) == 0 )
	{
		pos += 5;
		out = false;
		return true;
	}
	return false;
}

bool ParseSequenceObject( const std::string& s, size_t& pos, ChaserSequence& out )
{
	out.name.clear();
	out.steps.clear();
	out.generated = false;
	if( !Expect( s, pos, '{' ) )
		return false;
	SkipWhitespace( s, pos );
	if( Expect( s, pos, '}' ) )
		return true;
	while( true )
	{
		SkipWhitespace( s, pos );
		std::string key;
		if( !ParseString( s, pos, key ) )
			return false;
		SkipWhitespace( s, pos );
		if( !Expect( s, pos, ':' ) )
			return false;
		SkipWhitespace( s, pos );
		if( key == "name" )
		{
			if( !ParseString( s, pos, out.name ) )
				return false;
		}
		else if( key == "steps" )
		{
			if( !ParseStepsArray( s, pos, out.steps ) )
				return false;
		}
		else if( key == "generated" )
		{
			if( !ParseBool( s, pos, out.generated ) )
				return false;
		}
		else
		{
			if( !SkipValue( s, pos ) )
				return false;
		}
		SkipWhitespace( s, pos );
		if( Expect( s, pos, ',' ) )
			continue;
		if( Expect( s, pos, '}' ) )
			return true;
		return false;
	}
}

}// namespace

bool ParseSequenceFile( const std::string& path, std::vector< ChaserSequence >& outSequences, std::vector< std::string >& outHiddenSlices )
{
	outSequences.clear();
	outHiddenSlices.clear();

	std::ifstream file( path, std::ios::binary );
	if( !file )
		return false;
	std::ostringstream contentStream;
	contentStream << file.rdbuf();
	std::string content = contentStream.str();

	size_t pos = 0;
	SkipWhitespace( content, pos );
	if( !Expect( content, pos, '{' ) )
		return false;
	SkipWhitespace( content, pos );
	if( Expect( content, pos, '}' ) )
		return true;// valid but empty file -> no sequences, not an error

	while( true )
	{
		SkipWhitespace( content, pos );
		std::string key;
		if( !ParseString( content, pos, key ) )
			return false;
		SkipWhitespace( content, pos );
		if( !Expect( content, pos, ':' ) )
			return false;
		SkipWhitespace( content, pos );

		if( key == "sequences" )
		{
			if( !Expect( content, pos, '[' ) )
				return false;
			SkipWhitespace( content, pos );
			if( !Expect( content, pos, ']' ) )
			{
				while( true )
				{
					SkipWhitespace( content, pos );
					ChaserSequence seq;
					if( !ParseSequenceObject( content, pos, seq ) )
						return false;
					outSequences.push_back( seq );
					SkipWhitespace( content, pos );
					if( Expect( content, pos, ',' ) )
						continue;
					if( Expect( content, pos, ']' ) )
						break;
					return false;
				}
			}
		}
		else if( key == "hiddenSlices" )
		{
			if( !ParseArrayOfStrings( content, pos, outHiddenSlices ) )
				return false;
		}
		else
		{
			if( !SkipValue( content, pos ) )
				return false;
		}

		SkipWhitespace( content, pos );
		if( Expect( content, pos, ',' ) )
			continue;
		if( Expect( content, pos, '}' ) )
			break;
		return false;
	}

	return true;
}

// -- Projects ---------------------------------------------------------------
//
// See SequenceFileParser.h. One file per editor project, same shape as
// ChaserSequences.json, so selecting a project is only ever a change of path.

namespace
{
const char* const kProjectPrefix = "ChaserSequences - ";
const char* const kProjectSuffix = ".json";
}// namespace

std::string SequenceDirPath()
{
	const char* home = std::getenv( "HOME" );
	return std::string( home ? home : "" ) + "/Documents/Resolume Arena/Preferences";
}

std::vector< std::string > ListSequenceProjects()
{
	std::vector< std::string > names;

	// error_code overloads throughout: this runs inside ProcessOpenGL, and a
	// filesystem exception there would take the host down. A missing or
	// unreadable directory simply means "no projects", which the caller
	// renders as the single "Active (editor)" entry.
	std::error_code               ec;
	std::filesystem::directory_iterator it( SequenceDirPath(), ec );
	if( ec )
		return names;

	const std::string prefix( kProjectPrefix );
	const std::string suffix( kProjectSuffix );
	for( const auto& entry : it )
	{
		const std::string name = entry.path().filename().string();
		if( name.size() <= prefix.size() + suffix.size() )
			continue;
		if( name.compare( 0, prefix.size(), prefix ) != 0 )
			continue;
		if( name.compare( name.size() - suffix.size(), suffix.size(), suffix ) != 0 )
			continue;
		names.push_back( name.substr( prefix.size(), name.size() - prefix.size() - suffix.size() ) );
	}

	// Sorted so the dropdown order is stable across saves. directory_iterator
	// order is whatever the filesystem hands back, which would let entries
	// move under a saved composition's index.
	std::sort( names.begin(), names.end() );
	return names;
}

std::string SequenceFilePathForProject( const std::string& projectName )
{
	const std::string dir = SequenceDirPath();
	if( projectName.empty() )
		return dir + "/ChaserSequences.json";
	return dir + "/" + kProjectPrefix + projectName + kProjectSuffix;
}

long long SequenceDirStamp()
{
	std::error_code ec;
	const auto      when = std::filesystem::last_write_time( SequenceDirPath(), ec );
	if( ec )
		return 0;
	return static_cast< long long >( when.time_since_epoch().count() );
}
