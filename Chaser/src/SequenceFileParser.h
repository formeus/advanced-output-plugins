#pragma once
#include <string>
#include <vector>

// One named sequence as authored in Chaser/SequenceEditor (the companion
// web app) and saved to ChaserSequences.json. steps[i] is the list of
// active slice names (matching SliceInfo::sliceName) for step i.
struct ChaserSequence
{
	std::string                            name;
	std::vector< std::vector< std::string > > steps;

	// true for the built-in patterns (L-R, PINGPONG, ODD-EVEN, ...) that the
	// editor regenerates from the visible slices on every save. They live in
	// the same file and play identically -- the flag exists purely so the
	// plugin can offer them in their own fixed dropdown instead of burying
	// the handful of sequences the user actually authored among them.
	bool generated = false;
};

// Parses the small, fixed-shape JSON sequence file written by
// Chaser/SequenceEditor/server.py:
//   { "sequences": [ { "name": "...", "steps": [ ["A","B"], ["C"] ] } ] }
// Deliberately a small hand-rolled parser rather than a vendored JSON
// library, since the shape is narrow and fixed (see Chaser/CLAUDE.md) --
// exception-free by construction (no std::stoi/stoul, every cursor access
// bounds-checked), never crashes on malformed/truncated input: any parse
// failure clears outSequences and returns false. Unknown object keys are
// skipped rather than rejected, so the file stays forward-compatible with
// fields the editor app might add later.
// outHiddenSlices receives the document's top-level "hiddenSlices" array:
// slice names the user has switched off in the Sequence Editor's slice
// list. Plugins drop those slices entirely -- they are never lit, and they
// take no part in the point-in-quad hit test either, so a slice hidden on
// top of an overlapping one lets the one underneath be found instead.
bool ParseSequenceFile( const std::string& path,
                         std::vector< ChaserSequence >& outSequences,
                         std::vector< std::string >& outHiddenSlices );

// -- Projects ---------------------------------------------------------------
//
// The editor keeps several named projects (one per wall). Alongside
// ChaserSequences.json -- which always holds whichever project the editor
// currently has open -- it writes one "ChaserSequences - <name>.json" per
// project, in exactly the same shape. A plugin instance can therefore be
// pointed at a project other than the open one just by reading a different
// file: the parser above is untouched, and the plugin stays a dumb player of
// one flat sequence list.
//
// This lives here, in the file all four plugins already copy verbatim, so the
// per-plugin change stays down to one dropdown.

// ~/Documents/Resolume Arena/Preferences
std::string SequenceDirPath();

// Project names found on disk, sorted, without the prefix or the extension.
// Empty when the editor has never saved. Never throws: any filesystem error
// yields an empty list.
std::vector< std::string > ListSequenceProjects();

// The file to read. An empty projectName means ChaserSequences.json, i.e.
// "whatever project the editor has open" -- which is the default, and what
// every plugin did before projects were selectable.
std::string SequenceFilePathForProject( const std::string& projectName );

// Cheap change detector for the project list: the directory's own
// modification time, which moves when a project file is added or removed.
// Returns 0 when the directory can't be read. Used to avoid re-listing the
// directory on every frame.
long long SequenceDirStamp();
