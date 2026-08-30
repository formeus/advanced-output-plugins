// Signed distance (in the same units as the inputs, here pixels) from p to
// the boundary of an axis-aligned rectangle [rectMin, rectMax]: negative
// inside, 0 on the boundary, positive outside.
float rectSDFPixels( vec2 p, vec2 rectMin, vec2 rectMax )
{
	vec2 center = ( rectMin + rectMax ) * 0.5;
	vec2 halfSize = ( rectMax - rectMin ) * 0.5;
	vec2 d = abs( p - center ) - halfSize;
	float outside = length( max( d, vec2( 0.0 ) ) );
	float inside = min( max( d.x, d.y ), 0.0 );
	return outside + inside;
}

// Combines base (the underlying clip color) with blend (our generated edge/
// inner/effect color) using a classic compositing mode. mode: 0 Normal
// (blend replaces base outright), 1 Add, 2 Multiply, 3 Screen,
// 4 Difference, 5 Overlay.
vec3 blendColor( vec3 base, vec3 blend, int mode )
{
	if( mode == 1 )
		return base + blend;
	if( mode == 2 )
		return base * blend;
	if( mode == 3 )
		return 1.0 - ( 1.0 - base ) * ( 1.0 - blend );
	if( mode == 4 )
		return abs( base - blend );
	if( mode == 5 )
	{
		vec3 low = 2.0 * base * blend;
		vec3 high = 1.0 - 2.0 * ( 1.0 - base ) * ( 1.0 - blend );
		return mix( low, high, step( 0.5, base ) );
	}
	return blend;
}
