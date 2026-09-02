#pragma once
#include <FFGLSDK.h>
#include <chrono>
#include <deque>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>
#include "ScreenSetupParser.h"
#include "SequenceFileParser.h"

// Sibling of Chaser (see ../Chaser/CLAUDE.md for the shared "read Advanced
// Output XML from disk, one instance covers the whole wall" architecture)
// with a hands-on percussive transport instead of an animatable Step:
// Next/Previous tap buttons, a Blast auto-advance, and an Auto Reset idle
// timer. Same flat, group-free panel layout as Chaser, matching the real
// product. Blend Mode and Opacity come from Resolume itself.
//
// Unlike Chaser, Bumper needs its own instance-local std::chrono clock
// (NOT shared/static): there's only ever one Bumper instance per wall, so
// no cross-instance sync problem, just per-instance "when was the last tap"
// bookkeeping for Blast pacing, Auto Reset, and the fade envelope.
class BumperPlugin : public CFFGLPlugin
{
public:
	BumperPlugin();
	~BumperPlugin();

	FFResult InitGL( const FFGLViewportStruct* vp ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;
	FFResult DeInitGL() override;

	FFResult SetFloatParameter( unsigned int dwIndex, float value ) override;
	float GetFloatParameter( unsigned int index ) override;

private:
	void ReloadScreensetupIfChanged();
	void ReloadSequenceFileIfChanged();
	void UpdateSequenceDropdownIfChanged();
	static std::string ResolveScreensetupPath();
	// Not static any more: which sequence file this instance reads depends
	// on the Project dropdown.
	std::string ResolveSequenceFilePath() const;
	// Keeps the Project dropdown in step with the files the editor writes.
	void        UpdateProjectDropdownIfChanged();
	void PushStepHistory( int stepIndex, std::chrono::steady_clock::time_point when );

	ffglex::FFGLShader shader;
	ffglex::FFGLScreenQuad quad;

	// Slice geometry + per-slice opacity live in an RGBA32F texture rather
	// than uniform arrays, which exceeded the hardware's 4096
	// fragment-uniform-component limit -- see ../Chaser/src/ChaserPlugin.h.
	GLuint sliceDataTexture = 0;

	// -- The complete visible parameter set, in panel order --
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

	int scaling       = 1;// 0=Mask, 1=Fill, 2=Stretch (Fill/Stretch behave as Mask for now)
	int sequenceIndex = 0;
	// 0 = Off (use Sequence); 1..N select the Nth generated pattern.
	int patternIndex  = 0;// index into the dynamically-populated Sequence option list
	// Next/Previous are FF_TYPE_EVENT momentary buttons -- handled entirely
	// inside SetFloatParameter, no persistent value to store.
	bool  blastHeld       = false;
	float blastSpeed      = 0.4f;// normalized -> 0.5..20 steps/sec
	bool  autoReset       = true;
	float resetDelayParam = 0.2f;// normalized -> 0.5..10 seconds
	float fadeSpeed       = 0.5f;// normalized -> per-step envelope duration (inverted)
	int   echoes          = 0;
	float sustain         = 0.2f;
	float release         = 0.8f;

	// -- Transport state (internal, instance-local) --
	int                                   currentStepIndex = 0;// unbounded; wrapped only where used
	std::chrono::steady_clock::time_point lastAdvanceTime{ std::chrono::steady_clock::now() };
	std::deque< std::pair< int, std::chrono::steady_clock::time_point > > stepHistory;// most-recent-first

	// -- ScreenSetup XML cache (mtime-gated; also loaded in the constructor
	// so the slice list exists before the first rendered frame) --
	std::string                     lastResolvedXmlPath;
	std::filesystem::file_time_type lastXmlMTime{};
	bool                            lastXmlReadable = false;
	bool                            xmlCheckedOnce  = false;
	// The file the slices actually came from. Differs from
	// lastResolvedXmlPath whenever AdvancedOutput.xml is just a
	// `presetFile` pointer at a saved screen setup -- and then it is the
	// only file whose mtime moves when you edit the setup in Arena, so it
	// has to be watched as well or the reload never fires.
	std::string                     lastGeometryPath;
	std::filesystem::file_time_type lastGeometryMTime{};
	std::vector< SliceInfo >        allSlicesFromFile;

	// -- Sequence JSON cache --
	std::string                     lastResolvedSequencePath;
	std::filesystem::file_time_type lastSequenceMTime{};
	bool                            lastSequenceReadable = false;
	bool                            sequenceCheckedOnce  = false;
	std::vector< ChaserSequence >   cachedSequences;
	// Slice names hidden in the Sequence Editor -- dropped entirely, see
	// ../Chaser/src/ChaserPlugin.h.
	std::vector< std::string >     hiddenSliceNames;
	// Two dropdowns over one flat sequence list -- same split as Chaser, see
	// Chaser/CLAUDE.md. The index vectors map a dropdown position back to a
	// slot in cachedSequences.
	std::vector< size_t >           userSequenceIndices;
	std::vector< std::string >      lastPatternDropdownNames;
	std::string                     lastSelectedPatternName;
	std::vector< size_t >           patternSequenceIndices;
	std::vector< std::string >      lastDropdownNames;
	std::string                     lastSelectedSequenceName;
};
