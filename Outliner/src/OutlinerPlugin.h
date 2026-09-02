#pragma once
#include <FFGLSDK.h>
#include <filesystem>
#include <string>
#include <vector>
#include "ColorParam.h"
#include "ScreenSetupParser.h"
#include "SequenceFileParser.h"

// Draws an outline INSIDE every Advanced Output slice, optionally with
// tapered lines running around each slice's perimeter, optionally gated by a
// sequence authored in the Chaser Sequence Editor.
//
// Sibling of ../Chaser/: same "read the ScreenSetup XML from disk, one
// instance covers the whole wall, mtime-gated live reload" foundation, and
// the same ChaserSequences.json. The difference from ../SliceEdge/ (which is
// NOT touched by this plugin and stays as it is) is where the geometry comes
// from: SliceEdge discovers the slice shape by ray-marching a clip's alpha
// channel and needs one instance per slice; Outliner reads the real
// InputRect vertices out of the XML and covers the whole wall at once.
//
// Knowing the actual corners is what makes the stroke exact: for a point
// inside a convex quad, the distance to the boundary is just the minimum
// distance to the 4 edge lines -- no marching, no MaxSampleDist cap, and the
// perimeter coordinate the Chaser/Rainbow effects walk is exact even on
// rotated, non-rectangular slices (SliceEdge can only approximate it).
class OutlinerPlugin : public CFFGLPlugin
{
public:
	OutlinerPlugin();
	~OutlinerPlugin();

	FFResult InitGL( const FFGLViewportStruct* vp ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;
	FFResult DeInitGL() override;

	FFResult SetFloatParameter( unsigned int dwIndex, float value ) override;
	float GetFloatParameter( unsigned int index ) override;
	// Overridden purely to be failure-proof -- returning FF_FAIL from any
	// parameter setter makes the SDK delete the instance before InitGL ever
	// runs, with nothing logged. See the .cpp.
	FFResult SetTextParameter( unsigned int index, const char* value ) override;

private:
	void ReloadScreensetupIfChanged();
	void ReloadSequenceFileIfChanged();
	void UpdateSequenceDropdownIfChanged();
	void RegisterColorParam( unsigned int baseIndex, const char* label, const HSBAColor& defaultValue );
	static std::string ResolveScreensetupPath();
	// Not static any more: which sequence file this instance reads depends
	// on the Project dropdown.
	std::string ResolveSequenceFilePath() const;
	// Keeps the Project dropdown in step with the files the editor writes.
	void        UpdateProjectDropdownIfChanged();

	ffglex::FFGLShader shader;
	ffglex::FFGLScreenQuad quad;

	// Slice geometry + per-slice animation data live in an RGBA32F texture
	// rather than uniform arrays: uniform arrays exceeded the hardware's 4096
	// fragment-uniform-component limit and silently refused to link. See
	// shaders/outliner.frag for the 4-row layout.
	GLuint sliceDataTexture = 0;

	// -- Sequence gating (identical semantics to Chaser) --
	// 0 = Off (use Sequence); 1..N select the Nth generated pattern.
	// Which editor project this instance reads. 0 = "Active (editor)",
	// i.e. plain ChaserSequences.json -- what every instance did before
	// projects were selectable. The NAME is authoritative; the index is
	// only what the dropdown shows and is re-derived when the list changes.
	int         projectIndex = 0;
	std::string selectedProjectName;

	// Project list cache, gated on the Preferences directory's mtime so the
	// dropdown follows the editor without re-listing every frame.
	std::vector< std::string > lastProjectNames;
	long long                  lastProjectDirStamp   = 0;
	bool                       projectDirCheckedOnce = false;

	int patternIndex = 0;
	// Index into the dynamically-populated Sequence option list. Unlike
	// Chaser, entry 0 is always "All Slices" and means "no sequence gating":
	// a plain Outliner outlines everything, so an unset dropdown must light
	// every slice, not none of them.
	int   sequenceIndex = 0;
	float step          = 0.0f;
	int   echoes        = 0;
	float sustain       = 0.2f;
	float release       = 0.8f;

	// -- Outline look --
	float     widthPx   = 10.0f;
	HSBAColor outlineColor{ 0.0f, 0.0f, 1.0f, 1.0f };// white
	float     featherPx  = 0.0f;
	float     glow       = 0.0f;
	bool      secondEdge = false;
	HSBAColor innerColor{ 0.0f, 0.0f, 0.0f, 1.0f };
	float     innerOpacity = 0.0f;

	// -- Animate block (the documented Outliner animation set) --
	bool  animate = false;
	// Two independent, additive ways to move the line -- see ProcessOpenGL.
	// Phase is host-animated (timeline / BPM Sync / FFT) and one 0..1 sweep is
	// exactly one trip around, so it loops seamlessly. animSpeed is a
	// free-running rate in loops per second off SharedClock; it defaults to 0
	// so adding the effect never starts moving on its own, and so a purely
	// timeline-driven setup behaves exactly as authored.
	float phase     = 0.0f;
	float animSpeed = 0.0f;
	// Fan and Randomise are STATIC per-slice spread controls. Animating either
	// one always jumps at the loop point, because each slice's offset is a
	// different non-integer fraction of the perimeter -- Phase is the one to
	// animate.
	float fan       = 0.0f;
	float randomise = 0.0f;
	float lineLength    = 1.0f;
	int   lineCount     = 1;
	bool  oddEven       = false;
	bool  flipDirection = false;

	bool showOriginal = false;

	// -- Effect block, ported from SliceEdge (0=None, 1=Rotating Rays,
	// 2=Side To Side, 3=Up & Down, 4=Chaser, 5=Rainbow) --
	int       effectType = 0;
	bool      symmetry   = false;
	HSBAColor effectColor1{ 0.0f, 1.0f, 1.0f, 1.0f };
	HSBAColor effectColor2{ 0.6f, 1.0f, 1.0f, 1.0f };
	float     effectCycles = 1.0f;
	float     effectSpeed  = 1.0f;

	// Logged once per instance, same reasoning as Chaser: viewport size,
	// uniform resolution and the computed gate are otherwise unobservable
	// from outside, and diagnosing "nothing renders" without them cost
	// several blind round trips there.
	bool loggedRenderDiagnostics = false;
	bool loggedProcessEntry      = false;
	int  instanceId              = 0;

	// -- ScreenSetup XML cache (mtime-gated; also loaded in the constructor
	// so the slice list exists before the first rendered frame) --
	std::string                     lastResolvedXmlPath;
	std::filesystem::file_time_type lastXmlMTime{};
	bool                            lastXmlReadable = false;
	bool                            xmlCheckedOnce  = false;
	// The file the slices actually came from. Differs from
	// lastResolvedXmlPath whenever AdvancedOutput.xml is just a `presetFile`
	// pointer at a saved screen setup -- and then it is the only file whose
	// mtime moves when you edit the setup in Arena.
	std::string                     lastGeometryPath;
	std::filesystem::file_time_type lastGeometryMTime{};
	std::vector< SliceInfo >        allSlicesFromFile;

	// -- Sequence JSON cache (same technique) --
	std::string                     lastResolvedSequencePath;
	std::filesystem::file_time_type lastSequenceMTime{};
	bool                            lastSequenceReadable = false;
	bool                            sequenceCheckedOnce  = false;
	std::vector< ChaserSequence >   cachedSequences;
	std::vector< std::string >      hiddenSliceNames;
	std::vector< std::string >      lastDropdownNames;
	std::string                     lastSelectedSequenceName;
	std::vector< size_t >           userSequenceIndices;
	std::vector< std::string >      lastPatternDropdownNames;
	std::string                     lastSelectedPatternName;
	std::vector< size_t >           patternSequenceIndices;
};
