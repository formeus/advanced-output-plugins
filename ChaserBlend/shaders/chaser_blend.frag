// ChaserBlend is Chaser's hit test with two inputs instead of one.
// ChaserBlendPlugin.cpp has already resolved, once per frame in C++, every
// slice's gate (0..1). This shader finds which slice quad (if any) contains
// the pixel and crossfades between the two inputs by that slice's gate:
//
//   inside a slice:   mix( dry, wet, gate * Strength )
//   outside slices:   dry
//
// TextureDest = inputTextures[0] = Resolume's Dest = DRY (the layer below, or
//               the effect's input when this is an effect's Blend Mode)
// TextureSrc  = inputTextures[1] = Resolume's Src  = WET (this layer, or the
//               effect's result)
//
// Both arrive premultiplied, and a linear mix of two premultiplied colours is
// itself a valid premultiplied colour, so no un/re-premultiply is needed.
//
// Each input has its OWN MaxUV, applied here, once, per fetch. The vertex
// shader passes uv through unscaled; folding one MaxUV into it would read the
// other input at the wrong place whenever the two are padded differently.
//
// SliceData layout -- width = slice count, height = 3, RGBA32F:
//   row 0: (x0, y0, x1, y1)   InputRect vertices 0 and 1
//   row 1: (x2, y2, x3, y3)   InputRect vertices 2 and 3
//   row 2: (gate, -, -, -)
// Composition-pixel space; the quads can be genuinely rotated, so this is a
// real point-in-convex-quad test, never a bounding box.
uniform sampler2D TextureDest;
uniform sampler2D TextureSrc;
uniform vec2 MaxUVDest;
uniform vec2 MaxUVSrc;
uniform vec2 CanvasSizePx;
uniform int SliceCount;
uniform sampler2D SliceData;
uniform float Strength;

in vec2 uv;
out vec4 fragColor;

float Cross2( vec2 a, vec2 b )
{
	return a.x * b.y - a.y * b.x;
}

// True for a convex quad regardless of winding: a point is inside iff it
// lies on the same side of all four edges.
bool PointInQuad( vec2 p, vec2 v0, vec2 v1, vec2 v2, vec2 v3 )
{
	float d0 = Cross2( v1 - v0, p - v0 );
	float d1 = Cross2( v2 - v1, p - v1 );
	float d2 = Cross2( v3 - v2, p - v2 );
	float d3 = Cross2( v0 - v3, p - v3 );

	bool hasPos = ( d0 > 0.0 ) || ( d1 > 0.0 ) || ( d2 > 0.0 ) || ( d3 > 0.0 );
	bool hasNeg = ( d0 < 0.0 ) || ( d1 < 0.0 ) || ( d2 < 0.0 ) || ( d3 < 0.0 );
	return !( hasPos && hasNeg );
}

void main()
{
	vec4 dry = texture( TextureDest, uv * MaxUVDest );
	vec4 wet = texture( TextureSrc, uv * MaxUVSrc );

	// Y is flipped on purpose: OpenGL's uv starts at the BOTTOM left, the
	// Advanced Output XML measures InputRect from the TOP left. Without the
	// flip every slice is mirrored about the horizontal centre line -- and
	// that is invisible on a vertically symmetric wall. See ../CLAUDE.md.
	vec2 pixelPos = vec2( uv.x, 1.0 - uv.y ) * CanvasSizePx;

	// Outside every slice: dry, untouched. SliceCount == 0 (nothing loaded)
	// is the deliberate exception, mirroring Chaser's pass-through: the wet
	// input everywhere, i.e. the blend behaves like a plain crossfade by the
	// fader rather than silently doing nothing.
	float gate = ( SliceCount > 0 ) ? 0.0 : 1.0;
	for( int i = 0; i < SliceCount; ++i )
	{
		vec4 a = texelFetch( SliceData, ivec2( i, 0 ), 0 );
		vec4 b = texelFetch( SliceData, ivec2( i, 1 ), 0 );
		if( PointInQuad( pixelPos, a.xy, a.zw, b.xy, b.zw ) )
		{
			gate = texelFetch( SliceData, ivec2( i, 2 ), 0 ).r;
			break;// first-match-wins; slices are uploaded smallest-quad-first so a nested slice wins inside itself
		}
	}

	fragColor = mix( dry, wet, clamp( gate * Strength, 0.0, 1.0 ) );
}
