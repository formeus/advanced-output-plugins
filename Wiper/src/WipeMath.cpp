#include "WipeMath.h"

namespace wipe
{

namespace
{
float Clamp01( float v )
{
	if( !( v > 0.0f ) )// also NaN
		return 0.0f;
	return v > 1.0f ? 1.0f : v;
}
}// namespace

Direction ResolveBaseDirection( WiperDirection d, float widthPx, float heightPx )
{
	Direction out;
	switch( d )
	{
	case WiperDirection::Right:
		out.axis = AxisU;
		break;
	case WiperDirection::Left:
		out.axis    = AxisU;
		out.reverse = true;
		break;
	case WiperDirection::Down:
		out.axis = AxisV;
		break;
	case WiperDirection::Up:
		out.axis    = AxisV;
		out.reverse = true;
		break;
	case WiperDirection::MirrorH:
		out.axis   = AxisU;
		out.mirror = true;
		break;
	case WiperDirection::MirrorV:
		out.axis   = AxisV;
		out.mirror = true;
		break;
	case WiperDirection::Auto:
		// Along the longer side. Strictly wider -> horizontal; a square counts
		// as tall, which is Hybrid Constructs' documented tie rule.
		out.axis = ( widthPx > heightPx ) ? AxisU : AxisV;
		break;
	}
	return out;
}

Direction ApplyToggles( Direction base, bool swapDirections, bool flipDirection )
{
	if( swapDirections )
		base.axis = ( base.axis == AxisU ) ? AxisV : AxisU;
	if( flipDirection )
		base.reverse = !base.reverse;
	return base;
}

bool StepFlips( int stepIndex, bool oddEven )
{
	return oddEven && ( FloorModInt( stepIndex, 2 ) == 1 );
}

void SliceExtent( const float x[ 4 ], const float y[ 4 ], float& widthPx, float& heightPx )
{
	// Signed area (y down, so positive = clockwise on screen). Negative means
	// the XML listed the corners the other way round; swapping v1 and v3 is
	// exactly what wiper.frag does before InvBilinear, so U is the same edge
	// here and there.
	const float ax = x[ 1 ] - x[ 0 ], ay = y[ 1 ] - y[ 0 ];
	const float bx = x[ 2 ] - x[ 0 ], by = y[ 2 ] - y[ 0 ];
	const float cx = x[ 3 ] - x[ 0 ], cy = y[ 3 ] - y[ 0 ];
	const float area2 = ( ax * by - ay * bx ) + ( bx * cy - by * cx );
	const int   i1    = area2 < 0.0f ? 3 : 1;
	const int   i3    = area2 < 0.0f ? 1 : 3;
	auto        len   = [ & ]( int a, int b ) { return std::hypot( x[ b ] - x[ a ], y[ b ] - y[ a ] ); };
	widthPx           = 0.5f * ( len( 0, i1 ) + len( i3, 2 ) );
	heightPx          = 0.5f * ( len( 0, i3 ) + len( i1, 2 ) );
}

float TailFromLength( float length )
{
	return kMinTail + ( 1.0f - kMinTail ) * Clamp01( length );
}

float WipeDurationSteps( float overlap )
{
	const float o = std::min( Clamp01( overlap ), kMaxOverlap );
	return 1.0f / ( 1.0f - o );
}

int LoopsFromParam( float loops )
{
	if( !( loops > 1.0f ) )
		return 1;
	const int n = static_cast< int >( loops + 0.5f );
	return std::min( std::max( n, 1 ), 8 );
}

float EdgePosition( float t, float tail, const ChaserEnvelope* envelope )
{
	const float p = Clamp01( t );
	const float e = envelope ? SampleEnvelope( *envelope, p ) : p;
	return e * ( 1.0f + tail );
}

float AlongWipe( float u, float v, const Direction& dir, bool reverse )
{
	float x = ( dir.axis == AxisU ) ? u : v;
	if( dir.mirror )
		x = std::fabs( 2.0f * x - 1.0f );
	return reverse ? 1.0f - x : x;
}

float Brightness( float along, float edge, float tail )
{
	const float d = edge - along;// distance behind the edge
	if( d < 0.0f || d > tail )
		return 0.0f;
	return 1.0f - d / std::max( tail, 1e-6f );
}

float EffectiveTail( float tail, float extentPx )
{
	return std::max( tail, kMinTailPx / std::max( extentPx, 1.0f ) );
}

AutoPosition AutoStepPosition( float step, int loops, int stepCount )
{
	AutoPosition pos;
	pos.stepCount       = std::max( 1, stepCount );
	const double n      = static_cast< double >( pos.stepCount );
	const double total  = static_cast< double >( step ) * std::max( 1, loops ) * n;
	double       wrapped = std::fmod( total, n );
	if( wrapped < 0.0 )
		wrapped += n;
	if( !( wrapped >= 0.0 ) || wrapped >= n )// NaN, or fmod rounding up to n
		wrapped = 0.0;
	pos.stepFloor = static_cast< int >( std::floor( wrapped ) );
	pos.stepFrac  = static_cast< float >( wrapped - pos.stepFloor );
	return pos;
}

void ManualWipes::Hit( double now, int stepCount )
{
	lastStep = FloorModInt( lastStep + 1, std::max( 1, stepCount ) );
	wipes.push_back( { lastStep, now } );
	while( wipes.size() > kMaxManualWipes )
		wipes.pop_front();
}

void ManualWipes::Prune( double now, double durationSeconds )
{
	while( !wipes.empty() && ManualTimeFraction( now, wipes.front().start, durationSeconds ) >= 1.0f )
		wipes.pop_front();
}

float ManualTimeFraction( double now, double start, double durationSeconds )
{
	return static_cast< float >( ( now - start ) / std::max( durationSeconds, 1e-3 ) );
}

}// namespace wipe
