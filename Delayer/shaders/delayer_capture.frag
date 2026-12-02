// Delayer capture pass: the input, as it is, into one layer of the history
// (drawn at the history's own Quality-scaled size). No flip and no slice
// logic: the layer keeps the input's own orientation, so the delay pass can
// sample it with the very same uv it samples the input with.
uniform sampler2D InputTexture;
uniform vec2 MaxUV;

in vec2 uv;
out vec4 fragColor;

void main()
{
	fragColor = texture( InputTexture, uv * MaxUV );
}
