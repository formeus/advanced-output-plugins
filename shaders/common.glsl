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

	// Cheap pre-check: sample only the far end first. The vast majority of
	// pixels in a typical frame sit deep inside or deep outside any slice
	// shape, far from its border -- for those, this single extra fetch says
	// "no crossing exists in this direction" and we skip the stepped search
	// below entirely, instead of always walking the full maxDist regardless
	// of locality (which is what made this effect expensive: every pixel,
	// including background/empty ones, was paying the full worst case).
	vec2 farUV = uv + dir * texelSize * maxDist;
	bool farInside = texture( tex, farUV ).a > kAlphaThreshold;
	if( farInside == inside )
		return maxDist + 1.0;

	// A real crossing exists somewhere along this ray -- step by 2 texels
	// (half the fetches of stepping by 1) to find roughly where, then take
	// one extra sample to refine to sub-texel accuracy.
	float prevAlpha = startAlpha;
	float prevStep = 0.0;
	for( float step = 2.0; step <= maxDist; step += 2.0 )
	{
		vec2 sampleUV = uv + dir * texelSize * step;
		float a = texture( tex, sampleUV ).a;
		bool crossed = inside ? ( a <= kAlphaThreshold ) : ( a > kAlphaThreshold );
		if( crossed )
		{
			float midStep = prevStep + 1.0;
			vec2 midUV = uv + dir * texelSize * midStep;
			float midAlpha = texture( tex, midUV ).a;
			bool midCrossed = inside ? ( midAlpha <= kAlphaThreshold ) : ( midAlpha > kAlphaThreshold );

			float lo = midCrossed ? prevStep : midStep;
			float loAlpha = midCrossed ? prevAlpha : midAlpha;
			float hi = midCrossed ? midStep : step;
			float hiAlpha = midCrossed ? midAlpha : a;

			float t = clamp( ( kAlphaThreshold - loAlpha ) / max( hiAlpha - loAlpha, 1e-5 ), 0.0, 1.0 );
			return lo + t * ( hi - lo );
		}
		prevAlpha = a;
		prevStep = step;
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
