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
