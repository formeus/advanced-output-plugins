#pragma once
#include <algorithm>
#include <cmath>
#include <deque>
#include <string>
#include <vector>
#include "DirectionsParser.h"
#include "SequenceFileParser.h"

// Everything Wiper decides per frame, as free functions with no GL and no
// plugin state, so tools/test_wiper.cpp can drive the exact code the plugin
// runs. WiperPlugin.cpp only gathers inputs, calls these, and uploads.
//
// Vocabulary:
//  * a WIPE is one pass of the gradient band over the slices of one step;
//  * its TIME FRACTION t runs 0..1 over the wipe's duration;
//  * the Envelope maps t to the EDGE position (Linear = identity);
//  * the edge travels in slice-local units from 0 (the start side) to
//    1 + tail, so the band enters fully from outside and leaves fully;
//  * brightness at slice-local coordinate x is 1 exactly at the edge and
//    falls linearly to 0 over `tail` behind it, 0 ahead of it.

namespace wipe
{

// Up to this many wipes are drawn over one slice at the same time (most
// recent first). Overlap and rapid Manual hits can stack wipes on one slice;
// the texture carries one row of four edge positions per slice.
constexpr int kMaxWipesPerSlice = 4;

// Overlap is clamped here before it becomes a duration: 1/(1-0.95) = 20 steps
// is already longer than any useful wipe, and 1.0 would be infinite.
constexpr float kMaxOverlap = 0.95f;

// The thinnest band Length can produce, as a fraction of the slice. Length 0
// would otherwise be a band of zero width, i.e. nothing at all.
constexpr float kMinTail = 0.01f;

// Manual mode never keeps more wipes in flight than this; the oldest is
// dropped first. A stuck trigger or an FFT-driven Next must not grow a list
// without bound.
constexpr size_t kMaxManualWipes = 64;

// Which slice-local axis the band travels along: U runs v0->v1 (the slice's
// own "width", left->right on an unrotated slice), V runs v0->v3 (its own
// "height", top->bottom). Both follow the slice when it is rotated.
enum Axis
{
	AxisU = 0,
	AxisV = 1,
};

struct Direction
{
	int  axis    = AxisU;
	bool reverse = false;// travel from the far side (1 -> 0) instead of 0 -> 1
	bool mirror  = false;// from the centre outwards (reverse = from the edges in)
};

// The slice's own direction before the panel toggles. Auto wipes along the
// LONGER side, left->right or top->bottom in slice-local space; a square
// counts as tall (Hybrid Constructs' own tie rule).
Direction ResolveBaseDirection( WiperDirection d, float widthPx, float heightPx );

// Swap Directions exchanges the axis (horizontal <-> vertical); Flip Direction
// reverses it. Applied on top of the slice's own direction, per-slice ones
// included, as the reference documents.
Direction ApplyToggles( Direction base, bool swapDirections, bool flipDirection );

// Odd/Even flips every other STEP (step index within the sequence, 0-based:
// steps 1, 3, 5 ... run the other way).
bool StepFlips( int stepIndex, bool oddEven );

// Slice-local width/height in pixels from the quad, after the same winding
// normalisation the shader does (see wiper.frag), so "long side" here and the
// U/V the shader computes agree. Averages each pair of opposite edges.
void SliceExtent( const float x[ 4 ], const float y[ 4 ], float& widthPx, float& heightPx );

// The band's trailing length in slice-local units for a Length slider 0..1.
float TailFromLength( float length );

// Overlap 0..1 -> how many steps one wipe lasts. 0 = exactly one step (wipes
// back to back); 0.5 = two steps, so the next step starts when this one is
// half done; the overlap fraction IS the slider value.
float WipeDurationSteps( float overlap );

// Loops slider (float, 1..8) -> whole number of passes, rounded.
int LoopsFromParam( float loops );

// Edge position for time fraction t (clamped 0..1). The Envelope shapes the
// POSITION over time, not the visibility: flat = the edge holds still, steep
// = it moves fast. nullptr = Linear.
float EdgePosition( float t, float tail, const ChaserEnvelope* envelope );

// Slice-local coordinate along the wipe for local (u,v) in 0..1, honouring
// axis, mirror and reverse. 0 = where the edge enters, 1 = where it leaves.
float AlongWipe( float u, float v, const Direction& dir, bool reverse );

// The band itself; the shader's WipeBand() is this line for line.
float Brightness( float along, float edge, float tail );

// The tail actually drawn on a slice whose wipe axis is `extentPx` long (half
// the slice for a mirror): never thinner than kMinTailPx. Without the floor a
// Length-0 band on a narrow slice (1 % of 100 px = 1 px) falls between two
// pixel centres and the slice shows nothing at all. The shader's
// EffectiveTail() is this line for line; the edge still travels 0 -> 1 + tail.
constexpr float kMinTailPx = 1.5f;
float EffectiveTail( float tail, float extentPx );

// ---- Auto mode -------------------------------------------------------------

struct AutoPosition
{
	int   stepFloor = 0;// current step index within the sequence
	float stepFrac  = 0.0f;
	int   stepCount = 1;
};

// Step (0..1) * Loops * stepCount, wrapped into one pass. The timeline is
// cyclic: Loops only changes how many passes one Step 0->1 sweep plays.
AutoPosition AutoStepPosition( float step, int loops, int stepCount );

struct WipeHit
{
	int   step = 0;   // step index within the sequence (drives Odd/Even)
	float t    = 0.0f;// time fraction of that wipe, 0..1
};

// The wipes currently passing over one slice, most recent first, at most
// kMaxWipesPerSlice. `inStep( stepIndex )` answers "is this slice in that
// step". Looks back over every step whose wipe can still be running
// (ceil(duration) steps). The look-back is NOT capped at the sequence length:
// the timeline is cyclic, so a wipe started by the same step one pass earlier
// is a real, still-running wipe when Overlap makes a wipe longer than the
// sequence.
template< typename InStep >
int AutoWipeHits( const AutoPosition& pos, float durationSteps, InStep inStep, WipeHit out[ kMaxWipesPerSlice ] );

// ---- Manual mode -----------------------------------------------------------

struct ManualWipe
{
	int    step  = 0;  // step index at the moment Next was hit
	double start = 0.0;// seconds, on whatever clock the caller uses
};

// Every Next hit starts its own wipe of the next step, independent of every
// other one: a second hit while the first is still running does not cancel,
// restart or speed it up. Kept as a plain value type with the clock passed
// in, so the test drives it with made-up times.
class ManualWipes
{
public:
	// Starts the next step's wipe at `now`. stepCount < 1 is treated as 1.
	void Hit( double now, int stepCount );
	// Drops wipes that have finished (t >= 1) at `now` for `durationSeconds`.
	void Prune( double now, double durationSeconds );
	// Most recent LAST (push order).
	const std::deque< ManualWipe >& Active() const { return wipes; }
	int  LastStep() const { return lastStep; }
	void Reset()
	{
		wipes.clear();
		lastStep = -1;
	}

private:
	std::deque< ManualWipe > wipes;
	int                      lastStep = -1;
};

float ManualTimeFraction( double now, double start, double durationSeconds );

template< typename InStep >
int ManualWipeHits( const ManualWipes& wipes, double now, double durationSeconds, int stepCount, InStep inStep,
                    WipeHit out[ kMaxWipesPerSlice ] );

// ---- template definitions --------------------------------------------------

inline int FloorModInt( int a, int m )
{
	if( m <= 0 )
		return 0;
	const int r = a % m;
	return r < 0 ? r + m : r;
}

template< typename InStep >
int AutoWipeHits( const AutoPosition& pos, float durationSteps, InStep inStep, WipeHit out[ kMaxWipesPerSlice ] )
{
	int       count  = 0;
	const int window = static_cast< int >( std::ceil( durationSteps ) );
	for( int k = 0; k < window && count < kMaxWipesPerSlice; ++k )
	{
		const float age = static_cast< float >( k ) + pos.stepFrac;
		if( age >= durationSteps )
			break;// older wipes have all finished
		const int stepIndex = FloorModInt( pos.stepFloor - k, pos.stepCount );
		if( !inStep( stepIndex ) )
			continue;
		out[ count ].step = stepIndex;
		out[ count ].t    = age / durationSteps;
		++count;
	}
	return count;
}

template< typename InStep >
int ManualWipeHits( const ManualWipes& wipes, double now, double durationSeconds, int stepCount, InStep inStep,
                    WipeHit out[ kMaxWipesPerSlice ] )
{
	int         count  = 0;
	const auto& active = wipes.Active();
	for( auto it = active.rbegin(); it != active.rend() && count < kMaxWipesPerSlice; ++it )
	{
		const float t = ManualTimeFraction( now, it->start, durationSeconds );
		if( t < 0.0f || t >= 1.0f )
			continue;
		// Re-wrapped against the CURRENT step count, so a sequence that got
		// shorter while a wipe was in flight can't index past its end.
		const int stepIndex = FloorModInt( it->step, std::max( 1, stepCount ) );
		if( !inStep( stepIndex ) )
			continue;
		out[ count ].step = stepIndex;
		out[ count ].t    = t;
		++count;
	}
	return count;
}

}// namespace wipe
