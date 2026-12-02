// Pixelmap inspector -- the right-hand property panel, generated entirely from
// PIXELMAP_SCHEMA in pixelmap.js. Adding a property means adding a row to that
// schema; there is no per-property UI code here on purpose.
//
// Two scopes, chosen with the tabs at the top:
//   Slices   the current selection -- or, with nothing selected, the project's
//            DEFAULTS, which every slice falls back to. So "set the whole wall
//            to 128px panels" is deselect-and-type rather than select-all-and-
//            type, and the header always says which of the two you are editing.
//   Project  the map-wide title block and background, one value per map.
// It used to show both at once, Project first, even while slices were
// selected -- 51 rows in one column, and the top of it never applied to the
// selection you had just made.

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
	// A colour picker fires on every pixel of a drag and a number field on
	// every arrow press; one burst of edits to the same field is one undo.
	undoCoalesceKey( `pm:${ scope }:${ row.key }:${ inspectorTargets().join( '\u0000' ) }` );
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
		uiAlert( 'Only .png and .jpg logos are supported.' );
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
		uiAlert( `Could not save the logo:\n\n${ data.error || res.statusText }` );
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

	// A short choice is a segmented row, the way Resolume draws an option
	// parameter while its segments fit (Scaling: Mask | Fill | Stretch):
	// every choice visible, the current one mint. Mixed values press none.
	// Longer lists -- the nine positions, the fonts -- stay dropdowns.
	if( row.type === 'select' && row.options.length >= 2 && row.options.length <= 5 &&
		row.options.join( '' ).length <= 26 )
	{
		const group = document.createElement( 'div' );
		group.className = 'segmented';
		group.setAttribute( 'role', 'group' );
		group.setAttribute( 'aria-label', row.label );
		for( const name of row.options )
		{
			const seg = document.createElement( 'button' );
			const on = !mixed && String( value ) === name;
			seg.className = 'seg' + ( on ? ' current' : '' );
			seg.textContent = name;
			seg.title = name;
			seg.setAttribute( 'aria-pressed', on ? 'true' : 'false' );
			seg.addEventListener( 'click', () => {
				if( !on )
					writeValue( row, scope, name );
			} );
			group.appendChild( seg );
		}
		return group;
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
		pick.innerHTML = iconHtml( 'folder' );
		pick.title = 'Choose a logo file';
		pick.setAttribute( 'aria-label', 'Choose a logo file' );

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
		clear.innerHTML = iconHtml( 'x' );
		clear.title = 'Remove the logo';
		clear.setAttribute( 'aria-label', 'Remove the logo' );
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

// Per-viewer conveniences (which tab, which groups are open), so localStorage:
// they are not part of the document, and a private window forgetting them
// costs nothing.
const kInspectorViewKey = 'chaserEditor.inspector';
let inspectorView = null;

function inspectorViewState()
{
	if( inspectorView )
		return inspectorView;
	inspectorView = { tab: 'slices', open: {}, help: {} };
	try
	{
		const saved = JSON.parse( localStorage.getItem( kInspectorViewKey ) || 'null' );
		if( saved && typeof saved === 'object' )
		{
			if( saved.tab === 'project' )
				inspectorView.tab = 'project';
			if( saved.open && typeof saved.open === 'object' )
				inspectorView.open = saved.open;
		}
	}
	catch ( e )
	{
		// Defaults stand.
	}
	return inspectorView;
}

function storeInspectorView()
{
	try
	{
		localStorage.setItem( kInspectorViewKey, JSON.stringify( { tab: inspectorView.tab, open: inspectorView.open } ) );
	}
	catch ( e )
	{
		// Per-viewer convenience only.
	}
}

function groupIsOpen( group )
{
	const view = inspectorViewState();
	return has( view.open, group.group ) ? !!view.open[ group.group ] : !!group.open;
}

function renderInspector()
{
	const host = document.getElementById( 'inspector' );
	if( !host || state.mode !== 'pixelmap' )
		return;

	// Rebuilt on every change, so keep the reader where they were.
	const scrollTop = host.scrollTop || 0;
	host.innerHTML = '';

	const pm = pixelmapState();
	if( !pm )
		return;

	const view = inspectorViewState();
	const targets = inspectorTargets();
	// Selecting slices is a request to edit them; jump to their tab.
	if( targets.length > 0 && view.tab !== 'slices' )
		view.tab = 'slices';
	const scope = view.tab === 'project' ? 'project' : 'slice';

	const top = document.createElement( 'div' );
	top.className = 'inspector-top';

	const tabs = document.createElement( 'div' );
	tabs.className = 'tabs';
	tabs.setAttribute( 'role', 'group' );
	tabs.setAttribute( 'aria-label', 'What the settings apply to' );
	for( const [ id, label ] of [ [ 'slices', 'Slices' ], [ 'project', 'Project' ] ] )
	{
		const tab = document.createElement( 'button' );
		tab.className = 'mode-btn' + ( view.tab === id ? ' current' : '' );
		tab.textContent = label;
		tab.setAttribute( 'aria-pressed', view.tab === id ? 'true' : 'false' );
		tab.addEventListener( 'click', () => {
			if( view.tab === id )
				return;
			view.tab = id;
			storeInspectorView();
			renderInspector();
		} );
		tabs.appendChild( tab );
	}
	top.appendChild( tabs );

	const title = document.createElement( 'h2' );
	title.className = 'scope-title';
	const note = document.createElement( 'p' );
	note.className = 'scope-note';
	if( scope === 'project' )
	{
		title.textContent = 'Whole map';
		note.textContent = 'One title block and background for the map, or for each screen in the Output map.';
	}
	else if( targets.length === 0 )
	{
		title.textContent = 'Defaults';
		note.textContent = 'Every slice inherits these. Click, ⇧-click or drag across slices to give them their own values.';
	}
	else
	{
		title.textContent = targets.length === 1 ? targets[ 0 ] : `${ targets.length } slices`;
		title.title = targets.join( ', ' );
		note.textContent = 'Changes here apply only to the selection. Mixed values show —.';
	}
	top.appendChild( title );
	top.appendChild( note );

	if( scope === 'slice' && targets.length > 1 )
	{
		const chips = document.createElement( 'div' );
		chips.className = 'scope-chips';
		const shown = targets.slice( 0, 8 );
		for( const name of shown )
		{
			const chip = document.createElement( 'span' );
			chip.className = 'scope-chip';
			chip.textContent = name;
			chips.appendChild( chip );
		}
		if( targets.length > shown.length )
		{
			const more = document.createElement( 'span' );
			more.className = 'scope-chip';
			more.textContent = `+${ targets.length - shown.length } more`;
			chips.appendChild( more );
		}
		top.appendChild( chips );
	}

	if( scope === 'slice' && targets.length > 0 )
	{
		const clear = document.createElement( 'button' );
		clear.className = 'inspector-clear';
		clear.innerHTML = iconHtml( 'left' ) + '<span>Back to defaults</span>';
		clear.title = 'Deselect (Esc), so the groups below edit the values every slice falls back to';
		clear.addEventListener( 'click', () => setSelection( [] ) );
		top.appendChild( clear );
	}
	host.appendChild( top );

	for( const group of PIXELMAP_SCHEMA )
	{
		if( group.scope !== scope )
			continue;

		const details = document.createElement( 'details' );
		details.className = 'pm-group';
		details.open = groupIsOpen( group );
		details.addEventListener( 'toggle', () => {
			view.open[ group.group ] = details.open;
			storeInspectorView();
		} );

		const summary = document.createElement( 'summary' );
		const changed = group.rows.filter( row => isOverridden( row, group.scope ) ).length;
		summary.innerHTML = iconHtml( 'chevron', 'chev' );
		const name = document.createElement( 'span' );
		name.className = 'pm-group-title';
		name.textContent = group.group;
		summary.appendChild( name );
		// Shown even when the group is closed: an override you can't see is
		// the one that surprises you on the exported card.
		if( changed > 0 )
		{
			const badge = document.createElement( 'span' );
			badge.className = 'pm-changed';
			badge.textContent = `${ changed } changed`;
			summary.appendChild( badge );
		}

		let help = null;
		if( group.help )
		{
			const helpBtn = document.createElement( 'button' );
			helpBtn.className = 'pm-help-btn';
			helpBtn.innerHTML = iconHtml( 'info' );
			helpBtn.setAttribute( 'aria-label', `About ${ group.group }` );
			helpBtn.title = `About ${ group.group }`;
			const showing = !!view.help[ group.group ];
			helpBtn.setAttribute( 'aria-expanded', showing ? 'true' : 'false' );
			help = document.createElement( 'p' );
			help.className = 'pm-help';
			help.textContent = group.help;
			help.hidden = !showing;
			// Inside <summary>, so it must not also toggle the group.
			helpBtn.addEventListener( 'click', ( ev ) => {
				ev.preventDefault();
				ev.stopPropagation();
				view.help[ group.group ] = !view.help[ group.group ];
				help.hidden = !view.help[ group.group ];
				helpBtn.setAttribute( 'aria-expanded', view.help[ group.group ] ? 'true' : 'false' );
				if( view.help[ group.group ] )
					details.open = true;
			} );
			summary.appendChild( helpBtn );
		}
		details.appendChild( summary );
		if( help )
			details.appendChild( help );

		const body = document.createElement( 'div' );
		body.className = 'pm-body';
		for( const row of group.rows )
		{
			const overridden = isOverridden( row, group.scope );
			const line = document.createElement( 'div' );
			line.className = 'inspector-row' + ( overridden ? ' overridden' : '' );

			const widget = buildWidget( row, group.scope, readValue( row, group.scope ) );
			const fieldId = `pm-${ row.key }`;
			const label = document.createElement( 'label' );
			label.textContent = row.label;
			label.title = row.label;
			if( row.type !== 'logo' )
			{
				widget.id = fieldId;
				label.htmlFor = fieldId;
			}
			line.appendChild( label );

			const cell = document.createElement( 'div' );
			cell.className = 'inspector-control';
			cell.appendChild( widget );
			line.appendChild( cell );

			// Only shown when there is something to undo -- an always-visible
			// reset says nothing about whether this row was touched.
			const reset = document.createElement( 'button' );
			reset.className = 'inspector-reset';
			reset.innerHTML = iconHtml( 'reset' );
			reset.title = targets.length > 0 && group.scope === 'slice' ? 'Back to the default value' : 'Back to the built-in value';
			reset.setAttribute( 'aria-label', `Reset ${ row.label }` );
			if( !overridden )
			{
				reset.classList.add( 'inactive' );
				reset.tabIndex = -1;
			}
			reset.addEventListener( 'click', () => resetValue( row, group.scope ) );
			line.appendChild( reset );

			body.appendChild( line );
		}
		details.appendChild( body );
		host.appendChild( details );
	}

	host.scrollTop = scrollTop;
}
