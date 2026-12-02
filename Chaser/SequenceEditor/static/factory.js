// Factory -- generates a sequence from a grid laid over the wall.
//
// The wall is auto-clustered into rows and columns from the slices' centre
// points; the grid's borders can then be dragged, deleted and added by hand.
// Direction / Flip / Block / Modulo / Mirror / Ping-pong / Shuffle turn that
// grid into steps. The reference product's Factory, documented at
// hybridconstructs.com/support/chaser/factory; see "Editor: Phase B" in
// Chaser/CLAUDE.md for what was copied and what was decided here.
//
// Settings and grid are saved PER SEQUENCE, as `seq.factory` in
// ChaserProjects.json -- never in the plugin file, which only ever gets
// {name, steps}. Changing any setting regenerates THAT sequence's steps; hand
// edits made afterwards in Sequences are kept until a setting is touched
// again (the reference product's rule).
//
//   factory = { preset, direction, flipX, flipY, block, modulo, mirrorX,
//               mirrorY, pingPong, shuffle, seed, grid: { x: [], y: [] } }
//
// grid.x / grid.y are border positions normalised to the bounding box of the
// project's slices (like the position anchors), so moving the whole wall as a
// unit leaves the grid where it belongs on it.
//
// `preset` names one of the 8 built-in patterns. While it is set, the steps
// come from that pattern's own builder (PRESETS in app.js) -- the very code
// that writes the plugins' generated block -- so a Factory preset in the All
// view is that pattern, step for step. The settings shown alongside are its
// nearest grid equivalent; touching any of them turns the preset into a custom
// factory starting from there. The generated block itself is not touched by
// any of this: same names, order and content as before.

const FACTORY_DIRECTIONS = [
	[ 'horizontal', 'Horizontal — one slice per step, row by row' ],
	[ 'vertical', 'Vertical — one slice per step, column by column' ],
	[ 'row', 'Row — a whole row per step' ],
	[ 'column', 'Column — a whole column per step' ],
	[ 'random', 'Random — every slice once, in random order' ],
	[ 'centre', 'Centre out — by distance from the middle' ],
];

// The 8 built-in patterns as Factory presets: their nearest grid settings.
const FACTORY_PRESETS = {
	'L-R': { direction: 'vertical' },
	'R-L': { direction: 'vertical', flipX: true },
	'T-B': { direction: 'horizontal' },
	'B-T': { direction: 'horizontal', flipY: true },
	'PINGPONG': { direction: 'vertical', pingPong: true },
	'ODD-EVEN': { direction: 'vertical', modulo: 2 },
	'CENTER OUT': { direction: 'centre' },
	'RND': { direction: 'random' },
};

function factoryDefaults()
{
	return {
		preset: '',
		direction: 'horizontal',
		flipX: false,
		flipY: false,
		block: 1,
		modulo: 0,
		mirrorX: false,
		mirrorY: false,
		pingPong: false,
		shuffle: false,
		seed: 1,
		grid: null,
	};
}

// A stored factory, made safe to use: unknown values fall back to defaults.
function normaliseFactory( raw )
{
	const f = factoryDefaults();
	if( !raw || typeof raw !== 'object' )
		return f;
	if( typeof raw.preset === 'string' && FACTORY_PRESETS[ raw.preset ] )
		f.preset = raw.preset;
	if( FACTORY_DIRECTIONS.some( d => d[ 0 ] === raw.direction ) )
		f.direction = raw.direction;
	for( const k of [ 'flipX', 'flipY', 'mirrorX', 'mirrorY', 'pingPong', 'shuffle' ] )
		f[ k ] = !!raw[ k ];
	f.block = Math.max( 1, Math.round( Number( raw.block ) ) || 1 );
	f.modulo = Math.max( 0, Math.round( Number( raw.modulo ) ) || 0 );
	f.seed = ( Number( raw.seed ) >>> 0 ) || 1;
	if( raw.grid && Array.isArray( raw.grid.x ) && Array.isArray( raw.grid.y ) )
		f.grid = {
			x: raw.grid.x.filter( v => typeof v === 'number' && isFinite( v ) ).sort( ( a, b ) => a - b ),
			y: raw.grid.y.filter( v => typeof v === 'number' && isFinite( v ) ).sort( ( a, b ) => a - b ),
		};
	return f;
}

// ---------------------------------------------------------------------------
// The grid
// ---------------------------------------------------------------------------

// 1-D clustering of centre positions: sort, and start a new cluster wherever
// the gap to the previous centre is more than half a typical slice. Relative
// to slice size rather than a pixel count, so a 1080p wall and an 8K wall
// cluster the same, and a row whose slices sit a few pixels out of line still
// reads as one row (the reference documents exactly that case going wrong).
// Borders go halfway between neighbouring clusters.
function clusterBorders( values, typical )
{
	const v = values.slice().sort( ( a, b ) => a - b );
	const gap = Math.max( 1e-6, typical * 0.5 );
	const borders = [];
	for( let i = 1; i < v.length; ++i )
		if( v[ i ] - v[ i - 1 ] > gap )
			borders.push( ( v[ i ] + v[ i - 1 ] ) / 2 );
	return borders;
}

function median( list )
{
	const s = list.slice().sort( ( a, b ) => a - b );
	return s.length ? s[ Math.floor( s.length / 2 ) ] : 1;
}

// The visible slices of the active view, clustered into rows and columns,
// in the normalised coordinates the factory stores.
function autoFactoryGrid()
{
	const slices = visibleSlices();
	const b = layoutBounds( projectSlices() );
	if( slices.length === 0 )
		return { x: [], y: [] };
	const centres = slices.map( s => sliceCentre( s ) );
	const typW = median( slices.map( s => s.maxX - s.minX ) );
	const typH = median( slices.map( s => s.maxY - s.minY ) );
	return {
		x: clusterBorders( centres.map( c => c[ 0 ] ), typW ).map( x => ( x - b.minX ) / b.w ),
		y: clusterBorders( centres.map( c => c[ 1 ] ), typH ).map( y => ( y - b.minY ) / b.h ),
	};
}

// What the panel and the canvas show for a sequence: its own factory, or --
// for a sequence that never had one -- the defaults over the auto grid,
// computed fresh and NOT saved until a setting is actually touched.
function shownFactory( seq )
{
	if( seq && seq.factory )
	{
		if( !seq.factory.grid )
			seq.factory.grid = autoFactoryGrid();
		return seq.factory;
	}
	const f = factoryDefaults();
	f.grid = autoFactoryGrid();
	return f;
}

// ---------------------------------------------------------------------------
// Generation
// ---------------------------------------------------------------------------

function factoryGenerate( f )
{
	// Exactly the built-in pattern, from the code that writes the plugins'
	// generated block -- over the active view's slices (the same set in All).
	if( f.preset )
	{
		const preset = PRESETS.find( p => p.name === f.preset );
		if( preset )
			return preset.build();
	}

	const slices = visibleSlices();
	if( slices.length === 0 )
		return [ [] ];

	const b = layoutBounds( projectSlices() );
	const grid = f.grid || autoFactoryGrid();
	const xs = grid.x.map( n => b.minX + n * b.w ).sort( ( p, q ) => p - q );
	const ys = grid.y.map( n => b.minY + n * b.h ).sort( ( p, q ) => p - q );
	const nCols = xs.length + 1, nRows = ys.length + 1;

	const entries = slices.map( s => {
		const [ cx, cy ] = sliceCentre( s );
		return {
			name: s.sliceName,
			cx,
			cy,
			col: xs.filter( x => x < cx ).length,
			row: ys.filter( y => y < cy ).length,
		};
	} );
	const colKey = c => f.flipX ? nCols - 1 - c : c;
	const rowKey = r => f.flipY ? nRows - 1 - r : r;
	const byX = ( a, b2 ) => f.flipX ? b2.cx - a.cx : a.cx - b2.cx;
	const byY = ( a, b2 ) => f.flipY ? b2.cy - a.cy : a.cy - b2.cy;

	let units;
	if( f.direction === 'random' )
	{
		// Every slice exactly once: a shuffle, seeded so it is the same every
		// save until Re-roll picks a new seed.
		const rng = seededRandom( f.seed );
		const order = entries.slice();
		for( let i = order.length - 1; i > 0; --i )
		{
			const j = Math.floor( rng() * ( i + 1 ) );
			[ order[ i ], order[ j ] ] = [ order[ j ], order[ i ] ];
		}
		units = order.map( e => [ e ] );
	}
	else if( f.direction === 'centre' )
	{
		const [ wx, wy ] = wallCentre( slices );
		const order = entries.slice().sort( ( a, b2 ) => Math.hypot( a.cx - wx, a.cy - wy ) - Math.hypot( b2.cx - wx, b2.cy - wy ) );
		// Either flip turns centre-out into outside-in.
		if( f.flipX || f.flipY )
			order.reverse();
		units = order.map( e => [ e ] );
	}
	else if( f.direction === 'row' || f.direction === 'column' )
	{
		const byRow = f.direction === 'row';
		const groups = new Map();
		for( const e of entries )
		{
			const k = byRow ? rowKey( e.row ) : colKey( e.col );
			if( !groups.has( k ) )
				groups.set( k, [] );
			groups.get( k ).push( e );
		}
		units = [ ...groups.keys() ].sort( ( a, b2 ) => a - b2 ).map( k => groups.get( k ).sort( byRow ? byX : byY ) );
	}
	else
	{
		const vertical = f.direction === 'vertical';
		const order = entries.slice().sort( ( a, b2 ) => vertical
			? colKey( a.col ) - colKey( b2.col ) || rowKey( a.row ) - rowKey( b2.row ) || byY( a, b2 ) || byX( a, b2 )
			: rowKey( a.row ) - rowKey( b2.row ) || colKey( a.col ) - colKey( b2.col ) || byX( a, b2 ) || byY( a, b2 ) );
		units = order.map( e => [ e ] );
	}

	// Block: that many units light together. Modulo N: unit group i lands in
	// step i mod N, so the sequence has exactly N steps (N = 2 is odd/even).
	const block = Math.max( 1, Math.min( f.block || 1, units.length ) );
	const groups = Math.ceil( units.length / block );
	let steps;
	if( f.modulo > 0 )
	{
		const m = Math.max( 1, Math.min( f.modulo, groups ) );
		steps = Array.from( { length: m }, () => [] );
		units.forEach( ( u, i ) => steps[ Math.floor( i / block ) % m ].push( ...u ) );
	}
	else
	{
		steps = [];
		for( let i = 0; i < units.length; i += block )
			steps.push( [].concat( ...units.slice( i, i + block ) ) );
	}

	// Mirror: every lit slice also lights its counterpart in the mirrored
	// cell. Within a cell holding several slices, the counterpart is the one
	// at the same place in the mirrored order, so a cell of three mirrors
	// onto a cell of three slice for slice.
	if( f.mirrorX || f.mirrorY )
	{
		const cells = new Map();
		for( const e of entries )
		{
			const k = `${ e.col }:${ e.row }`;
			if( !cells.has( k ) )
				cells.set( k, [] );
			cells.get( k ).push( e );
		}
		const ranked = ( list, mx, my ) => list.slice().sort( ( a, b2 ) => ( mx ? b2.cx - a.cx : a.cx - b2.cx ) || ( my ? b2.cy - a.cy : a.cy - b2.cy ) );
		const partner = ( e, mx, my ) => {
			const target = cells.get( `${ mx ? nCols - 1 - e.col : e.col }:${ my ? nRows - 1 - e.row : e.row }` );
			if( !target || target.length === 0 )
				return null;
			const k = ranked( cells.get( `${ e.col }:${ e.row }` ), false, false ).indexOf( e );
			const list = ranked( target, mx, my );
			return list[ Math.min( Math.max( 0, k ), list.length - 1 ) ];
		};
		const flips = [];
		if( f.mirrorX )
			flips.push( [ true, false ] );
		if( f.mirrorY )
			flips.push( [ false, true ] );
		if( f.mirrorX && f.mirrorY )
			flips.push( [ true, true ] );
		steps = steps.map( step => {
			const out = step.slice();
			for( const e of step )
				for( const [ mx, my ] of flips )
				{
					const p = partner( e, mx, my );
					if( p && out.indexOf( p ) < 0 )
						out.push( p );
				}
			return out;
		} );
	}

	let named = steps.map( step => [ ...new Set( step.map( e => e.name ) ) ] );
	if( f.pingPong )
		named = repeatSteps( named, Math.max( 1, 2 * named.length - 2 ), true );
	if( f.shuffle )
	{
		// Shuffle reorders the finished steps (not the slices inside them).
		const rng = seededRandom( Math.imul( f.seed, 2654435761 ) ^ 0x5bd1e995 );
		for( let i = named.length - 1; i > 0; --i )
		{
			const j = Math.floor( rng() * ( i + 1 ) );
			[ named[ i ], named[ j ] ] = [ named[ j ], named[ i ] ];
		}
	}
	return named.length > 0 ? named : [ [] ];
}

// How many units Block and Modulo can usefully go up to, for the fields' max.
function factoryLimits( f )
{
	const n = visibleSlices().length;
	if( f.direction !== 'row' && f.direction !== 'column' )
		return { units: Math.max( 1, n ) };
	const grid = f.grid || { x: [], y: [] };
	return { units: Math.max( 1, f.direction === 'row' ? grid.y.length + 1 : grid.x.length + 1 ) };
}

// ---------------------------------------------------------------------------
// Applying a change
// ---------------------------------------------------------------------------

const factoryUi = {
	border: null,// { axis: 'x' | 'y', i } -- the selected border
	hover: null,
	drag: null,
	asking: false,
};

// A sequence that has never been generated but already lights slices is hand
// work. The first setting touched would replace all of it, so that one time
// it asks; ⌘Z would bring it back, but on a live wall the wrong steps would
// already have played.
async function ensureFactory( seq )
{
	if( seq.factory )
		return true;
	const filled = seq.steps.filter( s => s.length > 0 ).length;
	if( filled > 0 )
	{
		if( factoryUi.asking )
			return false;
		factoryUi.asking = true;
		const ok = await uiConfirm(
			`"${ seq.name }" was built by hand (${ filled } step${ filled === 1 ? '' : 's' } light slices).\n\n` +
			'Generating it with the Factory replaces those steps. ⌘Z brings them back.',
			{ okLabel: 'Replace steps' }
		);
		factoryUi.asking = false;
		if( !ok || currentSequence() !== seq )
			return false;
	}
	if( !seq.factory )
		seq.factory = JSON.parse( JSON.stringify( shownFactory( seq ) ) );
	return true;
}

function regenerateFactorySequence( seq )
{
	seq.steps = factoryGenerate( seq.factory );
	// The generated steps are a movement across the wall like any other:
	// record where each slice is, so a later layout change can follow it.
	captureAnchors( seq );
	if( seq === currentSequence() )
		state.currentStep = Math.min( state.currentStep, seq.steps.length - 1 );
	renderStepBar();
	renderSequenceList();
	render();
	scheduleSave();
}

// Every setting goes through here: make sure the sequence has a factory,
// change it, regenerate. A preset stays a preset only when the change IS the
// preset; anything else makes it custom.
async function touchFactory( mutate, keepPreset )
{
	const seq = currentSequence();
	if( !seq || !await ensureFactory( seq ) || currentSequence() !== seq )
	{
		renderFactoryPanel( true );
		return;
	}
	mutate( seq.factory );
	if( !keepPreset )
		seq.factory.preset = '';
	regenerateFactorySequence( seq );
	renderFactoryPanel( true );
}

function applyFactoryPreset( name )
{
	touchFactory( ( f ) => {
		const base = factoryDefaults();
		const grid = f.grid;
		const seed = f.seed;
		Object.assign( f, base, FACTORY_PRESETS[ name ] || {} );
		f.grid = grid;
		f.seed = seed;
		f.preset = FACTORY_PRESETS[ name ] ? name : '';
	}, true );
}

// ---------------------------------------------------------------------------
// The panel
// ---------------------------------------------------------------------------

// `force` writes Block / Modulo even while one has focus: after a typed value
// was applied (or refused), the field must show what is stored.
function renderFactoryPanel( force )
{
	const panel = document.getElementById( 'factoryPanel' );
	if( !panel )
		return;
	const seqs = projectSequences();
	const seq = currentSequence();

	const select = document.getElementById( 'factorySequenceSelect' );
	select.innerHTML = '';
	if( seqs.length === 0 )
	{
		const opt = document.createElement( 'option' );
		opt.value = '';
		opt.textContent = 'No sequences yet';
		select.appendChild( opt );
	}
	seqs.forEach( ( s, i ) => {
		const opt = document.createElement( 'option' );
		opt.value = String( i );
		opt.textContent = s.name;
		select.appendChild( opt );
	} );
	select.value = seq ? String( state.currentSequenceIndex ) : '';
	select.disabled = seqs.length === 0;

	const f = shownFactory( seq );
	const ids = [ 'factoryPresetSelect', 'factoryDirection', 'factoryBlock', 'factoryModulo', 'factoryPingPong', 'factoryShuffle', 'factoryReroll', 'factoryResetGrid', 'factoryFlipX', 'factoryFlipY', 'factoryMirrorX', 'factoryMirrorY' ];
	for( const id of ids )
		document.getElementById( id ).disabled = !seq;

	document.getElementById( 'factoryPresetSelect' ).value = f.preset || '';
	document.getElementById( 'factoryDirection' ).value = f.direction;
	const limits = factoryLimits( f );
	const block = document.getElementById( 'factoryBlock' );
	block.max = String( limits.units );
	if( force || document.activeElement !== block )
		block.value = String( f.block );
	const modulo = document.getElementById( 'factoryModulo' );
	modulo.max = String( Math.max( 1, Math.ceil( limits.units / Math.max( 1, f.block ) ) ) );
	if( force || document.activeElement !== modulo )
		modulo.value = f.modulo > 0 ? String( f.modulo ) : '';
	document.getElementById( 'factoryPingPong' ).checked = !!f.pingPong;
	document.getElementById( 'factoryShuffle' ).checked = !!f.shuffle;
	document.getElementById( 'factoryReroll' ).disabled = !seq || !( f.shuffle || f.direction === 'random' ) || !!f.preset;
	for( const [ id, key ] of [ [ 'factoryFlipX', 'flipX' ], [ 'factoryFlipY', 'flipY' ], [ 'factoryMirrorX', 'mirrorX' ], [ 'factoryMirrorY', 'mirrorY' ] ] )
	{
		const b = document.getElementById( id );
		b.classList.toggle( 'current', !!f[ key ] );
		b.setAttribute( 'aria-pressed', f[ key ] ? 'true' : 'false' );
	}

	// How many of the settings behind More are doing something, on its
	// summary -- so closing More never hides an active Flip or Shuffle.
	const more = [ f.flipX, f.flipY, f.mirrorX, f.mirrorY, f.pingPong, f.shuffle ].filter( Boolean ).length;
	const moreCount = document.getElementById( 'factoryMoreCount' );
	if( moreCount )
	{
		moreCount.textContent = more > 0 ? `${ more } on` : '';
		moreCount.title = more > 0 ? `${ more } of Flip, Mirror, Ping-pong and Shuffle are on` : '';
	}

	const grid = f.grid || { x: [], y: [] };
	document.getElementById( 'factoryGridCount' ).textContent = `${ grid.x.length + 1 } × ${ grid.y.length + 1 }`;
	document.getElementById( 'factoryGridCount' ).title = `${ grid.x.length + 1 } columns, ${ grid.y.length + 1 } rows`;

	// One sentence on what the Factory is doing to this sequence right now.
	const stateEl = document.getElementById( 'factoryState' );
	const viewName = state.activeView || 'All';
	const n = visibleSlices().length;
	if( !seq )
		stateEl.textContent = 'New from Factory makes a sequence from the grid.';
	else if( !seq.factory )
		stateEl.textContent = seq.steps.some( s => s.length > 0 )
			? `"${ seq.name }" was built by hand. Touching a setting asks before it replaces the steps.`
			: `"${ seq.name }" is empty. Touching a setting fills it from the grid.`;
	else if( f.preset )
		stateEl.textContent = `Preset ${ f.preset }: the built-in pattern exactly, over the ${ n } slices in ${ viewName }. Change a setting to customise it.`;
	else
		stateEl.textContent = `${ seq.steps.length } step${ seq.steps.length === 1 ? '' : 's' } from the ${ n } slices in ${ viewName }. Hand edits stay until you touch a setting again.`;
}

function wireFactoryPanel()
{
	const on = ( id, type, fn ) => {
		const el = document.getElementById( id );
		if( el )
			el.addEventListener( type, fn );
	};
	on( 'factorySequenceSelect', 'change', ( ev ) => {
		const i = parseInt( ev.target.value, 10 );
		if( isFinite( i ) )
			selectSequence( i );
		factoryUi.border = null;
		renderFactoryPanel();
	} );
	on( 'factoryPresetSelect', 'change', ( ev ) => {
		if( ev.target.value )
			applyFactoryPreset( ev.target.value );
		else
			touchFactory( ( f ) => {
				f.preset = '';
			} );
	} );
	on( 'factoryDirection', 'change', ( ev ) => touchFactory( ( f ) => {
		f.direction = ev.target.value;
	} ) );
	for( const [ id, key ] of [ [ 'factoryFlipX', 'flipX' ], [ 'factoryFlipY', 'flipY' ], [ 'factoryMirrorX', 'mirrorX' ], [ 'factoryMirrorY', 'mirrorY' ] ] )
		on( id, 'click', () => touchFactory( ( f ) => {
			f[ key ] = !f[ key ];
		} ) );
	on( 'factoryBlock', 'change', ( ev ) => touchFactory( ( f ) => {
		f.block = Math.max( 1, Math.round( Number( ev.target.value ) ) || 1 );
	} ) );
	on( 'factoryModulo', 'change', ( ev ) => touchFactory( ( f ) => {
		f.modulo = Math.max( 0, Math.round( Number( ev.target.value ) ) || 0 );
	} ) );
	on( 'factoryPingPong', 'change', ( ev ) => touchFactory( ( f ) => {
		f.pingPong = ev.target.checked;
	} ) );
	on( 'factoryShuffle', 'change', ( ev ) => touchFactory( ( f ) => {
		f.shuffle = ev.target.checked;
	} ) );
	on( 'factoryReroll', 'click', () => touchFactory( ( f ) => {
		f.seed = ( ( Math.random() * 0xffffffff ) >>> 0 ) || 1;
	} ) );
	on( 'factoryResetGrid', 'click', () => touchFactory( ( f ) => {
		f.grid = autoFactoryGrid();
		factoryUi.border = null;
	}, true ) );
	on( 'factoryNewBtn', 'click', () => newFactorySequence() );
	// Whether More is open is a per-viewer convenience, like the
	// inspector's groups: localStorage, and closed when it is unavailable.
	const moreBox = document.getElementById( 'factoryMore' );
	if( moreBox )
	{
		try
		{
			moreBox.open = localStorage.getItem( kFactoryMoreKey ) === '1';
		}
		catch ( e )
		{
			// Stays closed.
		}
		moreBox.addEventListener( 'toggle', () => {
			try
			{
				localStorage.setItem( kFactoryMoreKey, moreBox.open ? '1' : '0' );
			}
			catch ( e )
			{
				// Works for this session regardless.
			}
		} );
	}
}
const kFactoryMoreKey = 'chaserEditor.factoryMore';
wireFactoryPanel();

// A new sequence from the factory as it stands on the current one -- same
// settings, same grid ("new sequences use the current grid layout").
function newFactorySequence()
{
	const p = project();
	if( !p )
		return;
	const from = shownFactory( currentSequence() );
	const seq = { name: uniqueSequenceName( from.preset ? `${ from.preset } factory` : 'Factory' ), steps: [ [] ] };
	seq.factory = JSON.parse( JSON.stringify( from ) );
	if( !seq.factory.grid )
		seq.factory.grid = autoFactoryGrid();
	p.sequences.push( seq );
	selectSequence( p.sequences.length - 1 );
	regenerateFactorySequence( seq );
}

// ---------------------------------------------------------------------------
// The grid on the canvas
// ---------------------------------------------------------------------------

function factoryGridCanvasLines()
{
	const seq = currentSequence();
	const f = shownFactory( seq );
	const b = layoutBounds( projectSlices() );
	const grid = f.grid || { x: [], y: [] };
	const x0 = b.minX * transform.scale + transform.offsetX;
	const y0 = b.minY * transform.scale + transform.offsetY;
	const x1 = ( b.minX + b.w ) * transform.scale + transform.offsetX;
	const y1 = ( b.minY + b.h ) * transform.scale + transform.offsetY;
	return {
		box: { x0, y0, x1, y1 },
		x: grid.x.map( n => x0 + n * ( x1 - x0 ) ),
		y: grid.y.map( n => y0 + n * ( y1 - y0 ) ),
	};
}

// Drawn after the slices, as a description of the wall in this mode -- like
// the box select, it is about what is being edited, not chrome. Borders are
// secondary ink and dashed; the selected one is white (selection, as
// everywhere on the canvas) and solid; the hovered one solid.
function drawFactoryGrid()
{
	if( state.mode !== 'factory' || projectSlices().length === 0 )
		return;
	const lines = factoryGridCanvasLines();
	const k = devicePixelRatio;
	const ext = 14 * k;
	const { x0, y0, x1, y1 } = lines.box;
	ctx.save();
	ctx.strokeStyle = STAGE.offEdge;
	ctx.lineWidth = 1 * k;
	ctx.setLineDash( [ 3 * k, 4 * k ] );
	ctx.strokeRect( x0, y0, x1 - x0, y1 - y0 );
	const one = ( axis, i, pos ) => {
		const sel = factoryUi.border && factoryUi.border.axis === axis && factoryUi.border.i === i;
		const hot = factoryUi.hover && factoryUi.hover.axis === axis && factoryUi.hover.i === i;
		ctx.strokeStyle = sel ? STAGE.select : hot ? STAGE.labelOff : STAGE.border;
		ctx.lineWidth = ( sel ? 3 : hot ? 2.5 : 1.75 ) * k;
		ctx.setLineDash( sel || hot ? [] : [ 7 * k, 5 * k ] );
		ctx.beginPath();
		if( axis === 'x' )
		{
			ctx.moveTo( pos, y0 - ext );
			ctx.lineTo( pos, y1 + ext );
		}
		else
		{
			ctx.moveTo( x0 - ext, pos );
			ctx.lineTo( x1 + ext, pos );
		}
		ctx.stroke();
		// A grip at the outer end, where the border is easiest to pick up.
		ctx.setLineDash( [] );
		ctx.fillStyle = sel ? STAGE.select : hot ? STAGE.labelOff : STAGE.border;
		const r = ( sel || hot ? 5 : 4 ) * k;
		ctx.beginPath();
		if( axis === 'x' )
			ctx.arc( pos, y0 - ext, r, 0, Math.PI * 2 );
		else
			ctx.arc( x0 - ext, pos, r, 0, Math.PI * 2 );
		ctx.fill();
	};
	lines.x.forEach( ( pos, i ) => one( 'x', i, pos ) );
	lines.y.forEach( ( pos, i ) => one( 'y', i, pos ) );
	if( factoryUi.drag && factoryUi.drag.kind === 'new' && factoryUi.drag.preview )
	{
		const p = factoryUi.drag.preview;
		ctx.strokeStyle = STAGE.select;
		ctx.lineWidth = 2 * k;
		ctx.setLineDash( [ 5 * k, 4 * k ] );
		ctx.beginPath();
		if( p.axis === 'x' )
		{
			ctx.moveTo( p.pos, y0 - ext );
			ctx.lineTo( p.pos, y1 + ext );
		}
		else
		{
			ctx.moveTo( x0 - ext, p.pos );
			ctx.lineTo( x1 + ext, p.pos );
		}
		ctx.stroke();
	}
	ctx.restore();
}

function factoryBorderAt( px, py )
{
	const lines = factoryGridCanvasLines();
	const tol = 7 * devicePixelRatio;
	const ext = 20 * devicePixelRatio;
	const { x0, y0, x1, y1 } = lines.box;
	let best = null, bestD = tol;
	lines.x.forEach( ( pos, i ) => {
		const d = Math.abs( px - pos );
		if( d <= bestD && py >= y0 - ext && py <= y1 + ext )
		{
			best = { axis: 'x', i };
			bestD = d;
		}
	} );
	lines.y.forEach( ( pos, i ) => {
		const d = Math.abs( py - pos );
		if( d <= bestD && px >= x0 - ext && px <= x1 + ext )
		{
			best = { axis: 'y', i };
			bestD = d;
		}
	} );
	return best;
}

// Canvas pixel -> normalised grid coordinate along one axis.
function factoryNormalised( axis, px, py )
{
	const { box } = factoryGridCanvasLines();
	return axis === 'x'
		? ( px - box.x0 ) / Math.max( 1e-6, box.x1 - box.x0 )
		: ( py - box.y0 ) / Math.max( 1e-6, box.y1 - box.y0 );
}

// A border stays between its neighbours (they never swap) and inside the wall.
function moveFactoryBorder( f, axis, i, n )
{
	const list = f.grid[ axis ];
	const lo = i > 0 ? list[ i - 1 ] + 0.002 : 0.001;
	const hi = i < list.length - 1 ? list[ i + 1 ] - 0.002 : 0.999;
	list[ i ] = Math.min( hi, Math.max( lo, n ) );
}

function insertFactoryBorder( f, axis, n )
{
	const list = f.grid[ axis ];
	const v = Math.min( 0.999, Math.max( 0.001, n ) );
	let i = 0;
	while( i < list.length && list[ i ] < v )
		++i;
	list.splice( i, 0, v );
	return i;
}

function factoryReadout( text )
{
	readoutOverride = text;
	render();
	readoutOverride = null;
}

// By id rather than app.js's `canvas`: this file loads before app.js (whose
// init() checks that this one is present), so app.js's top-level names only
// exist by the time a handler runs, not while this line does.
document.getElementById( 'stageCanvas' ).addEventListener( 'mousedown', async ( ev ) => {
	if( state.mode !== 'factory' || ev.button !== 0 )
		return;
	ev.preventDefault();
	const seq = currentSequence();
	if( !seq )
		return;
	const [ px, py ] = canvasPoint( ev );
	const hit = factoryBorderAt( px, py );
	const alt = ev.altKey;
	if( !hit && !alt )
	{
		if( factoryUi.border )
		{
			factoryUi.border = null;
			render();
		}
		return;
	}
	// Anything that will change the grid needs the sequence to have a
	// factory first -- which may ask, and then this press only answered it.
	const hadFactory = !!seq.factory;
	const willAsk = !hadFactory && seq.steps.some( s => s.length > 0 );
	if( !await ensureFactory( seq ) || currentSequence() !== seq )
		return;
	if( !hadFactory )
	{
		// The sequence just became a factory one: show what the grid makes
		// of it. If that took a question, the button was let go while it
		// was open, so this press only answered it -- the next one drags.
		regenerateFactorySequence( seq );
		if( willAsk )
			return;
	}
	beginUndoGesture();
	if( hit )
	{
		let i = hit.i;
		// ⌥ on a border drags out a copy of it, the reference's gesture.
		if( alt )
		{
			i = insertFactoryBorder( seq.factory, hit.axis, seq.factory.grid[ hit.axis ][ hit.i ] + 0.002 );
			seq.factory.preset = '';
		}
		factoryUi.border = { axis: hit.axis, i };
		factoryUi.drag = { kind: 'move', axis: hit.axis, i };
	}
	else
	{
		// ⌥ on empty canvas draws a new border; the direction of the drag
		// says which way it runs (drag down = a vertical border).
		factoryUi.border = null;
		factoryUi.drag = { kind: 'new', x: px, y: py, preview: null };
	}
	render();
} );

window.addEventListener( 'mousemove', ( ev ) => {
	if( state.mode !== 'factory' )
		return;
	const [ px, py ] = canvasPoint( ev );
	const d = factoryUi.drag;
	const seq = currentSequence();
	if( !d )
	{
		if( ev.target !== canvas || paint || box || panDrag )
			return;
		const hit = factoryBorderAt( px, py );
		const was = factoryUi.hover ? `${ factoryUi.hover.axis }${ factoryUi.hover.i }` : '';
		const now = hit ? `${ hit.axis }${ hit.i }` : '';
		canvas.style.cursor = spaceHeld ? 'grab' : hit ? ( hit.axis === 'x' ? 'col-resize' : 'row-resize' ) : ev.altKey ? 'copy' : 'default';
		if( was !== now )
		{
			factoryUi.hover = hit;
			render();
		}
		return;
	}
	if( !seq || !seq.factory )
		return;
	if( d.kind === 'move' )
	{
		moveFactoryBorder( seq.factory, d.axis, d.i, factoryNormalised( d.axis, px, py ) );
		seq.factory.preset = '';
		regenerateFactorySequence( seq );
		renderFactoryPanel();
	}
	else if( d.kind === 'new' )
	{
		const dx = px - d.x, dy = py - d.y;
		if( Math.hypot( dx, dy ) < 6 * devicePixelRatio )
			return;
		const axis = Math.abs( dy ) > Math.abs( dx ) ? 'x' : 'y';
		d.preview = { axis, pos: axis === 'x' ? d.x : d.y };
		factoryReadout( axis === 'x' ? 'Release to add a column border here' : 'Release to add a row border here' );
	}
} );

window.addEventListener( 'mouseup', () => {
	const d = factoryUi.drag;
	if( !d )
		return;
	factoryUi.drag = null;
	const seq = currentSequence();
	if( d.kind === 'new' && d.preview && seq && seq.factory )
	{
		const n = factoryNormalised( d.preview.axis, d.x, d.y );
		const i = insertFactoryBorder( seq.factory, d.preview.axis, n );
		seq.factory.preset = '';
		factoryUi.border = { axis: d.preview.axis, i };
		regenerateFactorySequence( seq );
	}
	endUndoGesture();
	renderFactoryPanel();
	render();
} );

// Backspace / Delete removes the selected border, Esc lets go of it. In
// Factory these keys never touch steps -- app.js's step keys stand aside.
window.addEventListener( 'keydown', ( ev ) => {
	if( state.mode !== 'factory' || isDialogOpen() || isTypingTarget( ev.target ) || ev.metaKey || ev.ctrlKey || ev.altKey )
		return;
	if( ( ev.key === 'Delete' || ev.key === 'Backspace' ) && factoryUi.border )
	{
		ev.preventDefault();
		if( ev.repeat )
			return;
		const seq = currentSequence();
		const sel = factoryUi.border;
		factoryUi.border = null;
		if( !seq )
			return;
		touchFactory( ( f ) => {
			f.grid[ sel.axis ].splice( sel.i, 1 );
		} );
	}
	else if( ev.key === 'Escape' && factoryUi.border )
	{
		ev.preventDefault();
		factoryUi.border = null;
		render();
	}
} );
