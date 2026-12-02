// Unit tests for Wiper's per-frame maths (WipeMath) and the directions parser.
// No GL, no Resolume: these drive the exact functions WiperPlugin.cpp calls.
// Run with tools/run_tests.sh (builds with ASan + UBSan).
#include "DirectionsParser.h"
#include "SequenceFileParser.h"
#include "WipeMath.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using namespace wipe;

static int failures = 0;
static int checks   = 0;

static void Check( bool ok, const std::string& what )
{
	++checks;
	if( !ok )
	{
		std::printf( "FAIL  %s\n", what.c_str() );
		++failures;
	}
}
static bool Near( float a, float b, float eps = 1e-4f )
{
	return std::fabs( a - b ) <= eps;
}
static std::string F( float v )
{
	char buf[ 32 ];
	std::snprintf( buf, sizeof( buf ), "%.4f", v );
	return buf;
}

// A slice that belongs to the listed steps.
struct Member
{
	std::vector< int > steps;
	bool               operator()( int s ) const
	{
		for( int x : steps )
			if( x == s )
				return true;
		return false;
	}
};

static void TestAutoPosition()
{
	AutoPosition p = AutoStepPosition( 0.3f, 1, 4 );
	Check( p.stepFloor == 1 && Near( p.stepFrac, 0.2f ), "Step 0.3 of 4 steps = step 1 + 0.2" );
	p = AutoStepPosition( 0.3f, 2, 4 );
	Check( p.stepFloor == 2 && Near( p.stepFrac, 0.4f ), "Loops 2: Step 0.3 = 2.4 steps" );
	p = AutoStepPosition( 1.0f, 1, 4 );
	Check( p.stepFloor == 0 && Near( p.stepFrac, 0.0f ), "Step 1.0 wraps to step 0" );
	p = AutoStepPosition( -0.1f, 1, 4 );
	Check( p.stepFloor == 3 && Near( p.stepFrac, 0.6f ), "negative Step wraps backwards" );
	p = AutoStepPosition( NAN, 1, 4 );
	Check( p.stepFloor == 0 && p.stepFrac == 0.0f, "NaN Step reads as 0" );
	p = AutoStepPosition( 0.5f, 1, 0 );
	Check( p.stepCount == 1 && p.stepFloor == 0, "zero steps treated as one" );

	// Loops = number of passes through the sequence per Step 0->1 sweep.
	for( int loops = 1; loops <= 8; ++loops )
	{
		int passes = 0, prev = -1;
		for( int i = 0; i < 8000; ++i )
		{
			const AutoPosition q = AutoStepPosition( i / 8000.0f, loops, 5 );
			if( q.stepFloor == 0 && prev != 0 )
				++passes;
			prev = q.stepFloor;
		}
		Check( passes == loops, "Loops " + std::to_string( loops ) + " plays " + std::to_string( passes ) + " passes" );
	}

	Check( LoopsFromParam( 1.0f ) == 1 && LoopsFromParam( 1.4f ) == 1 && LoopsFromParam( 1.6f ) == 2 &&
	           LoopsFromParam( 8.0f ) == 8 && LoopsFromParam( 9.0f ) == 8 && LoopsFromParam( 0.0f ) == 1 && LoopsFromParam( NAN ) == 1,
	       "Loops rounds and clamps to 1..8" );
}

static void TestAutoHits()
{
	Check( Near( WipeDurationSteps( 0.0f ), 1.0f ) && Near( WipeDurationSteps( 0.5f ), 2.0f ) &&
	           Near( WipeDurationSteps( 1.0f ), 20.0f ) && Near( WipeDurationSteps( -3.0f ), 1.0f ) && Near( WipeDurationSteps( NAN ), 1.0f ),
	       "Overlap -> duration: 0->1, 0.5->2, 1->20 (clamped at 0.95)" );

	WipeHit h[ kMaxWipesPerSlice ];
	// Overlap 0: a slice in step 1 is wiped exactly during step 1.
	AutoPosition p{ 1, 0.25f, 4 };
	int          n = AutoWipeHits( p, 1.0f, Member{ { 1 } }, h );
	Check( n == 1 && h[ 0 ].step == 1 && Near( h[ 0 ].t, 0.25f ), "Overlap 0: in its own step, t = step fraction" );
	p = { 2, 0.25f, 4 };
	n = AutoWipeHits( p, 1.0f, Member{ { 1 } }, h );
	Check( n == 0, "Overlap 0: finished once the next step starts" );
	p = { 1, 0.0f, 4 };
	n = AutoWipeHits( p, 1.0f, Member{ { 1 } }, h );
	Check( n == 1 && Near( h[ 0 ].t, 0.0f ), "Overlap 0: t = 0 at the step boundary" );

	// Overlap 0.5: the next step starts when this one is half done.
	p = { 2, 0.25f, 4 };
	n = AutoWipeHits( p, 2.0f, Member{ { 1, 2 } }, h );
	Check( n == 2 && h[ 0 ].step == 2 && Near( h[ 0 ].t, 0.125f ) && h[ 1 ].step == 1 && Near( h[ 1 ].t, 0.625f ),
	       "Overlap 0.5: two wipes, most recent first (step2 t .125, step1 t .625)" );
	p = { 3, 0.0f, 4 };
	n = AutoWipeHits( p, 2.0f, Member{ { 1 } }, h );
	Check( n == 0, "Overlap 0.5: a wipe is over 2 steps after it started" );

	// Cyclic wrap: right after Step wraps, the last step's wipe is still running.
	p = { 0, 0.25f, 4 };
	n = AutoWipeHits( p, 2.0f, Member{ { 3 } }, h );
	Check( n == 1 && h[ 0 ].step == 3 && Near( h[ 0 ].t, 0.625f ), "wipe of the last step carries over the wrap" );

	// Continuity across the wrap: Step 0.999 and Step 0.001 differ by a hair.
	{
		WipeHit a[ kMaxWipesPerSlice ], b[ kMaxWipesPerSlice ];
		const int na = AutoWipeHits( AutoStepPosition( 0.9995f, 1, 4 ), 2.0f, Member{ { 3 } }, a );
		const int nb = AutoWipeHits( AutoStepPosition( 0.0005f, 1, 4 ), 2.0f, Member{ { 3 } }, b );
		Check( na == 1 && nb == 1 && std::fabs( a[ 0 ].t - b[ 0 ].t ) < 0.003f, "no jump across Step 1 -> 0 (" + F( na ? a[ 0 ].t : -1 ) + " vs " + F( nb ? b[ 0 ].t : -1 ) + ")" );
	}

	// All Slices (one step, every slice): with Overlap the same step's earlier
	// passes are real, still-running wipes -- up to the cap of four.
	p = { 0, 0.5f, 1 };
	n = AutoWipeHits( p, 4.0f, Member{ { 0 } }, h );
	Check( n == 4 && Near( h[ 0 ].t, 0.125f ) && Near( h[ 3 ].t, 0.875f ), "Overlap 0.75 on one step: four staggered wipes" );
	n = AutoWipeHits( p, 20.0f, Member{ { 0 } }, h );
	Check( n == kMaxWipesPerSlice, "never more than kMaxWipesPerSlice" );

	// Not in the sequence at all.
	n = AutoWipeHits( AutoStepPosition( 0.4f, 1, 4 ), 2.0f, Member{}, h );
	Check( n == 0, "slice in no step is never wiped" );
}

static void TestManual()
{
	ManualWipes m;
	m.Hit( 0.0, 3 );
	m.Hit( 0.1, 3 );
	m.Hit( 0.2, 3 );
	Check( m.Active().size() == 3 && m.Active()[ 0 ].step == 0 && m.Active()[ 1 ].step == 1 && m.Active()[ 2 ].step == 2,
	       "rapid Next: three independent wipes of steps 0,1,2" );

	WipeHit h[ kMaxWipesPerSlice ];
	int     n = ManualWipeHits( m, 0.5, 1.0, 3, Member{ { 0, 1, 2 } }, h );
	Check( n == 3 && h[ 0 ].step == 2 && Near( h[ 0 ].t, 0.3f ) && Near( h[ 1 ].t, 0.4f ) && Near( h[ 2 ].t, 0.5f ),
	       "each wipe keeps its own clock (t .3/.4/.5, most recent first)" );
	n = ManualWipeHits( m, 0.5, 1.0, 3, Member{ { 1 } }, h );
	Check( n == 1 && h[ 0 ].step == 1 && Near( h[ 0 ].t, 0.4f ), "a slice only sees its own steps' wipes" );

	m.Prune( 1.05, 1.0 );
	Check( m.Active().size() == 2, "the first wipe is dropped once finished, the others keep running" );
	m.Prune( 1.25, 1.0 );
	Check( m.Active().empty(), "all finished -> none left" );

	m.Hit( 2.0, 3 );
	Check( m.LastStep() == 0 && m.Active().back().step == 0, "the step counter wraps: after step 2 comes step 0" );

	// Speed change mid-wipe: the time fraction follows the current duration.
	Check( Near( ManualTimeFraction( 2.5, 2.0, 2.0 ), 0.25f ) && Near( ManualTimeFraction( 2.5, 2.0, 0.5 ), 1.0f ), "time fraction = elapsed / Speed" );

	// A shorter sequence while a wipe is in flight can't index past its end.
	ManualWipes s;
	for( int i = 0; i < 6; ++i )
		s.Hit( 0.0, 6 );// steps 0..5
	n = ManualWipeHits( s, 0.1, 1.0, 3, Member{ { 2 } }, h );// step 5 -> 5 mod 3 = 2
	Check( n == 2 && h[ 0 ].step == 2, "wipes re-wrapped against the current step count" );

	ManualWipes cap;
	for( int i = 0; i < 1000; ++i )
		cap.Hit( i * 0.001, 4 );
	Check( cap.Active().size() == kMaxManualWipes, "a flood of Next hits is capped" );

	n = ManualWipeHits( m, 1.9, 1.0, 3, Member{ { 0 } }, h );
	Check( n == 0, "a wipe that hasn't started yet (now < start) draws nothing" );
}

static void TestEnvelopeAndBand()
{
	const float tail = 0.5f;
	Check( Near( EdgePosition( 0.0f, tail, nullptr ), 0.0f ) && Near( EdgePosition( 0.5f, tail, nullptr ), 0.75f ) &&
	           Near( EdgePosition( 1.0f, tail, nullptr ), 1.5f ),
	       "Linear: edge runs 0 -> 1 + tail" );
	Check( Near( EdgePosition( 2.0f, tail, nullptr ), 1.5f ) && Near( EdgePosition( -1.0f, tail, nullptr ), 0.0f ), "t clamped" );

	ChaserEnvelope fast{ "fast", { 0.0f, 1.0f, 1.0f } };// arrives by t=0.5, then holds
	Check( Near( EdgePosition( 0.25f, tail, &fast ), 0.75f ) && Near( EdgePosition( 0.75f, tail, &fast ), 1.5f ),
	       "Envelope = edge POSITION over time (steep part fast, flat part holds)" );
	ChaserEnvelope hold{ "hold", { 0.0f, 0.5f, 0.5f, 1.0f } };
	Check( Near( EdgePosition( 0.40f, tail, &hold ), EdgePosition( 0.60f, tail, &hold ) ), "flat envelope segment = edge holds still" );
	ChaserEnvelope back{ "back", { 1.0f, 0.0f } };
	Check( EdgePosition( 0.2f, tail, &back ) > EdgePosition( 0.8f, tail, &back ), "a falling envelope runs the edge backwards" );

	Check( Near( TailFromLength( 0.0f ), kMinTail ) && Near( TailFromLength( 1.0f ), 1.0f ) && Near( TailFromLength( 5.0f ), 1.0f ),
	       "Length -> tail, floored and clamped" );

	Check( Near( Brightness( 0.5f, 0.5f, 0.25f ), 1.0f ) && Near( Brightness( 0.375f, 0.5f, 0.25f ), 0.5f ) &&
	           Near( Brightness( 0.25f, 0.5f, 0.25f ), 0.0f ) && Brightness( 0.6f, 0.5f, 0.25f ) == 0.0f &&
	           Brightness( 0.2f, 0.5f, 0.25f ) == 0.0f,
	       "band: 1 at the edge, linear to 0 over tail behind, 0 ahead" );
	Check( Near( EffectiveTail( 0.01f, 100.0f ), 0.015f ) && Near( EffectiveTail( 0.5f, 100.0f ), 0.5f ) &&
	           Near( EffectiveTail( 0.01f, 0.0f ), 1.5f ),
	       "tail never thinner than 1.5 px along the wipe" );
	// The floored band can't fall between pixel centres: on a 100 px slice,
	// for any edge position, at least one pixel centre is lit.
	{
		bool always = true;
		for( int i = 0; i <= 1000; ++i )
		{
			const float e    = i / 1000.0f;
			const float tl   = EffectiveTail( 0.01f, 100.0f );
			bool        some = false;
			for( int px = 0; px < 100; ++px )
				some = some || Brightness( ( px + 0.5f ) / 100.0f, e, tl ) > 0.0f;
			always = always && ( some || e < 0.005f );
		}
		Check( always, "Length 0 on a 100 px slice: some pixel always lit while the edge is inside" );
	}
	// At t=0 and t=1 nothing of the slice is lit.
	bool dark = true;
	for( int i = 0; i <= 100; ++i )
	{
		const float x = i / 100.0f;
		dark          = dark && Brightness( x, EdgePosition( 1.0f, tail, nullptr ), tail ) == 0.0f;
		dark          = dark && ( x == 0.0f || Brightness( x, EdgePosition( 0.0f, tail, nullptr ), tail ) == 0.0f );
	}
	Check( dark, "band enters from outside and leaves completely" );
}

static void TestDirections()
{
	Direction d = ResolveBaseDirection( WiperDirection::Auto, 200, 100 );
	Check( d.axis == AxisU && !d.reverse && !d.mirror, "Auto wide: U, left -> right" );
	d = ResolveBaseDirection( WiperDirection::Auto, 100, 200 );
	Check( d.axis == AxisV && !d.reverse, "Auto tall: V, top -> bottom" );
	d = ResolveBaseDirection( WiperDirection::Auto, 150, 150 );
	Check( d.axis == AxisV, "Auto square counts as tall" );
	d = ResolveBaseDirection( WiperDirection::Up, 200, 100 );
	Check( d.axis == AxisV && d.reverse, "Up: V reversed" );
	d = ResolveBaseDirection( WiperDirection::Down, 200, 100 );
	Check( d.axis == AxisV && !d.reverse, "Down: V" );
	d = ResolveBaseDirection( WiperDirection::Left, 100, 200 );
	Check( d.axis == AxisU && d.reverse, "Left: U reversed (moves leftwards)" );
	d = ResolveBaseDirection( WiperDirection::Right, 100, 200 );
	Check( d.axis == AxisU && !d.reverse, "Right: U" );
	d = ResolveBaseDirection( WiperDirection::MirrorV, 200, 100 );
	Check( d.axis == AxisV && d.mirror, "Mirror V: V from the centre" );
	d = ResolveBaseDirection( WiperDirection::MirrorH, 100, 200 );
	Check( d.axis == AxisU && d.mirror, "Mirror H: U from the centre" );

	d = ApplyToggles( ResolveBaseDirection( WiperDirection::Auto, 200, 100 ), true, false );
	Check( d.axis == AxisV && !d.reverse, "Swap Directions: wide slice wipes vertically" );
	d = ApplyToggles( ResolveBaseDirection( WiperDirection::Up, 200, 100 ), true, true );
	Check( d.axis == AxisU && !d.reverse, "Swap + Flip on Up = U forward" );
	d = ApplyToggles( ResolveBaseDirection( WiperDirection::MirrorV, 200, 100 ), false, true );
	Check( d.mirror && d.reverse, "Flip on a mirror = from the edges in" );

	Check( !StepFlips( 0, true ) && StepFlips( 1, true ) && !StepFlips( 2, true ) && StepFlips( 3, true ) && StepFlips( -1, true ) &&
	           !StepFlips( 1, false ),
	       "Odd/Even flips odd steps only, and only when on" );
	// Odd/Even combined with Flip: XOR, as the plugin computes it.
	const Direction f = ApplyToggles( ResolveBaseDirection( WiperDirection::Auto, 200, 100 ), false, true );
	Check( ( f.reverse != StepFlips( 0, true ) ) == true && ( f.reverse != StepFlips( 1, true ) ) == false, "Flip XOR Odd/Even" );

	Direction u{ AxisU, false, false };
	Direction v{ AxisV, false, false };
	Direction mu{ AxisU, false, true };
	Check( Near( AlongWipe( 0.2f, 0.9f, u, false ), 0.2f ) && Near( AlongWipe( 0.2f, 0.9f, v, true ), 0.1f ), "AlongWipe picks the axis and honours reverse" );
	Check( Near( AlongWipe( 0.5f, 0.0f, mu, false ), 0.0f ) && Near( AlongWipe( 0.0f, 0.0f, mu, false ), 1.0f ) &&
	           Near( AlongWipe( 1.0f, 0.0f, mu, false ), 1.0f ) && Near( AlongWipe( 0.5f, 0.0f, mu, true ), 1.0f ),
	       "mirror: 0 at the centre, 1 at both ends; reversed = edges in" );

	// Slice extent, including reversed winding and rotation.
	float       w = 0, h = 0;
	const float ax[ 4 ] = { 0, 200, 200, 0 }, ay[ 4 ] = { 0, 0, 100, 100 };// TL TR BR BL
	SliceExtent( ax, ay, w, h );
	Check( Near( w, 200 ) && Near( h, 100 ), "extent of an axis-aligned 200x100" );
	const float rx[ 4 ] = { 0, 0, 200, 200 }, ry[ 4 ] = { 0, 100, 100, 0 };// TL BL BR TR (reversed winding)
	SliceExtent( rx, ry, w, h );
	Check( Near( w, 200 ) && Near( h, 100 ), "reversed winding gives the same width/height" );
	// The same slice rotated 90 degrees clockwise about its centre (100,50):
	// TL (0,0) -> (150,-50), TR (200,0) -> (150,150), BR -> (50,150), BL -> (50,-50).
	const float qx[ 4 ] = { 150, 150, 50, 50 }, qy[ 4 ] = { -50, 150, 150, -50 };
	SliceExtent( qx, qy, w, h );
	Check( Near( w, 200 ) && Near( h, 100 ), "rotated 90: still 200 along its own U -> Auto wipes along U (now top->bottom on screen)" );
}

static void TestDirectionsParser()
{
	std::vector< SliceDirection > out;
	const std::string good = R"({ "sequences": [], "directions": [
		{ "slice": "A", "wiper": "up", "outliner": "cw" },
		{ "slice": "B", "wiper": "Mirror V" },
		{ "slice": "C", "wiper": "mirror_h", "outliner": "MIRRORED" },
		{ "slice": "D", "wiper": "LEFT", "extra": { "nested": [1, 2.5e3, true, null] } },
		{ "slice": "E" }
	], "hiddenSlices": [] })";
	Check( ParseDirectionsJson( good, out ) && out.size() == 5, "valid file: 5 entries" );
	if( out.size() == 5 )
	{
		Check( out[ 0 ].slice == "A" && out[ 0 ].wiper == WiperDirection::Up && out[ 0 ].outliner == OutlinerDirection::CW, "entry A" );
		Check( out[ 1 ].wiper == WiperDirection::MirrorV, "'Mirror V' spelling" );
		Check( out[ 2 ].wiper == WiperDirection::MirrorH && out[ 2 ].outliner == OutlinerDirection::Mirrored, "'mirror_h' + 'MIRRORED'" );
		Check( out[ 3 ].wiper == WiperDirection::Left, "unknown keys skipped, value case-insensitive" );
		Check( out[ 4 ].wiper == WiperDirection::Auto && out[ 4 ].outliner == OutlinerDirection::Auto, "missing values = Auto" );
	}

	Check( ParseDirectionsJson( R"({"sequences":[]})", out ) && out.empty(), "key absent -> ok, empty" );
	Check( ParseDirectionsJson( R"({"directions": 7})", out ) && out.empty(), "directions not an array -> ok, empty" );
	Check( ParseDirectionsJson( R"({"directions": {"slice":"A"}})", out ) && out.empty(), "directions an object -> ok, empty" );
	Check( ParseDirectionsJson( "{}", out ) && out.empty(), "empty object" );

	const std::string messy = R"({"directions": [
		3, "x", null, [ "slice", "A" ],
		{ "wiper": "up" },
		{ "slice": 12, "wiper": "up" },
		{ "slice": "", "wiper": "up" },
		{ "slice": "K", "wiper": 5 },
		{ "slice": "L", "wiper": "sideways", "outliner": "spiral" },
		{ "slice": "M", "wiper": "down" },
		{ "slice": "M", "wiper": "up" }
	]})";
	Check( ParseDirectionsJson( messy, out ) && out.size() == 3, "malformed entries skipped, the rest kept (" + std::to_string( out.size() ) + ")" );
	if( out.size() == 3 )
	{
		Check( out[ 0 ].slice == "K" && out[ 0 ].wiper == WiperDirection::Auto, "non-string wiper -> Auto, entry kept" );
		Check( out[ 1 ].slice == "L" && out[ 1 ].wiper == WiperDirection::Auto && out[ 1 ].outliner == OutlinerDirection::Auto, "unknown value -> Auto" );
		Check( out[ 2 ].slice == "M" && out[ 2 ].wiper == WiperDirection::Down, "duplicate slice: first one wins" );
	}

	// Unicode: the editor writes non-ASCII as \u escapes (Python ensure_ascii).
	Check( ParseDirectionsJson( R"({"directions":[{"slice":"Leva \u010d","wiper":"up"}]})", out ) && out.size() == 1 &&
	           out[ 0 ].slice == "Leva \xC4\x8D",
	       "\\u010d decodes to UTF-8 c-caron" );
	Check( ParseDirectionsJson( R"({"directions":[{"slice":"\ud83d\ude00"}]})", out ) && out.size() == 1 && out[ 0 ].slice == "\xF0\x9F\x98\x80",
	       "surrogate pair decodes to one 4-byte character" );
	Check( ParseDirectionsJson( R"({"directions":[{"slice":"a\ud83db"}]})", out ) && out.size() == 1 && out[ 0 ].slice == "a\xEF\xBF\xBD" "b",
	       "lone surrogate -> U+FFFD, not a failure" );
	Check( ParseDirectionsJson( "{\"directions\":[{\"slice\":\"Ra\xC4\x8D\"}]}", out ) && out.size() == 1 && out[ 0 ].slice == "Ra\xC4\x8D",
	       "raw UTF-8 passes through" );

	// Broken syntax fails the whole file and leaves the list empty.
	for( const char* bad : { "", "   ", "[]", "\"x\"", "{", "{\"directions\":[", "{\"directions\":[{\"slice\":\"A\"", "{\"directions\":[]} x",
	                         "{\"directions\":[{\"slice\":\"A\",}]}", "{\"directions\":[1,]}", "{\"a\":01e}", "{\"a\":\"\\q\"}",
	                         "{\"a\":\"\\u12\"}", "{\"a\":tru}", "{\"a\":\"line\nbreak\"}", "{\"a\" 1}" } )
	{
		out.push_back( SliceDirection{ "stale" } );
		const bool ok = ParseDirectionsJson( bad, out );
		Check( !ok && out.empty(), std::string( "broken syntax rejected: " ) + bad );
	}

	// Pathological nesting is refused, not recursed into until the stack dies.
	{
		std::string deep = "{\"x\":" + std::string( 100000, '[' ) + std::string( 100000, ']' ) + "}";
		Check( !ParseDirectionsJson( deep, out ) && out.empty(), "100000-deep nesting refused without a crash" );
		std::string ok = "{\"x\":" + std::string( 100, '[' ) + std::string( 100, ']' ) + ",\"directions\":[{\"slice\":\"Z\"}]}";
		Check( ParseDirectionsJson( ok, out ) && out.size() == 1, "100-deep nesting elsewhere is fine" );
	}

	// Every truncation of a valid document: never crashes, never half-succeeds.
	{
		int accepted = 0;
		for( size_t len = 0; len < good.size(); ++len )
		{
			if( ParseDirectionsJson( good.substr( 0, len ), out ) )
				++accepted;
		}
		Check( accepted == 0, "no strict prefix of a valid file parses (" + std::to_string( accepted ) + " did)" );
	}

	// Random byte mutations: must never crash (ASan/UBSan watch this).
	{
		std::mt19937 rng( 12345 );
		int          ok = 0;
		for( int i = 0; i < 20000; ++i )
		{
			std::string s     = good;
			const int   edits = 1 + static_cast< int >( rng() % 4 );
			for( int e = 0; e < edits; ++e )
			{
				const size_t at = rng() % s.size();
				switch( rng() % 3 )
				{
				case 0: s[ at ] = static_cast< char >( rng() % 256 ); break;
				case 1: s.erase( at, 1 + rng() % 8 ); break;
				default: s.insert( at, 1, "{}[],:\"\\u0"[ rng() % 11 ] ); break;
				}
				if( s.empty() )
					s = "{";
			}
			ok += ParseDirectionsJson( s, out ) ? 1 : 0;
		}
		Check( true, "20000 mutated documents survived (" + std::to_string( ok ) + " still parsed)" );
	}

	Check( !ParseDirectionsFile( "/nonexistent/ChaserSequences.json", out ) && out.empty(), "missing file -> false, empty" );

	// The shared SequenceFileParser copy must still read a file carrying the
	// new key (it skips unknown top-level keys) -- this is what lets the key be
	// added without touching it.
	{
		const char* path = std::getenv( "WIPER_TEST_TMP" );
		std::string file = std::string( path ? path : "/tmp" ) + "/wiper_dirs_test.json";
		std::ofstream( file ) << R"({"sequences":[{"name":"S","steps":[["A"],["B"]]}],"hiddenSlices":["H"],
			"directions":[{"slice":"A","wiper":"up","outliner":"cw"}],"envelopes":[{"name":"E","samples":[0,1]}]})";
		std::vector< ChaserSequence > seqs;
		std::vector< std::string >    hidden;
		std::vector< ChaserEnvelope > envs;
		const bool okSeq = ParseSequenceFile( file, seqs, hidden, nullptr, &envs );
		Check( okSeq && seqs.size() == 1 && seqs[ 0 ].steps.size() == 2 && hidden.size() == 1 && envs.size() == 1,
		       "SequenceFileParser still parses a file with \"directions\"" );
		Check( ParseDirectionsFile( file, out ) && out.size() == 1 && out[ 0 ].wiper == WiperDirection::Up, "and DirectionsParser reads it from disk" );
		std::remove( file.c_str() );
	}

	Check( std::string( WiperDirectionName( WiperDirection::MirrorV ) ) == "mirror-v" &&
	           ParseWiperDirectionName( WiperDirectionName( WiperDirection::MirrorH ) ) == WiperDirection::MirrorH,
	       "direction names round-trip" );
}

int main()
{
	TestAutoPosition();
	TestAutoHits();
	TestManual();
	TestEnvelopeAndBand();
	TestDirections();
	TestDirectionsParser();
	std::printf( "Wiper tests: %d checks, %d failure(s)\n", checks, failures );
	return failures ? 1 : 0;
}
