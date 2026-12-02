// Envelopes -- the shape of a slice's fade over the final step of a hit.
//
// The plugins (Chaser, Bumper, Random) read each curve as 256 opacity samples
// in every derived plugin file: "envelopes": [{ name, samples }], samples[k] =
// opacity at k/255 through the fading step. Their Envelope dropdown is
// "Linear" (= Sustain/Release, the old fade) followed by these, in this order,
// pinned BY NAME -- so a rename here makes every instance using the old name
// fall back to Linear. The renames below say so.
//
// The editor keeps the curve itself, not the samples: a cubic Bezier through
// anchors, each with an incoming and an outgoing handle. Envelopes are GLOBAL
// (one list shared by every project) and live at the top level of
// ChaserProjects.json; the samples are derived on every save, like the
// generated patterns. See "Editor: Phase B" in Chaser/CLAUDE.md.
//
//   anchor = { x, y, in: [ dx, dy ], out: [ dx, dy ], smooth }
//
// The first anchor sits at x = 0 and the last at x = 1, always: the curve
// must cover the whole step, because the plugins sample all of it.
//
// What you see IS what plays: the curve on screen is drawn from the very 256
// samples written into the plugin files, not from the Bezier, so a handle that
// overshoots 0..1 shows the clamp the plugins will apply.

const kEnvelopeSamples = 256;
const kEnvelopeReservedName = 'Linear';// entry 0 of every plugin's Envelope dropdown

// ---------------------------------------------------------------------------
// Model
// ---------------------------------------------------------------------------

function envAnchor( x, y, inH, outH, smooth )
{
	return { x, y, in: inH || [ 0, 0 ], out: outH || [ 0, 0 ], smooth: !!smooth };
}

// Straight segments between the given points: every handle a third of the way
// along its own segment, which is exactly a line.
function linearEnvelope( name, coords )
{
	const pts = coords.map( ( [ x, y ] ) => envAnchor( x, y, null, null, false ) );
	for( let i = 0; i + 1 < pts.length; ++i )
		makeSegmentLinear( pts, i );
	return { name, points: pts };
}

function makeSegmentLinear( pts, i )
{
	const a = pts[ i ], b = pts[ i + 1 ];
	if( !a || !b )
		return;
	const dx = ( b.x - a.x ) / 3, dy = ( b.y - a.y ) / 3;
	a.out = [ dx, dy ];
	b.in = [ -dx, -dy ];
	a.smooth = false;
	b.smooth = false;
}

// A few curves to start from, offered only when ChaserProjects.json has no
// envelopes key at all -- deleting every curve is a choice, and they do not
// come back behind your back.
function starterEnvelopes()
{
	return [
		linearEnvelope( 'Linear fall', [ [ 0, 1 ], [ 1, 0 ] ] ),
		{
			name: 'Punch',
			points: [
				envAnchor( 0, 1, null, [ 0.06, -0.78 ], false ),
				envAnchor( 1, 0, [ -0.62, 0 ], null, false ),
			],
		},
		{
			name: 'Slow fade',
			points: [
				envAnchor( 0, 1, null, [ 0.42, 0 ], false ),
				envAnchor( 1, 0, [ -0.42, 0 ], null, false ),
			],
		},
		linearEnvelope( 'Double flash', [ [ 0, 1 ], [ 0.18, 1 ], [ 0.2, 0 ], [ 0.38, 0 ], [ 0.4, 1 ], [ 0.58, 1 ], [ 0.6, 0 ], [ 1, 0 ] ] ),
	];
}

function finiteOr( v, fallback )
{
	return typeof v === 'number' && isFinite( v ) ? v : fallback;
}

// Whatever ChaserProjects.json holds, as a valid envelope or null. Endpoints
// are forced onto x = 0 and x = 1 and the anchors into x order, so a file
// edited by hand cannot hand the sampler a curve that runs backwards.
function normaliseEnvelope( raw )
{
	if( !raw || typeof raw !== 'object' || typeof raw.name !== 'string' || !raw.name.trim() || !Array.isArray( raw.points ) )
		return null;
	const pts = raw.points
		.filter( p => p && typeof p === 'object' )
		.map( p => envAnchor(
			Math.min( 1, Math.max( 0, finiteOr( p.x, 0 ) ) ),
			Math.min( 1, Math.max( 0, finiteOr( p.y, 0 ) ) ),
			Array.isArray( p.in ) ? [ Math.min( 0, finiteOr( p.in[ 0 ], 0 ) ), finiteOr( p.in[ 1 ], 0 ) ] : [ 0, 0 ],
			Array.isArray( p.out ) ? [ Math.max( 0, finiteOr( p.out[ 0 ], 0 ) ), finiteOr( p.out[ 1 ], 0 ) ] : [ 0, 0 ],
			p.smooth ) )
		.sort( ( a, b ) => a.x - b.x );
	if( pts.length < 2 )
		return null;
	pts[ 0 ].x = 0;
	pts[ pts.length - 1 ].x = 1;
	return { name: raw.name.trim(), points: pts };
}

function loadEnvelopes( raw )
{
	// Absent (a file from before envelopes existed): the starters. Present,
	// even empty: exactly what is there.
	if( !Array.isArray( raw ) )
		return starterEnvelopes();
	const seen = new Set();
	const out = [];
	for( const r of raw )
	{
		const e = normaliseEnvelope( r );
		// The plugins pin by name and drop a repeated one, so the editor
		// must never hold two either.
		if( !e || seen.has( e.name ) || e.name === kEnvelopeReservedName )
			continue;
		seen.add( e.name );
		out.push( e );
	}
	return out;
}

// ---------------------------------------------------------------------------
// Sampling -- the one function both the plugin files and the preview use
// ---------------------------------------------------------------------------

// The four control points of segment i, with the handles' x clamped so the
// segment's x(t) can only move forward: x0 <= x1 <= x2 <= x3 makes the
// derivative of x(t) non-negative everywhere, so every x has exactly one y
// and the curve can be sampled by x. Drawing and sampling both use this, so
// what a too-long handle does on screen is what it does in the plugin.
function segmentControls( pts, i )
{
	const a = pts[ i ], b = pts[ i + 1 ];
	const x0 = a.x, x3 = b.x;
	let x1 = Math.min( x3, Math.max( x0, a.x + a.out[ 0 ] ) );
	let x2 = Math.min( x3, Math.max( x0, b.x + b.in[ 0 ] ) );
	if( x1 > x2 )
		x1 = x2 = ( x1 + x2 ) / 2;
	return [ [ x0, a.y ], [ x1, a.y + a.out[ 1 ] ], [ x2, b.y + b.in[ 1 ] ], [ x3, b.y ] ];
}

function bezierAt( c, t )
{
	const u = 1 - t;
	const w0 = u * u * u, w1 = 3 * u * u * t, w2 = 3 * u * t * t, w3 = t * t * t;
	return [
		w0 * c[ 0 ][ 0 ] + w1 * c[ 1 ][ 0 ] + w2 * c[ 2 ][ 0 ] + w3 * c[ 3 ][ 0 ],
		w0 * c[ 0 ][ 1 ] + w1 * c[ 1 ][ 1 ] + w2 * c[ 2 ][ 1 ] + w3 * c[ 3 ][ 1 ],
	];
}

// t on segment c where x(t) = x. Bisection: x(t) is monotone (see
// segmentControls), so it always converges, including on flat stretches where
// Newton would stall.
function bezierTAtX( c, x )
{
	let lo = 0, hi = 1;
	for( let k = 0; k < 40; ++k )
	{
		const mid = ( lo + hi ) / 2;
		if( bezierAt( c, mid )[ 0 ] < x )
			lo = mid;
		else
			hi = mid;
	}
	return ( lo + hi ) / 2;
}

function envelopeSegmentAt( pts, x )
{
	for( let i = 0; i + 1 < pts.length; ++i )
		if( x <= pts[ i + 1 ].x )
			return i;
	return pts.length - 2;
}

function envelopeValueAt( env, x )
{
	const pts = env.points;
	const i = envelopeSegmentAt( pts, x );
	const c = segmentControls( pts, i );
	if( c[ 3 ][ 0 ] - c[ 0 ][ 0 ] <= 1e-9 )
		return c[ 3 ][ 1 ];// a vertical step: take the far side
	return bezierAt( c, bezierTAtX( c, x ) )[ 1 ];
}

// 256 samples, x = k/255, clamped to 0..1 like the plugins clamp them, and
// rounded to 4 decimals: invisible on a wall, and it keeps a dozen projects'
// files (each carries every curve) small.
function sampleEnvelopeCurve( env, count )
{
	const n = count || kEnvelopeSamples;
	const out = new Array( n );
	for( let k = 0; k < n; ++k )
	{
		const v = Math.min( 1, Math.max( 0, envelopeValueAt( env, k / ( n - 1 ) ) ) );
		out[ k ] = Math.round( v * 10000 ) / 10000;
	}
	return out;
}

// SampleEnvelope() in SequenceFileParser.cpp, line for line: linear between
// the samples, t clamped to 0..1. The preview plays curves through this, so it
// interpolates exactly what the plugin interpolates.
function sampleEnvelopeAt( samples, t )
{
	const n = samples.length;
	if( n === 0 )
		return 0;
	if( n === 1 )
		return samples[ 0 ];
	if( !( t > 0 ) )
		t = 0;
	if( t > 1 )
		t = 1;
	const x = t * ( n - 1 );
	const i = Math.min( Math.floor( x ), n - 2 );
	const frac = x - i;
	return samples[ i ] + ( samples[ i + 1 ] - samples[ i ] ) * frac;
}

// What every derived plugin file gets. Sent once per save; server.py merges it
// into each file (see clean_plugin_envelopes there for why not per project).
function pluginEnvelopesPayload()
{
	return state.envelopes.map( e => ( { name: e.name, samples: sampleEnvelopeCurve( e ) } ) );
}

function envelopeByName( name )
{
	return state.envelopes.find( e => e.name === name ) || null;
}

function uniqueEnvelopeName( base, except )
{
	const taken = new Set( state.envelopes.filter( e => e !== except ).map( e => e.name ) );
	const isFree = n => n && !taken.has( n ) && n !== kEnvelopeReservedName;
	if( isFree( base ) )
		return base;
	for( let i = 2; ; ++i )
	{
		const candidate = `${ base || 'Envelope' } ${ i }`;
		if( isFree( candidate ) )
			return candidate;
	}
}

// ---------------------------------------------------------------------------
// Editor state (navigation, not document: never in an undo snapshot)
// ---------------------------------------------------------------------------

// The curve the Play preview fades with, by name ('' = Linear). A per-viewer
// convenience like the other preview fields: localStorage, never the document.
let previewEnvelopeName = '';

const envUi = {
	index: 0,
	selected: new Set(),// anchor indices
	drag: null,
	box: null,
	hover: null,// { kind, i, side }
	menu: null,
};

const envCanvas = document.getElementById( 'envCanvas' );
const envCtx = envCanvas && envCanvas.getContext ? envCanvas.getContext( '2d' ) : null;

function currentEnvelope()
{
	return state.envelopes[ envUi.index ] || null;
}

function envDpr()
{
	const rect = envCanvas.getBoundingClientRect();
	return rect.width > 0 ? envCanvas.width / rect.width : devicePixelRatio;
}

// The graph's box on the canvas, in backing-store pixels. Left room for the
// opacity labels, bottom room for the time labels.
function envGraphRect()
{
	const k = envDpr();
	const left = 64 * k, right = 28 * k, top = 28 * k, bottom = 52 * k;
	return { x: left, y: top, w: Math.max( 10, envCanvas.width - left - right ), h: Math.max( 10, envCanvas.height - top - bottom ), k };
}

function envToPx( x, y, g )
{
	return [ g.x + x * g.w, g.y + ( 1 - y ) * g.h ];
}

function envFromPx( px, py, g )
{
	return [ ( px - g.x ) / g.w, 1 - ( py - g.y ) / g.h ];
}

function envPoint( ev )
{
	const rect = envCanvas.getBoundingClientRect();
	const sx = rect.width > 0 ? envCanvas.width / rect.width : devicePixelRatio;
	const sy = rect.height > 0 ? envCanvas.height / rect.height : devicePixelRatio;
	return [ ( ev.clientX - rect.left ) * sx, ( ev.clientY - rect.top ) * sy ];
}

function resizeEnvCanvas()
{
	if( !envCanvas || !envCanvas.clientWidth )
		return;
	envCanvas.width = envCanvas.clientWidth * devicePixelRatio;
	envCanvas.height = envCanvas.clientHeight * devicePixelRatio;
	renderEnvelopeCanvas();
}

// Handles shown: the outgoing one of every anchor but the last, the incoming
// one of every anchor but the first.
function envHandlePx( pts, i, side, g )
{
	const a = pts[ i ];
	const h = side === 'in' ? a.in : a.out;
	return envToPx( a.x + h[ 0 ], a.y + h[ 1 ], g );
}

function envHitTest( px, py )
{
	const env = currentEnvelope();
	if( !env )
		return null;
	const g = envGraphRect();
	const pts = env.points;
	const near = ( [ x, y ], r ) => Math.hypot( x - px, y - py ) <= r * g.k;
	for( let i = 0; i < pts.length; ++i )
		if( near( envToPx( pts[ i ].x, pts[ i ].y, g ), 9 ) )
			return { kind: 'anchor', i };
	for( let i = 0; i < pts.length; ++i )
	{
		if( i > 0 && near( envHandlePx( pts, i, 'in', g ), 8 ) )
			return { kind: 'handle', i, side: 'in' };
		if( i < pts.length - 1 && near( envHandlePx( pts, i, 'out', g ), 8 ) )
			return { kind: 'handle', i, side: 'out' };
	}
	const [ x ] = envFromPx( px, py, g );
	if( x >= 0 && x <= 1 )
	{
		const y = Math.min( 1, Math.max( 0, envelopeValueAt( env, x ) ) );
		const [ , cy ] = envToPx( x, y, g );
		if( Math.abs( cy - py ) <= 8 * g.k )
			return { kind: 'curve', i: envelopeSegmentAt( pts, x ), x };
	}
	return null;
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

function renderEnvelopeCanvas()
{
	if( !envCtx || state.mode !== 'envelopes' )
		return;
	const c = envCtx;
	const g = envGraphRect();
	const k = g.k;
	c.clearRect( 0, 0, envCanvas.width, envCanvas.height );

	const env = currentEnvelope();
	if( !env )
	{
		c.fillStyle = STAGE.message;
		c.font = `500 ${ 17 * k }px ${ STAGE.font }`;
		c.textAlign = 'center';
		c.textBaseline = 'middle';
		c.fillText( 'No envelopes. New makes one.', envCanvas.width / 2, envCanvas.height / 2 );
		return;
	}

	// The grid: tenths faint, halves stronger, the frame strongest. Snapping
	// lands on the twentieths between them.
	for( let i = 0; i <= 10; ++i )
	{
		const strong = i === 0 || i === 10;
		const half = i === 5;
		c.strokeStyle = strong ? STAGE.offEdge : half ? STAGE.gridHalf : STAGE.grid;
		c.lineWidth = ( strong ? 1.5 : 1 ) * k;
		const [ x ] = envToPx( i / 10, 0, g );
		const [ , y ] = envToPx( 0, i / 10, g );
		c.beginPath();
		c.moveTo( x, g.y );
		c.lineTo( x, g.y + g.h );
		c.moveTo( g.x, y );
		c.lineTo( g.x + g.w, y );
		c.stroke();
	}

	c.fillStyle = STAGE.message;
	c.font = `600 ${ 13 * k }px ${ STAGE.font }`;
	c.textBaseline = 'middle';
	c.textAlign = 'right';
	for( const v of [ 0, 0.5, 1 ] )
		c.fillText( `${ Math.round( v * 100 ) }%`, g.x - 10 * k, envToPx( 0, v, g )[ 1 ] );
	// Time runs through the ONE final step of a hit (after any Echoes hold);
	// the plugins switch the slice off when that step ends, whatever the
	// curve's last level -- so the right edge says so.
	c.textBaseline = 'top';
	c.textAlign = 'left';
	c.fillText( 'Final step starts', g.x, g.y + g.h + 10 * k );
	c.textAlign = 'center';
	c.fillText( 'Half way', g.x + g.w / 2, g.y + g.h + 10 * k );
	c.textAlign = 'right';
	c.fillText( 'Step ends: off', g.x + g.w, g.y + g.h + 10 * k );

	// The curve, from the samples the plugins will read.
	const samples = sampleEnvelopeCurve( env );
	c.beginPath();
	samples.forEach( ( v, i ) => {
		const [ x, y ] = envToPx( i / ( samples.length - 1 ), v, g );
		if( i === 0 )
			c.moveTo( x, y );
		else
			c.lineTo( x, y );
	} );
	c.save();
	c.lineTo( g.x + g.w, g.y + g.h );
	c.lineTo( g.x, g.y + g.h );
	c.closePath();
	// Mint means lit, and the area under the curve is how lit the slice is --
	// the one place this mode spends it.
	c.fillStyle = STAGE.litWash;
	c.fill();
	c.restore();
	c.beginPath();
	samples.forEach( ( v, i ) => {
		const [ x, y ] = envToPx( i / ( samples.length - 1 ), v, g );
		if( i === 0 )
			c.moveTo( x, y );
		else
			c.lineTo( x, y );
	} );
	c.strokeStyle = STAGE.on;
	c.lineWidth = 2.5 * k;
	c.lineJoin = 'round';
	c.stroke();

	// Handles, then anchors on top.
	const pts = env.points;
	c.lineWidth = 1.25 * k;
	for( let i = 0; i < pts.length; ++i )
	{
		const [ ax, ay ] = envToPx( pts[ i ].x, pts[ i ].y, g );
		for( const side of [ 'in', 'out' ] )
		{
			if( ( side === 'in' && i === 0 ) || ( side === 'out' && i === pts.length - 1 ) )
				continue;
			const h = side === 'in' ? pts[ i ].in : pts[ i ].out;
			if( Math.abs( h[ 0 ] ) < 1e-6 && Math.abs( h[ 1 ] ) < 1e-6 )
				continue;
			const [ hx, hy ] = envHandlePx( pts, i, side, g );
			const hot = envUi.hover && envUi.hover.kind === 'handle' && envUi.hover.i === i && envUi.hover.side === side;
			c.strokeStyle = STAGE.handleLine;
			c.beginPath();
			c.moveTo( ax, ay );
			c.lineTo( hx, hy );
			c.stroke();
			c.fillStyle = hot ? STAGE.labelOff : STAGE.handle;
			c.beginPath();
			c.arc( hx, hy, ( hot ? 5 : 4 ) * k, 0, Math.PI * 2 );
			c.fill();
		}
	}
	for( let i = 0; i < pts.length; ++i )
	{
		const [ ax, ay ] = envToPx( pts[ i ].x, pts[ i ].y, g );
		const selected = envUi.selected.has( i );
		const hot = envUi.hover && envUi.hover.kind === 'anchor' && envUi.hover.i === i;
		const r = ( hot ? 6.5 : 5.5 ) * k;
		// Unselected anchors in the secondary ink, selected ones white with
		// a white ring outside the dark keyline -- selection is white on the
		// canvas, as everywhere (mint is the curve: how lit the slice is).
		c.fillStyle = selected ? STAGE.select : hot ? STAGE.labelOff : STAGE.handle;
		c.strokeStyle = STAGE.gap;
		c.lineWidth = 2 * k;
		// Endpoints are drawn as bars: they only move up and down.
		const bar = i === 0 || i === pts.length - 1;
		const hw = bar ? r * 0.7 : r, hh = bar ? r * 1.3 : r;
		c.fillRect( ax - hw, ay - hh, hw * 2, hh * 2 );
		c.strokeRect( ax - hw, ay - hh, hw * 2, hh * 2 );
		if( selected )
		{
			const o = 3 * k;
			c.save();
			c.strokeStyle = STAGE.select;
			c.lineWidth = 1.5 * k;
			c.strokeRect( ax - hw - o, ay - hh - o, ( hw + o ) * 2, ( hh + o ) * 2 );
			c.restore();
		}
	}

	if( envUi.box )
	{
		const b = envUi.box;
		c.save();
		c.strokeStyle = STAGE.select;
		c.fillStyle = STAGE.selectFill;
		c.lineWidth = 1.5 * k;
		c.setLineDash( [ 6 * k, 4 * k ] );
		c.fillRect( b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0 );
		c.strokeRect( b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0 );
		c.restore();
	}
}

// ---------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------

const kEnvSnap = 0.05;
const kEnvMinGap = 0.002;

function envSnap( v )
{
	return Math.round( v / kEnvSnap ) * kEnvSnap;
}

function afterEnvelopeEdit()
{
	renderEnvelopeCanvas();
	renderAnchorFields();
	renderEnvelopeList();
	scheduleSave();
}

// Moves anchors so their x order holds and the endpoints stay on 0 and 1.
function clampEnvelopeOrder( pts )
{
	pts[ 0 ].x = 0;
	pts[ pts.length - 1 ].x = 1;
	for( let i = 1; i < pts.length - 1; ++i )
	{
		const lo = pts[ i - 1 ].x + kEnvMinGap;
		const hi = pts[ i + 1 ].x - kEnvMinGap;
		pts[ i ].x = Math.min( Math.max( pts[ i ].x, lo ), Math.max( lo, hi ) );
	}
	for( const p of pts )
		p.y = Math.min( 1, Math.max( 0, p.y ) );
}

// Double-click on the curve: a new anchor exactly where the curve already is,
// splitting that segment with de Casteljau so the shape does not move at all.
function insertEnvelopeAnchor( x )
{
	const env = currentEnvelope();
	if( !env )
		return;
	const pts = env.points;
	const i = envelopeSegmentAt( pts, x );
	if( x - pts[ i ].x < kEnvMinGap * 2 || pts[ i + 1 ].x - x < kEnvMinGap * 2 )
		return;
	const c = segmentControls( pts, i );
	const t = bezierTAtX( c, x );
	const lerp = ( p, q ) => [ p[ 0 ] + ( q[ 0 ] - p[ 0 ] ) * t, p[ 1 ] + ( q[ 1 ] - p[ 1 ] ) * t ];
	const p01 = lerp( c[ 0 ], c[ 1 ] ), p12 = lerp( c[ 1 ], c[ 2 ] ), p23 = lerp( c[ 2 ], c[ 3 ] );
	const p012 = lerp( p01, p12 ), p123 = lerp( p12, p23 );
	const s = lerp( p012, p123 );
	const y = Math.min( 1, Math.max( 0, s[ 1 ] ) );
	pts[ i ].out = [ p01[ 0 ] - c[ 0 ][ 0 ], p01[ 1 ] - c[ 0 ][ 1 ] ];
	pts[ i + 1 ].in = [ p23[ 0 ] - c[ 3 ][ 0 ], p23[ 1 ] - c[ 3 ][ 1 ] ];
	pts.splice( i + 1, 0, envAnchor( s[ 0 ], y, [ p012[ 0 ] - s[ 0 ], p012[ 1 ] - s[ 1 ] ], [ p123[ 0 ] - s[ 0 ], p123[ 1 ] - s[ 1 ] ], true ) );
	envUi.selected = new Set( [ i + 1 ] );
	afterEnvelopeEdit();
}

// Endpoints cannot go: the curve has to span the whole step.
function deleteEnvelopeAnchors( indices )
{
	const env = currentEnvelope();
	if( !env )
		return false;
	const drop = [ ...indices ].filter( i => i > 0 && i < env.points.length - 1 ).sort( ( a, b ) => b - a );
	if( drop.length === 0 )
		return false;
	for( const i of drop )
		env.points.splice( i, 1 );
	envUi.selected = new Set();
	afterEnvelopeEdit();
	return true;
}

function makeEnvelopeSegmentLinear( i )
{
	const env = currentEnvelope();
	if( !env || i < 0 || i >= env.points.length - 1 )
		return;
	makeSegmentLinear( env.points, i );
	afterEnvelopeEdit();
}

// ---------------------------------------------------------------------------
// Mouse
// ---------------------------------------------------------------------------

if( envCanvas )
{
	envCanvas.addEventListener( 'mousedown', ( ev ) => {
		if( state.mode !== 'envelopes' || ev.button !== 0 )
			return;
		closeEnvelopeMenu();
		const env = currentEnvelope();
		if( !env )
			return;
		ev.preventDefault();
		const [ px, py ] = envPoint( ev );
		const hit = envHitTest( px, py );
		if( hit && hit.kind === 'anchor' )
		{
			if( ev.shiftKey )
			{
				if( envUi.selected.has( hit.i ) )
					envUi.selected.delete( hit.i );
				else
					envUi.selected.add( hit.i );
				renderEnvelopeCanvas();
				renderAnchorFields();
				return;
			}
			if( !envUi.selected.has( hit.i ) )
				envUi.selected = new Set( [ hit.i ] );
			beginUndoGesture();
			envUi.drag = {
				kind: 'anchors',
				lead: hit.i,
				startPx: [ px, py ],
				start: env.points.map( p => [ p.x, p.y ] ),
			};
		}
		else if( hit && hit.kind === 'handle' )
		{
			beginUndoGesture();
			envUi.drag = { kind: 'handle', i: hit.i, side: hit.side, startPx: [ px, py ] };
		}
		else
		{
			envUi.box = null;
			envUi.drag = { kind: 'box', startPx: [ px, py ], additive: ev.shiftKey, base: new Set( envUi.selected ) };
		}
		renderEnvelopeCanvas();
		renderAnchorFields();
	} );

	envCanvas.addEventListener( 'dblclick', ( ev ) => {
		if( state.mode !== 'envelopes' )
			return;
		const [ px, py ] = envPoint( ev );
		const hit = envHitTest( px, py );
		if( hit && hit.kind === 'anchor' )
			deleteEnvelopeAnchors( [ hit.i ] );
		else if( hit && hit.kind === 'curve' )
			insertEnvelopeAnchor( hit.x );
	} );

	envCanvas.addEventListener( 'contextmenu', ( ev ) => {
		if( state.mode !== 'envelopes' )
			return;
		ev.preventDefault();
		const [ px, py ] = envPoint( ev );
		const hit = envHitTest( px, py );
		if( hit && ( hit.kind === 'curve' ) )
			openEnvelopeMenu( ev, hit.i );
		else
			closeEnvelopeMenu();
	} );

	envCanvas.addEventListener( 'mousemove', ( ev ) => {
		if( state.mode !== 'envelopes' || envUi.drag )
			return;
		const [ px, py ] = envPoint( ev );
		const hit = envHitTest( px, py );
		const key = hit ? `${ hit.kind }:${ hit.i }:${ hit.side || '' }` : '';
		const was = envUi.hover ? `${ envUi.hover.kind }:${ envUi.hover.i }:${ envUi.hover.side || '' }` : '';
		envCanvas.style.cursor = !hit ? 'crosshair' : hit.kind === 'curve' ? 'copy' : 'move';
		if( key !== was )
		{
			envUi.hover = hit;
			renderEnvelopeCanvas();
		}
	} );

	envCanvas.addEventListener( 'mouseleave', () => {
		if( envUi.hover && !envUi.drag )
		{
			envUi.hover = null;
			renderEnvelopeCanvas();
		}
	} );
}

window.addEventListener( 'mousemove', ( ev ) => {
	const d = envUi.drag;
	if( !d || state.mode !== 'envelopes' )
		return;
	const env = currentEnvelope();
	if( !env )
		return;
	const g = envGraphRect();
	const [ px, py ] = envPoint( ev );

	if( d.kind === 'box' )
	{
		if( !envUi.box && Math.hypot( px - d.startPx[ 0 ], py - d.startPx[ 1 ] ) < 4 * g.k )
			return;
		const b = { x0: Math.min( d.startPx[ 0 ], px ), y0: Math.min( d.startPx[ 1 ], py ), x1: Math.max( d.startPx[ 0 ], px ), y1: Math.max( d.startPx[ 1 ], py ) };
		envUi.box = b;
		const caught = new Set( d.additive ? d.base : [] );
		env.points.forEach( ( p, i ) => {
			const [ x, y ] = envToPx( p.x, p.y, g );
			if( x >= b.x0 && x <= b.x1 && y >= b.y0 && y <= b.y1 )
				caught.add( i );
		} );
		envUi.selected = caught;
		renderEnvelopeCanvas();
		renderAnchorFields();
		return;
	}

	let dx = ( px - d.startPx[ 0 ] ) / g.w;
	let dy = -( py - d.startPx[ 1 ] ) / g.h;
	// ⇧ keeps the move on one axis, whichever the drag has gone further along.
	if( ev.shiftKey )
	{
		if( Math.abs( dx * g.w ) >= Math.abs( dy * g.h ) )
			dy = 0;
		else
			dx = 0;
	}

	if( d.kind === 'anchors' )
	{
		// Snap the anchor under the pointer to the grid and move the rest of
		// the selection by the same amount. ⌘/Ctrl lets go of the grid.
		const [ lx, ly ] = d.start[ d.lead ];
		let nx = lx + dx, ny = ly + dy;
		if( !( ev.metaKey || ev.ctrlKey ) )
		{
			if( dx !== 0 )
				nx = envSnap( nx );
			if( dy !== 0 )
				ny = envSnap( ny );
		}
		const sdx = nx - lx, sdy = ny - ly;
		env.points.forEach( ( p, i ) => {
			if( !envUi.selected.has( i ) )
				return;
			p.x = d.start[ i ][ 0 ] + sdx;
			p.y = d.start[ i ][ 1 ] + sdy;
		} );
		clampEnvelopeOrder( env.points );
	}
	else if( d.kind === 'handle' )
	{
		const a = env.points[ d.i ];
		let hx = ( px - g.x ) / g.w - a.x;
		let hy = ( 1 - ( py - g.y ) / g.h ) - a.y;
		if( ev.shiftKey )
		{
			if( Math.abs( hx * g.w ) >= Math.abs( hy * g.h ) )
				hy = 0;
			else
				hx = 0;
		}
		// An outgoing handle points forward in time, an incoming one back;
		// anything else would make the curve run backwards.
		hx = d.side === 'out' ? Math.max( 0, hx ) : Math.min( 0, hx );
		if( d.side === 'out' )
			a.out = [ hx, hy ];
		else
			a.in = [ hx, hy ];
		// ⌥ breaks the tangent: from then on the two handles move apart.
		if( ev.altKey )
			a.smooth = false;
		const hasOther = ( d.side === 'out' && d.i > 0 ) || ( d.side === 'in' && d.i < env.points.length - 1 );
		if( a.smooth && hasOther )
		{
			const other = d.side === 'out' ? a.in : a.out;
			const len = Math.hypot( other[ 0 ], other[ 1 ] );
			const mine = Math.hypot( hx, hy );
			if( mine > 1e-9 && len > 1e-9 )
			{
				const mirrored = [ -hx / mine * len, -hy / mine * len ];
				if( d.side === 'out' )
					a.in = mirrored;
				else
					a.out = mirrored;
			}
		}
	}
	renderEnvelopeCanvas();
	renderAnchorFields();
	scheduleSave();
} );

window.addEventListener( 'mouseup', () => {
	const d = envUi.drag;
	if( !d )
		return;
	// A plain click on empty graph (no box drawn, no ⇧) lets go of the
	// selection, as on any canvas; ⇧-click keeps it.
	if( d.kind === 'box' && !envUi.box && !d.additive )
		envUi.selected = new Set();
	envUi.drag = null;
	envUi.box = null;
	if( d.kind !== 'box' )
		endUndoGesture();
	renderEnvelopeCanvas();
	renderAnchorFields();
	renderEnvelopeList();
} );

// The right-click menu on a segment: one action, so one small panel at the
// pointer, in the same menu style as the project menu.
function openEnvelopeMenu( ev, segment )
{
	closeEnvelopeMenu();
	const stage = document.getElementById( 'stage' );
	const menu = document.createElement( 'div' );
	menu.className = 'menu-panel env-menu';
	menu.setAttribute( 'role', 'menu' );
	const r = stage.getBoundingClientRect();
	menu.style.left = `${ ev.clientX - r.left }px`;
	menu.style.top = `${ ev.clientY - r.top }px`;
	const btn = document.createElement( 'button' );
	btn.type = 'button';
	btn.setAttribute( 'role', 'menuitem' );
	btn.textContent = 'Make linear';
	btn.addEventListener( 'click', () => {
		closeEnvelopeMenu();
		makeEnvelopeSegmentLinear( segment );
	} );
	menu.appendChild( btn );
	stage.appendChild( menu );
	envUi.menu = menu;
	btn.focus();
}

function closeEnvelopeMenu()
{
	if( envUi.menu )
	{
		envUi.menu.remove();
		envUi.menu = null;
	}
}

window.addEventListener( 'mousedown', ( ev ) => {
	if( envUi.menu && !( ev.target && ev.target.closest && ev.target.closest( '.env-menu' ) ) )
		closeEnvelopeMenu();
} );

// Delete / Backspace removes the selected anchors (never the endpoints), Esc
// closes the menu or clears the selection. Only in this mode, never while
// typing or behind a dialog -- app.js's step keys stand aside here.
window.addEventListener( 'keydown', ( ev ) => {
	if( state.mode !== 'envelopes' || isDialogOpen() || isTypingTarget( ev.target ) || ev.metaKey || ev.ctrlKey || ev.altKey )
		return;
	if( ev.key === 'Escape' )
	{
		if( envUi.menu )
			closeEnvelopeMenu();
		else if( envUi.selected.size > 0 )
		{
			envUi.selected = new Set();
			renderEnvelopeCanvas();
			renderAnchorFields();
		}
		else
			return;
		ev.preventDefault();
	}
	else if( ( ev.key === 'Delete' || ev.key === 'Backspace' ) && !ev.repeat )
	{
		ev.preventDefault();
		deleteEnvelopeAnchors( envUi.selected );
	}
} );

// ---------------------------------------------------------------------------
// The anchor's numbers, for the value you can't hit with a mouse
// ---------------------------------------------------------------------------

// `force` writes the fields even while one has focus: after a typed value
// was applied (and maybe clamped), the field must show what was stored.
function renderAnchorFields( force )
{
	const xField = document.getElementById( 'envXInput' );
	const yField = document.getElementById( 'envYInput' );
	const note = document.getElementById( 'envAnchorNote' );
	if( !xField || !yField )
		return;
	const env = currentEnvelope();
	const only = env && envUi.selected.size === 1 ? [ ...envUi.selected ][ 0 ] : -1;
	const a = only >= 0 ? env.points[ only ] : null;
	const endpoint = a && ( only === 0 || only === env.points.length - 1 );
	xField.disabled = !a || endpoint;
	yField.disabled = !a;
	const fmt = v => String( Math.round( v * 1000 ) / 1000 );
	if( force || document.activeElement !== xField )
		xField.value = a ? fmt( a.x ) : '';
	if( force || document.activeElement !== yField )
		yField.value = a ? fmt( a.y ) : '';
	if( note )
		note.textContent = !env
			? ''
			: envUi.selected.size > 1
				? `${ envUi.selected.size } anchors selected — drag one to move them all.`
				: !a
					? 'Select an anchor to type its position.'
					: endpoint
						? 'The ends stay at the start and end of the step; only their level moves.'
						: `Anchor ${ only + 1 } of ${ env.points.length }.`;
}

function setAnchorFromField( axis, text )
{
	const env = currentEnvelope();
	if( !env || envUi.selected.size !== 1 )
		return;
	const i = [ ...envUi.selected ][ 0 ];
	const v = parseFloat( text );
	if( !isFinite( v ) )
	{
		renderAnchorFields( true );
		return;
	}
	const a = env.points[ i ];
	if( axis === 'x' )
	{
		if( i === 0 || i === env.points.length - 1 )
			return;
		a.x = v;
	}
	else
		a.y = v;
	clampEnvelopeOrder( env.points );
	afterEnvelopeEdit();
	renderAnchorFields( true );
}

for( const [ id, axis ] of [ [ 'envXInput', 'x' ], [ 'envYInput', 'y' ] ] )
{
	const field = document.getElementById( id );
	if( field )
		field.addEventListener( 'change', () => setAnchorFromField( axis, field.value ) );
}

// ---------------------------------------------------------------------------
// The list (right panel)
// ---------------------------------------------------------------------------

function selectEnvelope( index )
{
	envUi.index = Math.max( 0, Math.min( index, state.envelopes.length - 1 ) );
	envUi.selected = new Set();
	envUi.hover = null;
	closeEnvelopeMenu();
	renderEnvelopeList();
	renderAnchorFields();
	renderEnvelopeCanvas();
}

function renderEnvelopeList()
{
	const list = document.getElementById( 'envelopeList' );
	if( !list )
		return;
	list.innerHTML = '';
	if( envUi.index >= state.envelopes.length )
		envUi.index = Math.max( 0, state.envelopes.length - 1 );
	if( state.envelopes.length === 0 )
	{
		const li = document.createElement( 'li' );
		li.className = 'empty-row';
		li.textContent = 'No envelopes — New makes one. Every plugin keeps Linear.';
		list.appendChild( li );
	}
	state.envelopes.forEach( ( env, i ) => {
		const li = document.createElement( 'li' );
		li.className = 'sequence-row' + ( i === envUi.index ? ' current' : '' );
		if( i === envUi.index )
			li.setAttribute( 'aria-current', 'true' );
		const marker = document.createElement( 'span' );
		marker.className = 'seq-marker-wrap';
		marker.innerHTML = iconHtml( 'chevron', 'seq-marker' );
		const name = document.createElement( 'span' );
		name.className = 'sequence-name';
		name.textContent = env.name;
		name.title = 'Click to edit, double-click to rename';
		const count = document.createElement( 'span' );
		count.className = 'step-count';
		count.innerHTML = `${ env.points.length }<span class="unit"> pts</span>`;
		count.title = `${ env.points.length } anchors`;
		const actions = document.createElement( 'span' );
		actions.className = 'row-actions';
		const rowButton = ( cls, iconName, title, fn, disabled ) => {
			const b = document.createElement( 'button' );
			b.className = cls;
			b.innerHTML = iconHtml( iconName );
			b.title = title;
			b.setAttribute( 'aria-label', `${ title.replace( / \(.*\)$/, '' ) }: ${ env.name }` );
			b.disabled = !!disabled;
			b.addEventListener( 'click', ( ev ) => {
				ev.stopPropagation();
				fn();
			} );
			actions.appendChild( b );
		};
		rowButton( 'row-up', 'up', 'Move up (earlier in the plugins\' Envelope list)', () => moveEnvelope( i, -1 ), i === 0 );
		rowButton( 'row-down', 'down', 'Move down (later in the plugins\' Envelope list)', () => moveEnvelope( i, +1 ), i === state.envelopes.length - 1 );
		rowButton( 'row-dup', 'copy', 'Duplicate this envelope', () => duplicateEnvelope( i ) );
		rowButton( 'row-del', 'x', 'Delete this envelope', () => deleteEnvelope( i ) );
		li.appendChild( marker );
		li.appendChild( name );
		li.appendChild( count );
		li.appendChild( actions );
		li.addEventListener( 'click', () => selectEnvelope( i ) );
		li.addEventListener( 'dblclick', () => renameEnvelope( i ) );
		list.appendChild( li );
	} );
	renderEnvelopeSelect();
}

async function newEnvelope()
{
	const name = await uiPrompt( 'New envelope name:', uniqueEnvelopeName( `Envelope ${ state.envelopes.length + 1 }` ) );
	if( !name || !name.trim() )
		return;
	state.envelopes.push( linearEnvelope( uniqueEnvelopeName( name.trim() ), [ [ 0, 1 ], [ 1, 0 ] ] ) );
	selectEnvelope( state.envelopes.length - 1 );
	scheduleSave();
}

// The plugins remember a curve by its name, so a rename makes every instance
// that uses it fall back to Linear until it is picked again. Said up front.
async function renameEnvelope( index )
{
	const env = state.envelopes[ index ];
	if( !env )
		return;
	const name = await uiPrompt( `Rename envelope:\n\nPlugin instances that use "${ env.name }" fall back to Linear until you pick the new name in Resolume.`, env.name );
	if( !name || name.trim() === env.name || state.envelopes[ index ] !== env )
		return;
	env.name = uniqueEnvelopeName( name.trim(), env );
	renderEnvelopeList();
	scheduleSave();
}

function duplicateEnvelope( index )
{
	const env = state.envelopes[ index ];
	if( !env )
		return;
	const copy = JSON.parse( JSON.stringify( env ) );
	copy.name = uniqueEnvelopeName( `${ env.name } copy` );
	state.envelopes.splice( index + 1, 0, copy );
	selectEnvelope( index + 1 );
	scheduleSave();
}

async function deleteEnvelope( index )
{
	const env = state.envelopes[ index ];
	if( !env )
		return;
	if( !await uiConfirm( `Delete envelope "${ env.name }"?\n\nPlugin instances that use it fall back to Linear. ⌘Z brings it back.`, { okLabel: 'Delete' } ) )
		return;
	if( state.envelopes[ index ] !== env )
		return;
	state.envelopes.splice( index, 1 );
	selectEnvelope( Math.min( index, state.envelopes.length - 1 ) );
	scheduleSave();
}

function moveEnvelope( index, delta )
{
	const to = index + delta;
	if( to < 0 || to >= state.envelopes.length )
		return;
	const [ env ] = state.envelopes.splice( index, 1 );
	state.envelopes.splice( to, 0, env );
	if( envUi.index === index )
		envUi.index = to;
	else if( envUi.index === to )
		envUi.index = index;
	renderEnvelopeList();
	scheduleSave();
}

{
	const btn = document.getElementById( 'newEnvelopeBtn' );
	if( btn )
		btn.addEventListener( 'click', () => newEnvelope() );
}

// ---------------------------------------------------------------------------
// The preview's Envelope selector (step bar, next to Echoes/Sus/Rel)
// ---------------------------------------------------------------------------

// Rebuilt whenever the list changes; keeps the chosen curve by NAME, the way
// the plugins' dropdown does, and falls back to Linear when it is gone.
function renderEnvelopeSelect()
{
	const select = document.getElementById( 'envelopeSelect' );
	if( !select )
		return;
	const wanted = previewEnvelopeName;
	select.innerHTML = '';
	const linear = document.createElement( 'option' );
	linear.value = '';
	linear.textContent = 'Linear';
	select.appendChild( linear );
	for( const env of state.envelopes )
	{
		const opt = document.createElement( 'option' );
		opt.value = env.name;
		opt.textContent = env.name;
		select.appendChild( opt );
	}
	select.value = envelopeByName( wanted ) ? wanted : '';
	renderSustainReleaseState();
}

// The plugins hide Sustain and Release while a curve shapes the fade; the
// preview greys them out for the same reason -- they do nothing then.
function renderSustainReleaseState()
{
	const curve = !!envelopeByName( previewEnvelopeName );
	for( const id of [ 'sustainInput', 'releaseInput' ] )
	{
		const el = document.getElementById( id );
		if( !el )
			continue;
		el.disabled = curve;
		el.title = curve ? 'Not used while an envelope shapes the fade (the plugins hide it too)' : '';
	}
	// The popover's summary names the envelope; it follows a rename too.
	if( typeof renderPreviewSummary === 'function' )
		renderPreviewSummary();
}
