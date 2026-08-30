// "Is there any content here" rather than "is this mostly opaque": a Solid
// Color clip with its own Alpha slider turned down (e.g. 20%) still has a
// uniform LOW alpha inside the slice vs. exactly 0 outside it. A 0.5
// threshold would misclassify that low-opacity interior as "outside" too,
// losing the edge entirely once the clip's alpha drops below 50%.
const float kAlphaThreshold = 0.02;

// Marches from uv in `dir` (texelSize units) up to maxDist texels, looking
// for the nearest texel where alpha crosses kAlphaThreshold relative to
// startAlpha's inside/outside state. Returns the texel-space distance to
// that crossing, or maxDist + 1.0 ("far away" sentinel) if none is found.
float marchToCrossing( sampler2D tex, vec2 uv, vec2 dir, vec2 texelSize, float maxDist, float startAlpha )
{
	bool inside = startAlpha > kAlphaThreshold;
	float prevAlpha = startAlpha;
	for( float step = 1.0; step <= maxDist; step += 1.0 )
	{
		vec2 sampleUV = uv + dir * texelSize * step;
		float a = texture( tex, sampleUV ).a;
		bool crossed = inside ? ( a <= kAlphaThreshold ) : ( a > kAlphaThreshold );
		if( crossed )
		{
			float t = clamp( ( kAlphaThreshold - prevAlpha ) / max( a - prevAlpha, 1e-5 ), 0.0, 1.0 );
			return step - 1.0 + t;
		}
		prevAlpha = a;
	}
	return maxDist + 1.0;
}

// Marches outward in 8 directions, taking the nearest crossing. Returns a
// texel-space signed distance to the alpha boundary: positive outside the
// shape, negative inside.
float alphaEdgeDistance( sampler2D tex, vec2 uv, vec2 texelSize, float maxDist, float centerAlpha )
{
	bool inside = centerAlpha > kAlphaThreshold;
	float best = maxDist + 1.0;

	vec2 dirs[ 8 ];
	dirs[ 0 ] = vec2( 1.0, 0.0 );
	dirs[ 1 ] = vec2( -1.0, 0.0 );
	dirs[ 2 ] = vec2( 0.0, 1.0 );
	dirs[ 3 ] = vec2( 0.0, -1.0 );
	dirs[ 4 ] = normalize( vec2( 1.0, 1.0 ) );
	dirs[ 5 ] = normalize( vec2( 1.0, -1.0 ) );
	dirs[ 6 ] = normalize( vec2( -1.0, 1.0 ) );
	dirs[ 7 ] = normalize( vec2( -1.0, -1.0 ) );

	for( int d = 0; d < 8; ++d )
		best = min( best, marchToCrossing( tex, uv, dirs[ d ], texelSize, maxDist, centerAlpha ) );

	return inside ? -best : best;
}
