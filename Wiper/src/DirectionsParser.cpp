#include "DirectionsParser.h"
#include <fstream>
#include <sstream>

namespace
{

constexpr int kMaxDepth = 256;

struct Reader
{
	const std::string& s;
	size_t             pos = 0;

	explicit Reader( const std::string& text ) : s( text ) {}

	void SkipWs()
	{
		while( pos < s.size() && ( s[ pos ] == ' ' || s[ pos ] == '\t' || s[ pos ] == '\n' || s[ pos ] == '\r' ) )
			++pos;
	}
	bool Peek( char c ) const { return pos < s.size() && s[ pos ] == c; }
	bool Eat( char c )
	{
		if( !Peek( c ) )
			return false;
		++pos;
		return true;
	}
	bool EatWord( const char* word )
	{
		size_t i = 0;
		while( word[ i ] != '\0' )
		{
			if( pos + i >= s.size() || s[ pos + i ] != word[ i ] )
				return false;
			++i;
		}
		pos += i;
		return true;
	}
};

void AppendUtf8( std::string& out, unsigned int cp )
{
	if( cp < 0x80 )
	{
		out += static_cast< char >( cp );
	}
	else if( cp < 0x800 )
	{
		out += static_cast< char >( 0xC0 | ( cp >> 6 ) );
		out += static_cast< char >( 0x80 | ( cp & 0x3F ) );
	}
	else if( cp < 0x10000 )
	{
		out += static_cast< char >( 0xE0 | ( cp >> 12 ) );
		out += static_cast< char >( 0x80 | ( ( cp >> 6 ) & 0x3F ) );
		out += static_cast< char >( 0x80 | ( cp & 0x3F ) );
	}
	else
	{
		out += static_cast< char >( 0xF0 | ( cp >> 18 ) );
		out += static_cast< char >( 0x80 | ( ( cp >> 12 ) & 0x3F ) );
		out += static_cast< char >( 0x80 | ( ( cp >> 6 ) & 0x3F ) );
		out += static_cast< char >( 0x80 | ( cp & 0x3F ) );
	}
}

bool ReadHex4( Reader& r, unsigned int& out )
{
	if( r.pos + 4 > r.s.size() )
		return false;
	out = 0;
	for( size_t i = 0; i < 4; ++i )
	{
		const char c = r.s[ r.pos + i ];
		out <<= 4;
		if( c >= '0' && c <= '9' )
			out |= static_cast< unsigned int >( c - '0' );
		else if( c >= 'a' && c <= 'f' )
			out |= static_cast< unsigned int >( c - 'a' + 10 );
		else if( c >= 'A' && c <= 'F' )
			out |= static_cast< unsigned int >( c - 'A' + 10 );
		else
			return false;
	}
	r.pos += 4;
	return true;
}

// Full JSON string decode. The editor's server writes with Python's default
// ensure_ascii=True, so every non-ASCII slice name arrives as \uXXXX escapes
// (surrogate pairs above the BMP). Decoding them to UTF-8 is what lets a name
// like "Leva č" match the XML's own UTF-8 bytes. A lone surrogate becomes
// U+FFFD rather than failing the file.
bool ParseString( Reader& r, std::string& out )
{
	out.clear();
	if( !r.Eat( '"' ) )
		return false;
	while( r.pos < r.s.size() )
	{
		const char c = r.s[ r.pos ];
		if( c == '"' )
		{
			++r.pos;
			return true;
		}
		if( static_cast< unsigned char >( c ) < 0x20 )
			return false;// raw control character: not JSON
		if( c != '\\' )
		{
			out += c;
			++r.pos;
			continue;
		}
		++r.pos;
		if( r.pos >= r.s.size() )
			return false;
		const char e = r.s[ r.pos++ ];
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
			unsigned int cp = 0;
			if( !ReadHex4( r, cp ) )
				return false;
			if( cp >= 0xD800 && cp <= 0xDBFF )
			{
				// High surrogate: only a following \uDC00..\uDFFF completes it.
				const size_t save = r.pos;
				unsigned int low  = 0;
				if( r.EatWord( "\\u" ) && ReadHex4( r, low ) && low >= 0xDC00 && low <= 0xDFFF )
				{
					cp = 0x10000 + ( ( cp - 0xD800 ) << 10 ) + ( low - 0xDC00 );
				}
				else
				{
					r.pos = save;
					cp    = 0xFFFD;
				}
			}
			else if( cp >= 0xDC00 && cp <= 0xDFFF )
			{
				cp = 0xFFFD;
			}
			AppendUtf8( out, cp );
			break;
		}
		default:
			return false;
		}
	}
	return false;// unterminated
}

bool SkipNumber( Reader& r )
{
	const size_t start = r.pos;
	r.Eat( '-' );
	size_t digits = 0;
	while( r.pos < r.s.size() && r.s[ r.pos ] >= '0' && r.s[ r.pos ] <= '9' )
	{
		++r.pos;
		++digits;
	}
	if( digits == 0 )
	{
		r.pos = start;
		return false;
	}
	if( r.Eat( '.' ) )
	{
		size_t frac = 0;
		while( r.pos < r.s.size() && r.s[ r.pos ] >= '0' && r.s[ r.pos ] <= '9' )
		{
			++r.pos;
			++frac;
		}
		if( frac == 0 )
			return false;
	}
	if( r.Peek( 'e' ) || r.Peek( 'E' ) )
	{
		++r.pos;
		if( r.Peek( '+' ) || r.Peek( '-' ) )
			++r.pos;
		size_t exp = 0;
		while( r.pos < r.s.size() && r.s[ r.pos ] >= '0' && r.s[ r.pos ] <= '9' )
		{
			++r.pos;
			++exp;
		}
		if( exp == 0 )
			return false;
	}
	return true;
}

bool SkipValue( Reader& r, int depth );

// Calls member( key ) for each member of the object at the cursor; member must
// consume the value. Handles the braces, colons and commas.
template< typename F >
bool ForEachMember( Reader& r, int depth, F member )
{
	if( depth > kMaxDepth || !r.Eat( '{' ) )
		return false;
	r.SkipWs();
	if( r.Eat( '}' ) )
		return true;
	while( true )
	{
		r.SkipWs();
		std::string key;
		if( !ParseString( r, key ) )
			return false;
		r.SkipWs();
		if( !r.Eat( ':' ) )
			return false;
		r.SkipWs();
		if( !member( key ) )
			return false;
		r.SkipWs();
		if( r.Eat( ',' ) )
			continue;
		if( r.Eat( '}' ) )
			return true;
		return false;
	}
}

template< typename F >
bool ForEachElement( Reader& r, int depth, F element )
{
	if( depth > kMaxDepth || !r.Eat( '[' ) )
		return false;
	r.SkipWs();
	if( r.Eat( ']' ) )
		return true;
	while( true )
	{
		r.SkipWs();
		if( !element() )
			return false;
		r.SkipWs();
		if( r.Eat( ',' ) )
			continue;
		if( r.Eat( ']' ) )
			return true;
		return false;
	}
}

bool SkipValue( Reader& r, int depth )
{
	if( depth > kMaxDepth )
		return false;
	r.SkipWs();
	if( r.pos >= r.s.size() )
		return false;
	switch( r.s[ r.pos ] )
	{
	case '"':
	{
		std::string dummy;
		return ParseString( r, dummy );
	}
	case '{':
		return ForEachMember( r, depth + 1, [ & ]( const std::string& ) { return SkipValue( r, depth + 1 ); } );
	case '[':
		return ForEachElement( r, depth + 1, [ & ]() { return SkipValue( r, depth + 1 ); } );
	case 't': return r.EatWord( "true" );
	case 'f': return r.EatWord( "false" );
	case 'n': return r.EatWord( "null" );
	default: return SkipNumber( r );
	}
}

// A string value, or -- for anything else -- the value skipped and
// isString=false, so a wrong type degrades instead of failing the file.
bool ParseLooseString( Reader& r, int depth, std::string& out, bool& isString )
{
	isString = r.Peek( '"' );
	if( isString )
		return ParseString( r, out );
	out.clear();
	return SkipValue( r, depth );
}

std::string Normalise( const std::string& in )
{
	std::string out;
	out.reserve( in.size() );
	for( char c : in )
	{
		if( c >= 'A' && c <= 'Z' )
			c = static_cast< char >( c - 'A' + 'a' );
		else if( c == '_' || c == ' ' )
			c = '-';
		out += c;
	}
	return out;
}

bool ParseEntry( Reader& r, int depth, SliceDirection& out, bool& valid )
{
	valid = false;
	if( !r.Peek( '{' ) )
		return SkipValue( r, depth );// not an object: skipped, not fatal

	bool haveSlice = false;
	const bool ok  = ForEachMember( r, depth + 1, [ & ]( const std::string& key ) {
        std::string value;
        bool        isString = false;
        if( key == "slice" )
        {
            if( !ParseLooseString( r, depth + 1, value, isString ) )
                return false;
            if( isString && !value.empty() )
            {
                out.slice = value;
                haveSlice = true;
            }
            return true;
        }
        if( key == "wiper" )
        {
            if( !ParseLooseString( r, depth + 1, value, isString ) )
                return false;
            out.wiper = isString ? ParseWiperDirectionName( value ) : WiperDirection::Auto;
            return true;
        }
        if( key == "outliner" )
        {
            if( !ParseLooseString( r, depth + 1, value, isString ) )
                return false;
            out.outliner = isString ? ParseOutlinerDirectionName( value ) : OutlinerDirection::Auto;
            return true;
        }
        return SkipValue( r, depth + 1 );
    } );
	valid = ok && haveSlice;
	return ok;
}

}// namespace

WiperDirection ParseWiperDirectionName( const std::string& name )
{
	const std::string n = Normalise( name );
	if( n == "up" )
		return WiperDirection::Up;
	if( n == "down" )
		return WiperDirection::Down;
	if( n == "left" )
		return WiperDirection::Left;
	if( n == "right" )
		return WiperDirection::Right;
	if( n == "mirror-v" || n == "mirrorv" )
		return WiperDirection::MirrorV;
	if( n == "mirror-h" || n == "mirrorh" )
		return WiperDirection::MirrorH;
	return WiperDirection::Auto;
}

OutlinerDirection ParseOutlinerDirectionName( const std::string& name )
{
	const std::string n = Normalise( name );
	if( n == "cw" )
		return OutlinerDirection::CW;
	if( n == "ccw" )
		return OutlinerDirection::CCW;
	if( n == "mirrored" || n == "mirror" )
		return OutlinerDirection::Mirrored;
	return OutlinerDirection::Auto;
}

const char* WiperDirectionName( WiperDirection d )
{
	switch( d )
	{
	case WiperDirection::Up: return "up";
	case WiperDirection::Down: return "down";
	case WiperDirection::Left: return "left";
	case WiperDirection::Right: return "right";
	case WiperDirection::MirrorV: return "mirror-v";
	case WiperDirection::MirrorH: return "mirror-h";
	case WiperDirection::Auto: break;
	}
	return "auto";
}

bool ParseDirectionsJson( const std::string& text, std::vector< SliceDirection >& out )
{
	out.clear();
	std::vector< SliceDirection > parsed;
	Reader                        r( text );
	r.SkipWs();
	if( !r.Peek( '{' ) )
		return false;

	const bool ok = ForEachMember( r, 1, [ & ]( const std::string& key ) {
		if( key != "directions" || !r.Peek( '[' ) )
			return SkipValue( r, 1 );// any other key, or "directions" of the wrong type
		return ForEachElement( r, 2, [ & ]() {
			SliceDirection entry;
			bool           valid = false;
			if( !ParseEntry( r, 2, entry, valid ) )
				return false;
			if( !valid )
				return true;
			for( const SliceDirection& existing : parsed )
			{
				if( existing.slice == entry.slice )
					return true;// first one wins
			}
			parsed.push_back( std::move( entry ) );
			return true;
		} );
	} );
	if( !ok )
		return false;
	r.SkipWs();
	if( r.pos != text.size() )
		return false;// trailing garbage: treat like a half-written file

	out = std::move( parsed );
	return true;
}

bool ParseDirectionsFile( const std::string& path, std::vector< SliceDirection >& out )
{
	out.clear();
	std::ifstream file( path, std::ios::binary );
	if( !file )
		return false;
	std::ostringstream content;
	content << file.rdbuf();
	return ParseDirectionsJson( content.str(), out );
}
