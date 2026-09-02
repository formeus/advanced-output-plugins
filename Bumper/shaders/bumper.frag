// Bumper does no per-pixel sequencing math -- BumperPlugin.cpp already
// resolved, once per frame in C++, which slices are lit and how brightly.
// This shader only finds which slice quad (if any) contains the current
// pixel and multiplies by that slice's precomputed opacity.
//
// Slice data arrives in a TEXTURE, not uniform arrays. Uniform arrays were
// tried first and hard-failed on real hardware: the driver pads every
// default-block array element to a full vec4, so vec2[1024] + float[256]
// came to 5136 components against an Apple M3 Pro limit of 4096, and the
// program silently refused to link ("Implementation limit of 4096 ...
// exceeded"). A texture has no such limit and scales to any slice count.
//
// SliceData layout -- width = slice count, height = 3, RGBA32F:
//   row 0: (x0, y0, x1, y1)   InputRect vertices 0 and 1
//   row 1: (x2, y2, x3, y3)   InputRect vertices 2 and 3
//   row 2: (opacity, -, -, -)
// All coordinates are composition-pixel space, and the quads can be
// genuinely rotated, so this is a real point-in-convex-quad test rather
// than an axis-aligned bounds check.
uniform sampler2D InputTexture;
uniform vec2 MaxUV;
uniform vec2 CanvasSizePx;
uniform int SliceCount;
uniform sampler2D SliceData;

in vec2 uv;
out vec4 fragColor;

float Cross2( vec2 a, vec2 b )
{
	return a.x * b.y - a.y * b.x;
}

// True for a convex quad regardless of winding: a point is inside iff it
// lies on the same side of all four edges, i.e. the edge cross products
// never mix positive and negative signs.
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
	vec4 srcColor = texture( InputTexture, uv * MaxUV );
	// Y is flipped on purpose. OpenGL's uv has its origin at the BOTTOM
	// left, while Resolume's Advanced Output XML measures InputRect from
	// the TOP left of the composition. Without this flip every slice is
	// mirrored about the composition's horizontal centre line -- which is
	// invisible on a vertically symmetric test wall (the reason it went
	// unnoticed) and blatantly wrong the moment the wall isn't.
	vec2 pixelPos = vec2( uv.x, 1.0 - uv.y ) * CanvasSizePx;

	// Pixels covered by no slice are masked out, matching the real
	// product's Mask mode. SliceCount == 0 is the deliberate exception:
	// with no slices loaded, blacking the whole layer would be a far worse
	// failure mode than passing the content through untouched.
	float opacityMultiplier = ( SliceCount > 0 ) ? 0.0 : 1.0;
	for( int i = 0; i < SliceCount; ++i )
	{
		vec4 a = texelFetch( SliceData, ivec2( i, 0 ), 0 );
		vec4 b = texelFetch( SliceData, ivec2( i, 1 ), 0 );
		if( PointInQuad( pixelPos, a.xy, a.zw, b.xy, b.zw ) )
		{
			opacityMultiplier = texelFetch( SliceData, ivec2( i, 2 ), 0 ).r;
			break;// first-match-wins; slices aren't expected to overlap
		}
	}

	fragColor = srcColor * opacityMultiplier;// valid for premultiplied-alpha input
}
