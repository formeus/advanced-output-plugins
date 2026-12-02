#include "SequenceFileParser.h"
#include <algorithm>
#include <cctype>
#include <cmath>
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

// Four hex digits at s[at..at+3] -> code. False if short or not hex.
bool ReadHex4( const std::string& s, size_t at, unsigned int& code )
{
	if( at + 4 > s.size() )
		return false;
	code = 0;
	for( size_t i = 0; i < 4; ++i )
	{
		char hc = s[ at + i ];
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
	return true;
}

void AppendUtf8( std::string& out, unsigned int code )
{
	if( code < 0x80 )
	{
		out += static_cast< char >( code );
	}
	else if( code < 0x800 )
	{
		out += static_cast< char >( 0xC0 | ( code >> 6 ) );
		out += static_cast< char >( 0x80 | ( code & 0x3F ) );
	}
	else if( code < 0x10000 )
	{
		out += static_cast< char >( 0xE0 | ( code >> 12 ) );
		out += static_cast< char >( 0x80 | ( ( code >> 6 ) & 0x3F ) );
		out += static_cast< char >( 0x80 | ( code & 0x3F ) );
	}
	else
	{
		out += static_cast< char >( 0xF0 | ( code >> 18 ) );
		out += static_cast< char >( 0x80 | ( ( code >> 12 ) & 0x3F ) );
		out += static_cast< char >( 0x80 | ( ( code >> 6 ) & 0x3F ) );
		out += static_cast< char >( 0x80 | ( code & 0x3F ) );
	}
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
			// Full \uXXXX decoding into UTF-8. The editor's server writes
			// JSON with ensure_ascii, so "Leva č" arrives as "Leva č",
			// while the same slice name comes out of the Advanced Output XML
			// (tinyxml2) as raw UTF-8 bytes. Substituting '?' for anything
			// non-ASCII -- what this used to do -- meant a Slovenian slice
			// name never matched in sequences, hiddenSlices or views, in
			// every plugin, silently. Surrogate pairs are joined; a lone
			// surrogate becomes U+FFFD rather than rejecting the file.
			unsigned int code = 0;
			if( !ReadHex4( s, pos + 1, code ) )
				return false;
			pos += 4;
			if( code >= 0xD800 && code <= 0xDBFF )
			{
				unsigned int low = 0;
				if( pos + 2 < s.size() && s[ pos + 1 ] == '\\' && s[ pos + 2 ] == 'u' &&
				    ReadHex4( s, pos + 3, low ) && low >= 0xDC00 && low <= 0xDFFF )
				{
					code = 0x10000 + ( ( code - 0xD800 ) << 10 ) + ( low - 0xDC00 );
					pos += 6;
				}
				else
				{
					code = 0xFFFD;
				}
			}
			else if( code >= 0xDC00 && code <= 0xDFFF )
			{
				code = 0xFFFD;
			}
			AppendUtf8( out, code );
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

// Locale-independent on purpose: strtod/stod honour the C locale's decimal
// separator, and a host that has called setlocale() with a comma locale would
// read "0.5" as 0. Also exception-free, like everything else here. Accepts
// the JSON number grammar (plus a leading '+'); the caller checks that the
// whole token was consumed.
bool ParseNumber( const std::string& s, size_t& pos, double& out )
{
	size_t p        = pos;
	bool   negative = false;
	if( p < s.size() && ( s[ p ] == '-' || s[ p ] == '+' ) )
	{
		negative = s[ p ] == '-';
		++p;
	}
	double value  = 0.0;
	int    digits = 0;
	while( p < s.size() && std::isdigit( static_cast< unsigned char >( s[ p ] ) ) )
	{
		value = value * 10.0 + ( s[ p ] - '0' );
		++digits;
		++p;
	}
	if( p < s.size() && s[ p ] == '.' )
	{
		++p;
		double scale = 0.1;
		while( p < s.size() && std::isdigit( static_cast< unsigned char >( s[ p ] ) ) )
		{
			value += ( s[ p ] - '0' ) * scale;
			scale *= 0.1;
			++digits;
			++p;
		}
	}
	if( digits == 0 )
		return false;
	if( p < s.size() && ( s[ p ] == 'e' || s[ p ] == 'E' ) )
	{
		++p;
		bool expNegative = false;
		if( p < s.size() && ( s[ p ] == '-' || s[ p ] == '+' ) )
		{
			expNegative = s[ p ] == '-';
			++p;
		}
		int exponent  = 0;
		int expDigits = 0;
		while( p < s.size() && std::isdigit( static_cast< unsigned char >( s[ p ] ) ) )
		{
			if( exponent < 1000 )// saturate; pow() takes it to 0 or inf from there
				exponent = exponent * 10 + ( s[ p ] - '0' );
			++expDigits;
			++p;
		}
		if( expDigits == 0 )
			return false;
		value *= std::pow( 10.0, expNegative ? -exponent : exponent );
	}
	out = negative ? -value : value;
	pos = p;
	return true;
}

// One element of an array whose elements we can't trust: consumed with
// SkipValue (so any JSON value is syntactically fine), then read as a number
// only if the whole token is one. Returns false only on broken syntax;
// isNumber says whether the element was usable.
bool ParseLooseNumber( const std::string& s, size_t& pos, double& out, bool& isNumber )
{
	const size_t start = pos;
	if( !SkipValue( s, pos ) )
		return false;
	const std::string token = s.substr( start, pos - start );
	size_t            used  = 0;
	isNumber                = ParseNumber( token, used, out ) && used == token.size();
	return true;
}

// The element at pos as a string if it is one; anything else is skipped and
// reported through isString. False only on broken syntax.
bool ParseLooseString( const std::string& s, size_t& pos, std::string& out, bool& isString )
{
	isString = pos < s.size() && s[ pos ] == '"';
	if( isString )
		return ParseString( s, pos, out );
	out.clear();
	return SkipValue( s, pos );
}

// Calls parseElement( s, pos ) for each element of a JSON array at pos. The
// callback must consume exactly one value and return false only on broken
// syntax.
template< typename F >
bool ForEachArrayElement( const std::string& s, size_t& pos, F parseElement )
{
	if( !Expect( s, pos, '[' ) )
		return false;
	SkipWhitespace( s, pos );
	if( Expect( s, pos, ']' ) )
		return true;
	while( true )
	{
		SkipWhitespace( s, pos );
		if( !parseElement( s, pos ) )
			return false;
		SkipWhitespace( s, pos );
		if( Expect( s, pos, ',' ) )
			continue;
		if( Expect( s, pos, ']' ) )
			return true;
		return false;
	}
}

// Calls parseMember( key, s, pos ) for each member of a JSON object at pos,
// with pos on the member's value. Same contract as above.
template< typename F >
bool ForEachObjectMember( const std::string& s, size_t& pos, F parseMember )
{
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
		if( !parseMember( key, s, pos ) )
			return false;
		SkipWhitespace( s, pos );
		if( Expect( s, pos, ',' ) )
			continue;
		if( Expect( s, pos, '}' ) )
			return true;
		return false;
	}
}

bool NameTaken( const std::vector< ChaserView >& list, const std::string& name )
{
	for( const ChaserView& v : list )
		if( v.name == name )
			return true;
	return false;
}
bool NameTaken( const std::vector< ChaserEnvelope >& list, const std::string& name )
{
	for( const ChaserEnvelope& e : list )
		if( e.name == name )
			return true;
	return false;
}

// "slices": [ "Slice 1", ... ] -- a non-string element is dropped on its own.
bool ParseViewSlices( const std::string& s, size_t& pos, std::vector< std::string >& out )
{
	out.clear();
	return ForEachArrayElement( s, pos, [ &out ]( const std::string& str, size_t& p ) {
		std::string slice;
		bool        isString = false;
		if( !ParseLooseString( str, p, slice, isString ) )
			return false;
		if( isString )
			out.push_back( slice );
		return true;
	} );
}

// "samples": [ 0.0, ... ] -- clamped to 0..1. allNumbers goes false on the
// first element that isn't a number; the caller then drops the envelope.
bool ParseEnvelopeSamples( const std::string& s, size_t& pos, std::vector< float >& out, bool& allNumbers )
{
	out.clear();
	allNumbers = true;
	return ForEachArrayElement( s, pos, [ &out, &allNumbers ]( const std::string& str, size_t& p ) {
		double value    = 0.0;
		bool   isNumber = false;
		if( !ParseLooseNumber( str, p, value, isNumber ) )
			return false;
		if( !isNumber )
		{
			allNumbers = false;
			return true;
		}
		// !(value > 0) also catches NaN, which ParseNumber can't produce
		// today, but a clamp shouldn't rely on that.
		out.push_back( !( value > 0.0 ) ? 0.0f : ( value > 1.0 ? 1.0f : static_cast< float >( value ) ) );
		return true;
	} );
}

// One element of "views". valid says whether it is a usable view: an object
// with a non-empty string name and a "slices" array.
bool ParseViewObject( const std::string& s, size_t& pos, ChaserView& out, bool& valid )
{
	valid = false;
	if( pos >= s.size() || s[ pos ] != '{' )
		return SkipValue( s, pos );

	bool haveName   = false;
	bool haveSlices = false;
	auto member = [ & ]( const std::string& key, const std::string& str, size_t& p ) {
		if( key == "name" )
			return ParseLooseString( str, p, out.name, haveName );
		if( key == "slices" )
		{
			haveSlices = p < str.size() && str[ p ] == '[';
			return haveSlices ? ParseViewSlices( str, p, out.slices ) : SkipValue( str, p );
		}
		return SkipValue( str, p );
	};
	if( !ForEachObjectMember( s, pos, member ) )
		return false;
	valid = haveName && !out.name.empty() && haveSlices;
	return true;
}

// One element of "envelopes". valid: an object with a non-empty string name
// and at least 2 samples, every one of them a number. A curve with a hole in
// it has no sensible interpolation, so one bad sample drops the envelope.
bool ParseEnvelopeObject( const std::string& s, size_t& pos, ChaserEnvelope& out, bool& valid )
{
	valid = false;
	if( pos >= s.size() || s[ pos ] != '{' )
		return SkipValue( s, pos );

	bool haveName    = false;
	bool samplesGood = false;
	auto member = [ & ]( const std::string& key, const std::string& str, size_t& p ) {
		if( key == "name" )
			return ParseLooseString( str, p, out.name, haveName );
		if( key == "samples" )
		{
			if( p < str.size() && str[ p ] == '[' )
				return ParseEnvelopeSamples( str, p, out.samples, samplesGood );
			samplesGood = false;
			return SkipValue( str, p );
		}
		return SkipValue( str, p );
	};
	if( !ForEachObjectMember( s, pos, member ) )
		return false;
	valid = haveName && !out.name.empty() && samplesGood && out.samples.size() >= 2;
	return true;
}

// "views": [ { "name": "...", "slices": [ ... ] }, ... ]. Malformed entries
// and repeated names are skipped (see the header); only broken syntax fails.
bool ParseViewsArray( const std::string& s, size_t& pos, std::vector< ChaserView >& out )
{
	return ForEachArrayElement( s, pos, [ &out ]( const std::string& str, size_t& p ) {
		ChaserView view;
		bool       valid = false;
		if( !ParseViewObject( str, p, view, valid ) )
			return false;
		if( valid && !NameTaken( out, view.name ) )
			out.push_back( std::move( view ) );
		return true;
	} );
}

// "envelopes": [ { "name": "...", "samples": [ ... ] }, ... ]. Same rules.
bool ParseEnvelopesArray( const std::string& s, size_t& pos, std::vector< ChaserEnvelope >& out )
{
	return ForEachArrayElement( s, pos, [ &out ]( const std::string& str, size_t& p ) {
		ChaserEnvelope envelope;
		bool           valid = false;
		if( !ParseEnvelopeObject( str, p, envelope, valid ) )
			return false;
		if( valid && !NameTaken( out, envelope.name ) )
			out.push_back( std::move( envelope ) );
		return true;
	} );
}

}// namespace

float SampleEnvelope( const ChaserEnvelope& envelope, float t )
{
	const size_t n = envelope.samples.size();
	if( n == 0 )
		return 0.0f;
	if( n == 1 )
		return envelope.samples[ 0 ];
	if( !( t > 0.0f ) )// also NaN
		t = 0.0f;
	if( t > 1.0f )
		t = 1.0f;
	const float  x    = t * static_cast< float >( n - 1 );
	const size_t i    = std::min( static_cast< size_t >( x ), n - 2 );
	const float  frac = x - static_cast< float >( i );
	return envelope.samples[ i ] + ( envelope.samples[ i + 1 ] - envelope.samples[ i ] ) * frac;
}

bool ParseSequenceFile( const std::string& path, std::vector< ChaserSequence >& outSequences, std::vector< std::string >& outHiddenSlices,
                        std::vector< ChaserView >* outViews, std::vector< ChaserEnvelope >* outEnvelopes )
{
	outSequences.clear();
	outHiddenSlices.clear();
	// Parsed into locals and handed over only on success, so a failed parse
	// leaves the caller's lists empty, exactly like outSequences.
	std::vector< ChaserView >     views;
	std::vector< ChaserEnvelope > envelopes;
	if( outViews != nullptr )
		outViews->clear();
	if( outEnvelopes != nullptr )
		outEnvelopes->clear();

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
		else if( key == "views" && pos < content.size() && content[ pos ] == '[' )
		{
			if( !ParseViewsArray( content, pos, views ) )
				return false;
		}
		else if( key == "envelopes" && pos < content.size() && content[ pos ] == '[' )
		{
			if( !ParseEnvelopesArray( content, pos, envelopes ) )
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

	if( outViews != nullptr )
		*outViews = std::move( views );
	if( outEnvelopes != nullptr )
		*outEnvelopes = std::move( envelopes );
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
