// Directions mode: which way Wiper wipes and which way Outliner's line runs,
// per slice. Loaded BEFORE app.js (init() checks it in missingDependency()),
// so like factory.js and envelopes.js it touches app.js's top-level names
// (`state`, `canvas`, `ctx`, `STAGE`, …) only inside functions and handlers,
// never while loading.
//
// The plugins read one optional top-level key of every derived plugin file:
//
//   "directions": [ { "slice": "Slice 1",
//                     "wiper":    "auto|up|down|left|right|mirror-v|mirror-h",
//                     "outliner": "auto|cw|ccw|mirrored" } ]
//
// (format defined in Wiper/CLAUDE.md; parsed by Wiper's and Outliner's
// DirectionsParser.cpp). The editor keeps exactly that list per project in
// ChaserProjects.json, holding only slices with at least one non-auto value,
// and pluginPayload() copies it -- nothing translates between the two.
//
// Attached to the slice NAME, like hiddenSlices: a Refresh never touches it,
// a slice that disappears keeps its entry for when it comes back, and the
// plugins silently ignore names they cannot find. Same in every View.
//
// Every edit ends in scheduleSave(), so the never-loaded guard, Live/Hold and
// undo cover it with no code of their own. Selection is navigation, not
// document: never saved, never undone.

const WIPER_DIRECTIONS = [ 'auto', 'right', 'down', 'left', 'up', 'mirror-h', 'mirror-v' ];
const OUTLINER_DIRECTIONS = [ 'auto', 'cw', 'ccw', 'mirrored' ];

const DIRECTION_WORDS = {
	auto: 'Auto',
	right: 'Right',
	left: 'Left',
	down: 'Down',
	up: 'Up',
	'mirror-h': 'Mirror horizontal',
	'mirror-v': 'Mirror vertical',
	cw: 'Clockwise',
	ccw: 'Counter-clockwise',
	mirrored: 'Mirrored',
};

// The preset buttons: two to a row for Wiper, so the mirrors are shortened
// (the button's title says them in full); Outliner's four sit one to a row.
const DIRECTION_BUTTON = {
	'mirror-h': 'Mirror H',
	'mirror-v': 'Mirror V',
};

// Short words for the slice list, where two values share one narrow row.
const DIRECTION_SHORT = {
	auto: 'auto',
	right: 'right',
	left: 'left',
	down: 'down',
	up: 'up',
	'mirror-h': 'mirror H',
	'mirror-v': 'mirror V',
	cw: 'cw',
	ccw: 'ccw',
	mirrored: 'mirrored',
};

const DIRECTION_TARGETS = {
	wiper: { values: WIPER_DIRECTIONS, word: 'Wiper' },
	outliner: { values: OUTLINER_DIRECTIONS, word: 'Outliner' },
};

const kDirTargetKey = 'chaserEditor.directionTarget';

const dirUi = {
	// Which plugin the canvas shows and a click cycles. A per-viewer
	// convenience (localStorage), like the preview settings.
	target: 'wiper',
	selection: new Set(),
	box: null,// { x0, y0, x1, y1, active, additive, base } in canvas pixels
	menu: null,
	listKey: '',
};

// ---------------------------------------------------------------------------
// Document
// ---------------------------------------------------------------------------

// Spellings the plugins accept are wider ("Mirror V", "mirror_v"); the editor
// only ever writes the canonical ones, and reads the wide ones back as those.
function canonicalDirection( value, target )
{
	if( typeof value !== 'string' )
		return 'auto';
	const v = value.trim().toLowerCase().replace( /[_ ]/g, '-' );
	return DIRECTION_TARGETS[ target ].values.indexOf( v ) >= 0 ? v : 'auto';
}

// Clean list for ChaserProjects.json and the plugins: objects with a
// non-empty string `slice`, first one wins (the parser's own rule), values
// canonical, and an entry that is auto on both sides dropped -- auto is
// what a missing entry means.
function normaliseDirections( raw )
{
	if( !Array.isArray( raw ) )
		return [];
	const seen = new Set();
	const out = [];
	for( const e of raw )
	{
		if( !e || typeof e !== 'object' || typeof e.slice !== 'string' || !e.slice || seen.has( e.slice ) )
			continue;
		seen.add( e.slice );
		const wiper = canonicalDirection( e.wiper, 'wiper' );
		const outliner = canonicalDirection( e.outliner, 'outliner' );
		if( wiper === 'auto' && outliner === 'auto' )
			continue;
		out.push( { slice: e.slice, wiper, outliner } );
	}
	return out;
}

function projectDirections( p )
{
	p = p || project();
	if( !p )
		return [];
	if( !Array.isArray( p.directions ) )
		p.directions = [];
	return p.directions;
}

function sliceDirection( name, p )
{
	const e = projectDirections( p ).find( d => d.slice === name );
	return e ? { wiper: e.wiper, outliner: e.outliner } : { wiper: 'auto', outliner: 'auto' };
}

// Sets `target` to `value` on every name. Entries keep their place in the
// list (so an edit does not reshuffle the file the plugins read); an entry
// that becomes auto on both sides is removed. Returns whether anything
// changed -- a no-op must not become an undo step or a save.
function setSliceDirections( names, target, value, p )
{
	p = p || project();
	if( !p || !DIRECTION_TARGETS[ target ] )
		return false;
	value = canonicalDirection( value, target );
	const list = projectDirections( p );
	let changed = false;
	for( const name of names )
	{
		let e = list.find( d => d.slice === name );
		if( !e )
		{
			if( value === 'auto' )
				continue;
			e = { slice: name, wiper: 'auto', outliner: 'auto' };
			list.push( e );
		}
		if( e[ target ] !== value )
		{
			e[ target ] = value;
			changed = true;
		}
	}
	const kept = list.filter( d => d.wiper !== 'auto' || d.outliner !== 'auto' );
	if( kept.length !== list.length )
	{
		p.directions = kept;
		changed = true;
	}
	return changed;
}

// What the plugins get: exactly the stored list (already non-auto only).
// null when empty, and pluginPayload() then leaves the key out entirely, so a
// project that never set a direction writes byte-for-byte the file it wrote
// before this existed -- no spurious "pending" in Hold after an upgrade.
function directionsPayload( p )
{
	const list = normaliseDirections( p && p.directions );
	return list.length > 0 ? list : null;
}

// ---------------------------------------------------------------------------
// What the plugins derive for Auto
// ---------------------------------------------------------------------------

// wipe::SliceExtent() in Wiper/src/WipeMath.cpp, line for line: the winding
// is normalised (v1 and v3 swapped when the XML lists the corners
// anticlockwise on screen) so U is the slice's own left->right edge here
// exactly as in wiper.frag. Returns the swapped indices too, for drawing.
function wiperExtent( v )
{
	const ax = v[ 1 ][ 0 ] - v[ 0 ][ 0 ], ay = v[ 1 ][ 1 ] - v[ 0 ][ 1 ];
	const bx = v[ 2 ][ 0 ] - v[ 0 ][ 0 ], by = v[ 2 ][ 1 ] - v[ 0 ][ 1 ];
	const cx = v[ 3 ][ 0 ] - v[ 0 ][ 0 ], cy = v[ 3 ][ 1 ] - v[ 0 ][ 1 ];
	const area2 = ( ax * by - ay * bx ) + ( bx * cy - by * cx );
	const i1 = area2 < 0 ? 3 : 1;
	const i3 = area2 < 0 ? 1 : 3;
	const len = ( a, b ) => Math.hypot( v[ b ][ 0 ] - v[ a ][ 0 ], v[ b ][ 1 ] - v[ a ][ 1 ] );
	return {
		i1,
		i3,
		width: 0.5 * ( len( 0, i1 ) + len( i3, 2 ) ),
		height: 0.5 * ( len( 0, i3 ) + len( i1, 2 ) ),
	};
}

// ResolveBaseDirection() in WipeMath.cpp. Auto: along the longer side,
// strictly wider -> horizontal, a square counts as tall (the reference's tie
// rule). Before the panel's Swap / Flip / Odd-Even, which apply on top.
function wiperResolved( s, value )
{
	if( value && value !== 'auto' )
		return value;
	const v = s.vertices;
	if( !Array.isArray( v ) || v.length < 4 )
		return 'down';
	const e = wiperExtent( v );
	return e.width > e.height ? 'right' : 'down';
}

// Outliner's wall centre: the MEAN of the slice centres over All (every slice
// minus hiddenSlices), never the active view, so a slice runs the same way in
// every view -- OutlinerPlugin.cpp, "The wall's centre is the MEAN of the
// visible slice centres". Only when All is empty does the whole layout stand in.
function outlinerWallCentreX( p )
{
	p = p || project();
	if( !p )
		return 0;
	let list = p.slices.filter( s => p.hiddenSlices.indexOf( s.sliceName ) < 0 && Array.isArray( s.vertices ) && s.vertices.length >= 4 );
	if( list.length === 0 )
		list = p.slices.filter( s => Array.isArray( s.vertices ) && s.vertices.length >= 4 );
	if( list.length === 0 )
		return 0;
	let sum = 0;
	for( const s of list )
		sum += ( s.vertices[ 0 ][ 0 ] + s.vertices[ 1 ][ 0 ] + s.vertices[ 2 ][ 0 ] + s.vertices[ 3 ][ 0 ] ) * 0.25;
	return sum / list.length;
}

// Auto in OutlinerPlugin.cpp: right of the wall centre clockwise, left
// counter-clockwise, within 1 px (kCentreEpsPx) of it mirrored.
function outlinerResolved( s, value, centreX )
{
	if( value && value !== 'auto' )
		return value;
	const v = s.vertices;
	if( !Array.isArray( v ) || v.length < 4 )
		return 'mirrored';
	const cx = ( v[ 0 ][ 0 ] + v[ 1 ][ 0 ] + v[ 2 ][ 0 ] + v[ 3 ][ 0 ] ) * 0.25;
	const dx = cx - centreX;
	return Math.abs( dx ) < 1 ? 'mirrored' : ( dx > 0 ? 'cw' : 'ccw' );
}

function resolvedDirection( s, target, value, centreX )
{
	return target === 'outliner' ? outlinerResolved( s, value, centreX ) : wiperResolved( s, value );
}

// ---------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------

function nextDirection( target, value )
{
	const list = DIRECTION_TARGETS[ target ].values;
	return list[ ( list.indexOf( value ) + 1 ) % list.length ];
}

// One edit = one save = one undo step, however many slices it touches.
function applyDirection( names, target, value )
{
	if( !setSliceDirections( names, target, value ) )
		return false;
	afterDirectionEdit();
	return true;
}

function afterDirectionEdit()
{
	renderDirectionsPanel();
	render();
	scheduleSave();
}

// A click cycles the clicked slice to its next value for the target plugin.
// When the clicked slice is part of a selection of several, the whole
// selection takes that same next value: cycling them one by one would leave a
// box you just drew in as many different states as it has slices.
function cycleDirectionAt( s )
{
	const target = dirUi.target;
	const current = sliceDirection( s.sliceName )[ target ];
	const next = nextDirection( target, current );
	const names = dirUi.selection.has( s.sliceName ) && dirUi.selection.size > 1
		? [ ...dirUi.selection ]
		: [ s.sliceName ];
	applyDirection( names, target, next );
}

function setDirectionSelection( names )
{
	dirUi.selection = new Set( names );
	renderDirectionsPanel();
	render();
}

function directionSelectable()
{
	// All, never a custom view -- a direction belongs to the slice, not to
	// a view -- and never a hidden slice: the plugins drop those entirely.
	return projectSlices().filter( s => !isHidden( s ) );
}

// ---------------------------------------------------------------------------
// Canvas
// ---------------------------------------------------------------------------

// Arrows are ink, never a signal colour: a direction is neither lit, live,
// held nor selected. Set ones are solid and heavy; Auto is drawn as what the
// plugin derives, dashed and dimmer, so "is this mine or the plugin's?" has
// an answer at a glance and in shape, not only in tone.
const DIR_STAGE = {
	set: '#f0f0f0',
	auto: '#939393',
	start: '#f0f0f0',
};

function vecSub( a, b )
{
	return [ a[ 0 ] - b[ 0 ], a[ 1 ] - b[ 1 ] ];
}

function vecLen( a )
{
	return Math.hypot( a[ 0 ], a[ 1 ] );
}

function vecUnit( a )
{
	const l = vecLen( a ) || 1;
	return [ a[ 0 ] / l, a[ 1 ] / l ];
}

function drawArrowHead( tip, dir, size )
{
	const [ ux, uy ] = vecUnit( dir );
	const px = -uy, py = ux;
	ctx.beginPath();
	ctx.moveTo( tip[ 0 ] - ux * size + px * size * 0.62, tip[ 1 ] - uy * size + py * size * 0.62 );
	ctx.lineTo( tip[ 0 ], tip[ 1 ] );
	ctx.lineTo( tip[ 0 ] - ux * size - px * size * 0.62, tip[ 1 ] - uy * size - py * size * 0.62 );
	ctx.stroke();
}

function drawShaft( a, b, dashed )
{
	ctx.save();
	if( dashed )
		ctx.setLineDash( [ 5 * devicePixelRatio, 4 * devicePixelRatio ] );
	ctx.beginPath();
	ctx.moveTo( a[ 0 ], a[ 1 ] );
	ctx.lineTo( b[ 0 ], b[ 1 ] );
	ctx.stroke();
	ctx.restore();
}

// Wiper: a straight arrow along the slice's own U (left->right) or V
// (top->bottom) axis -- rotation and reversed winding included, because the
// frame is built from the quad exactly as the shader builds it.
function drawWiperGlyph( pts, value, explicit )
{
	const e = wiperExtent( pts );
	const p0 = pts[ 0 ], p1 = pts[ e.i1 ], p2 = pts[ 2 ], p3 = pts[ e.i3 ];
	const U = [ ( p1[ 0 ] - p0[ 0 ] + p2[ 0 ] - p3[ 0 ] ) / 2, ( p1[ 1 ] - p0[ 1 ] + p2[ 1 ] - p3[ 1 ] ) / 2 ];
	const V = [ ( p3[ 0 ] - p0[ 0 ] + p2[ 0 ] - p1[ 0 ] ) / 2, ( p3[ 1 ] - p0[ 1 ] + p2[ 1 ] - p1[ 1 ] ) / 2 ];
	const c = polygonCentroid( pts );
	const horizontal = value === 'right' || value === 'left' || value === 'mirror-h';
	const axis = horizontal ? U : V;
	const across = horizontal ? V : U;
	const k = devicePixelRatio;
	const len = Math.min( vecLen( axis ) * 0.62, 150 * k );
	if( len < 10 * k || vecLen( across ) < 8 * k )
		return;
	const dir = vecUnit( axis );
	const sign = value === 'left' || value === 'up' ? -1 : 1;
	const head = Math.min( 9 * k, len * 0.32 );
	if( value === 'mirror-h' || value === 'mirror-v' )
	{
		// From the centre outwards, both ways, with a bar where it starts.
		const half = len / 2;
		const a = [ c[ 0 ] - dir[ 0 ] * half, c[ 1 ] - dir[ 1 ] * half ];
		const b = [ c[ 0 ] + dir[ 0 ] * half, c[ 1 ] + dir[ 1 ] * half ];
		drawShaft( c, a, !explicit );
		drawShaft( c, b, !explicit );
		drawArrowHead( a, [ -dir[ 0 ], -dir[ 1 ] ], head );
		drawArrowHead( b, dir, head );
		const bar = vecUnit( across );
		const bl = Math.min( 7 * k, vecLen( across ) * 0.25 );
		drawShaft( [ c[ 0 ] - bar[ 0 ] * bl, c[ 1 ] - bar[ 1 ] * bl ], [ c[ 0 ] + bar[ 0 ] * bl, c[ 1 ] + bar[ 1 ] * bl ], false );
		return;
	}
	const d = [ dir[ 0 ] * sign, dir[ 1 ] * sign ];
	const from = [ c[ 0 ] - d[ 0 ] * len / 2, c[ 1 ] - d[ 1 ] * len / 2 ];
	const to = [ c[ 0 ] + d[ 0 ] * len / 2, c[ 1 ] + d[ 1 ] * len / 2 ];
	drawShaft( from, to, !explicit );
	drawArrowHead( to, d, head );
}

// Outliner: the line's run around the inside of the slice, from its start
// corner (v0, the first XML vertex -- where the plugin starts it) clockwise
// or counter-clockwise ON SCREEN, or both ways at once for mirrored. Drawn on
// a copy of the quad pulled in towards the centre, so it reads as "inside".
function drawOutlinerGlyph( pts, value, explicit )
{
	const k = devicePixelRatio;
	const c = polygonCentroid( pts );
	const inset = pts.map( p => [ c[ 0 ] + ( p[ 0 ] - c[ 0 ] ) * 0.7, c[ 1 ] + ( p[ 1 ] - c[ 1 ] ) * 0.7 ] );
	const xs = inset.map( p => p[ 0 ] ), ys = inset.map( p => p[ 1 ] );
	// Too thin to hold a run around its inside: drawn as nothing rather than
	// as a smear; the hover tag, the readout and the list still say it.
	if( Math.min( Math.max( ...xs ) - Math.min( ...xs ), Math.max( ...ys ) - Math.min( ...ys ) ) < 7 * k )
		return;
	// y runs down on the canvas, so a positive shoelace sum is clockwise on
	// screen -- the same normalisation the shader applies to `t`.
	let area2 = 0;
	for( let i = 0; i < 4; ++i )
	{
		const a = inset[ i ], b = inset[ ( i + 1 ) % 4 ];
		area2 += a[ 0 ] * b[ 1 ] - b[ 0 ] * a[ 1 ];
	}
	const cwOrder = area2 >= 0 ? [ 0, 1, 2, 3 ] : [ 0, 3, 2, 1 ];
	const order = value === 'ccw' ? [ 0, cwOrder[ 3 ], cwOrder[ 2 ], cwOrder[ 1 ] ] : cwOrder;
	const perimeter = [ 0, 1, 2, 3 ].reduce( ( sum, i ) => sum + vecLen( vecSub( inset[ ( i + 1 ) % 4 ], inset[ i ] ) ), 0 );

	// Walks `fraction` of the perimeter along `seq` (vertex indices, closed),
	// draws it, and puts the arrowhead on its end.
	function run( seq, fraction )
	{
		let left = perimeter * fraction;
		const path = [ inset[ seq[ 0 ] ] ];
		let lastDir = [ 1, 0 ];
		for( let i = 0; i < 4 && left > 0; ++i )
		{
			const a = inset[ seq[ i ] ], b = inset[ seq[ ( i + 1 ) % 4 ] ];
			const edge = vecSub( b, a );
			const l = vecLen( edge );
			lastDir = edge;
			if( l <= left )
			{
				path.push( b );
				left -= l;
			}
			else
			{
				const t = left / l;
				path.push( [ a[ 0 ] + edge[ 0 ] * t, a[ 1 ] + edge[ 1 ] * t ] );
				left = 0;
			}
		}
		ctx.save();
		if( !explicit )
			ctx.setLineDash( [ 5 * k, 4 * k ] );
		ctx.beginPath();
		ctx.moveTo( path[ 0 ][ 0 ], path[ 0 ][ 1 ] );
		for( let i = 1; i < path.length; ++i )
			ctx.lineTo( path[ i ][ 0 ], path[ i ][ 1 ] );
		ctx.stroke();
		ctx.restore();
		drawArrowHead( path[ path.length - 1 ], lastDir, Math.min( 9 * k, perimeter * 0.06 ) );
	}

	if( value === 'mirrored' )
	{
		run( cwOrder, 0.44 );
		run( [ 0, cwOrder[ 3 ], cwOrder[ 2 ], cwOrder[ 1 ] ], 0.44 );
	}
	else
	{
		run( order, 0.62 );
	}
	// The start corner, so a rotated slice says where its line begins.
	ctx.save();
	ctx.fillStyle = explicit ? DIR_STAGE.set : DIR_STAGE.auto;
	ctx.beginPath();
	ctx.arc( inset[ 0 ][ 0 ], inset[ 0 ][ 1 ], 3 * k, 0, Math.PI * 2 );
	ctx.fill();
	ctx.restore();
}

// Called by render() in Directions mode, after the slices are drawn
// (`ordered` = visibleSlicesBigToSmall, canvas-space points).
function drawDirections( ordered )
{
	const k = devicePixelRatio;
	const centreX = outlinerWallCentreX();
	ctx.save();
	ctx.lineCap = 'round';
	ctx.lineJoin = 'round';
	for( const { s, pts } of ordered )
	{
		if( pts.length < 4 )
			continue;
		const stored = sliceDirection( s.sliceName )[ dirUi.target ];
		const explicit = stored !== 'auto';
		const value = resolvedDirection( s, dirUi.target, stored, centreX );
		ctx.strokeStyle = explicit ? DIR_STAGE.set : DIR_STAGE.auto;
		ctx.lineWidth = ( explicit ? 2.75 : 1.75 ) * k;
		if( dirUi.target === 'outliner' )
			drawOutlinerGlyph( pts, value, explicit );
		else
			drawWiperGlyph( pts, value, explicit );
	}
	ctx.restore();

	// Selection: a white outline and wash, the selection look everywhere on
// the canvas (mint means lit).
	ctx.save();
	ctx.strokeStyle = STAGE.select;
	ctx.lineWidth = 2.5 * k;
	for( const { s, pts } of ordered )
	{
		if( !dirUi.selection.has( s.sliceName ) )
			continue;
		ctx.beginPath();
		ctx.moveTo( pts[ 0 ][ 0 ], pts[ 0 ][ 1 ] );
		for( let i = 1; i < pts.length; ++i )
			ctx.lineTo( pts[ i ][ 0 ], pts[ i ][ 1 ] );
		ctx.closePath();
		ctx.fillStyle = STAGE.selectFill;
		ctx.fill();
		ctx.stroke();
	}
	const b = dirUi.box;
	if( b && b.active )
	{
		ctx.setLineDash( [ 6 * k, 4 * k ] );
		ctx.lineWidth = 1.5 * k;
		ctx.fillStyle = STAGE.selectFill;
		ctx.fillRect( b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0 );
		ctx.strokeRect( b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0 );
	}
	ctx.restore();
}

function directionBoxCaught( b )
{
	const minX = Math.min( b.x0, b.x1 ), maxX = Math.max( b.x0, b.x1 );
	const minY = Math.min( b.y0, b.y1 ), maxY = Math.max( b.y0, b.y1 );
	const caught = [];
	for( const s of directionSelectable() )
	{
		const pts = transformedVertices( s );
		if( !pts )
			continue;
		const [ cx, cy ] = polygonCentroid( pts );
		if( cx >= minX && cx <= maxX && cy >= minY && cy <= maxY )
			caught.push( s.sliceName );
	}
	return caught;
}

// ---------------------------------------------------------------------------
// Mouse: click cycles, ⇧-click and a box select, right-click opens the menu
// ---------------------------------------------------------------------------

document.getElementById( 'stageCanvas' ).addEventListener( 'mousedown', ( ev ) => {
	if( state.mode !== 'directions' || ev.button !== 0 )
		return;
	// ⌃-click is a right-click on a Mac; the contextmenu handler has it.
	if( ev.ctrlKey )
		return;
	ev.preventDefault();
	closeDirectionMenu();
	const [ x, y ] = canvasPoint( ev );
	const hit = hitTestSlice( x, y );
	if( hit && ev.shiftKey )
	{
		const next = new Set( dirUi.selection );
		if( next.has( hit.sliceName ) )
			next.delete( hit.sliceName );
		else
			next.add( hit.sliceName );
		setDirectionSelection( [ ...next ] );
		return;
	}
	if( hit )
	{
		cycleDirectionAt( hit );
		return;
	}
	dirUi.box = { x0: x, y0: y, x1: x, y1: y, active: false, additive: ev.shiftKey, base: [ ...dirUi.selection ] };
} );

window.addEventListener( 'mousemove', ( ev ) => {
	const b = dirUi.box;
	if( !b )
		return;
	const [ x, y ] = canvasPoint( ev );
	b.x1 = x;
	b.y1 = y;
	if( !b.active && Math.hypot( x - b.x0, y - b.y0 ) < kLassoThresholdPx * devicePixelRatio )
		return;
	b.active = true;
	scheduleRender();
} );

window.addEventListener( 'mouseup', () => {
	const b = dirUi.box;
	if( !b )
		return;
	dirUi.box = null;
	if( !b.active )
	{
		// A click on empty wall clears the selection (⇧ keeps it).
		if( !b.additive )
			setDirectionSelection( [] );
		return;
	}
	const caught = directionBoxCaught( b );
	setDirectionSelection( b.additive ? [ ...new Set( b.base.concat( caught ) ) ] : caught );
} );

document.getElementById( 'stageCanvas' ).addEventListener( 'contextmenu', ( ev ) => {
	if( state.mode !== 'directions' )
		return;
	ev.preventDefault();
	const [ x, y ] = canvasPoint( ev );
	const hit = hitTestSlice( x, y );
	if( !hit )
	{
		closeDirectionMenu();
		return;
	}
	// On a slice that is part of the selection, the menu sets the whole
	// selection; on any other slice, that slice alone.
	const names = dirUi.selection.has( hit.sliceName ) ? [ ...dirUi.selection ] : [ hit.sliceName ];
	openDirectionMenu( ev, names );
} );

// The in-page menu: both plugins side by side, the current value of each
// ticked (none when the slices it applies to disagree).
function openDirectionMenu( ev, names )
{
	closeDirectionMenu();
	const stage = document.getElementById( 'stage' );
	const menu = document.createElement( 'div' );
	menu.className = 'menu-panel dir-menu';
	menu.setAttribute( 'role', 'menu' );
	menu.setAttribute( 'aria-label', names.length === 1 ? `Direction of ${ names[ 0 ] }` : `Direction of ${ names.length } slices` );
	const title = document.createElement( 'p' );
	title.className = 'dir-menu-title';
	title.textContent = names.length === 1 ? names[ 0 ] : `${ names.length } selected slices`;
	menu.appendChild( title );
	const cols = document.createElement( 'div' );
	cols.className = 'dir-menu-cols';
	let firstFocus = null;
	for( const target of [ 'wiper', 'outliner' ] )
	{
		const col = document.createElement( 'div' );
		col.className = 'dir-menu-col';
		col.setAttribute( 'role', 'group' );
		col.setAttribute( 'aria-label', DIRECTION_TARGETS[ target ].word );
		const head = document.createElement( 'p' );
		head.className = 'dir-menu-head';
		head.textContent = DIRECTION_TARGETS[ target ].word;
		col.appendChild( head );
		const values = new Set( names.map( n => sliceDirection( n )[ target ] ) );
		const current = values.size === 1 ? [ ...values ][ 0 ] : null;
		for( const value of DIRECTION_TARGETS[ target ].values )
		{
			const btn = document.createElement( 'button' );
			btn.type = 'button';
			btn.setAttribute( 'role', 'menuitemradio' );
			btn.setAttribute( 'aria-checked', value === current ? 'true' : 'false' );
			if( value === current )
				btn.classList.add( 'current' );
			btn.innerHTML = `${ iconHtml( `dir-${ value }` ) }<span>${ escapeHtml( DIRECTION_WORDS[ value ] ) }</span>`;
			btn.addEventListener( 'click', () => {
				closeDirectionMenu();
				applyDirection( names, target, value );
			} );
			col.appendChild( btn );
			if( !firstFocus && ( value === current || target === dirUi.target ) )
				firstFocus = btn;
		}
		cols.appendChild( col );
	}
	menu.appendChild( cols );
	stage.appendChild( menu );
	// At the pointer, kept inside the stage.
	const r = stage.getBoundingClientRect();
	const w = menu.offsetWidth || 320, h = menu.offsetHeight || 300;
	const left = Math.max( 4, Math.min( ev.clientX - r.left, r.width - w - 4 ) );
	const top = Math.max( 4, Math.min( ev.clientY - r.top, r.height - h - 4 ) );
	menu.style.left = `${ left }px`;
	menu.style.top = `${ top }px`;
	dirUi.menu = menu;
	if( firstFocus )
		firstFocus.focus();
}

function closeDirectionMenu()
{
	if( dirUi.menu )
	{
		dirUi.menu.remove();
		dirUi.menu = null;
	}
}

window.addEventListener( 'mousedown', ( ev ) => {
	if( dirUi.menu && !( ev.target && ev.target.closest && ev.target.closest( '.dir-menu' ) ) )
		closeDirectionMenu();
} );

// Esc closes the menu, then clears the selection; ⌘A selects every slice the
// plugins see. Arrow keys move inside the menu. Only in this mode, never while
// typing or behind a dialog -- app.js's step keys stand aside here.
window.addEventListener( 'keydown', ( ev ) => {
	if( state.mode !== 'directions' || isDialogOpen() || isTypingTarget( ev.target ) )
		return;
	if( ev.key === 'Escape' )
	{
		if( dirUi.menu )
		{
			ev.preventDefault();
			closeDirectionMenu();
		}
		else if( dirUi.selection.size > 0 )
		{
			ev.preventDefault();
			setDirectionSelection( [] );
		}
		return;
	}
	if( dirUi.menu && ( ev.key === 'ArrowDown' || ev.key === 'ArrowUp' || ev.key === 'ArrowLeft' || ev.key === 'ArrowRight' ) )
	{
		ev.preventDefault();
		const items = [ ...dirUi.menu.querySelectorAll( 'button' ) ];
		const at = items.indexOf( document.activeElement );
		const cols = [ ...dirUi.menu.querySelectorAll( '.dir-menu-col' ) ].map( c => [ ...c.querySelectorAll( 'button' ) ] );
		let next = at;
		if( ev.key === 'ArrowDown' )
			next = ( at + 1 ) % items.length;
		else if( ev.key === 'ArrowUp' )
			next = ( at - 1 + items.length ) % items.length;
		else if( cols.length === 2 )
		{
			// Across: the same row in the other column, or its last item.
			const inFirst = cols[ 0 ].indexOf( document.activeElement );
			const inSecond = cols[ 1 ].indexOf( document.activeElement );
			if( inFirst >= 0 )
				next = items.indexOf( cols[ 1 ][ Math.min( inFirst, cols[ 1 ].length - 1 ) ] );
			else if( inSecond >= 0 )
				next = items.indexOf( cols[ 0 ][ inSecond ] );
		}
		if( items[ next ] )
			items[ next ].focus();
		return;
	}
	if( ( ev.metaKey || ev.ctrlKey ) && !ev.altKey && !ev.shiftKey && ev.key.toLowerCase() === 'a' )
	{
		ev.preventDefault();
		setDirectionSelection( directionSelectable().map( s => s.sliceName ) );
	}
} );

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------

function setDirectionTarget( target )
{
	if( !DIRECTION_TARGETS[ target ] )
		return;
	dirUi.target = target;
	try
	{
		localStorage.setItem( kDirTargetKey, target );
	}
	catch ( e )
	{
		// Per-viewer convenience only.
	}
	renderDirectionsPanel();
	render();
}

function restoreDirectionTarget()
{
	try
	{
		const saved = localStorage.getItem( kDirTargetKey );
		if( saved && DIRECTION_TARGETS[ saved ] )
			dirUi.target = saved;
	}
	catch ( e )
	{
		// Wiper it is.
	}
}

// What the pointer is on, in words -- both plugins, auto said as what it
// resolves to. Shown in the panel because the step bar (and its readout) is
// not on screen in this mode.
function directionReadoutText( name )
{
	const p = project();
	const s = p && p.slices.find( x => x.sliceName === name );
	if( !s )
		return '';
	const d = sliceDirection( name );
	const centreX = outlinerWallCentreX();
	const say = ( target ) => {
		const v = d[ target ];
		const r = resolvedDirection( s, target, v, centreX );
		return v === 'auto' ? `auto (${ DIRECTION_WORDS[ r ].toLowerCase() })` : DIRECTION_WORDS[ v ].toLowerCase();
	};
	return `<b>${ escapeHtml( name ) }</b> · Wiper ${ say( 'wiper' ) } · Outliner ${ say( 'outliner' ) }`;
}

function renderDirectionReadout()
{
	const el = document.getElementById( 'dirReadout' );
	if( !el )
		return;
	const name = hoverSliceName || ( dirUi.selection.size === 1 ? [ ...dirUi.selection ][ 0 ] : null );
	el.innerHTML = name ? directionReadoutText( name ) : ( dirUi.selection.size === 0 ? 'Click a slice to step its direction on, or ⇧-click / drag a box to select slices and set them here. ' : '' ) + 'Point at a slice to see both of its directions.';
}

function renderDirectionsPanel()
{
	const panel = document.getElementById( 'directionsPanel' );
	if( !panel )
		return;
	const p = project();
	const target = dirUi.target;
	const names = new Set( p ? p.slices.map( s => s.sliceName ) : [] );
	// A selection never outlives its slices (a project switch, a Refresh).
	for( const n of [ ...dirUi.selection ] )
		if( !names.has( n ) )
			dirUi.selection.delete( n );

	for( const [ t, id ] of [ [ 'wiper', 'dirTargetWiper' ], [ 'outliner', 'dirTargetOutliner' ] ] )
	{
		const b = document.getElementById( id );
		b.classList.toggle( 'current', t === target );
		b.setAttribute( 'aria-pressed', t === target ? 'true' : 'false' );
	}
	document.getElementById( 'dirTargetNote' ).textContent = target === 'wiper'
		? 'The way the wipe travels, in the slice\'s own orientation. Auto runs along the longer side, left to right or top to bottom. The plugin\'s Swap, Flip and Odd/Even still apply on top.'
		: 'The way the line runs around the slice, from its first corner (the dot). Auto: clockwise right of the wall\'s centre, counter-clockwise left of it, mirrored on it. Flip and Odd/Even still apply on top.';

	const list = projectDirections( p );
	const setCount = list.filter( d => d[ target ] !== 'auto' ).length;
	const countEl = document.getElementById( 'dirSetCount' );
	countEl.innerHTML = `${ setCount }<span class="unit"> set</span>`;
	countEl.title = `${ setCount } slice${ setCount === 1 ? '' : 's' } with a ${ DIRECTION_TARGETS[ target ].word } direction of their own; the rest are on Auto`;

	const sel = [ ...dirUi.selection ];
	const selCount = document.getElementById( 'dirSelCount' );
	selCount.innerHTML = `${ sel.length }<span class="unit"> selected</span>`;
	document.getElementById( 'dirClearSelBtn' ).disabled = sel.length === 0;
	document.getElementById( 'dirResetBtn' ).disabled = sel.length === 0;

	// One button per value of the target plugin, for the selection. The one
	// every selected slice already has is pressed.
	const grid = document.getElementById( 'dirPresetGrid' );
	grid.innerHTML = '';
	grid.classList.toggle( 'one-column', target === 'outliner' );
	const values = new Set( sel.map( n => sliceDirection( n )[ target ] ) );
	const common = values.size === 1 ? [ ...values ][ 0 ] : null;
	for( const value of DIRECTION_TARGETS[ target ].values )
	{
		const b = document.createElement( 'button' );
		b.type = 'button';
		b.className = 'dir-preset' + ( value === common ? ' current' : '' );
		b.disabled = sel.length === 0;
		b.setAttribute( 'aria-pressed', value === common ? 'true' : 'false' );
		b.title = `${ DIRECTION_TARGETS[ target ].word }: ${ DIRECTION_WORDS[ value ] } for the selected slices`;
		b.innerHTML = `${ iconHtml( `dir-${ value }` ) }<span>${ escapeHtml( DIRECTION_BUTTON[ value ] || DIRECTION_WORDS[ value ] ) }</span>`;
		b.setAttribute( 'aria-label', `${ DIRECTION_WORDS[ value ] } for the selected slices` );
		b.addEventListener( 'click', () => applyDirection( [ ...dirUi.selection ], dirUi.target, value ) );
		grid.appendChild( b );
	}

	renderDirectionSliceList();
	renderDirectionReadout();
}

// Every slice the plugins see, with both of its directions. A row is a toggle
// for the selection -- the keyboard way to pick slices, and the place a slice
// too thin to click on the wall can still be reached.
function renderDirectionSliceList()
{
	const ul = document.getElementById( 'dirSliceList' );
	if( !ul )
		return;
	const slices = directionSelectable();
	const key = JSON.stringify( [ slices.map( s => s.sliceName ), projectDirections(), [ ...dirUi.selection ], dirUi.target ] );
	if( key === dirUi.listKey )
		return;// unchanged: keep the focus and the scroll position where they are
	dirUi.listKey = key;
	ul.innerHTML = '';
	const centreX = outlinerWallCentreX();
	for( const s of slices )
	{
		const d = sliceDirection( s.sliceName );
		const li = document.createElement( 'li' );
		const b = document.createElement( 'button' );
		b.type = 'button';
		const selected = dirUi.selection.has( s.sliceName );
		b.className = 'dir-row' + ( selected ? ' selected' : '' );
		b.setAttribute( 'aria-pressed', selected ? 'true' : 'false' );
		const word = ( target ) => {
			const v = d[ target ];
			const auto = v === 'auto';
			const shown = auto ? resolvedDirection( s, target, v, centreX ) : v;
			return `<span class="dir-val${ auto ? ' auto' : '' }${ target === dirUi.target ? ' active' : '' }" title="${ DIRECTION_TARGETS[ target ].word }: ${ auto ? 'Auto (' + DIRECTION_WORDS[ shown ].toLowerCase() + ')' : DIRECTION_WORDS[ v ] }">${ iconHtml( `dir-${ shown }` ) }${ auto ? 'auto' : escapeHtml( DIRECTION_SHORT[ v ] ) }</span>`;
		};
		b.innerHTML = `<span class="dir-name">${ escapeHtml( s.sliceName ) }</span>${ word( 'wiper' ) }${ word( 'outliner' ) }`;
		b.setAttribute( 'aria-label', `${ s.sliceName }: Wiper ${ d.wiper }, Outliner ${ d.outliner }${ selected ? ', selected' : '' }` );
		b.addEventListener( 'click', () => {
			const next = new Set( dirUi.selection );
			if( next.has( s.sliceName ) )
				next.delete( s.sliceName );
			else
				next.add( s.sliceName );
			setDirectionSelection( [ ...next ] );
		} );
		li.appendChild( b );
		ul.appendChild( li );
	}
}

function wireDirectionsPanel()
{
	const on = ( id, type, fn ) => {
		const el = document.getElementById( id );
		if( el )
			el.addEventListener( type, fn );
	};
	on( 'dirTargetWiper', 'click', () => setDirectionTarget( 'wiper' ) );
	on( 'dirTargetOutliner', 'click', () => setDirectionTarget( 'outliner' ) );
	on( 'dirClearSelBtn', 'click', () => setDirectionSelection( [] ) );
	on( 'dirSelectAllBtn', 'click', () => setDirectionSelection( directionSelectable().map( s => s.sliceName ) ) );
	// Both plugins back to Auto for the selection, in one undo step.
	on( 'dirResetBtn', 'click', () => {
		const names = [ ...dirUi.selection ];
		const a = setSliceDirections( names, 'wiper', 'auto' );
		const b = setSliceDirections( names, 'outliner', 'auto' );
		if( a || b )
			afterDirectionEdit();
	} );
}
restoreDirectionTarget();
wireDirectionsPanel();
