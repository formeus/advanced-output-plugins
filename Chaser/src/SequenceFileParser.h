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

// A named subset of the wall, authored in the editor (top-level "views").
// slices = the slice names VISIBLE in that view. The implicit "All" view
// (every slice minus hiddenSlices) is never written to the file; a plugin
// offers it itself as entry 0 of its View dropdown.
struct ChaserView
{
	std::string                name;
	std::vector< std::string > slices;
};

// A named fade curve, authored in the editor (top-level "envelopes").
// samples[k] = opacity at time k/(n-1) through the fading step, each clamped
// to 0..1. The editor writes 256 of them, but any count >= 2 is accepted --
// SampleEnvelope interpolates linearly between whatever is there, so the
// plugins never depend on the editor's resolution.
struct ChaserEnvelope
{
	std::string          name;
	std::vector< float > samples;
};

// Opacity of `envelope` at t (0..1 through the fading step), linearly
// interpolated. t is clamped to 0..1 (NaN reads as 0). Never fails: an
// envelope with no samples reads 0, one sample reads that sample -- the
// parser never produces either, but a gate computation must not be able to
// index out of bounds whatever it is handed.
float SampleEnvelope( const ChaserEnvelope& envelope, float t );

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
//
// outViews / outEnvelopes (optional -- pass nullptr when a plugin has no use
// for them) receive the top-level "views" and "envelopes" arrays, both absent
// in files written before they existed (absent = empty, not an error). Unlike
// the rest of the file, a malformed ENTRY in either is skipped rather than
// failing the whole parse: an entry without a string name, a view without a
// "slices" array, an envelope with fewer than 2 samples or a non-numeric
// sample, or an entry repeating an earlier entry's name (the plugins pin
// their dropdowns by name, so a duplicate could never be selected anyway).
// Non-string slice names inside a view are dropped individually. Only broken
// JSON syntax still fails the whole file, as before -- that is what a
// half-written file looks like.
bool ParseSequenceFile( const std::string& path,
                         std::vector< ChaserSequence >& outSequences,
                         std::vector< std::string >& outHiddenSlices,
                         std::vector< ChaserView >* outViews         = nullptr,
                         std::vector< ChaserEnvelope >* outEnvelopes = nullptr );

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
