uniform sampler2D InputTexture;
uniform vec2 MaxUV;
uniform vec2 TexelSize;
uniform float MaxSampleDist;

uniform vec2 CanvasSizePx;
uniform float EdgeWidthPx;
uniform float OffsetPx;
uniform float SecondEdge;
uniform vec4 EdgeColor;
uniform vec4 InnerColor;
uniform float InnerOpacity;

uniform int EffectType;// 0 = None, 1 = Rotating Rays, 2 = Side To Side, 3 = Up & Down, 4 = Chaser
uniform float Symmetry;
uniform vec4 EffectColor1;
uniform vec4 EffectColor2;
uniform float EffectCycles;
uniform float EffectSpeed;
uniform float SharedTime;

in vec2 uv;

out vec4 fragColor;

const float TAU = 6.28318530718;

float wavePattern( float coordinate01, float cycles, float phaseTime )
{
	return fract( coordinate01 * cycles + phaseTime );
}

// Rotating Rays/Side To Side/Up & Down all read the fragment's absolute
// composition pixel position (not a coordinate local to this slice), so the
// same call made once per pixel gives every slice on every layer running
// this effect the same pattern value at the same instant -- that's what
// makes them read as one continuous pattern crossing every slice regardless
// of where each slice is positioned or what shape it is.
vec3 globalPatternColor( vec2 pixelPos )
{
	float coordinate;
	if( EffectType == 1 )// Rotating Rays
	{
		vec2 center = CanvasSizePx * 0.5;
		vec2 rel = pixelPos - center;
		float angle = atan( rel.y, rel.x );
		if( Symmetry > 0.5 )
			angle = abs( angle );
		coordinate = angle / TAU + 0.5;
	}
	else if( EffectType == 2 )// Side To Side
	{
		coordinate = pixelPos.x / max( CanvasSizePx.x, 1.0 );
		if( Symmetry > 0.5 )
			coordinate = abs( coordinate - 0.5 ) * 2.0;
	}
	else// Up & Down (3)
	{
		coordinate = pixelPos.y / max( CanvasSizePx.y, 1.0 );
		if( Symmetry > 0.5 )
			coordinate = abs( coordinate - 0.5 ) * 2.0;
	}

	float pattern = wavePattern( coordinate, EffectCycles, SharedTime * EffectSpeed );
	float mixT = smoothstep( 0.48, 0.52, pattern );
	return mix( EffectColor1.rgb, EffectColor2.rgb, mixT );
}

// Chaser: a comet traveling around this slice's own border. There's no
// host-provided bounding box (this shape can be any polygon a Slice
// Transform produced), so we reconstruct a LOCAL one live: marching left/
// right/up/down from this fragment to the alpha boundary in each direction
// gives, for an axis-aligned rectangle, exactly that rectangle's width/
// height and this fragment's position within it (any scanline through a
// rectangle spans its full width, so left-distance + right-distance = the
// rectangle's width, and left-distance/width = this point's local X).
// Walking the resulting 4 sides in proportion to their length reproduces a
// true perimeter parametrization without needing the actual rectangle
// corners. Multiple slices stay phase-locked because they all read the
// same SharedTime. Degrades gracefully (but not exactly) for non-rectangular
// slices, since it's only exact when a horizontal/vertical scanline through
// the fragment spans the whole shape.
vec3 chaserColor( vec2 texUV, float centerAlpha )
{
	float distLeft = marchToCrossing( InputTexture, texUV, vec2( -1.0, 0.0 ), TexelSize, MaxUV, MaxSampleDist, centerAlpha );
	float distRight = marchToCrossing( InputTexture, texUV, vec2( 1.0, 0.0 ), TexelSize, MaxUV, MaxSampleDist, centerAlpha );
	float distDown = marchToCrossing( InputTexture, texUV, vec2( 0.0, -1.0 ), TexelSize, MaxUV, MaxSampleDist, centerAlpha );
	float distUp = marchToCrossing( InputTexture, texUV, vec2( 0.0, 1.0 ), TexelSize, MaxUV, MaxSampleDist, centerAlpha );

	float localWidth = max( distLeft + distRight, 1.0 );
	float localHeight = max( distDown + distUp, 1.0 );
	float localX = distLeft / localWidth;// 0 at left edge, 1 at right edge
	float localY = distDown / localHeight;// 0 at bottom edge, 1 at top edge

	float perim = max( 2.0 * ( localWidth + localHeight ), 1.0 );
	float m = min( min( distLeft, distRight ), min( distUp, distDown ) );

	float tPerim;
	if( m == distDown )
		tPerim = localX * localWidth;
	else if( m == distRight )
		tPerim = localWidth + localY * localHeight;
	else if( m == distUp )
		tPerim = localWidth + localHeight + ( 1.0 - localX ) * localWidth;
	else
		tPerim = 2.0 * localWidth + localHeight + ( 1.0 - localY ) * localHeight;
	tPerim = clamp( tPerim, 0.0, perim ) / perim;

	// A smooth, seamless brightness wave (cosine, not a narrow comet blob
	// against a flat background) traveling around the perimeter: EffectCycles
	// full light/dark gradients fit around the loop, animated by SharedTime.
	float wave = 0.5 + 0.5 * cos( ( tPerim * EffectCycles - SharedTime * EffectSpeed ) * TAU );
	return mix( EffectColor2.rgb, EffectColor1.rgb, wave );
}

void main()
{
	vec2 pixelPos = uv * CanvasSizePx;
	vec2 texUV = uv * MaxUV;

	// The host feeds premultiplied colors; unpremultiply so we can do
	// straight color math (tinting), then premultiply again at the end.
	vec4 srcPremul = texture( InputTexture, texUV );
	vec3 srcRGB = srcPremul.a > 0.0001 ? srcPremul.rgb / srcPremul.a : vec3( 0.0 );
	float srcA = srcPremul.a;

	float dist = alphaEdgeDistance( InputTexture, texUV, TexelSize, MaxUV, MaxSampleDist, srcA );

	float halfWidth = max( EdgeWidthPx, 0.001 ) * 0.5;
	float gapPx = max( EdgeWidthPx, 1.0 );
	float offset2 = OffsetPx - ( EdgeWidthPx + gapPx );

	float band1 = 1.0 - smoothstep( halfWidth - 1.0, halfWidth + 1.0, abs( dist - OffsetPx ) );
	float band2 = SecondEdge * ( 1.0 - smoothstep( halfWidth - 1.0, halfWidth + 1.0, abs( dist - offset2 ) ) );
	float edgeCoverage = clamp( band1 + band2, 0.0, 1.0 );

	vec3 finalEdgeRGB = EdgeColor.rgb;
	if( EffectType == 1 || EffectType == 2 || EffectType == 3 )
		finalEdgeRGB = globalPatternColor( pixelPos );
	else if( EffectType == 4 )
		finalEdgeRGB = chaserColor( texUV, srcA );

	// Interior = the real clip content, inside the alpha shape minus the
	// edge band -- this is what makes the clip "project only through" the
	// slice: srcA already IS the slice mask (shaped by Slice Transform
	// upstream), so there's nothing extra to gate here.
	float interiorMask = clamp( srcA - edgeCoverage, 0.0, 1.0 );

	float edgeA = edgeCoverage * EdgeColor.a;
	vec3 interiorRGB = mix( srcRGB, InnerColor.rgb, InnerColor.a * InnerOpacity );
	float interiorA = interiorMask;

	vec3 outRGB = finalEdgeRGB * edgeA + interiorRGB * interiorA;
	float outA = edgeA + interiorA;

	fragColor = vec4( outRGB, outA );
}
