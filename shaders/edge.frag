uniform sampler2D InputTexture;
uniform vec2 TexelSize;
uniform float MaxSampleDist;
uniform float EdgeWidthPx;
uniform float OffsetPx;
uniform float SecondEdge;
uniform vec4 EdgeColor;
uniform vec4 InnerColor;
uniform float InnerOpacity;

in vec2 uv;

out vec4 fragColor;

void main()
{
	float centerAlpha = texture( InputTexture, uv ).a;
	float dist = alphaEdgeDistance( InputTexture, uv, TexelSize, MaxSampleDist, centerAlpha );

	float halfWidth = max( EdgeWidthPx, 0.001 ) * 0.5;
	float band1 = 1.0 - smoothstep( halfWidth - 1.0, halfWidth + 1.0, abs( dist - OffsetPx ) );

	float gapPx = max( EdgeWidthPx, 1.0 );
	float offset2 = OffsetPx - ( EdgeWidthPx + gapPx );
	float band2 = SecondEdge * ( 1.0 - smoothstep( halfWidth - 1.0, halfWidth + 1.0, abs( dist - offset2 ) ) );

	float edgeCoverage = clamp( band1 + band2, 0.0, 1.0 );
	float interiorCoverage = centerAlpha * ( 1.0 - edgeCoverage );

	vec3 edgeRGB = EdgeColor.rgb * EdgeColor.a;
	float edgeA = EdgeColor.a;

	vec3 innerRGB = InnerColor.rgb * InnerColor.a * InnerOpacity;
	float innerA = InnerColor.a * InnerOpacity;

	vec3 outRGB = edgeRGB * edgeCoverage + innerRGB * interiorCoverage;
	float outA = edgeA * edgeCoverage + innerA * interiorCoverage;

	fragColor = vec4( outRGB, outA );
}
