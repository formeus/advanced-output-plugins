// Marches outward from (uv) in 8 directions, texelSize.xy apart, up to
// maxDist texels, looking for the nearest texel where alpha crosses 0.5.
// Returns a texel-space signed distance to that boundary: positive outside
// the shape, negative inside. When no boundary is found within maxDist
// (deep interior/exterior), returns +-(maxDist + 1) as a "far away" sentinel.
float alphaEdgeDistance( sampler2D tex, vec2 uv, vec2 texelSize, float maxDist, float centerAlpha )
{
	bool inside = centerAlpha > 0.5;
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
	{
		float prevAlpha = centerAlpha;
		for( float step = 1.0; step <= maxDist; step += 1.0 )
		{
			vec2 sampleUV = uv + dirs[ d ] * texelSize * step;
			float a = texture( tex, sampleUV ).a;
			bool crossed = inside ? ( a <= 0.5 ) : ( a > 0.5 );
			if( crossed )
			{
				float t = clamp( ( 0.5 - prevAlpha ) / max( a - prevAlpha, 1e-5 ), 0.0, 1.0 );
				best = min( best, step - 1.0 + t );
				break;
			}
			prevAlpha = a;
		}
	}

	return inside ? -best : best;
}
