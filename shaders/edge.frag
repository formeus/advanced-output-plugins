uniform vec2 CanvasSizePx;
uniform float EdgeWidthPx;
uniform float OffsetPx;
uniform float SecondEdge;
uniform vec4 EdgeColor;
uniform vec4 InnerColor;
uniform float InnerOpacity;

uniform float SliceEnabled[ 4 ];
uniform vec2 SliceMin[ 4 ];
uniform vec2 SliceMax[ 4 ];

in vec2 uv;

out vec4 fragColor;

void main()
{
	vec2 pixelPos = uv * CanvasSizePx;

	float halfWidth = max( EdgeWidthPx, 0.001 ) * 0.5;
	float gapPx = max( EdgeWidthPx, 1.0 );
	float offset2 = OffsetPx - ( EdgeWidthPx + gapPx );

	float edgeCoverage = 0.0;
	float insideAny = 0.0;

	for( int i = 0; i < 4; ++i )
	{
		if( SliceEnabled[ i ] < 0.5 )
			continue;

		float dist = rectSDFPixels( pixelPos, SliceMin[ i ], SliceMax[ i ] );

		float band1 = 1.0 - smoothstep( halfWidth - 1.0, halfWidth + 1.0, abs( dist - OffsetPx ) );
		float band2 = SecondEdge * ( 1.0 - smoothstep( halfWidth - 1.0, halfWidth + 1.0, abs( dist - offset2 ) ) );
		float bandI = clamp( band1 + band2, 0.0, 1.0 );
		float insideI = 1.0 - smoothstep( -1.0, 1.0, dist );

		edgeCoverage = max( edgeCoverage, bandI );
		insideAny = max( insideAny, insideI );
	}

	edgeCoverage = clamp( edgeCoverage, 0.0, 1.0 );
	float interiorCoverage = insideAny * ( 1.0 - edgeCoverage );

	vec3 edgeRGB = EdgeColor.rgb * EdgeColor.a;
	vec3 innerRGB = InnerColor.rgb * InnerColor.a * InnerOpacity;
	float innerA = InnerColor.a * InnerOpacity;

	vec3 outRGB = edgeRGB * edgeCoverage + innerRGB * interiorCoverage;
	float outA = EdgeColor.a * edgeCoverage + innerA * interiorCoverage;

	fragColor = vec4( outRGB, outA );
}
