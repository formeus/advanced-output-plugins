// Chaser Sequence Editor -- vanilla JS, no build step/npm.
//
// Two files, and the split is the whole design:
//
//   ChaserProjects.json   this editor's own file. Several named projects,
//                         each with its own snapshot of the slice layout,
//                         its own hand-built sequences and its own
//                         hidden-slice list. The plugins never read it.
//
//   ChaserSequences.json  the plugins' file, in exactly the shape it has
//                         always had. Written from whichever project is
//                         active, with the generated pattern sequences
//                         merged in.
//
// Nothing in the FFGL plugins changed for any of this: their JSON parser
// already skips object keys it doesn't recognise, so the "generated" tag
// rides along invisibly.

const state = {
	// [{ name, source, slices, capturedAt, capturedMtime, sequences, hiddenSlices }]
	//   source        "" = Resolume's live Advanced Output; otherwise the
	//                 file name of a saved screen setup preset. Binding a
	//                 project to a saved setup is what lets you edit it
	//                 without loading it in Arena first.
	//   slices        snapshot of this project's layout, pulled from `source`
	//   sequences     ONLY the hand-built ones -- see PRESETS
	//   hiddenSlices  slice names switched off in the sidebar. Persisted to
	//                 the plugins' file, which drop them entirely: never
	//                 lit, and excluded from the hit test so an overlapping
	//                 slice underneath can be reached instead.
	projects: [],
	activeIndex: 0,
	// [{ id, name, path, mtime }] -- live output first, then saved presets
	sources: [],
	currentSequenceIndex: 0,
	currentStep: 0,
	playing: false,
	playTimer: null,
	// 'sequences' | 'pixelmap'. Both draw on the same canvas and read the same
	// project; only render(), the sidebar and the step bar differ. Keeping one
	// window means one copy of the layout and one state file -- the reference
	// product's Export is likewise just another entry in its own left menu.
	mode: 'sequences',
	// Slice names selected in pixelmap mode. Empty means "editing the values
	// every slice falls back to", not "nothing to edit".
	selection: [],
	lasso: null,
	// mtime of Resolume's AdvancedOutput.xml as of this project's last
	// capture, vs. what's on disk now -- the difference is what lights the
	// dot on the Refresh button.
	capturedMtime: 0,
	liveMtime: 0,
};

const canvas = document.getElementById( 'stageCanvas' );
const ctx = canvas.getContext( '2d' );
let transform = { scale: 1, offsetX: 0, offsetY: 0 };

// ---------------------------------------------------------------------------
// Accessors
// ---------------------------------------------------------------------------

function project()
{
	return state.projects[ state.activeIndex ] || null;
}

function projectSlices()
{
	const p = project();
	return p ? p.slices : [];
}

function projectSequences()
{
	const p = project();
	return p ? p.sequences : [];
}

function currentSequence()
{
	return projectSequences()[ state.currentSequenceIndex ] || null;
}

// The optional `forProject` on these is what lets the generated patterns be
// rebuilt for EVERY project on save, not just the one that happens to be open
// -- each project gets its own ChaserSequences file for the plugins' Project
// dropdown. Omitted, they mean the active project exactly as before.
function isHiddenName( name, forProject )
{
	const p = forProject || project();
	return !!p && p.hiddenSlices.indexOf( name ) >= 0;
}

function isHidden( s, forProject )
{
	return isHiddenName( s.sliceName, forProject );
}

function ensureStepArray( seq, stepIndex )
{
	while( seq.steps.length <= stepIndex )
		seq.steps.push( [] );
}

// ---------------------------------------------------------------------------
// Generated pattern sequences
//
// The reference product's PINGPONG / ODD-EVEN / CENTER OUT / RND buttons are
// not plugin features -- they are just *sequence names*. Here they are
// maintained automatically: recomputed from the visible slices on every save,
// written into the plugins' file, and deliberately NOT listed in this editor.
// You pick them in Resolume's own Sequence dropdown; this window is only for
// the ones you build yourself.
//
// Deliberately ordering-based, never grid-based. Sorting slices by centre X,
// centre Y, distance-from-centre or at random covers every pattern below, and
// avoids auto-clustering an irregular wall of differently sized panels into
// rows/columns -- the one part that would be fragile here. Row/column sweeps
// are the only thing that would need a grid, and they're out of scope.
// ---------------------------------------------------------------------------

function sliceCentre( s )
{
	// Use the real (possibly rotated) polygon centroid, not the bounding-box
	// middle -- these quads can be genuinely rotated.
	return polygonCentroid( s.vertices );
}

function visibleSlices( forProject )
{
	// Hidden slices must never end up in a generated sequence -- excluding
	// them is the entire point of hiding.
	const slices = forProject ? forProject.slices : projectSlices();
	return slices.filter( s => !isHidden( s, forProject ) );
}

function wallCentre( slices )
{
	// Mean of the slice centres rather than the bounding-box middle, so one
	// far-flung slice can't drag the perceived "middle" of the wall away
	// from where the mass of the panels actually is.
	let cx = 0, cy = 0;
	for( const s of slices )
	{
		const [ x, y ] = sliceCentre( s );
		cx += x;
		cy += y;
	}
	return [ cx / slices.length, cy / slices.length ];
}

function typicalSliceSize( slices )
{
	const sizes = slices.map( s => Math.min( s.maxX - s.minX, s.maxY - s.minY ) );
	sizes.sort( ( a, b ) => a - b );
	return sizes[ Math.floor( sizes.length / 2 ) ] || 1;
}

// RND is regenerated on every save, so it must not actually be random or it
// would reshuffle under your feet mid-show every time you touch anything.
// Seeding from the slice names makes it arbitrary but *stable*: same wall ->
// same shuffle, and it only changes when the slice set itself does.
function hashString( str )
{
	let h = 2166136261;
	for( let i = 0; i < str.length; ++i )
	{
		h ^= str.charCodeAt( i );
		h = Math.imul( h, 16777619 );
	}
	return h >>> 0;
}

function seededRandom( seed )
{
	let a = seed >>> 0;
	return function()
	{
		a = ( a + 0x6D2B79F5 ) >>> 0;
		let t = Math.imul( a ^ ( a >>> 15 ), 1 | a );
		t = ( t + Math.imul( t ^ ( t >>> 7 ), 61 | t ) ) ^ t;
		return ( ( t ^ ( t >>> 14 ) ) >>> 0 ) / 4294967296;
	};
}

// Builds steps from an ordering of the visible slices.
//   orderKey 'x' | 'y' | 'centre' | 'random'
//   reverse  flips the direction
//   block    how many slices light per step (default 1)
//   modulo   0 = one step per block; N = exactly N steps, with the slice at
//            ordered index i landing in step i % N -- this is what makes
//            odd/even and other "repeat every N" patterns
//   mirror   also lights each slice's counterpart mirrored across the wall
//            centre, for symmetric looks
function buildSteps( { orderKey = 'x', reverse = false, block = 1, modulo = 0, mirror = false } = {}, forProject )
{
	const slices = visibleSlices( forProject );
	if( slices.length === 0 )
		return [ [] ];

	const [ wx, wy ] = wallCentre( slices );
	const rng = seededRandom( hashString( slices.map( s => s.sliceName ).join( ' ' ) ) );

	const keyed = slices.map( s => {
		const [ cx, cy ] = sliceCentre( s );
		let key;
		if( orderKey === 'y' )
			key = cy;
		else if( orderKey === 'centre' )
			key = Math.hypot( cx - wx, cy - wy );
		else if( orderKey === 'random' )
			key = rng();
		else
			key = cx;
		return { s, cx, cy, key };
	} );

	keyed.sort( ( a, b ) => a.key - b.key );
	if( reverse )
		keyed.reverse();

	const blockSize = Math.max( 1, block );
	let steps;

	if( modulo > 0 )
	{
		steps = Array.from( { length: modulo }, () => [] );
		keyed.forEach( ( entry, i ) => {
			steps[ Math.floor( i / blockSize ) % modulo ].push( entry.s.sliceName );
		} );
	}
	else
	{
		steps = [];
		for( let i = 0; i < keyed.length; i += blockSize )
			steps.push( keyed.slice( i, i + blockSize ).map( e => e.s.sliceName ) );
	}

	if( mirror )
	{
		const tolerance = typicalSliceSize( slices ) * 0.5;
		for( const step of steps )
		{
			const extra = [];
			for( const name of step )
			{
				const entry = keyed.find( e => e.s.sliceName === name );
				if( !entry )
					continue;
				const mx = 2 * wx - entry.cx;
				const my = 2 * wy - entry.cy;
				// Nearest slice to the mirrored point, but only if it is
				// genuinely close -- better to add nothing than the wrong slice.
				let best = null, bestDist = Infinity;
				for( const cand of keyed )
				{
					const d = Math.hypot( cand.cx - mx, cand.cy - my );
					if( d < bestDist )
					{
						bestDist = d;
						best = cand;
					}
				}
				if( best && bestDist <= tolerance && !step.includes( best.s.sliceName ) )
					extra.push( best.s.sliceName );
			}
			for( const name of extra )
				if( !step.includes( name ) )
					step.push( name );
		}
	}

	return steps.length > 0 ? steps : [ [] ];
}

// Repeats the leading filled steps across `totalSteps`.
//   pingPong false -> 1-2-3-4-1-2-3-4...
//   pingPong true  -> 1-2-3-4-5-4-3-2-1-2-3-4-5-4-3-2  (the reference
//                     product's documented example for 5 filled / 16 total)
function repeatSteps( sourceSteps, totalSteps, pingPong )
{
	const n = sourceSteps.length;
	if( n === 0 )
		return Array.from( { length: totalSteps }, () => [] );

	const out = [];
	for( let i = 0; i < totalSteps; ++i )
	{
		let src;
		if( !pingPong || n <= 1 )
		{
			src = i % n;// n <= 1 has no ping-pong period; plain repeat avoids /0
		}
		else
		{
			const period = 2 * n - 2;
			const p = i % period;
			src = p < n ? p : period - p;
		}
		out.push( sourceSteps[ src ].slice() );
	}
	return out;
}

const PRESETS = [
	{ name: 'L-R', build: ( p ) => buildSteps( { orderKey: 'x' }, p ) },
	{ name: 'R-L', build: ( p ) => buildSteps( { orderKey: 'x', reverse: true }, p ) },
	{ name: 'T-B', build: ( p ) => buildSteps( { orderKey: 'y' }, p ) },
	{ name: 'B-T', build: ( p ) => buildSteps( { orderKey: 'y', reverse: true }, p ) },
	{
		name: 'PINGPONG',
		build: ( p ) => {
			const base = buildSteps( { orderKey: 'x' }, p );
			// One full there-and-back cycle, with no duplicated step at the
			// seam, so it loops cleanly when Step wraps around.
			return repeatSteps( base, Math.max( 1, 2 * base.length - 2 ), true );
		},
	},
	{ name: 'ODD-EVEN', build: ( p ) => buildSteps( { orderKey: 'x', modulo: 2 }, p ) },
	{ name: 'CENTER OUT', build: ( p ) => buildSteps( { orderKey: 'centre' }, p ) },
	{ name: 'RND', build: ( p ) => buildSteps( { orderKey: 'random' }, p ) },
];

const PRESET_NAMES = new Set( PRESETS.map( p => p.name ) );

// The generated block is written FIRST and always has the same length, so its
// indices never move. A Chaser instance in Resolume pointing at "PINGPONG"
// keeps pointing at it no matter how many sequences you add or delete here.
//
// `forProject` defaults to the active project. It is a parameter because every
// project's payload is now written to its own file as well -- see
// allProjectPayloads().
function pluginPayload( forProject )
{
	const p = forProject || project();
	if( !p )
		return { sequences: [], hiddenSlices: [] };

	const generated = PRESETS.map( preset => ( {
		name: preset.name,
		steps: preset.build( p ),
		generated: true,
	} ) );

	const authored = p.sequences.map( s => ( { name: s.name, steps: s.steps } ) );

	return {
		sequences: generated.concat( authored ),
		hiddenSlices: p.hiddenSlices.slice(),
	};
}

// Every EXPOSED project's payload, for the per-project ChaserSequences files
// the plugins' Project dropdown reads. ChaserSequences.json still holds the
// active project, so existing plugin instances are unaffected.
//
// Filtered rather than "all projects" because Resolume renders an option
// parameter as a row of segments while they fit, and a dozen projects turns
// that row into unreadable slivers. Which projects are worth offering to the
// plugins is a decision only the person running the show can make, so it is
// made here -- an archive of finished walls shouldn't clutter the panel.
function allProjectPayloads()
{
	return state.projects
		.filter( p => isExposed( p ) )
		.map( p => ( { name: p.name, plugin: pluginPayload( p ) } ) );
}

// Projects saved before this existed have no flag and stay exposed, which is
// exactly what they did before -- opting out is the new capability, so the
// default must be the old behaviour.
function isExposed( p )
{
	return !p || p.exposeToPlugins !== false;
}


// ---------------------------------------------------------------------------
// Position anchors
//
// A hand-built sequence is authored by clicking shapes on a picture of the
// wall: what you are drawing is a *movement across that wall*, and the slice
// names are an implementation detail you never think about. So every step
// also records WHERE on the wall each of its slices was when you clicked it,
// and those anchors are what a layout change re-resolves against.
//
// Without this, moving slices in Arena left hand-built sequences chasing the
// same names to their new places -- the generated patterns recomputed and the
// user's own sequences visibly did not, which is exactly the complaint.
//
// Anchors are normalised to the wall's bounding box, not stored in raw
// composition pixels: that way nudging one slice remaps only around that
// slice, while moving or rescaling the whole wall as a unit changes nothing
// at all.
// ---------------------------------------------------------------------------

function layoutBounds( slices )
{
	if( slices.length === 0 )
		return { minX: 0, minY: 0, w: 1, h: 1 };
	const minX = Math.min( ...slices.map( s => s.minX ) );
	const minY = Math.min( ...slices.map( s => s.minY ) );
	const maxX = Math.max( ...slices.map( s => s.maxX ) );
	const maxY = Math.max( ...slices.map( s => s.maxY ) );
	return { minX, minY, w: Math.max( 1e-6, maxX - minX ), h: Math.max( 1e-6, maxY - minY ) };
}

function normalisedCentre( s, bounds )
{
	const [ cx, cy ] = sliceCentre( s );
	return [ ( cx - bounds.minX ) / bounds.w, ( cy - bounds.minY ) / bounds.h ];
}

// Re-derives a sequence's anchors from the layout as it is right now. Called
// after every edit to its steps, so the anchors always describe the wall the
// user was actually looking at when they authored it.
function captureAnchors( seq )
{
	const slices = projectSlices();
	const bounds = layoutBounds( slices );
	const byName = new Map( slices.map( s => [ s.sliceName, s ] ) );

	seq.anchors = seq.steps.map( step =>
		step.map( name => {
			const s = byName.get( name );
			return s ? normalisedCentre( s, bounds ) : null;
		} )
	);
}

// Greedy nearest-match, and unique *within a step*: two anchors in the same
// step must never collapse onto one slice, or a 3-slice step would silently
// become a 1-slice step.
function resolveStepFromAnchors( anchors, slices, bounds )
{
	const used = new Set();
	const out = [];

	// Closest pairs first, so an anchor sitting almost exactly on a slice
	// wins it before a vaguer one can take it.
	const pairs = [];
	anchors.forEach( ( anchor, ai ) => {
		if( !anchor )
			return;
		slices.forEach( ( s, si ) => {
			const [ nx, ny ] = normalisedCentre( s, bounds );
			pairs.push( { ai, si, d: Math.hypot( nx - anchor[ 0 ], ny - anchor[ 1 ] ) } );
		} );
	} );
	pairs.sort( ( a, b ) => a.d - b.d );

	const takenAnchors = new Set();
	for( const pair of pairs )
	{
		if( takenAnchors.has( pair.ai ) || used.has( pair.si ) )
			continue;
		takenAnchors.add( pair.ai );
		used.add( pair.si );
		out.push( { ai: pair.ai, name: slices[ pair.si ].sliceName } );
	}

	// Keep the click order the user built, not the distance order.
	out.sort( ( a, b ) => a.ai - b.ai );
	return out.map( e => e.name );
}

// True when a slice that exists in both layouts sits somewhere meaningfully
// different. Pure renames/additions/removals alone don't count -- only actual
// movement, since that is the only thing anchors can fix.
function layoutPositionsMoved( oldSlices, newSlices )
{
	const oldBounds = layoutBounds( oldSlices );
	const newBounds = layoutBounds( newSlices );
	const newByName = new Map( newSlices.map( s => [ s.sliceName, s ] ) );

	for( const o of oldSlices )
	{
		const n = newByName.get( o.sliceName );
		if( !n )
			continue;
		const [ ox, oy ] = normalisedCentre( o, oldBounds );
		const [ nx, ny ] = normalisedCentre( n, newBounds );
		if( Math.hypot( nx - ox, ny - oy ) > 0.005 )
			return true;
	}
	return false;
}

// Rewrites every hand-built sequence so it keeps the same movement across the
// wall. Returns how many actually changed, for an honest summary -- claiming
// "remapped 4 sequences" when nothing moved would be noise.
function remapSequencesToLayout()
{
	const p = project();
	if( !p )
		return 0;

	const slices = projectSlices();
	if( slices.length === 0 )
		return 0;
	const bounds = layoutBounds( slices );

	let changed = 0;
	for( const seq of p.sequences )
	{
		// Authored before positions were recorded: there is no picture of the
		// old wall to resolve against, so the honest thing is to adopt the
		// wall as it is now. That leaves the steps alone but makes every
		// FUTURE move remap this sequence like all the others.
		if( !Array.isArray( seq.anchors ) )
		{
			captureAnchors( seq );
			continue;
		}

		const before = JSON.stringify( seq.steps );
		seq.steps = seq.steps.map( ( step, i ) => {
			const anchors = seq.anchors[ i ];
			if( !Array.isArray( anchors ) || anchors.length === 0 )
				return step.slice();
			return resolveStepFromAnchors( anchors, slices, bounds );
		} );
		if( JSON.stringify( seq.steps ) !== before )
			++changed;

		// Re-anchor against the layout we just resolved into, so the next
		// move remaps from here rather than from a stale picture.
		captureAnchors( seq );
	}
	return changed;
}

// ---------------------------------------------------------------------------
// Load / save
// ---------------------------------------------------------------------------

function newProject( name, slices )
{
	return {
		name,
		source: '',
		slices: slices || [],
		// The composition's own size, needed as the canvas size for the Input
		// pixelmap. /api/slices has always returned it; it simply used to be
		// thrown away here.
		compWidth: 0,
		compHeight: 0,
		capturedAt: new Date().toISOString(),
		capturedMtime: 0,
		sequences: [],
		hiddenSlices: [],
		// Offered in the plugins' Project dropdown. New projects are exposed;
		// you untick the ones you don't want cluttering the panel.
		exposeToPlugins: true,
		pixelmap: newPixelmapState(),
	};
}

async function fetchSourceSlices( sourceId )
{
	const res = await fetch( '/api/slices?source=' + encodeURIComponent( sourceId || '' ) );
	const data = await res.json();
	return {
		slices: data.slices || [],
		mtime: data.mtime || 0,
		path: data.path || '',
		compWidth: data.compWidth || 0,
		compHeight: data.compHeight || 0,
	};
}

async function fetchSources()
{
	try
	{
		const res = await fetch( '/api/screensetups' );
		const data = await res.json();
		state.sources = Array.isArray( data.sources ) ? data.sources : [];
	}
	catch ( e )
	{
		state.sources = [ { id: '', name: 'Resolume (live)' } ];
	}
}

function sourceName( id )
{
	const hit = state.sources.find( s => s.id === ( id || '' ) );
	if( hit )
		return hit.name;
	// A preset the project points at that has since been deleted or renamed.
	return id ? `${ id.replace( /\.xml$/i, '' ) } (missing)` : 'Resolume (live)';
}

async function loadState()
{
	const res = await fetch( '/api/state' );
	const data = await res.json();
	state.liveMtime = data.screensetupMtime || 0;
	state.sources = Array.isArray( data.sources ) ? data.sources : [ { id: '', name: 'Resolume (live)' } ];

	if( data.projects && Array.isArray( data.projects.projects ) && data.projects.projects.length > 0 )
	{
		state.projects = data.projects.projects.map( p => ( {
			name: String( p.name || 'Project' ),
			source: typeof p.source === 'string' ? p.source : '',
			slices: Array.isArray( p.slices ) ? p.slices : [],
			compWidth: typeof p.compWidth === 'number' ? p.compWidth : 0,
			compHeight: typeof p.compHeight === 'number' ? p.compHeight : 0,
			capturedAt: p.capturedAt || '',
			capturedMtime: typeof p.capturedMtime === 'number' ? p.capturedMtime : 0,
			sequences: Array.isArray( p.sequences ) ? p.sequences : [],
			hiddenSlices: Array.isArray( p.hiddenSlices ) ? p.hiddenSlices : [],
			// Absent on projects saved before this existed -> exposed, i.e.
			// unchanged behaviour.
			exposeToPlugins: p.exposeToPlugins !== false,
			// Projects saved before pixelmaps existed have no settings; a null
			// here is picked up lazily by pixelmapState() rather than needing a
			// migration pass.
			pixelmap: p.pixelmap && typeof p.pixelmap === 'object' ? p.pixelmap : newPixelmapState(),
		} ) );
		const wanted = state.projects.findIndex( p => p.name === data.projects.activeProject );
		state.activeIndex = wanted >= 0 ? wanted : 0;
		return;
	}

	// First run: migrate whatever is already in ChaserSequences.json into a
	// first project, so no existing work is left stranded. The generated
	// pattern names are dropped -- they come back automatically -- but every
	// hand-built sequence is carried over untouched.
	const legacy = data.legacy || {};
	const legacySequences = Array.isArray( legacy.sequences ) ? legacy.sequences : [];
	const authored = legacySequences
		.filter( s => !s.generated && !PRESET_NAMES.has( s.name ) )
		.map( s => ( { name: String( s.name ), steps: Array.isArray( s.steps ) ? s.steps : [ [] ] } ) );

	const live = await fetchSourceSlices( '' );
	const p = newProject( 'Default', live.slices );
	p.capturedMtime = live.mtime;
	p.compWidth = live.compWidth;
	p.compHeight = live.compHeight;
	p.sequences = authored;
	p.hiddenSlices = Array.isArray( legacy.hiddenSlices ) ? legacy.hiddenSlices : [];
	state.projects = [ p ];
	state.activeIndex = 0;
	state.liveMtime = live.mtime;
}

let saveTimer = null;
function scheduleSave()
{
	clearTimeout( saveTimer );
	saveTimer = setTimeout( saveState, 300 );
}

// Set only once loadState() has completed. Everything that writes to disk is
// gated on it -- see saveState().
let stateLoaded = false;

async function saveState()
{
	clearTimeout( saveTimer );

	// NEVER write a state that was never loaded. This destroyed the user's real
	// work once: a script failed to load, loadState() threw partway through and
	// left state.projects empty, and the "+ New" button -- which begins with
	// `await saveState()` -- then wrote {projects: []} straight over
	// ChaserProjects.json AND the derived ChaserSequences.json. Three projects
	// and every hand-built sequence, gone in one click, with the window looking
	// merely empty rather than broken.
	//
	// Same class of bug as "Hide all" silently wiping the sequences (see
	// Chaser/CLAUDE.md): a failure has to stay a failure and must not turn
	// itself into a destructive save. state.projects is never legitimately
	// empty -- loadState() always produces at least one, and deleting the last
	// project is refused -- so zero means "not loaded", every time.
	if( !stateLoaded || state.projects.length === 0 )
	{
		console.warn( 'saveState() refused: editor state was never loaded — not overwriting the files on disk.' );
		return;
	}

	const p = project();
	await fetch( '/api/state', {
		method: 'POST',
		headers: { 'Content-Type': 'application/json' },
		body: JSON.stringify( {
			activeProject: p ? p.name : '',
			projects: state.projects,
			plugin: pluginPayload(),
			// One file per project as well, so a plugin instance can be
			// pointed at a project other than the one open here.
			projectPlugins: allProjectPayloads(),
		} ),
	} );
	flashSaved();
}

let savedFlashTimer = null;
function flashSaved()
{
	const el = document.getElementById( 'savedIndicator' );
	el.classList.add( 'show' );
	clearTimeout( savedFlashTimer );
	savedFlashTimer = setTimeout( () => el.classList.remove( 'show' ), 1200 );
}

// ---------------------------------------------------------------------------
// Canvas
// ---------------------------------------------------------------------------

function computeTransform()
{
	// Pixelmap mode fits the whole composition/screen rect, not the slice
	// bounding box -- cropping to the slices would hide the very margins a
	// test card is there to check.
	if( state.mode === 'pixelmap' )
	{
		transform = computePixelmapTransform();
		return;
	}

	const slices = projectSlices();
	if( slices.length === 0 )
	{
		transform = { scale: 1, offsetX: 0, offsetY: 0 };
		return;
	}
	// Fit to every slice, hidden ones included, so toggling visibility
	// never makes the whole stage jump around under the cursor.
	const minX = Math.min( ...slices.map( s => s.minX ) );
	const minY = Math.min( ...slices.map( s => s.minY ) );
	const maxX = Math.max( ...slices.map( s => s.maxX ) );
	const maxY = Math.max( ...slices.map( s => s.maxY ) );
	const w = Math.max( 1, maxX - minX );
	const h = Math.max( 1, maxY - minY );
	const pad = 24 * devicePixelRatio;
	const availW = canvas.width - pad * 2;
	const availH = canvas.height - pad * 2;
	const scale = Math.max( 0.001, Math.min( availW / w, availH / h ) );
	transform = {
		scale,
		offsetX: pad - minX * scale + ( availW - w * scale ) / 2,
		offsetY: pad - minY * scale + ( availH - h * scale ) / 2,
	};
}

function resizeCanvas()
{
	canvas.width = canvas.clientWidth * devicePixelRatio;
	canvas.height = canvas.clientHeight * devicePixelRatio;
	computeTransform();
	render();
}

// InputRect can be genuinely rotated on a real rig (confirmed on an actual
// Advanced Output setup: non-zero `orientation`, non-axis-aligned
// vertices), so slices are drawn and hit-tested as their real quad, not an
// axis-aligned box -- otherwise neighboring rotated slices visibly overlap
// on screen even though their real shapes don't.
// The quad to draw and hit-test against. Sequence mode is always InputRect;
// pixelmap mode follows the Input/Output switch, so clicking a slice in the
// Output view hits it where it actually is on the physical screen.
function sliceQuad( s )
{
	if( state.mode === 'pixelmap' )
		return pixelmapQuad( s );
	return Array.isArray( s.vertices ) && s.vertices.length >= 3 ? s.vertices : null;
}

function transformedVertices( s )
{
	const q = sliceQuad( s );
	if( !q )
		return null;
	return q.map( ( [ x, y ] ) => [
		x * transform.scale + transform.offsetX,
		y * transform.scale + transform.offsetY,
	] );
}

function polygonCentroid( pts )
{
	let cx = 0, cy = 0;
	for( const [ x, y ] of pts )
	{
		cx += x;
		cy += y;
	}
	return [ cx / pts.length, cy / pts.length ];
}

// True for a convex polygon regardless of vertex winding (CW or CCW) --
// mirrors chaser.frag's PointInQuad GLSL test, kept in sync deliberately
// so the preview and the real-time plugin agree on slice boundaries.
function pointInPolygon( px, py, pts )
{
	let hasPos = false, hasNeg = false;
	for( let i = 0; i < pts.length; ++i )
	{
		const [ x0, y0 ] = pts[ i ];
		const [ x1, y1 ] = pts[ ( i + 1 ) % pts.length ];
		const cross = ( x1 - x0 ) * ( py - y0 ) - ( y1 - y0 ) * ( px - x0 );
		if( cross > 0 ) hasPos = true;
		if( cross < 0 ) hasNeg = true;
	}
	return !( hasPos && hasNeg );
}

function render()
{
	if( state.mode === 'pixelmap' )
	{
		renderPixelmapPreview();
		return;
	}

	ctx.clearRect( 0, 0, canvas.width, canvas.height );

	const slices = projectSlices();
	if( slices.length === 0 )
	{
		ctx.fillStyle = '#7c8998';
		ctx.font = `${ 14 * devicePixelRatio }px sans-serif`;
		ctx.textAlign = 'center';
		ctx.textBaseline = 'middle';
		ctx.fillText( 'No slices in this project — hit "Refresh slices" to pull them from Resolume.', canvas.width / 2, canvas.height / 2 );
		return;
	}

	const seq = currentSequence();
	const activeNames = new Set( seq ? ( seq.steps[ state.currentStep ] || [] ) : [] );

	function tracePath( pts )
	{
		ctx.beginPath();
		ctx.moveTo( pts[ 0 ][ 0 ], pts[ 0 ][ 1 ] );
		for( let i = 1; i < pts.length; ++i )
			ctx.lineTo( pts[ i ][ 0 ], pts[ i ][ 1 ] );
		ctx.closePath();
	}

	function labelSlice( s, pts, color )
	{
		const [ cx, cy ] = polygonCentroid( pts );
		// Rough on-screen size estimate (bounding box of the transformed
		// points) just to decide whether the shape is too small to label.
		const xs = pts.map( p => p[ 0 ] );
		const ys = pts.map( p => p[ 1 ] );
		const w = Math.max( ...xs ) - Math.min( ...xs );
		const h = Math.max( ...ys ) - Math.min( ...ys );
		if( w <= 20 || h <= 14 )
			return;
		ctx.fillStyle = color;
		ctx.font = `${ Math.max( 10, Math.min( 16, Math.min( w, h ) / 6 ) ) }px sans-serif`;
		ctx.textAlign = 'center';
		ctx.textBaseline = 'middle';
		ctx.fillText( s.sliceName, cx, cy );
	}

	// Two passes, and hidden slices are drawn as a dashed OUTLINE with no
	// fill. Both details matter: a hidden slice is often a big one covering
	// the whole stage (that's usually why it's being hidden), so if it were
	// filled -- or drawn after the visible ones -- it would paint straight
	// over everything underneath and hiding it would reveal nothing.
	ctx.save();
	ctx.setLineDash( [ 6 * devicePixelRatio, 5 * devicePixelRatio ] );
	ctx.strokeStyle = '#39465a';
	ctx.lineWidth = 1.5 * devicePixelRatio;
	for( const s of slices )
	{
		if( !isHidden( s ) )
			continue;
		const pts = transformedVertices( s );
		if( !pts )
			continue;
		tracePath( pts );
		ctx.stroke();
		labelSlice( s, pts, '#3d4a5c' );
	}
	ctx.restore();

	for( const s of slices )
	{
		if( isHidden( s ) )
			continue;
		const pts = transformedVertices( s );
		if( !pts )
			continue;
		const isOn = activeNames.has( s.sliceName );

		tracePath( pts );
		ctx.fillStyle = isOn ? '#e08a2a' : '#26405e';
		ctx.fill();
		ctx.strokeStyle = '#0a0d11';
		ctx.lineWidth = 2 * devicePixelRatio;
		ctx.stroke();

		labelSlice( s, pts, isOn ? '#241300' : '#c8d4e0' );
	}
}

function hitTestSlice( mouseX, mouseY )
{
	const slices = projectSlices();
	for( let i = slices.length - 1; i >= 0; --i )
	{
		const s = slices[ i ];
		if( isHidden( s ) )
			continue;// hidden slices are unclickable, matching the plugins
		const pts = transformedVertices( s );
		if( pts && pointInPolygon( mouseX, mouseY, pts ) )
			return s;
	}
	return null;
}

function canvasPoint( ev )
{
	const rect = canvas.getBoundingClientRect();
	return [
		( ev.clientX - rect.left ) * devicePixelRatio,
		( ev.clientY - rect.top ) * devicePixelRatio,
	];
}

canvas.addEventListener( 'click', ( ev ) => {
	if( state.mode === 'pixelmap' )
		return;// pixelmap mode selects on mousedown/up, for the lasso

	const [ mouseX, mouseY ] = canvasPoint( ev );
	const hit = hitTestSlice( mouseX, mouseY );
	if( !hit )
		return;

	const seq = currentSequence();
	if( !seq )
		return;
	ensureStepArray( seq, state.currentStep );
	const stepSlices = seq.steps[ state.currentStep ];
	const idx = stepSlices.indexOf( hit.sliceName );
	if( idx >= 0 )
		stepSlices.splice( idx, 1 );
	else
		stepSlices.push( hit.sliceName );

	captureAnchors( seq );
	render();
	renderSequenceList();
	scheduleSave();
} );

// ---------------------------------------------------------------------------
// Pixelmap mode: selection, lasso, logo drag & drop, mode switching
// ---------------------------------------------------------------------------

function setSelection( names )
{
	state.selection = names.slice();
	render();
	renderInspector();
}

// A drag only becomes a lasso once it has actually moved -- otherwise every
// click would be a zero-size lasso that deselects everything.
const kLassoThresholdPx = 4;
let dragStart = null;

canvas.addEventListener( 'mousedown', ( ev ) => {
	if( state.mode !== 'pixelmap' || ev.button !== 0 )
		return;
	const [ x, y ] = canvasPoint( ev );
	dragStart = { x, y, additive: ev.shiftKey, base: state.selection.slice() };
} );

canvas.addEventListener( 'mousemove', ( ev ) => {
	if( !dragStart )
		return;
	const [ x, y ] = canvasPoint( ev );
	if( !state.lasso && Math.hypot( x - dragStart.x, y - dragStart.y ) < kLassoThresholdPx * devicePixelRatio )
		return;
	state.lasso = { x0: dragStart.x, y0: dragStart.y, x1: x, y1: y };
	render();
} );

window.addEventListener( 'mouseup', ( ev ) => {
	if( !dragStart )
		return;
	const start = dragStart;
	const lasso = state.lasso;
	dragStart = null;
	state.lasso = null;

	if( lasso )
	{
		// A slice counts as caught when its CENTRE is inside the box, not when
		// it merely overlaps -- brushing past the edge of a big slice should
		// not drag it into the selection.
		const minX = Math.min( lasso.x0, lasso.x1 );
		const maxX = Math.max( lasso.x0, lasso.x1 );
		const minY = Math.min( lasso.y0, lasso.y1 );
		const maxY = Math.max( lasso.y0, lasso.y1 );
		const caught = [];
		for( const s of projectSlices() )
		{
			if( isHidden( s ) )
				continue;
			const pts = transformedVertices( s );
			if( !pts )
				continue;
			const [ cx, cy ] = polygonCentroid( pts );
			if( cx >= minX && cx <= maxX && cy >= minY && cy <= maxY )
				caught.push( s.sliceName );
		}
		const names = start.additive
			? [ ...new Set( start.base.concat( caught ) ) ]
			: caught;
		setSelection( names );
		return;
	}

	// Plain click. Only counts when the mouse went down on the canvas too, so
	// a drag that ends over the sidebar doesn't clear the selection.
	if( ev.target !== canvas )
		return;
	const [ x, y ] = canvasPoint( ev );
	const hit = hitTestSlice( x, y );
	if( !hit )
	{
		setSelection( start.additive ? start.base : [] );
		return;
	}
	if( start.additive )
	{
		const names = start.base.slice();
		const idx = names.indexOf( hit.sliceName );
		if( idx >= 0 ) names.splice( idx, 1 );
		else names.push( hit.sliceName );
		setSelection( names );
	}
	else
	{
		setSelection( [ hit.sliceName ] );
	}
} );

// Drop a .png/.jpg anywhere on the canvas to give the selected slices a logo
// (or, with nothing selected, every slice via the defaults).
//
// Registered on WINDOW, not on the canvas. A file dropped anywhere a page
// doesn't handle makes the browser navigate to it, and in the WKWebView app
// that means the editor is replaced by the bare image with no way back except
// relaunching -- so every drop has to be swallowed, including the ones aimed
// at the sidebar, the toolbar, or the wrong mode.
window.addEventListener( 'dragover', ( ev ) => {
	if( !hasFiles( ev ) )
		return;
	ev.preventDefault();
	ev.dataTransfer.dropEffect = state.mode === 'pixelmap' ? 'copy' : 'none';
} );

window.addEventListener( 'drop', async ( ev ) => {
	if( !hasFiles( ev ) )
		return;
	ev.preventDefault();

	if( state.mode !== 'pixelmap' )
	{
		// Swallowed on purpose above; say why, or dropping a logo in the wrong
		// mode looks exactly like the feature being broken.
		alert( 'Logos belong to the pixelmap. Switch to Pixelmap mode, then drop the image again.' );
		return;
	}

	const file = ev.dataTransfer.files && ev.dataTransfer.files[ 0 ];
	if( !file )
		return;

	// Dropping ONTO a slice targets that slice, which is what the gesture
	// looks like it should do; dropping on empty space keeps whatever is
	// already selected.
	if( ev.target === canvas )
	{
		const [ x, y ] = canvasPoint( ev );
		const hit = hitTestSlice( x, y );
		if( hit && state.selection.indexOf( hit.sliceName ) < 0 )
			setSelection( [ hit.sliceName ] );
	}

	const name = await uploadLogoFile( file );
	if( name )
		applyLogoName( name );
} );

// dataTransfer.types is the only thing readable during a drag -- the files
// themselves are withheld until the drop. Checking it keeps the handler from
// eating ordinary in-page drags (text selection, the step buttons).
function hasFiles( ev )
{
	const types = ev.dataTransfer && ev.dataTransfer.types;
	return !!types && Array.prototype.indexOf.call( types, 'Files' ) >= 0;
}

function setMode( mode )
{
	state.mode = mode;
	document.body.classList.toggle( 'pixelmap-mode', mode === 'pixelmap' );
	document.getElementById( 'modeSequencesBtn' ).classList.toggle( 'current', mode === 'sequences' );
	document.getElementById( 'modePixelmapBtn' ).classList.toggle( 'current', mode === 'pixelmap' );
	renderPixelmapToolbar();
	renderInspector();
	computeTransform();
	render();
}

function renderPixelmapToolbar()
{
	const pm = pixelmapState();
	if( !pm )
		return;

	document.getElementById( 'viewSelect' ).value = pm.view;

	// The screen picker only exists because an Output map can be several
	// screens, each with its own resolution and its own coordinate space. With
	// one screen it is noise, so it hides itself.
	const screens = pixelmapScreens();
	const wrap = document.getElementById( 'screenSelectWrap' );
	const select = document.getElementById( 'screenSelect' );
	const show = pm.view === 'output' && screens.length > 1;
	wrap.style.display = show ? '' : 'none';
	if( show )
	{
		select.innerHTML = '';
		for( const sc of screens )
		{
			const opt = document.createElement( 'option' );
			opt.value = sc.name;
			opt.textContent = sc.name || '(unnamed screen)';
			select.appendChild( opt );
		}
		const current = currentScreen();
		select.value = current ? current.name : '';
	}
}

document.getElementById( 'modeSequencesBtn' ).addEventListener( 'click', () => setMode( 'sequences' ) );
document.getElementById( 'modePixelmapBtn' ).addEventListener( 'click', () => setMode( 'pixelmap' ) );

document.getElementById( 'viewSelect' ).addEventListener( 'change', ( ev ) => {
	const pm = pixelmapState();
	if( !pm )
		return;
	pm.view = ev.target.value === 'output' ? 'output' : 'input';
	renderPixelmapToolbar();
	computeTransform();
	render();
	renderInspector();
	scheduleSave();
} );

document.getElementById( 'screenSelect' ).addEventListener( 'change', ( ev ) => {
	const pm = pixelmapState();
	if( !pm )
		return;
	pm.screen = ev.target.value;
	computeTransform();
	render();
	scheduleSave();
} );

// A prompt rather than a folder picker: WKWebView has no directory chooser,
// and prompt() is already implemented in ChaserEditorApp.m (a WKUIDelegate
// that doesn't implement it makes buttons like this silently do nothing).
document.getElementById( 'setFolderBtn' ).addEventListener( 'click', () => {
	const pm = pixelmapState();
	if( !pm )
		return;
	const answer = prompt(
		'Folder to save pixelmaps into:\n\n(leave empty for ~/Documents/Resolume Arena/Pixelmaps)',
		pm.folder || ''
	);
	if( answer === null )
		return;
	pm.folder = answer.trim();
	renderExportInfo();
	scheduleSave();
} );

document.getElementById( 'savePixelmapBtn' ).addEventListener( 'click', () => exportPixelmap() );

function renderExportInfo()
{
	const pm = pixelmapState();
	document.getElementById( 'exportInfo' ).textContent =
		pm && pm.folder ? pm.folder : '~/Documents/Resolume Arena/Pixelmaps';
}

// ---------------------------------------------------------------------------
// Slice list
//
// Hiding is PURELY a visibility flag -- it must never edit the sequences. An
// earlier version also stripped the hidden slice out of every step, which
// meant "Hide all" silently wiped every sequence the user had built and
// unhiding could not bring them back. There is no need for it either: the
// plugins filter hidden slices out of their slice list, so a hidden name
// sitting in a step is simply never looked up. Hiding is fully reversible,
// and that's the point.
// ---------------------------------------------------------------------------

function renderSliceList()
{
	const list = document.getElementById( 'sliceList' );
	list.innerHTML = '';

	const slices = projectSlices();
	const visible = slices.filter( s => !isHidden( s ) ).length;
	document.getElementById( 'visibleCount' ).textContent = `${ visible }/${ slices.length }`;

	slices.forEach( ( s ) => {
		const li = document.createElement( 'li' );
		const hidden = isHidden( s );
		if( hidden )
			li.classList.add( 'hidden-slice' );
		li.title = hidden ? 'Hidden — click to show' : 'Visible — click to hide';

		const eye = document.createElement( 'span' );
		eye.className = 'eye';
		eye.textContent = hidden ? '○' : '◉';

		const name = document.createElement( 'span' );
		name.className = 'slice-name';
		name.textContent = s.sliceName;

		li.appendChild( eye );
		li.appendChild( name );
		li.addEventListener( 'click', () => setSliceHidden( s.sliceName, !hidden ) );
		list.appendChild( li );
	} );
}

function setSliceHidden( sliceName, hidden )
{
	const p = project();
	if( !p )
		return;
	const idx = p.hiddenSlices.indexOf( sliceName );
	if( hidden && idx < 0 )
		p.hiddenSlices.push( sliceName );
	else if( !hidden && idx >= 0 )
		p.hiddenSlices.splice( idx, 1 );

	renderSliceList();
	render();
	scheduleSave();
}

document.getElementById( 'showAllBtn' ).addEventListener( 'click', () => {
	const p = project();
	if( !p )
		return;
	p.hiddenSlices = [];
	renderSliceList();
	render();
	scheduleSave();
} );

document.getElementById( 'hideAllBtn' ).addEventListener( 'click', () => {
	const p = project();
	if( !p )
		return;
	p.hiddenSlices = projectSlices().map( s => s.sliceName );
	renderSliceList();
	render();
	scheduleSave();
} );

// ---------------------------------------------------------------------------
// Sequence list (sidebar, same shape as the slice list)
// ---------------------------------------------------------------------------

function uniqueSequenceName( base )
{
	// Never overwrite an existing sequence, and never collide with a
	// generated pattern name either -- two identical names in Resolume's
	// Sequence dropdown would be indistinguishable.
	const taken = new Set( projectSequences().map( s => s.name ) );
	const isFree = n => !taken.has( n ) && !PRESET_NAMES.has( n );
	if( isFree( base ) )
		return base;
	for( let i = 2; ; ++i )
	{
		const candidate = `${ base } ${ i }`;
		if( isFree( candidate ) )
			return candidate;
	}
}

function selectSequence( index )
{
	state.currentSequenceIndex = index;
	state.currentStep = 0;
	renderSequenceList();
	renderStepBar();
	render();
}

function renderSequenceList()
{
	const list = document.getElementById( 'sequenceList' );
	list.innerHTML = '';

	const sequences = projectSequences();
	if( sequences.length === 0 )
	{
		const li = document.createElement( 'li' );
		li.className = 'empty-row';
		li.textContent = 'No sequences yet — hit + to make one.';
		list.appendChild( li );
	}

	sequences.forEach( ( seq, i ) => {
		const li = document.createElement( 'li' );
		li.className = 'sequence-row' + ( i === state.currentSequenceIndex ? ' current' : '' );

		const name = document.createElement( 'span' );
		name.className = 'sequence-name';
		name.textContent = seq.name;
		name.title = 'Click to edit, double-click to rename';

		const count = document.createElement( 'span' );
		count.className = 'step-count';
		const filled = seq.steps.filter( s => s.length > 0 ).length;
		count.textContent = `${ filled }/${ seq.steps.length }`;
		count.title = `${ filled } filled of ${ seq.steps.length } steps`;

		const del = document.createElement( 'button' );
		del.className = 'row-del';
		del.textContent = '✕';
		del.title = 'Delete this sequence';
		del.addEventListener( 'click', ( ev ) => {
			ev.stopPropagation();
			deleteSequence( i );
		} );

		li.appendChild( name );
		li.appendChild( count );
		li.appendChild( del );
		li.addEventListener( 'click', () => selectSequence( i ) );
		li.addEventListener( 'dblclick', () => renameSequence( i ) );
		list.appendChild( li );
	} );

	document.getElementById( 'generatedNote' ).textContent =
		`${ PRESETS.length } patterns (${ PRESETS.map( p => p.name ).join( ', ' ) }) are kept up to date automatically and appear only in Resolume's Sequence list.`;
}

// Same remap the Refresh offers, on demand. Two uses: you cancelled the
// question at Refresh time and changed your mind, and -- more importantly --
// sequences authored before positions were recorded, which this adopts into
// the system without touching their steps.
document.getElementById( 'remapBtn' ).addEventListener( 'click', () => {
	const p = project();
	if( !p || p.sequences.length === 0 )
		return;
	const withoutAnchors = p.sequences.filter( s => !Array.isArray( s.anchors ) ).length;
	if( !confirm(
		`Recalculate the ${ p.sequences.length } sequence(s) in "${ p.name }" against the slice positions as they are now?` +
		( withoutAnchors > 0
			? `\n\n${ withoutAnchors } of them have no recorded positions yet — those keep their steps and simply start following the layout from now on.`
			: '' )
	) )
		return;

	const changed = remapSequencesToLayout();
	render();
	renderSequenceList();
	renderStepBar();
	saveState();
	alert( changed > 0
		? `${ changed } sequence(s) recalculated.`
		: 'Nothing changed — every step already lands on the slice nearest its recorded position.' );
} );

document.getElementById( 'newSequenceBtn' ).addEventListener( 'click', () => {
	const p = project();
	if( !p )
		return;
	const name = prompt( 'New sequence name:', `Sequence ${ p.sequences.length + 1 }` );
	if( !name )
		return;
	p.sequences.push( { name: uniqueSequenceName( name.trim() ), steps: [ [] ], anchors: [ [] ] } );
	selectSequence( p.sequences.length - 1 );
	scheduleSave();
} );

function renameSequence( index )
{
	const p = project();
	const seq = p && p.sequences[ index ];
	if( !seq )
		return;
	const name = prompt( 'Rename sequence:', seq.name );
	if( !name || name.trim() === seq.name )
		return;
	// Take the name out of the taken-set first, so renaming "Foo" to "Foo"
	// with different capitalisation doesn't turn into "Foo 2".
	const original = seq.name;
	seq.name = '';
	seq.name = uniqueSequenceName( name.trim() ) || original;
	renderSequenceList();
	scheduleSave();
}

function deleteSequence( index )
{
	const p = project();
	const seq = p && p.sequences[ index ];
	if( !seq )
		return;
	if( !confirm( `Delete sequence "${ seq.name }"?` ) )
		return;
	p.sequences.splice( index, 1 );
	state.currentSequenceIndex = Math.max( 0, Math.min( state.currentSequenceIndex, p.sequences.length - 1 ) );
	state.currentStep = 0;
	renderSequenceList();
	renderStepBar();
	render();
	scheduleSave();
}

// ---------------------------------------------------------------------------
// Projects
// ---------------------------------------------------------------------------

function uniqueProjectName( base )
{
	const taken = new Set( state.projects.map( p => p.name ) );
	if( !taken.has( base ) )
		return base;
	for( let i = 2; ; ++i )
	{
		const candidate = `${ base } ${ i }`;
		if( !taken.has( candidate ) )
			return candidate;
	}
}

function renderProjectSelect()
{
	const select = document.getElementById( 'projectSelect' );
	select.innerHTML = '';
	state.projects.forEach( ( p, i ) => {
		const opt = document.createElement( 'option' );
		opt.value = String( i );
		// Same ◉/○ language the slice list already uses for visibility, so you
		// can see which projects reach the plugins without opening each one.
		opt.textContent = `${ isExposed( p ) ? '◉' : '○' } ${ p.name }`;
		select.appendChild( opt );
	} );
	select.value = String( state.activeIndex );
	renderExposeToggle();
	renderCaptureInfo();
}

// The "In plugins" tick for the current project, plus a running count so you
// can tell how long the plugins' Project dropdown has got without opening
// Resolume -- which is the whole thing this control exists to keep short.
function renderExposeToggle()
{
	const box = document.getElementById( 'exposeCheckbox' );
	const info = document.getElementById( 'exposeInfo' );
	const p = project();
	if( !p )
		return;
	box.checked = isExposed( p );
	const exposed = state.projects.filter( isExposed ).length;
	info.textContent = `${ exposed }/${ state.projects.length }`;
	info.title = `${ exposed } of ${ state.projects.length } projects are offered in the plugins' Project dropdown`;
}

document.getElementById( 'exposeCheckbox' ).addEventListener( 'change', ( ev ) => {
	const p = project();
	if( !p )
		return;
	p.exposeToPlugins = ev.target.checked;
	// Rewrites the per-project files immediately, so Resolume's dropdown
	// follows within a frame -- the plugins watch the directory's mtime.
	renderProjectSelect();
	saveState();
} );

function renderCaptureInfo()
{
	const p = project();
	const info = document.getElementById( 'captureInfo' );
	if( !p )
	{
		info.textContent = '';
		return;
	}
	const when = p.capturedAt ? new Date( p.capturedAt ) : null;
	const stamp = when && !isNaN( when ) ? when.toLocaleTimeString() : 'never';
	info.textContent = `${ p.slices.length } slices · pulled ${ stamp }`;

	// The dot only says "the source file changed since this project's last
	// pull" -- it can't know whether that's a new slice or an unrelated
	// tweak, so it nudges rather than acts.
	const stale = state.liveMtime > 0 && p.capturedMtime !== undefined && state.liveMtime > ( p.capturedMtime || 0 );
	document.getElementById( 'refreshDot' ).classList.toggle( 'stale', !!stale );
}

document.getElementById( 'projectSelect' ).addEventListener( 'change', async ( ev ) => {
	// Flush anything pending against the OLD project before switching, or
	// the debounce would write it into the new one's slot.
	await saveState();
	state.activeIndex = parseInt( ev.target.value, 10 );
	state.currentSequenceIndex = 0;
	state.currentStep = 0;
	state.selection = [];
	renderProjectSelect();
	renderSourceSelect();
	renderSequenceList();
	renderSliceList();
	renderStepBar();
	renderPixelmapToolbar();
	renderExportInfo();
	renderInspector();
	computeTransform();
	render();
	// Switching project rewrites the plugins' file, so Resolume follows.
	await saveState();
	// Projects can sit on different sources, so the staleness dot has to be
	// re-evaluated against the new one rather than carried over.
	pollLiveMtime();
} );

document.getElementById( 'newProjectBtn' ).addEventListener( 'click', async () => {
	const name = prompt( 'New project name:', `Project ${ state.projects.length + 1 }` );
	if( !name )
		return;
	await saveState();
	await fetchSources();

	// Name the project after a saved screen setup and it binds to that setup
	// straight away -- which is the point of naming them the same. Otherwise
	// it starts on the live output, and you can repoint it with the "Slices
	// from" dropdown at any time.
	const wanted = name.trim();
	const match = state.sources.find( s => s.id && s.name.toLowerCase() === wanted.toLowerCase() );
	const sourceId = match ? match.id : '';

	const pulled = await fetchSourceSlices( sourceId );
	const p = newProject( uniqueProjectName( wanted ), pulled.slices );
	p.source = sourceId;
	p.capturedMtime = pulled.mtime;
	p.compWidth = pulled.compWidth;
	p.compHeight = pulled.compHeight;
	state.projects.push( p );
	state.activeIndex = state.projects.length - 1;
	state.currentSequenceIndex = 0;
	state.currentStep = 0;
	state.selection = [];
	state.liveMtime = pulled.mtime;
	renderProjectSelect();
	renderSourceSelect();
	renderSequenceList();
	renderSliceList();
	renderStepBar();
	renderPixelmapToolbar();
	renderExportInfo();
	renderInspector();
	computeTransform();
	render();
	await saveState();
} );

document.getElementById( 'renameProjectBtn' ).addEventListener( 'click', () => {
	const p = project();
	if( !p )
		return;
	const name = prompt( 'Rename project:', p.name );
	if( !name )
		return;
	const original = p.name;
	p.name = '';
	p.name = uniqueProjectName( name.trim() ) || original;
	renderProjectSelect();
	scheduleSave();
} );

document.getElementById( 'deleteProjectBtn' ).addEventListener( 'click', () => {
	const p = project();
	if( !p )
		return;
	if( state.projects.length <= 1 )
	{
		alert( 'At least one project must remain.' );
		return;
	}
	if( !confirm( `Delete project "${ p.name }" and all ${ p.sequences.length } of its sequences?` ) )
		return;
	state.projects.splice( state.activeIndex, 1 );
	state.activeIndex = Math.max( 0, state.activeIndex - 1 );
	state.currentSequenceIndex = 0;
	state.currentStep = 0;
	state.selection = [];
	renderProjectSelect();
	renderSourceSelect();
	renderSequenceList();
	renderSliceList();
	renderStepBar();
	renderPixelmapToolbar();
	renderExportInfo();
	renderInspector();
	computeTransform();
	render();
	scheduleSave();
	pollLiveMtime();
} );

// ---------------------------------------------------------------------------
// Refresh -- pull the live Advanced Output into THIS project
// ---------------------------------------------------------------------------

function renderSourceSelect()
{
	const select = document.getElementById( 'sourceSelect' );
	const p = project();
	const current = p ? ( p.source || '' ) : '';
	select.innerHTML = '';

	const ids = state.sources.map( s => s.id );
	const options = state.sources.slice();
	// Keep a project pointing at a preset that has since vanished, and say
	// so, rather than silently snapping it back to the live output.
	if( current && !ids.includes( current ) )
		options.push( { id: current, name: sourceName( current ) } );

	for( const s of options )
	{
		const opt = document.createElement( 'option' );
		opt.value = s.id;
		opt.textContent = s.name;
		select.appendChild( opt );
	}
	select.value = current;
}

// Shared by the Refresh button and by switching source: both mean "replace
// this project's layout with what that file says right now".
async function pullFromSource( sourceId )
{
	const p = project();
	if( !p )
		return;

	const pulled = await fetchSourceSlices( sourceId );
	state.liveMtime = pulled.mtime;

	if( pulled.slices.length === 0 )
	{
		alert( `"${ sourceName( sourceId ) }" has no slices right now, or the file could not be read.\n\nNothing was changed.` );
		renderSourceSelect();// put the dropdown back on the project's real source
		return;
	}

	const oldNames = p.slices.map( s => s.sliceName );
	const newNames = pulled.slices.map( s => s.sliceName );
	const kept = newNames.filter( n => oldNames.includes( n ) );

	// Zero overlap almost always means this is a *different* wall -- either
	// Arena has another project loaded, or the wrong preset got picked --
	// and pulling would quietly swap this project's whole layout out from
	// under its sequences. Worth one question.
	if( oldNames.length > 0 && kept.length === 0 )
	{
		const ok = confirm(
			`"${ sourceName( sourceId ) }" shares no slice names with project "${ p.name }" ` +
			`(${ oldNames.length } here, ${ newNames.length } there).\n\n` +
			'That usually means it is a different wall. Replace this project\'s layout anyway?'
		);
		if( !ok )
		{
			renderSourceSelect();
			return;
		}
	}

	const added = newNames.filter( n => !oldNames.includes( n ) );
	const removed = oldNames.filter( n => !newNames.includes( n ) );

	const oldSlices = p.slices;
	const moved    = layoutPositionsMoved( oldSlices, pulled.slices );

	p.source = sourceId || '';
	p.slices = pulled.slices;
	p.compWidth = pulled.compWidth;
	p.compHeight = pulled.compHeight;
	p.capturedAt = new Date().toISOString();
	p.capturedMtime = pulled.mtime;

	// Pixelmap overrides for slices that just disappeared are LEFT ALONE, the
	// same rule Refresh already follows for hidden names: a slice that comes
	// back keeps its settings, and a stale entry is simply never looked up.
	// Only the selection is pruned, because it drives what the inspector edits
	// right now.
	const liveNames = new Set( pulled.slices.map( s => s.sliceName ) );
	state.selection = state.selection.filter( n => liveNames.has( n ) );

	// Hidden names are left exactly as they are, even when they refer to
	// slices that just disappeared: a slice that comes back keeps its hidden
	// state. The plugins ignore names they can't find, so stale entries cost
	// nothing.

	// Slices moved, so every hand-built sequence is now drawing its movement
	// over a wall that no longer looks like the one it was authored on. Offer
	// to re-resolve it from the recorded positions -- this is the whole point
	// of anchors, and skipping it is what made the plugin look like it was
	// still playing the old layout.
	let remapped = 0;
	if( moved && p.sequences.length > 0 )
	{
		const ok = confirm(
			'Slice positions changed.\n\n' +
			`Recalculate the ${ p.sequences.length } sequence(s) in "${ p.name }" so each step keeps ` +
			'the same place on the wall?\n\n' +
			'Cancel keeps the exact slice names each step already has.'
		);
		if( ok )
			remapped = remapSequencesToLayout();
	}

	renderSourceSelect();
	renderProjectSelect();
	renderSliceList();
	renderSequenceList();
	renderPixelmapToolbar();
	renderInspector();
	computeTransform();
	render();
	await saveState();

	const info = document.getElementById( 'captureInfo' );
	const parts = [];
	if( added.length > 0 || removed.length > 0 )
		parts.push( `+${ added.length } new, −${ removed.length } gone` );
	if( remapped > 0 )
		parts.push( `${ remapped } sequence(s) recalculated` );
	else if( moved )
		parts.push( 'positions moved' );
	info.textContent = parts.length > 0 ? parts.join( ' · ' ) : 'No change — same slices';
	info.classList.add( 'flash' );
	setTimeout( () => {
		info.classList.remove( 'flash' );
		renderCaptureInfo();
	}, 2600 );
}

document.getElementById( 'refreshBtn' ).addEventListener( 'click', async () => {
	// Re-list first: a screen setup you just saved in Arena should show up
	// in the dropdown without reloading the page.
	await fetchSources();
	renderSourceSelect();
	const p = project();
	await pullFromSource( p ? p.source : '' );
} );

document.getElementById( 'sourceSelect' ).addEventListener( 'change', async ( ev ) => {
	await pullFromSource( ev.target.value );
} );

// Cheap poll so the Refresh dot lights up on its own when the project's
// source file changes. Only reads an mtime; it never touches the project or
// the files.
async function pollLiveMtime()
{
	const p = project();
	try
	{
		const res = await fetch( '/api/ping?source=' + encodeURIComponent( p ? p.source || '' : '' ) );
		const data = await res.json();
		state.liveMtime = data.screensetupMtime || state.liveMtime;
		renderCaptureInfo();
	}
	catch ( e )
	{
		// Server restarted or went away -- nothing to do, try again later.
	}
}

// ---------------------------------------------------------------------------
// Step bar
// ---------------------------------------------------------------------------

// Index of the last step that has anything in it, +1. Everything before that
// is treated as the user's hand-made source block.
function filledStepCount( seq )
{
	let last = -1;
	seq.steps.forEach( ( step, i ) => {
		if( step.length > 0 )
			last = i;
	} );
	return last + 1;
}

document.getElementById( 'fillBtn' ).addEventListener( 'click', () => {
	const seq = currentSequence();
	if( !seq )
		return;
	const n = filledStepCount( seq );
	if( n === 0 )
		return;
	seq.steps = repeatSteps( seq.steps.slice( 0, n ), seq.steps.length, false );
	captureAnchors( seq );
	render();
	renderSequenceList();
	scheduleSave();
} );

document.getElementById( 'fillPingPongBtn' ).addEventListener( 'click', () => {
	const seq = currentSequence();
	if( !seq )
		return;
	const n = filledStepCount( seq );
	if( n === 0 )
		return;
	seq.steps = repeatSteps( seq.steps.slice( 0, n ), seq.steps.length, true );
	captureAnchors( seq );
	render();
	renderSequenceList();
	scheduleSave();
} );

document.getElementById( 'clearStepsBtn' ).addEventListener( 'click', () => {
	const seq = currentSequence();
	if( !seq )
		return;
	// The only deliberately destructive control here, so it asks first.
	if( !confirm( `Clear all steps of "${ seq.name }"?` ) )
		return;
	seq.steps = seq.steps.map( () => [] );
	captureAnchors( seq );
	render();
	renderSequenceList();
	scheduleSave();
} );

function renderStepBar()
{
	const seq = currentSequence();
	const container = document.getElementById( 'stepButtons' );
	container.innerHTML = '';
	if( !seq )
		return;
	seq.steps.forEach( ( _, i ) => {
		const btn = document.createElement( 'button' );
		btn.className = 'step-btn' + ( i === state.currentStep ? ' current' : '' );
		btn.textContent = String( i + 1 );
		btn.addEventListener( 'click', () => {
			state.currentStep = i;
			renderStepBar();
			render();
		} );
		container.appendChild( btn );
	} );
}

document.getElementById( 'addStepBtn' ).addEventListener( 'click', () => {
	const seq = currentSequence();
	if( !seq )
		return;
	seq.steps.push( [] );
	captureAnchors( seq );
	state.currentStep = seq.steps.length - 1;
	renderStepBar();
	render();
	renderSequenceList();
	scheduleSave();
} );

document.getElementById( 'removeStepBtn' ).addEventListener( 'click', () => {
	const seq = currentSequence();
	if( !seq || seq.steps.length <= 1 )
		return;
	seq.steps.splice( state.currentStep, 1 );
	captureAnchors( seq );
	state.currentStep = Math.min( state.currentStep, seq.steps.length - 1 );
	renderStepBar();
	render();
	renderSequenceList();
	scheduleSave();
} );

// Preview-only: cycles the local UI's highlighted step so you can eyeball
// the chase while building it. Not connected to Resolume in any way --
// actual playback timing/speed/direction is controlled by the FFGL
// Chaser plugin's own Step parameter.
document.getElementById( 'playBtn' ).addEventListener( 'click', () => {
	const btn = document.getElementById( 'playBtn' );
	if( state.playing )
	{
		clearInterval( state.playTimer );
		state.playing = false;
		btn.textContent = '▶ Play';
		return;
	}
	state.playing = true;
	btn.textContent = '⏸ Stop';
	state.playTimer = setInterval( () => {
		const seq = currentSequence();
		if( !seq || seq.steps.length === 0 )
			return;
		state.currentStep = ( state.currentStep + 1 ) % seq.steps.length;
		renderStepBar();
		render();
	}, 400 );
} );

window.addEventListener( 'resize', resizeCanvas );

// A script that fails to load leaves its functions undefined, and the first
// call throws somewhere inside init() -- which produces an empty window with
// no projects, no slices and dead buttons, and nothing on screen to explain
// it. That happened for real: a long-running server 404'd pixelmap.js and
// inspector.js after they were split out of app.js. Same rule as the plugins'
// file reloads (see Chaser/CLAUDE.md): never fail silently.
function missingDependency()
{
	for( const [ name, fn ] of [
		[ 'pixelmap.js', 'newPixelmapState' ],
		[ 'inspector.js', 'renderInspector' ],
	] )
		if( typeof window[ fn ] !== 'function' )
			return name;
	return null;
}

async function init()
{
	const missing = missingDependency();
	if( missing )
	{
		const message =
			`The editor could not load "${ missing }".\n\n` +
			'That usually means the server is an older process that predates the file. ' +
			'Quit the app and run "chaser restart", then reopen it.';
		ctx.fillStyle = '#e08a2a';
		ctx.font = '15px sans-serif';
		ctx.textAlign = 'center';
		ctx.textBaseline = 'middle';
		ctx.fillText( `Could not load ${ missing } — run "chaser restart"`, canvas.clientWidth / 2, 40 );
		alert( message );
		return;
	}

	await loadState();
	// Only now may anything be written to disk. Set after loadState() returns,
	// never before: a throw partway through must leave saving disabled.
	stateLoaded = true;

	// First run migrates an existing ChaserSequences.json into a project;
	// write it out straight away so the two files agree from the start.
	renderProjectSelect();
	renderSourceSelect();
	renderSequenceList();
	renderSliceList();
	renderStepBar();
	renderExportInfo();
	setMode( 'sequences' );
	resizeCanvas();
	await saveState();

	setInterval( pollLiveMtime, 5000 );
}

init();
