#pragma once
#include <string>
#include <vector>

// Per-slice wipe/outline directions, read from an optional top-level
// "directions" key in the derived plugin file (ChaserSequences.json and every
// "ChaserSequences - <name>.json"):
//
//   "directions": [
//     { "slice": "Slice 1", "wiper": "auto|up|down|left|right|mirror-v|mirror-h",
//                           "outliner": "auto|cw|ccw|mirrored" }, ...
//   ]
//
// Deliberately NOT part of SequenceFileParser.{h,cpp}: that pair is copied
// byte-identically into every sibling plugin, and only Wiper reads this key so
// far. Keeping it in its own file means the shared copy stays identical and a
// diff between plugins still shows nothing. Outliner can copy this pair the
// day it learns per-slice directions; "outliner" is parsed here already so the
// format only has to be defined once.

enum class WiperDirection
{
	Auto,   // derived from the slice's shape (see WipeMath.h)
	Up,     // slice-local bottom -> top
	Down,   // slice-local top -> bottom
	Left,   // slice-local right -> left
	Right,  // slice-local left -> right
	MirrorV,// from the slice's centre outwards, vertically
	MirrorH,// from the slice's centre outwards, horizontally
};

enum class OutlinerDirection
{
	Auto,
	CW,
	CCW,
	Mirrored,
};

struct SliceDirection
{
	std::string       slice;
	WiperDirection    wiper    = WiperDirection::Auto;
	OutlinerDirection outliner = OutlinerDirection::Auto;
};

// Value spellings are matched case-insensitively, with '_' and ' ' treated as
// '-' ("Mirror V", "mirror_v" and "mirror-v" are the same). An unknown or
// non-string value reads as Auto -- a direction the plugin doesn't understand
// must degrade to the default, never knock the entry (or the file) out.
WiperDirection    ParseWiperDirectionName( const std::string& name );
OutlinerDirection ParseOutlinerDirectionName( const std::string& name );
const char*       WiperDirectionName( WiperDirection d );

// Parses `text` as the whole plugin JSON document and fills `out` with its
// "directions" entries, in file order. Rules (same spirit as the views and
// envelopes in SequenceFileParser):
//  * key absent, or not an array -> true, empty list (older files have none);
//  * an ENTRY that is not an object, or has no non-empty string "slice", is
//    skipped; a repeated slice name is skipped too (first one wins), since a
//    slice can only point one way;
//  * broken JSON syntax anywhere -> false, empty list (that is what a
//    half-written file looks like);
//  * strings are decoded fully, \uXXXX including surrogate pairs, to UTF-8 --
//    slice names are matched against the UTF-8 names in the ScreenSetup XML;
//  * nesting deeper than 256 levels is refused rather than recursed into.
// Never throws.
bool ParseDirectionsJson( const std::string& text, std::vector< SliceDirection >& out );

// Reads `path` and calls ParseDirectionsJson. false (empty list) when the file
// can't be read.
bool ParseDirectionsFile( const std::string& path, std::vector< SliceDirection >& out );
