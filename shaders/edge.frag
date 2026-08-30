uniform sampler2D InputTexture;
uniform vec2 MaxUV;

uniform vec2 CanvasSizePx;
uniform float EdgeWidthPx;
uniform float OffsetPx;
uniform float SecondEdge;
uniform vec4 EdgeColor;
uniform vec4 InnerColor;
uniform float InnerOpacity;
uniform int BlendMode;

uniform int EffectType;// 0 = None, 1 = Rotating Rays, 2 = Side To Side, 3 = Up & Down, 4 = Chaser
uniform float Symmetry;
uniform vec4 EffectColor1;
uniform vec4 EffectColor2;
uniform float EffectCycles;
uniform float EffectSpeed;
uniform float SharedTime;

uniform float SliceEnabled[ 4 ];
uniform vec2 SliceMin[ 4 ];
uniform vec2 SliceMax[ 4 ];

in vec2 uv;

out vec4 fragColor;

const float TAU = 6.28318530718;

float wavePattern( float coordinate01, float cycles, float phaseTime )
{
	return fract( coordinate01 * cycles + phaseTime );
}

// Rotating Rays/Side To Side/Up & Down all read the fragment's absolute
// composition pixel position (not a per-slice-normalized coordinate), so the
// same call made once per pixel gives every slice on every layer running
// this effect the same pattern value at the same instant -- that's what
// makes them read as one continuous pattern crossing every slice regardless
// of where each slice rectangle is positioned or sized.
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

// Chaser is the one effect that's inherently per-slice: a comet traveling
// around THIS slice's own rectangle perimeter. Multiple slices' chasers stay
// phase-locked because they all read the same SharedTime.
vec3 chaserColor( vec2 pixelPos, vec2 rMin, vec2 rMax )
{
	vec2 size = max( rMax - rMin, vec2( 1.0 ) );
	float perim = max( 2.0 * ( size.x + size.y ), 1.0 );
	vec2 p = clamp( pixelPos, rMin, rMax );

	float dBottom = abs( p.y - rMin.y );
	float dTop = abs( p.y - rMax.y );
	float dLeft = abs( p.x - rMin.x );
	float dRight = abs( p.x - rMax.x );
	float m = min( min( dBottom, dTop ), min( dLeft, dRight ) );

	float tPerim;
	if( m == dBottom )
		tPerim = p.x - rMin.x;
	else if( m == dRight )
		tPerim = size.x + ( p.y - rMin.y );
	else if( m == dTop )
		tPerim = size.x + size.y + ( rMax.x - p.x );
	else
		tPerim = 2.0 * size.x + size.y + ( rMax.y - p.y );
	tPerim = clamp( tPerim, 0.0, perim ) / perim;

	float chasePhase = wavePattern( tPerim, EffectCycles, SharedTime * EffectSpeed );
	float comet = 1.0 - smoothstep( 0.0, 0.12, min( chasePhase, 1.0 - chasePhase ) );
	return mix( EffectColor2.rgb, EffectColor1.rgb, comet );
}

void main()
{
	vec2 pixelPos = uv * CanvasSizePx;
	vec2 texUV = uv * MaxUV;

	// The host feeds premultiplied colors; unpremultiply so we can do
	// straight color math (blend modes, tinting), then premultiply again
	// when writing fragColor at the end.
	vec4 srcPremul = texture( InputTexture, texUV );
	vec3 srcRGB = srcPremul.a > 0.0001 ? srcPremul.rgb / srcPremul.a : vec3( 0.0 );
	float srcA = srcPremul.a;

	float halfWidth = max( EdgeWidthPx, 0.001 ) * 0.5;
	float gapPx = max( EdgeWidthPx, 1.0 );
	float offset2 = OffsetPx - ( EdgeWidthPx + gapPx );

	bool isGlobalPatternEffect = ( EffectType == 1 || EffectType == 2 || EffectType == 3 );
	bool isChaser = ( EffectType == 4 );
	vec3 globalColor = isGlobalPatternEffect ? globalPatternColor( pixelPos ) : vec3( 0.0 );

	float edgeCoverage = 0.0;
	float insideAny = 0.0;

	// Every effect is masked to the edge band only (the same mask flat Edge
	// Color already uses) -- it changes what color the border draws with, it
	// never fills the slice's interior.
	vec3 animatedEdgeRGB = EdgeColor.rgb;
	float animatedActive = 0.0;

	for( int i = 0; i < 4; ++i )
	{
		if( SliceEnabled[ i ] < 0.5 )
			continue;

		vec2 rMin = SliceMin[ i ];
		vec2 rMax = SliceMax[ i ];

		float dist = rectSDFPixels( pixelPos, rMin, rMax );

		float band1 = 1.0 - smoothstep( halfWidth - 1.0, halfWidth + 1.0, abs( dist - OffsetPx ) );
		float band2 = SecondEdge * ( 1.0 - smoothstep( halfWidth - 1.0, halfWidth + 1.0, abs( dist - offset2 ) ) );
		float bandI = clamp( band1 + band2, 0.0, 1.0 );
		float insideI = 1.0 - smoothstep( -1.0, 1.0, dist );

		edgeCoverage = max( edgeCoverage, bandI );
		insideAny = max( insideAny, insideI );

		if( bandI > 0.001 )
		{
			vec3 colorForSlice = EdgeColor.rgb;
			if( isGlobalPatternEffect )
				colorForSlice = globalColor;
			else if( isChaser )
				colorForSlice = chaserColor( pixelPos, rMin, rMax );

			animatedEdgeRGB = mix( animatedEdgeRGB, colorForSlice, bandI );
			animatedActive = max( animatedActive, bandI );
		}
	}

	edgeCoverage = clamp( edgeCoverage, 0.0, 1.0 );

	vec3 finalEdgeRGB = ( EffectType != 0 ) ? mix( EdgeColor.rgb, animatedEdgeRGB, animatedActive ) : EdgeColor.rgb;

	// The layer only shows through where it's inside an enabled slice --
	// everywhere else is fully transparent, so a clip on this layer only
	// ever projects through the union of the user's slice rectangles.
	float maskA = srcA * insideAny;

	vec3 edgeBlended = blendColor( srcRGB, finalEdgeRGB, BlendMode );
	vec3 edgeOutRGB = mix( srcRGB, edgeBlended, EdgeColor.a );

	vec3 innerBlended = blendColor( srcRGB, InnerColor.rgb, BlendMode );
	vec3 innerOutRGB = mix( srcRGB, innerBlended, InnerColor.a * InnerOpacity );

	vec3 outRGB = mix( innerOutRGB, edgeOutRGB, edgeCoverage );

	fragColor = vec4( outRGB * maskA, maskA );
}
