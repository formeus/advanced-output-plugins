#pragma once
#include <FFGLSDK.h>
#include <chrono>
#include <deque>
#include <filesystem>
#include <random>
#include <string>
#include <utility>
#include <vector>
#include "ScreenSetupParser.h"
#include "SequenceFileParser.h"

// Sibling of Chaser (see ../Chaser/CLAUDE.md for the shared "read Advanced
// Output XML from disk, one instance covers the whole wall" architecture).
// Random has no Sequence/Pattern concept at all: it periodically reshuffles
// a random subset of the slice list and chases those. Same flat,
// group-free panel as its siblings; Blend Mode and Opacity come from
// Resolume itself.
//
// Uses a real (non-deterministic) RNG rather than a seeded hash: with one
// instance per wall there's no cross-instance determinism to preserve, and
// genuine randomness is what this plugin is for.
class RandomPlugin : public CFFGLPlugin
{
public:
	RandomPlugin();
	~RandomPlugin();

	FFResult InitGL( const FFGLViewportStruct* vp ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;
	FFResult DeInitGL() override;

	FFResult SetFloatParameter( unsigned int dwIndex, float value ) override;
	float GetFloatParameter( unsigned int index ) override;

private:
	void ReloadScreensetupIfChanged();
	// Random has no sequences of its own, but it still reads the sequence
	// JSON for its "hiddenSlices" list so a slice hidden in the editor is
	// hidden for every plugin, not just the sequence-driven ones.
	void ReloadHiddenSlicesIfChanged();
	static std::string ResolveScreensetupPath();
	// Not static any more: which sequence file this instance reads depends
	// on the Project dropdown.
	std::string ResolveSequenceFilePath() const;
	// Keeps the Project dropdown in step with the files the editor writes.
	void        UpdateProjectDropdownIfChanged();
	void PushSelectionHistory( std::vector< std::string > chosen, std::chrono::steady_clock::time_point when );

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

	int   scaling   = 1;// 0=Mask, 1=Fill, 2=Stretch (Fill/Stretch behave as Mask for now)
	int   maxSlices = 4;// 1..7, further capped at runtime to min(maxSlices, 7, totalSlots/2)
	float speed     = 0.5f;// normalized -> reshuffle interval (inverted: higher = faster)
	int   echoes    = 0;
	float sustain   = 0.2f;
	float release   = 0.8f;

	// -- Reshuffle state (internal, instance-local) --
	std::mt19937                          rng{ std::random_device{}() };
	std::chrono::steady_clock::time_point lastShuffleTime{ std::chrono::steady_clock::now() };
	std::deque< std::pair< std::vector< std::string >, std::chrono::steady_clock::time_point > > selectionHistory;// most-recent-first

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

	// -- Hidden-slice list, read from the same JSON the editor writes --
	std::string                     lastResolvedSequencePath;
	std::filesystem::file_time_type lastSequenceMTime{};
	bool                            lastSequenceReadable = false;
	bool                            sequenceCheckedOnce  = false;
	std::vector< std::string >      hiddenSliceNames;
};
