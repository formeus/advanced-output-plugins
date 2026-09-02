// Pixelmap inspector -- the right-hand property panel, generated entirely from
// PIXELMAP_SCHEMA in pixelmap.js. Adding a property means adding a row to that
// schema; there is no per-property UI code here on purpose.
//
// Two scopes, matching the reference: the Project group always applies to
// every screen, everything else applies to the current selection. With nothing
// selected, the slice groups edit the project's DEFAULTS, which is what every
// slice falls back to -- so "set the whole wall to 128px panels" is
// deselect-and-type rather than select-all-and-type.

// ---------------------------------------------------------------------------
// Reading and writing through the override layers
// ---------------------------------------------------------------------------

function inspectorTargets()
{
	// Names, filtered to slices that still exist -- a stale selection after a
	// Refresh must not resurrect settings for a slice that is gone.
	const present = new Set( projectSlices().map( s => s.sliceName ) );
	return state.selection.filter( n => present.has( n ) );
}

// The value to show. `mixed: true` when the selected slices disagree, which
// the widgets render as an empty/indeterminate control rather than silently
// picking one slice's value and hiding the difference.
function readValue( row, scope )
{
	if( scope === 'project' )
		return { value: projectProp( row.key ), mixed: false };

	const targets = inspectorTargets();
	if( targets.length === 0 )
	{
		const pm = pixelmapState();
		const value = has( pm.defaults, row.key ) ? pm.defaults[ row.key ] : SLICE_DEFAULTS[ row.key ];
		return { value, mixed: false };
	}

	const first = sliceProp( targets[ 0 ], row.key );
	for( let i = 1; i < targets.length; ++i )
		if( sliceProp( targets[ i ], row.key ) !== first )
			return { value: first, mixed: true };
	return { value: first, mixed: false };
}

function writeValue( row, scope, value )
{
	const pm = pixelmapState();
	if( scope === 'project' )
	{
		pm.project[ row.key ] = value;
	}
	else
	{
		const targets = inspectorTargets();
		if( targets.length === 0 )
		{
			pm.defaults[ row.key ] = value;
		}
		else
		{
			for( const name of targets )
			{
				if( !pm.slices[ name ] )
					pm.slices[ name ] = {};
				pm.slices[ name ][ row.key ] = value;
			}
		}
	}
	afterInspectorChange();
}

// True when this row has a value of its own at the current scope -- which is
// exactly when the reset arrow is meaningful.
function isOverridden( row, scope )
{
	const pm = pixelmapState();
	if( scope === 'project' )
		return has( pm.project, row.key );

	const targets = inspectorTargets();
	if( targets.length === 0 )
		return has( pm.defaults, row.key );
	return targets.some( name => has( pm.slices[ name ], row.key ) );
}

function resetValue( row, scope )
{
	const pm = pixelmapState();
	if( scope === 'project' )
	{
		delete pm.project[ row.key ];
	}
	else
	{
		const targets = inspectorTargets();
		if( targets.length === 0 )
		{
			delete pm.defaults[ row.key ];
		}
		else
		{
			for( const name of targets )
			{
				if( pm.slices[ name ] )
				{
					delete pm.slices[ name ][ row.key ];
					// Don't leave empty objects behind: an empty override is
					// indistinguishable from none, and keeping it would grow
					// ChaserProjects.json for nothing.
					if( Object.keys( pm.slices[ name ] ).length === 0 )
						delete pm.slices[ name ];
				}
			}
		}
	}
	afterInspectorChange();
}

function afterInspectorChange()
{
	render();
	renderInspector();
	scheduleSave();
}

// ---------------------------------------------------------------------------
// Logo upload -- shared by the inspector's button and by drag & drop
// ---------------------------------------------------------------------------

// Logos are stored as real files in ChaserAssets and referenced by name.
// Inlining them as base64 in ChaserProjects.json was rejected in the server:
// a logo is easily 100 KB and that file is read on every page load.
async function uploadLogoFile( file )
{
	if( !file || !/\.(png|jpe?g)$/i.test( file.name ) )
	{
		alert( 'Only .png and .jpg logos are supported.' );
		return null;
	}

	const dataUrl = await new Promise( ( resolve, reject ) => {
		const reader = new FileReader();
		reader.onload = () => resolve( reader.result );
		reader.onerror = reject;
		reader.readAsDataURL( file );
	} );

	const res = await fetch( '/api/asset', {
		method: 'POST',
		headers: { 'Content-Type': 'application/json' },
		body: JSON.stringify( { name: file.name, dataUrl } ),
	} );
	const data = await res.json().catch( () => ( {} ) );
	if( !res.ok || data.error )
	{
		alert( `Could not save the logo:\n\n${ data.error || res.statusText }` );
		return null;
	}

	// A re-uploaded file with the same name replaces the old bytes, so drop
	// any cached image for it or the canvas would keep drawing the old one.
	logoCache.delete( file.name );
	return file.name;
}

function applyLogoName( name )
{
	const pm = pixelmapState();
	const targets = inspectorTargets();
	if( targets.length === 0 )
	{
		pm.defaults.logo = name;
	}
	else
	{
		for( const sliceName of targets )
		{
			if( !pm.slices[ sliceName ] )
				pm.slices[ sliceName ] = {};
			pm.slices[ sliceName ].logo = name;
		}
	}
	afterInspectorChange();
}

// ---------------------------------------------------------------------------
// Widgets
// ---------------------------------------------------------------------------

function buildWidget( row, scope, current )
{
	const { value, mixed } = current;

	if( row.type === 'checkbox' )
	{
		const input = document.createElement( 'input' );
		input.type = 'checkbox';
		input.checked = !!value;
		input.indeterminate = mixed;
		input.addEventListener( 'change', () => writeValue( row, scope, input.checked ) );
		return input;
	}

	if( row.type === 'color' )
	{
		const input = document.createElement( 'input' );
		input.type = 'color';
		input.value = mixed ? '#000000' : String( value || '#000000' );
		input.addEventListener( 'input', () => writeValue( row, scope, input.value ) );
		return input;
	}

	if( row.type === 'select' || row.type === 'font' )
	{
		const select = document.createElement( 'select' );
		const options = row.type === 'font' ? FONTS : row.options;
		if( mixed )
		{
			const opt = document.createElement( 'option' );
			opt.value = '';
			opt.textContent = '—';
			select.appendChild( opt );
		}
		for( const name of options )
		{
			const opt = document.createElement( 'option' );
			opt.value = name;
			opt.textContent = name;
			select.appendChild( opt );
		}
		select.value = mixed ? '' : String( value );
		select.addEventListener( 'change', () => {
			if( select.value !== '' )
				writeValue( row, scope, select.value );
		} );
		return select;
	}

	if( row.type === 'logo' )
	{
		const wrap = document.createElement( 'div' );
		wrap.className = 'logo-cell';

		const label = document.createElement( 'span' );
		label.className = 'logo-name';
		label.textContent = mixed ? '—' : ( value || '(none)' );
		label.title = label.textContent;

		const pick = document.createElement( 'button' );
		pick.className = 'mini-btn';
		pick.textContent = '…';
		pick.title = 'Choose a logo file';

		const file = document.createElement( 'input' );
		file.type = 'file';
		file.accept = 'image/png,image/jpeg';
		file.style.display = 'none';
		file.addEventListener( 'change', async () => {
			const chosen = file.files && file.files[ 0 ];
			if( !chosen )
				return;
			const name = await uploadLogoFile( chosen );
			if( name )
				applyLogoName( name );
		} );
		pick.addEventListener( 'click', () => file.click() );

		const clear = document.createElement( 'button' );
		clear.className = 'mini-btn';
		clear.textContent = '✕';
		clear.title = 'Remove the logo';
		clear.addEventListener( 'click', () => applyLogoName( '' ) );

		wrap.appendChild( label );
		wrap.appendChild( pick );
		wrap.appendChild( clear );
		wrap.appendChild( file );
		return wrap;
	}

	const input = document.createElement( 'input' );
	if( row.type === 'number' )
	{
		input.type = 'number';
		if( row.min !== undefined ) input.min = String( row.min );
		if( row.max !== undefined ) input.max = String( row.max );
		if( row.step !== undefined ) input.step = String( row.step );
		input.value = mixed ? '' : String( value );
		input.placeholder = mixed ? '—' : '';
		input.addEventListener( 'change', () => {
			if( input.value === '' )
				return;
			let n = parseFloat( input.value );
			if( !isFinite( n ) )
				return;
			if( row.min !== undefined ) n = Math.max( row.min, n );
			if( row.max !== undefined ) n = Math.min( row.max, n );
			writeValue( row, scope, n );
		} );
	}
	else
	{
		input.type = 'text';
		input.value = mixed ? '' : String( value || '' );
		input.placeholder = mixed ? '—' : ( row.placeholder || '' );
		input.addEventListener( 'change', () => writeValue( row, scope, input.value ) );
	}
	return input;
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------

function renderInspector()
{
	const host = document.getElementById( 'inspector' );
	if( !host || state.mode !== 'pixelmap' )
		return;

	host.innerHTML = '';

	const pm = pixelmapState();
	if( !pm )
		return;

	const targets = inspectorTargets();

	const head = document.createElement( 'div' );
	head.className = 'inspector-head';
	if( targets.length === 0 )
		head.textContent = 'Editing defaults — click a slice to edit it';
	else if( targets.length === 1 )
		head.textContent = targets[ 0 ];
	else
		head.textContent = `${ targets.length } slices selected`;
	host.appendChild( head );

	if( targets.length > 0 )
	{
		const clear = document.createElement( 'button' );
		clear.className = 'inspector-clear';
		clear.textContent = 'Back to defaults';
		clear.title = 'Deselect, so the groups below edit the values every slice falls back to';
		clear.addEventListener( 'click', () => setSelection( [] ) );
		host.appendChild( clear );
	}

	for( const group of PIXELMAP_SCHEMA )
	{
		const title = document.createElement( 'div' );
		title.className = 'inspector-group';
		title.textContent = group.group;
		host.appendChild( title );

		if( group.note )
		{
			const note = document.createElement( 'div' );
			note.className = 'inspector-note';
			note.textContent = group.note;
			host.appendChild( note );
		}

		for( const row of group.rows )
		{
			const line = document.createElement( 'div' );
			line.className = 'inspector-row';

			const label = document.createElement( 'label' );
			label.textContent = row.label;
			line.appendChild( label );

			const cell = document.createElement( 'div' );
			cell.className = 'inspector-control';
			cell.appendChild( buildWidget( row, group.scope, readValue( row, group.scope ) ) );
			line.appendChild( cell );

			// Only shown when there is something to undo -- an always-visible
			// arrow says nothing about whether this row was touched.
			const reset = document.createElement( 'button' );
			reset.className = 'inspector-reset';
			reset.textContent = '⟲';
			reset.title = 'Reset to default';
			if( !isOverridden( row, group.scope ) )
				reset.classList.add( 'inactive' );
			reset.addEventListener( 'click', () => resetValue( row, group.scope ) );
			line.appendChild( reset );

			host.appendChild( line );
		}
	}
}
