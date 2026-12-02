// Import sequences from another project. Loaded BEFORE app.js (init() checks
// it in missingDependency()); touches app.js's names only inside functions.
//
// A hand-built sequence is a movement across a wall (see "Position anchors"
// in Chaser/CLAUDE.md), and its anchors are normalised to that wall's
// bounding box -- so the same movement can be laid onto ANOTHER wall: every
// step is re-resolved with resolveStepFromAnchors() against this project's
// slices, exactly as ⟳ Remap does after a layout change. A sequence (or a
// step) that has no anchors falls back to its slice names, kept where this
// wall has a slice of that name and reported where it does not.
//
// The whole import is one edit: one scheduleSave(), one undo step, and the
// same never-loaded guard and Live/Hold rules as every other edit.

// What an import would produce, without touching anything. One entry per
// picked sequence:
//   { from, name, steps, method: 'position'|'names'|'mixed'|'skipped',
//     missing, reason }
// `missing` counts slice references that could not be placed on this wall.
function planImport( source, indexes, target )
{
	target = target || project();
	if( !source || !target )
		return [];
	// Candidates are the slices the plugins see (All, minus hidden): an
	// anchor that landed on a hidden slice would light nothing on the wall.
	// The bounds stay those of the WHOLE layout, because that is what every
	// anchor was normalised against when it was captured (captureAnchors).
	// ⟳ Remap differs on purpose -- it re-resolves a sequence on its own wall,
	// where a step that lit a slice now hidden is still the user's choice.
	const bounds = layoutBounds( target.slices );
	const slices = target.slices.filter( s => target.hiddenSlices.indexOf( s.sliceName ) < 0 );
	const names = new Set( slices.map( s => s.sliceName ) );
	const taken = new Set( target.sequences.map( s => s.name ) );
	const unique = ( base ) => {
		const free = n => n && !taken.has( n ) && !PRESET_NAMES.has( n );
		let name = base || 'Sequence';
		for( let i = 2; !free( name ); ++i )
			name = `${ base || 'Sequence' } ${ i }`;
		taken.add( name );
		return name;
	};

	const plan = [];
	for( const i of indexes )
	{
		const seq = source.sequences[ i ];
		if( !seq || !Array.isArray( seq.steps ) )
			continue;
		const anchors = Array.isArray( seq.anchors ) ? seq.anchors : null;
		let byPosition = 0, byName = 0, missing = 0, refs = 0;
		const steps = seq.steps.map( ( step, si ) => {
			step = Array.isArray( step ) ? step.filter( n => typeof n === 'string' ) : [];
			refs += step.length;
			const a = anchors ? anchors[ si ] : null;
			// Anchors that line up with the step and say where at least one
			// of its slices was: resolve by position on this wall.
			if( Array.isArray( a ) && a.length === step.length && a.some( x => Array.isArray( x ) ) && slices.length > 0 )
			{
				const out = resolveStepFromAnchors( a, slices, bounds );
				missing += step.length - out.length;
				if( step.length > 0 )
					++byPosition;
				return out;
			}
			const kept = step.filter( n => names.has( n ) );
			missing += step.length - kept.length;
			if( step.length > 0 )
				++byName;
			return kept;
		} );
		const placed = steps.reduce( ( n, s ) => n + s.length, 0 );
		let method = byPosition > 0 && byName > 0 ? 'mixed' : byPosition > 0 ? 'position' : 'names';
		let reason = '';
		// A sequence that only had names to go by, and none of them exist
		// here, would arrive as a row of empty steps. Say so and leave it out.
		if( refs > 0 && placed === 0 )
		{
			method = 'skipped';
			reason = byPosition > 0 ? 'this wall has no slices' : 'no recorded positions, and no slice names in common';
		}
		plan.push( {
			from: seq.name,
			name: method === 'skipped' ? seq.name : unique( seq.name ),
			steps: steps.length > 0 ? steps : [ [] ],
			method,
			missing,
			reason,
			refs,
		} );
	}
	return plan;
}

// Adds the planned sequences to the open project. Returns how many arrived.
// Factory settings are NOT carried over: their grid belonged to the other
// wall, so an imported sequence is hand-built here until the Factory touches
// it (and then it asks first, like any hand-built sequence).
function commitImport( plan )
{
	const p = project();
	if( !p )
		return 0;
	const firstNew = p.sequences.length;
	let added = 0;
	for( const entry of plan )
	{
		if( entry.method === 'skipped' )
			continue;
		const seq = { name: entry.name, steps: entry.steps.map( s => s.slice() ) };
		// Anchors describe THIS wall from now on -- the same rule as every
		// other step mutation (captureAnchors after every edit of seq.steps).
		captureAnchors( seq );
		p.sequences.push( seq );
		++added;
	}
	if( added === 0 )
		return 0;
	selectSequence( firstNew );
	renderSequenceList();
	renderStepBar();
	render();
	scheduleSave();
	return added;
}

function importMethodWords( e )
{
	if( e.method === 'skipped' )
		return `left out: ${ e.reason }`;
	// Nothing to place, so no method to report: "by slice name" would claim
	// a match that never happened.
	if( e.refs === 0 )
		return 'empty, imported as it is';
	const how = e.method === 'position' ? 'by position' : e.method === 'names' ? 'by slice name' : 'by position and name';
	return e.missing > 0 ? `${ how }, ${ e.missing } slice${ e.missing === 1 ? '' : 's' } not placed` : how;
}

// The picture of the result: this wall, every slice the imported sequence
// lights in mint (it is what that sequence lights), numbered with the
// first step that lights it -- the Factory's labelling, for the same reason:
// order is what is being judged.
function drawImportPreview( cnv, entry )
{
	const c = cnv.getContext && cnv.getContext( '2d' );
	if( !c )
		return;
	const k = devicePixelRatio || 1;
	const w = cnv.clientWidth || 420, h = cnv.clientHeight || 180;
	cnv.width = Math.round( w * k );
	cnv.height = Math.round( h * k );
	c.fillStyle = STAGE.gap;
	c.fillRect( 0, 0, cnv.width, cnv.height );
	const slices = projectSlices().filter( s => Array.isArray( s.vertices ) && s.vertices.length >= 3 );
	if( slices.length === 0 )
		return;
	const b = layoutBounds( slices );
	const pad = 10 * k;
	const scale = Math.min( ( cnv.width - pad * 2 ) / b.w, ( cnv.height - pad * 2 ) / b.h );
	const ox = pad + ( cnv.width - pad * 2 - b.w * scale ) / 2 - b.minX * scale;
	const oy = pad + ( cnv.height - pad * 2 - b.h * scale ) / 2 - b.minY * scale;
	const first = new Map();
	if( entry )
		entry.steps.forEach( ( step, i ) => step.forEach( n => {
			if( !first.has( n ) )
				first.set( n, i + 1 );
		} ) );
	const ordered = slices.map( s => ( { s, pts: s.vertices.map( ( [ x, y ] ) => [ x * scale + ox, y * scale + oy ] ) } ) )
		.sort( ( a, b2 ) => polygonArea( b2.pts ) - polygonArea( a.pts ) );
	const p = project();
	const labels = [];
	for( const { s, pts } of ordered )
	{
		const lit = first.has( s.sliceName );
		c.beginPath();
		c.moveTo( pts[ 0 ][ 0 ], pts[ 0 ][ 1 ] );
		for( let i = 1; i < pts.length; ++i )
			c.lineTo( pts[ i ][ 0 ], pts[ i ][ 1 ] );
		c.closePath();
		// Hidden slices as on the wall: a dashed outline, never filled, so a
		// big hidden backdrop cannot cover the picture.
		if( p && p.hiddenSlices.indexOf( s.sliceName ) >= 0 )
		{
			c.save();
			c.setLineDash( [ 4 * k, 4 * k ] );
			c.strokeStyle = STAGE.hiddenEdge;
			c.lineWidth = 1 * k;
			c.stroke();
			c.restore();
			continue;
		}
		c.fillStyle = lit ? STAGE.on : STAGE.off;
		c.fill();
		c.strokeStyle = STAGE.gap;
		c.lineWidth = 2 * k;
		c.stroke();
		if( lit )
		{
			const [ cx, cy ] = polygonCentroid( pts );
			const xs = pts.map( p => p[ 0 ] ), ys = pts.map( p => p[ 1 ] );
			const size = Math.min( Math.max( ...xs ) - Math.min( ...xs ), Math.max( ...ys ) - Math.min( ...ys ) );
			labels.push( { text: String( first.get( s.sliceName ) ), cx, cy, size } );
		}
	}
	// Numbers after every slice, so a later (smaller) slice cannot paint over
	// one. A slice too thin to hold its number (every visible slice of a wall
	// of strips and pillars) still gets it, in ink on a ground-coloured halo
	// straddling the slice -- otherwise the caption's promise of numbers is
	// kept on no slice at all.
	c.textAlign = 'center';
	c.textBaseline = 'middle';
	for( const l of labels )
	{
		if( l.size > 14 * k )
		{
			c.fillStyle = STAGE.labelOn;
			c.font = `700 ${ Math.min( 13 * k, l.size * 0.5 ) }px ${ STAGE.font }`;
			c.fillText( l.text, l.cx, l.cy );
			continue;
		}
		c.font = `700 ${ 11 * k }px ${ STAGE.font }`;
		c.lineJoin = 'round';
		c.lineWidth = 3 * k;
		c.strokeStyle = STAGE.gap;
		c.strokeText( l.text, l.cx, l.cy );
		c.fillStyle = STAGE.labelOff;
		c.fillText( l.text, l.cx, l.cy );
	}
}

async function openImportDialog()
{
	const p = project();
	if( !p )
		return;
	const sources = state.projects.filter( q => q !== p && q.sequences.length > 0 );
	if( sources.length === 0 )
	{
		uiAlert( 'No other project has sequences to import.' );
		return;
	}

	const body = document.createElement( 'div' );
	body.className = 'import-body';

	const fromRow = document.createElement( 'label' );
	fromRow.className = 'fx-row';
	const fromWord = document.createElement( 'span' );
	fromWord.className = 'field-label';
	fromWord.textContent = 'From';
	const select = document.createElement( 'select' );
	sources.forEach( ( q, i ) => {
		const opt = document.createElement( 'option' );
		opt.value = String( i );
		opt.textContent = `${ q.name } (${ q.sequences.length })`;
		select.appendChild( opt );
	} );
	fromRow.appendChild( fromWord );
	fromRow.appendChild( select );
	body.appendChild( fromRow );

	const list = document.createElement( 'ul' );
	list.className = 'import-list';
	list.setAttribute( 'aria-label', 'Sequences to import' );
	body.appendChild( list );

	const preview = document.createElement( 'canvas' );
	preview.className = 'import-preview';
	preview.setAttribute( 'aria-hidden', 'true' );
	body.appendChild( preview );
	const caption = document.createElement( 'p' );
	caption.className = 'fx-note import-caption';
	body.appendChild( caption );

	let source = sources[ 0 ];
	let picked = new Set( source.sequences.map( ( _, i ) => i ) );
	let focus = 0;
	let plan = [];

	function okButton()
	{
		const box = body.closest ? body.closest( '.dialog' ) : null;
		return box ? box.querySelector( '.dialog-ok' ) : null;
	}

	function refresh()
	{
		plan = planImport( source, [ ...picked ].sort( ( a, b ) => a - b ) );
		list.replaceChildren();
		source.sequences.forEach( ( seq, i ) => {
			const li = document.createElement( 'li' );
			const label = document.createElement( 'label' );
			const box = document.createElement( 'input' );
			box.type = 'checkbox';
			box.checked = picked.has( i );
			box.addEventListener( 'change', () => {
				if( box.checked )
					picked.add( i );
				else
					picked.delete( i );
				focus = i;
				refresh();
			} );
			box.addEventListener( 'focus', () => {
				if( focus !== i )
				{
					focus = i;
					drawPreview();
				}
			} );
			const name = document.createElement( 'span' );
			name.className = 'import-name';
			const entry = plan.find( e => e.from === seq.name && picked.has( i ) );
			name.textContent = entry && entry.name !== seq.name ? `${ seq.name } → ${ entry.name }` : seq.name;
			name.title = name.textContent;
			const count = document.createElement( 'span' );
			count.className = 'step-count';
			count.textContent = `${ seq.steps.length }`;
			count.title = `${ seq.steps.length } steps`;
			label.appendChild( box );
			label.appendChild( name );
			label.appendChild( count );
			li.appendChild( label );
			const stamp = document.createElement( 'span' );
			stamp.className = 'stamp';
			const planned = entry || planImport( source, [ i ] )[ 0 ];
			stamp.textContent = planned ? importMethodWords( planned ) : '';
			li.appendChild( stamp );
			li.addEventListener( 'mouseenter', () => {
				if( focus !== i )
				{
					focus = i;
					drawPreview();
				}
			} );
			list.appendChild( li );
		} );
		const n = plan.filter( e => e.method !== 'skipped' ).length;
		const ok = okButton();
		if( ok )
		{
			ok.textContent = n === 1 ? 'Import 1 sequence' : `Import ${ n } sequences`;
			ok.disabled = n === 0;
		}
		drawPreview();
	}

	function drawPreview()
	{
		const seq = source.sequences[ focus ];
		const entry = seq ? planImport( source, [ focus ] )[ 0 ] : null;
		drawImportPreview( preview, entry && entry.method !== 'skipped' ? entry : null );
		caption.textContent = !seq ? ''
			: entry && entry.method === 'skipped'
				? `"${ seq.name }" would be left out: ${ entry.reason }.`
				: `"${ seq.name }" on "${ p.name }": ${ seq.steps.length } step${ seq.steps.length === 1 ? '' : 's' }, each lit slice numbered with the first step that lights it.`;
	}

	select.addEventListener( 'change', () => {
		source = sources[ parseInt( select.value, 10 ) ] || sources[ 0 ];
		picked = new Set( source.sequences.map( ( _, i ) => i ) );
		focus = 0;
		refresh();
	} );

	refresh();
	// Once the dialog is on screen the OK button exists and the preview has a
	// real size; draw both again then.
	setTimeout( refresh, 0 );

	const ok = await uiDialog( `Import sequences into "${ p.name }"`, { body, okLabel: 'Import' } );
	if( !ok || project() !== p )
		return;
	// Planned again now: the answer must describe the document as it is at
	// the moment of committing, not as it was when the dialog opened.
	const final = planImport( source, [ ...picked ].sort( ( a, b ) => a - b ) );
	const added = commitImport( final );
	const left = final.filter( e => e.method === 'skipped' );
	const partial = final.filter( e => e.method !== 'skipped' && e.missing > 0 );
	if( left.length > 0 || partial.length > 0 || added === 0 )
	{
		const lines = [];
		lines.push( added === 0 ? 'Nothing was imported.' : `${ added } sequence${ added === 1 ? '' : 's' } imported. ⌘Z takes ${ added === 1 ? 'it' : 'them' } back out.` );
		for( const e of left )
			lines.push( `"${ e.from }" left out: ${ e.reason }.` );
		for( const e of partial )
			lines.push( `"${ e.name }": ${ e.missing } slice${ e.missing === 1 ? '' : 's' } had no place on this wall.` );
		uiAlert( lines.join( '\n' ) );
	}
}

document.getElementById( 'importSequencesBtn' ).addEventListener( 'click', () => openImportDialog() );
