#pragma once

// Stored as Hue/Saturation/Brightness/Alpha, not RGBA: Resolume only renders
// its native single-swatch color picker (Pick/HSB/RGB/Palette tabs) for four
// consecutive FF_TYPE_HUE/SATURATION/BRIGHTNESS/ALPHA params. The equally
// "correct-looking" FF_TYPE_RED/GREEN/BLUE/ALPHA convention (used by FFGL's
// own FFGLGradients example) renders as four separate plain sliders instead.
struct HSBAColor
{
	float h = 0.0f, s = 0.0f, b = 0.0f, a = 1.0f;
};
