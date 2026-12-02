#pragma once
// Live status file for the Sequence Editor's monitor.
//
// Each plugin instance rewrites one small JSON file, at most once a second,
// at
//   ~/Documents/Resolume Arena/Preferences/ChaserStatus/<plugin>-<pid>-<instance>.json
// and deletes it when the instance is destroyed. The editor only reads them.
//
// Header-only on purpose, and copied byte-for-byte into every plugin folder
// that uses it (same independence rule as the parsers, see the root
// CLAUDE.md): a header needs no new entry in anybody's source list, so every
// existing build script and test harness that compiles a plugin's .cpp files
// by name keeps linking unchanged.
//
// Constraints this has to honour, all of them load-bearing:
//
// * It runs inside ProcessOpenGL. Nothing here may throw (error_code
//   overloads and C stdio only), and a failure is logged ONCE and otherwise
//   swallowed -- a monitor that cannot write must never cost a frame.
// * The files live in a SUBFOLDER, never in Preferences itself. Every plugin
//   re-lists its Project dropdown whenever the Preferences directory's mtime
//   moves; writing (or renaming) a file directly in Preferences once a second
//   would re-list projects once a second in every instance. Inside
//   ChaserStatus/ only that subfolder's mtime moves. The single exception is
//   the first mkdir of ChaserStatus/ itself, which happens once per machine.
// * Atomic: written to a dot-prefixed .tmp in the same folder and renamed
//   over the real name, so a reader never sees half a file.
// * Numbers are formatted without printf's %f/%g: those follow the C locale,
//   and a host that calls setlocale() with a comma-decimal locale (Slovene
//   is one) would turn 0.42 into "0,42" -- invalid JSON.
//
// An instance only writes while Resolume renders it (ProcessOpenGL is the
// only per-frame hook there is), so a file whose updatedAt stops advancing
// means "not rendering right now", and one left behind by a crashed Resolume
// is recognisable by its dead pid.

#include <FFGLSDK.h>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <unistd.h>
#include <vector>

class StatusWriter
{
public:
	StatusWriter()                                 = default;
	StatusWriter( const StatusWriter& )            = delete;
	StatusWriter& operator=( const StatusWriter& ) = delete;

	~StatusWriter()
	{
		if( wroteOnce && !filePath.empty() )
			std::remove( filePath.c_str() );
	}

	// Call once, from the plugin's constructor. instance <= 0 assigns a
	// per-plugin counter of its own (for plugins that keep no instance id).
	void Begin( const char* pluginName, int instance = 0 )
	{
		static int nextInstance = 1;
		plugin                  = pluginName ? pluginName : "";
		instanceId              = instance > 0 ? instance : nextInstance++;
		pid                     = static_cast< long long >( getpid() );

		const char* home = std::getenv( "HOME" );
		dirPath          = std::string( home ? home : "" ) + "/Documents/Resolume Arena/Preferences/ChaserStatus";
		const std::string base = plugin + "-" + std::to_string( pid ) + "-" + std::to_string( instanceId ) + ".json";
		filePath               = dirPath + "/" + base;
		tmpPath                = dirPath + "/." + base + ".tmp";
	}

	// True at most once a second (steady clock), and then starts a new
	// document with the identity fields already in it. Cheap enough to call
	// every frame; only when it says yes is the rest worth assembling.
	bool Due()
	{
		if( filePath.empty() )
			return false;
		const auto now = std::chrono::steady_clock::now();
		if( haveLast && now - lastWrite < std::chrono::seconds( 1 ) )
			return false;
		haveLast  = true;
		lastWrite = now;

		body.clear();
		body += '{';
		firstField = true;
		Add( "plugin", plugin );
		Add( "instance", instanceId );
		Add( "pid", pid );
		return true;
	}

	void Add( const char* key, const std::string& value )
	{
		Key( key );
		AppendString( value );
	}
	void Add( const char* key, const char* value ) { Add( key, std::string( value ? value : "" ) ); }
	void Add( const char* key, int value ) { Add( key, static_cast< long long >( value ) ); }
	void Add( const char* key, long long value )
	{
		Key( key );
		body += std::to_string( value );
	}
	void Add( const char* key, double value )
	{
		Key( key );
		AppendNumber( value );
	}

	// Stamps updatedAt (wall clock, seconds since the Unix epoch) and writes
	// the file atomically. Never throws; logs the first failure only.
	void Commit()
	{
		const double wall = std::chrono::duration< double >(
		                        std::chrono::system_clock::now().time_since_epoch() )
		                        .count();
		Add( "updatedAt", wall );
		body += "}\n";

		FILE* f = std::fopen( tmpPath.c_str(), "wb" );
		if( f == nullptr && errno == ENOENT )
		{
			// The ChaserStatus folder doesn't exist yet. create_directory, not
			// create_directories: if Preferences itself is missing this is no
			// Resolume install, and inventing one would be wrong.
			std::error_code ec;
			std::filesystem::create_directory( dirPath, ec );
			f = std::fopen( tmpPath.c_str(), "wb" );
		}
		if( f == nullptr )
		{
			Fail( "cannot create", errno );
			return;
		}
		const bool written = std::fwrite( body.data(), 1, body.size(), f ) == body.size();
		const int  writeErr = errno;
		const bool closed   = std::fclose( f ) == 0;
		if( !written || !closed )
		{
			const int err = written ? errno : writeErr;
			std::remove( tmpPath.c_str() );
			Fail( "cannot write", err );
			return;
		}
		if( std::rename( tmpPath.c_str(), filePath.c_str() ) != 0 )
		{
			const int err = errno;
			std::remove( tmpPath.c_str() );
			Fail( "cannot rename", err );
			return;
		}
		wroteOnce = true;
	}

	// The label at `index` of a dropdown's element list, "" when out of range.
	static const std::string& Pick( const std::vector< std::string >& names, int index )
	{
		static const std::string empty;
		if( index < 0 || static_cast< size_t >( index ) >= names.size() )
			return empty;
		return names[ static_cast< size_t >( index ) ];
	}

private:
	void Key( const char* key )
	{
		if( !firstField )
			body += ',';
		firstField = false;
		AppendString( key ? key : "" );
		body += ':';
	}

	// JSON string: quotes, backslash and control characters escaped; valid
	// UTF-8 passed through as is; an invalid byte becomes U+FFFD so a bad
	// name can never make the whole file unparseable.
	void AppendString( const std::string& s )
	{
		body += '"';
		const size_t n = s.size();
		for( size_t i = 0; i < n; )
		{
			const unsigned char c = static_cast< unsigned char >( s[ i ] );
			if( c == '"' || c == '\\' )
			{
				body += '\\';
				body += static_cast< char >( c );
				++i;
			}
			else if( c < 0x20 )
			{
				char esc[ 8 ];
				std::snprintf( esc, sizeof( esc ), "\\u%04x", static_cast< unsigned >( c ) );
				body += esc;
				++i;
			}
			else if( c < 0x80 )
			{
				body += static_cast< char >( c );
				++i;
			}
			else
			{
				const size_t len = Utf8Length( s, i );
				if( len == 0 )
				{
					body += "\\ufffd";
					++i;
				}
				else
				{
					body.append( s, i, len );
					i += len;
				}
			}
		}
		body += '"';
	}

	// Length of the well-formed UTF-8 sequence starting at s[i], or 0.
	static size_t Utf8Length( const std::string& s, size_t i )
	{
		const unsigned char c = static_cast< unsigned char >( s[ i ] );
		size_t              len;
		unsigned            cp;
		if( c >= 0xC2 && c <= 0xDF )
		{
			len = 2;
			cp  = c & 0x1F;
		}
		else if( c >= 0xE0 && c <= 0xEF )
		{
			len = 3;
			cp  = c & 0x0F;
		}
		else if( c >= 0xF0 && c <= 0xF4 )
		{
			len = 4;
			cp  = c & 0x07;
		}
		else
			return 0;
		if( i + len > s.size() )
			return 0;
		for( size_t k = 1; k < len; ++k )
		{
			const unsigned char cc = static_cast< unsigned char >( s[ i + k ] );
			if( ( cc & 0xC0 ) != 0x80 )
				return 0;
			cp = ( cp << 6 ) | ( cc & 0x3F );
		}
		// Overlong forms, UTF-16 surrogates and anything past U+10FFFF.
		if( ( len == 3 && cp < 0x800 ) || ( len == 4 && cp < 0x10000 ) || cp > 0x10FFFF ||
		    ( cp >= 0xD800 && cp <= 0xDFFF ) )
			return 0;
		return len;
	}

	// Locale-independent: integer arithmetic plus %lld, which no locale
	// alters. Six decimals, trailing zeros trimmed. Non-finite becomes 0
	// (JSON has no NaN/Infinity).
	void AppendNumber( double v )
	{
		if( !std::isfinite( v ) )
		{
			body += '0';
			return;
		}
		if( std::fabs( v ) >= 1e12 )
		{
			body += std::to_string( std::llround( v ) );
			return;
		}
		const long long scaled   = std::llround( v * 1e6 );
		const bool      negative = scaled < 0;
		const long long mag      = negative ? -scaled : scaled;
		char            buf[ 48 ];
		std::snprintf( buf, sizeof( buf ), "%s%lld.%06lld", negative ? "-" : "", mag / 1000000, mag % 1000000 );
		std::string out( buf );
		while( out.back() == '0' )
			out.pop_back();
		if( out.back() == '.' )
			out.pop_back();
		body += out;
	}

	void Fail( const char* what, int err )
	{
		if( loggedFailure )
			return;
		loggedFailure = true;
		const std::string msg = plugin + ": status file " + what + " (" + std::strerror( err ) + "): " + filePath +
		                        " -- monitor only, rendering unaffected; not logged again";
		FFGLLog::LogToHost( msg.c_str() );
	}

	std::string plugin;
	int         instanceId = 0;
	long long   pid        = 0;
	std::string dirPath;
	std::string filePath;
	std::string tmpPath;

	std::string                           body;
	bool                                  firstField = true;
	bool                                  haveLast   = false;
	std::chrono::steady_clock::time_point lastWrite{};
	bool                                  wroteOnce     = false;
	bool                                  loggedFailure = false;
};
