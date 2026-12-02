#pragma once
#include <FFGLSDK.h>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "DirectionsParser.h"
#include "ScreenSetupParser.h"
#include "SequenceFileParser.h"
#include "StatusWriter.h"
#include "WipeMath.h"

// Planet 6 Wiper. Sibling of Chaser (see ../Chaser/CLAUDE.md for the shared
// "read Advanced Output XML from disk, one instance covers the whole wall"
// architecture): on each step of the chosen sequence a gradient band sweeps
// across that step's slices, each slice in its own slice-local direction
// (Tiler's inverse-bilinear solve gives the local coordinate, so a rotated
// slice wipes along its own axes).
//
// Auto mode follows the externally driven Step exactly like Chaser (no
// internal clock). Manual mode is trigger-driven: each Next starts one wipe of
// the next step, timed by an instance-local steady_clock, every wipe running
// independently of the others.
class WiperPlugin : public CFFGLPlugin
{
public:
	WiperPlugin();
	~WiperPlugin();

	FFResult InitGL( const FFGLViewportStruct* vp ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;
	FFResult DeInitGL() override;

	FFResult SetFloatParameter( unsigned int dwIndex, float value ) override;
	float GetFloatParameter( unsigned int index ) override;
	// Overridden purely to be failure-proof -- returning FF_FAIL from any
	// parameter setter makes the SDK delete the instance (Chaser/CLAUDE.md).
	FFResult SetTextParameter( unsigned int index, const char* value ) override;

private:
	// SetParamInfo + SetParamRange for a parameter that speaks real units.
	void AddRangedParam( unsigned int index, const char* name, float defaultValue, float lo, float hi );
	void ReloadScreensetupIfChanged();
	void ReloadSequenceFileIfChanged();
	void RebuildStepSets();
	void RebuildDirectionMap();
	void UpdateSequenceDropdownIfChanged();
	void UpdateEnvelopeDropdownIfChanged();
	void UpdateProjectDropdownIfChanged();
	// Auto shows Step/Overlap/Loops, Manual shows Next/Speed -- the reference
	// panel's own swap.
	void UpdateModeParamVisibility();
	const ChaserEnvelope* SelectedEnvelope() const;
	static std::string ResolveScreensetupPath();
	std::string        ResolveSequenceFilePath() const;
	double             NowSeconds() const;

	ffglex::FFGLShader   shader;
	ffglex::FFGLScreenQuad quad;
	GLuint               sliceDataTexture = 0;

	// -- Parameter state, in panel order --
	int         projectIndex = 0;
	std::string selectedProjectName;
	int         patternIndex  = 0;
	int         sequenceIndex = 0;
	float       step          = 0.0f;
	int         mode          = 0;// 0 = Auto, 1 = Manual
	float       speedSeconds  = 0.5f;
	float       length        = 0.5f;
	float       overlap       = 0.0f;
	float       loops         = 1.0f;// raw slider value; rounded where consumed
	int         envelopeIndex = 0;
	bool        flipDirection = false;
	bool        oddEven       = false;
	bool        swapDirections = false;
	bool        showOriginal  = false;

	// Manual-mode wipes in flight, and the instance-local clock they run on.
	wipe::ManualWipes                     manualWipes;
	std::chrono::steady_clock::time_point clockOrigin{ std::chrono::steady_clock::now() };

	bool loggedRenderDiagnostics = false;
	bool loggedProcessEntry      = false;
	int  instanceId              = 0;

	// -- ScreenSetup XML cache (same technique as Chaser) --
	std::string                     lastResolvedXmlPath;
	std::filesystem::file_time_type lastXmlMTime{};
	bool                            lastXmlReadable = false;
	bool                            xmlCheckedOnce  = false;
	std::string                     lastGeometryPath;
	std::filesystem::file_time_type lastGeometryMTime{};
	std::vector< SliceInfo >        allSlicesFromFile;

	// -- Sequence JSON cache --
	std::string                     lastResolvedSequencePath;
	std::filesystem::file_time_type lastSequenceMTime{};
	bool                            lastSequenceReadable = false;
	bool                            sequenceCheckedOnce  = false;
	std::vector< ChaserSequence >   cachedSequences;
	std::vector< std::string >      hiddenSliceNames;
	std::vector< std::vector< std::unordered_set< std::string > > > cachedStepSets;
	std::vector< ChaserEnvelope >   cachedEnvelopes;
	// Per-slice directions from the same file ("directions"), by slice name.
	std::vector< SliceDirection >                        cachedDirections;
	std::unordered_map< std::string, WiperDirection >    directionBySlice;
	size_t                          lastTruncatedFrom = 0;

	std::vector< std::string > lastDropdownNames;
	std::string                lastSelectedSequenceName;
	std::vector< size_t >      userSequenceIndices;
	std::vector< std::string > lastPatternDropdownNames;
	std::string                lastSelectedPatternName;
	std::vector< size_t >      patternSequenceIndices;
	std::vector< std::string > lastEnvelopeDropdownNames;
	std::string                lastSelectedEnvelopeName;

	std::vector< std::string > lastProjectNames;
	long long                  lastProjectDirStamp   = 0;
	bool                       projectDirCheckedOnce = false;

	// The Sequence Editor's monitor file (ChaserStatus/), rewritten at most
	// once a second from ProcessOpenGL and removed with the instance.
	StatusWriter status;

	// Resolume calls the parameter setters on its own threads ("Input
	// Controller" for a dropdown click, MIDI, OSC) while ProcessOpenGL runs on
	// the render thread. The Project setter reloads the sequence file and so
	// rebuilds the same containers ProcessOpenGL is walking; unguarded, the two
	// freed the same vector at once and took Arena down (Delayer crash,
	// 2026-12-02). Every setter and ProcessOpenGL hold this. Recursive because
	// UpdateProjectDropdownIfChanged calls SetFloatParameter from inside
	// ProcessOpenGL.
	std::recursive_mutex stateMutex;
};
