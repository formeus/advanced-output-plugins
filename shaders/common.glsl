// "Is there any content here" rather than "is this mostly opaque": a Solid
// Color clip with its own Alpha slider turned down (e.g. 20%) still has a
// uniform LOW alpha inside the slice vs. exactly 0 outside it. A 0.5
// threshold would misclassify that low-opacity interior as "outside" too,
// losing the edge entirely once the clip's alpha drops below 50%.
const float kAlphaThreshold = 0.02;

// Reads alpha at uv, but treats anywhere outside the texture's valid content
// area [0, maxUV] as alpha 0 -- GL's default edge sampling instead repeats
// the boundary texel's real value forever, so a slice whose right/top/
// bottom side happens to land exactly on the canvas edge (e.g. a plain
// left/right split, extremely common for Slice Transform output) would
// never find a crossing marching past that side: the sampled alpha simply
// keeps repeating the same nonzero value out to maxDist and beyond, so that
// side of the rectangle never gets detected. Treating "off the canvas" as
// implicitly transparent gives that side a real crossing to find, exactly
// like the sides that do have real transparent padding around them.
float sampleAlphaOrZero( sampler2D tex, vec2 uv, vec2 maxUV )
{
	if( uv.x < 0.0 || uv.y < 0.0 || uv.x > maxUV.x || uv.y > maxUV.y )
		return 0.0;
	return texture( tex, uv ).a;
}

// Marches from uv in `dir` (texelSize units) up to maxDist texels, looking
// for the nearest texel where alpha crosses kAlphaThreshold relative to
// startAlpha's inside/outside state. Returns the texel-space distance to
// that crossing, or maxDist + 1.0 ("far away" sentinel) if none is found.
float marchToCrossing( sampler2D tex, vec2 uv, vec2 dir, vec2 texelSize, vec2 maxUV, float maxDist, float startAlpha )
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
	bool farInside = sampleAlphaOrZero( tex, farUV, maxUV ) > kAlphaThreshold;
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
		float a = sampleAlphaOrZero( tex, sampleUV, maxUV );
		bool crossed = inside ? ( a <= kAlphaThreshold ) : ( a > kAlphaThreshold );
		if( crossed )
		{
			float midStep = prevStep + 1.0;
			vec2 midUV = uv + dir * texelSize * midStep;
			float midAlpha = sampleAlphaOrZero( tex, midUV, maxUV );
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

// Marches outward in the 4 cardinal directions, taking the nearest crossing.
// Returns a texel-space signed distance to the alpha boundary: positive
// outside the shape, negative inside. Cardinal-only (no diagonals) trades a
// small accuracy loss right at corners of rotated/non-rectangular slices for
// half the cost -- slices are axis-aligned rectangles in the overwhelmingly
// common case (Slice Transform output), where 4 directions already find the
// true nearest boundary everywhere except a few pixels at the corners.
//
// Also hands back the 4 individual directional distances via out params:
// Chaser needs exactly these same 4 marches to reconstruct its local
// bounding box, so callers that need both no longer have to march twice.
float alphaEdgeDistance( sampler2D tex, vec2 uv, vec2 texelSize, vec2 maxUV, float maxDist, float centerAlpha,
	out float distRight, out float distLeft, out float distUp, out float distDown )
{
	bool inside = centerAlpha > kAlphaThreshold;

	distRight = marchToCrossing( tex, uv, vec2( 1.0, 0.0 ), texelSize, maxUV, maxDist, centerAlpha );
	distLeft = marchToCrossing( tex, uv, vec2( -1.0, 0.0 ), texelSize, maxUV, maxDist, centerAlpha );
	distUp = marchToCrossing( tex, uv, vec2( 0.0, 1.0 ), texelSize, maxUV, maxDist, centerAlpha );
	distDown = marchToCrossing( tex, uv, vec2( 0.0, -1.0 ), texelSize, maxUV, maxDist, centerAlpha );

	float best = min( min( distRight, distLeft ), min( distUp, distDown ) );
	return inside ? -best : best;
}
