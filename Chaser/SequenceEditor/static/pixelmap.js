// Pixelmap -- draws every slice as an LED test card (checkerboard, panel
// coordinates, logo, metadata, deco) and exports it as a PNG.
//
// Nothing here touches the FFGL plugins. A pixelmap is a picture made in the
// browser and written to disk; ChaserSequences.json is not involved at all.
//
// THE structural decision in this file: there is ONE renderer, `drawPixelmap`,
// and it draws in *map space* -- composition pixels for the Input map, screen
// pixels for the Output map -- putting every point through a supplied
// transform. The on-screen preview passes the fit-to-canvas transform; the
// export passes identity onto an offscreen canvas the size of the composition
// (or the screen). So the exported PNG is the preview by construction, at a
// different resolution. Two separate drawing routines would drift apart on the
// first fix.

// ---------------------------------------------------------------------------
// Property model
//
// Sparse overrides, never a full copy per slice: a slice's entry in
// `pixelmap.slices` holds ONLY the keys that differ. That is what makes the
// reset arrow ("instant regret button") almost free -- a row shows it exactly
// when the key is present, and clicking it deletes the key. A full per-slice
// copy would need a separate defaults table just to know what to compare to.
// ---------------------------------------------------------------------------

const POSITIONS = [
	"Don't Show",
	'Top Left', 'Top Center', 'Top Right',
	'Center Left', 'Center', 'Center Right',
	'Bottom Left', 'Bottom Center', 'Bottom Right',
];

// A fixed list rather than an enumeration: a browser has no reliable way to
// list installed fonts, and a name the machine doesn't have silently falls
// back to something else anyway.
const FONTS = [ 'Arial', 'Helvetica', 'Verdana', 'Georgia', 'Times New Roman', 'Courier New', 'Menlo' ];

const PROJECT_DEFAULTS = {
	font: 'Arial',
	fontSize: 45,
	position: 'Bottom Right',
	showScreenName: true,
	showResolution: true,
	showProjectInfo: false,
	projectInfo: '',
	showAspectRatio: false,
	showBorder: false,
	transparentBackground: false,
	background: '#101418',
};

// Panel Size X/Y is the size of ONE LED panel IN PIXELS, not a panel count.
// The source documentation says "amount of LED panels in a row and column",
// but its own screenshot's arithmetic says otherwise and is unambiguous:
// Size 200 + pitch 5mm on a 1008x1512 slice is shown as "5.0m x 7.6m"
// (1008 * 5mm = 5040mm) over a 5-column x 8-row grid (ceil(1008/200) = 6,
// ceil(1512/200) = 8). Confirmed with the user. Physical size is therefore
// pixels * pitch -- multiplied, not "divided by the pixel pitch" as the prose
// claims. This is the one place where the reference docs must not be believed.
const SLICE_DEFAULTS = {
	// Main
	name: '',// blank = use the slice's real name

	// Panel
	panelMode: 'Fit to Slice',
	sizeX: 200,
	sizeY: 300,
	pitchH: 5,
	pitchV: 5,
	// Per SQUARE METRE of LED, which is how panel datasheets and rental stock
	// lists quote both figures -- and the only form that survives being applied
	// to slices of wildly different sizes. Derived from the reference card, which
	// is exact at these numbers: 768x1024 px at 3.90625mm pitch is 3.00m x 4.00m
	// = 12.00 m2, so 30 kg/m2 * 12 = "360.0kg", and 360 W/m2 * 12 = 4320W which
	// on three phases at 230V is 4320 / (sqrt(3) * 230) = "10.84A". Both printed
	// values fall out to the last digit, so the model is right, not merely close.
	powerPerSqm: 360,
	weightPerSqm: 30,
	voltage: 230,
	phases: 3,
	autoColor: true,
	colorA: '#c0295a',
	colorB: '#8e1f42',
	coordinates: 'Letter, Number',
	coordFontPct: 17,
	gridWidth: 1,
	gridColor: '#000000',

	// Logo
	//
	// A filename, not blank, and deliberately so: ChaserAssets is a single
	// folder shared by every project, so naming the file here makes the same
	// logo appear in every project without setting it per project -- which is
	// what the user asked for. A project that wants a different one overrides
	// `logo`; the Logo row's x button sets it to '' to have none at all.
	//
	// If the file is ever deleted the load fails, `entry.failed` is set and
	// nothing is drawn. It cannot hang the export -- awaitLogo() resolves on
	// `error` as well as `load`.
	logo: 'PixleMapLogo.png',
	// Percent of the slice's SHORTER side, not pixels -- see the note above
	// SHORT_SIDE_PERCENT_KEYS.
	logoSizePct: 70,
	logoPosition: 'Center',

	// Info
	infoFont: 'Arial',
	orientation: 'Normal',
	// Up in the corner next to TopLeft, not in the middle: with the logo pinned
	// to the centre at 70% the middle is spoken for, and the name reads better
	// as a header than as one more line in the stack under the logo.
	namePos: 'Top Left',
	// Bigger than the data lines now that it is a corner header rather than a
	// line in the centre column -- it names the slice from a distance, which is
	// the one thing you read before walking up to it.
	nameFontPct: 5,
	dataFontPct: 3.5,
	// Top Left, not Center: it is the slice's origin, and printing it anywhere
	// else makes you work out which corner it refers to.
	topLeftPos: 'Top Left',
	resolutionPos: 'Center',
	aspectPos: "Don't Show",
	physicalPos: 'Center',
	powerPos: "Don't Show",
	weightPos: "Don't Show",
	units: 'Metric',

	// Deco
	//
	// Cross and corner points on, both circles off. That is the user's own
	// setup: at a 70% logo the circles run underneath it and add clutter rather
	// than information. Both are still there and still worth turning on for a
	// card without a big logo -- see the CLAUDE.md note on why only one of them
	// can reveal a stretched output.
	cross: true,
	circle: false,
	innerCircle: false,
	// Diameter as a percent of the slice's shorter side, matching logoSizePct's
	// convention (a full size, not a radius). 80 puts it clearly inside the
	// inscribed ellipse instead of grazing it at the short-axis extremes, where
	// the two would touch and read as a rendering glitch.
	innerCirclePct: 80,
	corners: true,
	lineWidth: 2,
	dotSize: 8,
	decoColor: '#ffffff',
};

// Logo size and the two info font sizes are percentages of the slice's SHORTER
// side, not absolute pixels.
//
// Absolute pixels only look right at one slice size. The reference card is a
// 1008x1512 slice, where a 200px logo and a 42px name read perfectly; drop the
// same numbers on a 426x347 slice and the logo swallows a third of the card and
// the labels run off the edge. Percentages make one setting correct for a whole
// wall of mixed slice sizes, which is the normal case.
//
// The keys were RENAMED rather than reinterpreted (logoSize -> logoSizePct and
// so on) because the unit changed: a stored 200 meant 200px and would mean
// 200% of the short side. Silently rereading it would blow every logo up to
// twice the slice. The old keys are stripped on load instead.
const SHORT_SIDE_PERCENT_KEYS = { logoSize: 'logoSizePct', nameFontSize: 'nameFontPct', dataFontSize: 'dataFontPct' };

// Drives the inspector. One row per property; `type` picks the widget. This is
// UI only -- the renderer reads values by `key` and never looks at this table,
// so regrouping or relabelling rows here cannot change a pixel of the export.
//
// `scope` is 'project' (one value for the whole map) or 'slice' (the
// selection, or the defaults every slice inherits when nothing is selected).
// `open` is whether the group starts expanded; `help` sits behind the group's
// info button. Labels are unique across the inspector on purpose: three rows
// used to be called "Position" / "Font" / "Name".
const PIXELMAP_SCHEMA = [
	{
		group: 'Name',
		scope: 'slice',
		open: true,
		rows: [
			{ key: 'name', label: 'Display name', type: 'text', placeholder: '(slice name)' },
		],
	},
	{
		group: 'Panels',
		scope: 'slice',
		open: true,
		help: 'Size X/Y is one panel in pixels, not a panel count. Fit to Slice treats it as a target and divides the slice into whole panels, so none is a clipped sliver; Exact Pixels keeps the size and clips the last row and column. Pixel pitch turns pixels into metres.',
		rows: [
			{ key: 'panelMode', label: 'Panel grid', type: 'select', options: [ 'Fit to Slice', 'Exact Pixels' ] },
			{ key: 'sizeX', label: 'Panel width px', type: 'number', min: 1, max: 4096, step: 1 },
			{ key: 'sizeY', label: 'Panel height px', type: 'number', min: 1, max: 4096, step: 1 },
			{ key: 'pitchH', label: 'Pitch horizontal mm', type: 'number', min: 0.1, max: 200, step: 0.1 },
			{ key: 'pitchV', label: 'Pitch vertical mm', type: 'number', min: 0.1, max: 200, step: 0.1 },
		],
	},
	{
		group: 'Colour & grid',
		scope: 'slice',
		open: true,
		help: 'Auto Color spreads the hue of Color A across the slices, keeping the shades of A and B; untick it to use Color A and B exactly as they are.',
		rows: [
			{ key: 'autoColor', label: 'Auto colour per slice', type: 'checkbox' },
			{ key: 'colorA', label: 'Color A', type: 'color' },
			{ key: 'colorB', label: 'Color B', type: 'color' },
			{ key: 'gridWidth', label: 'Grid line width', type: 'number', min: 0, max: 40, step: 0.5 },
			{ key: 'gridColor', label: 'Grid colour', type: 'color' },
		],
	},
	{
		group: 'Panel coordinates',
		scope: 'slice',
		rows: [
			{ key: 'coordinates', label: 'Coordinates', type: 'select', options: [ "Don't Show", 'Letter', 'Number', 'Letter, Number', 'Number, Letter' ] },
			{ key: 'coordFontPct', label: 'Coordinate size %', type: 'number', min: 1, max: 100, step: 1 },
		],
	},
	{
		group: 'Logo',
		scope: 'slice',
		open: true,
		help: 'Drop a .png or .jpg onto the canvas, or choose one here. Size is a percent of the slice\'s shorter side.',
		rows: [
			{ key: 'logo', label: 'Logo file', type: 'logo' },
			{ key: 'logoSizePct', label: 'Logo size %', type: 'number', min: 1, max: 200, step: 0.5 },
			{ key: 'logoPosition', label: 'Logo position', type: 'select', options: POSITIONS },
		],
	},
	{
		group: 'Labels',
		scope: 'slice',
		help: 'Font sizes are a percent of the slice\'s shorter side. Everything that shares a position stacks into one block, so nothing overlaps.',
		rows: [
			{ key: 'infoFont', label: 'Label font', type: 'font' },
			{ key: 'orientation', label: 'Orientation', type: 'select', options: [ 'Normal', 'Rotated' ] },
			{ key: 'nameFontPct', label: 'Name size %', type: 'number', min: 0.2, max: 40, step: 0.1 },
			{ key: 'dataFontPct', label: 'Data size %', type: 'number', min: 0.2, max: 40, step: 0.1 },
			{ key: 'units', label: 'Units', type: 'select', options: [ 'Metric', 'Imperial' ] },
		],
	},
	{
		group: 'Label positions',
		scope: 'slice',
		rows: [
			{ key: 'namePos', label: 'Name', type: 'select', options: POSITIONS },
			{ key: 'topLeftPos', label: 'Top-left X,Y', type: 'select', options: POSITIONS },
			{ key: 'resolutionPos', label: 'Resolution', type: 'select', options: POSITIONS },
			{ key: 'aspectPos', label: 'Aspect ratio', type: 'select', options: POSITIONS },
			{ key: 'physicalPos', label: 'Physical size', type: 'select', options: POSITIONS },
			{ key: 'powerPos', label: 'Power', type: 'select', options: POSITIONS },
			{ key: 'weightPos', label: 'Weight', type: 'select', options: POSITIONS },
		],
	},
	{
		group: 'Power & weight',
		scope: 'slice',
		help: 'Per square metre of LED, the way panel datasheets quote them. Current is P / (√3 · V) on three phases, P / V on one.',
		rows: [
			{ key: 'powerPerSqm', label: 'Power W/m²', type: 'number', min: 0, max: 5000, step: 1 },
			{ key: 'weightPerSqm', label: 'Weight kg/m²', type: 'number', min: 0, max: 500, step: 0.1 },
			{ key: 'voltage', label: 'Voltage V', type: 'number', min: 1, max: 1000, step: 1 },
			{ key: 'phases', label: 'Phases', type: 'number', min: 1, max: 3, step: 1 },
		],
	},
	{
		group: 'Deco',
		scope: 'slice',
		help: 'Circle is stretched to fit the slice; Inner circle stays a true circle, so it goes oval if the output is stretched -- which is what it is there to show.',
		rows: [
			{ key: 'cross', label: 'Cross', type: 'checkbox' },
			{ key: 'circle', label: 'Circle (fits slice)', type: 'checkbox' },
			{ key: 'innerCircle', label: 'Inner circle (true)', type: 'checkbox' },
			{ key: 'innerCirclePct', label: 'Inner circle size %', type: 'number', min: 1, max: 200, step: 1 },
			{ key: 'corners', label: 'Corner points', type: 'checkbox' },
			{ key: 'lineWidth', label: 'Line width', type: 'number', min: 0, max: 40, step: 0.5 },
			{ key: 'dotSize', label: 'Dot size', type: 'number', min: 0, max: 200, step: 1 },
			{ key: 'decoColor', label: 'Deco colour', type: 'color' },
		],
	},
	{
		group: 'Title block',
		scope: 'project',
		open: true,
		help: 'One block of text for the whole map (or for each screen in the Output map): screen name, resolution, your own line of info.',
		rows: [
			{ key: 'position', label: 'Title position', type: 'select', options: POSITIONS },
			{ key: 'font', label: 'Title font', type: 'font' },
			{ key: 'fontSize', label: 'Title size px', type: 'number', min: 4, max: 400, step: 1 },
			{ key: 'showScreenName', label: 'Show screen name', type: 'checkbox' },
			{ key: 'showResolution', label: 'Show resolution', type: 'checkbox' },
			{ key: 'showAspectRatio', label: 'Show aspect ratio', type: 'checkbox' },
			{ key: 'showProjectInfo', label: 'Show project info', type: 'checkbox' },
			{ key: 'projectInfo', label: 'Project info', type: 'text' },
		],
	},
	{
		group: 'Background',
		scope: 'project',
		open: true,
		rows: [
			{ key: 'showBorder', label: 'Show border', type: 'checkbox' },
			{ key: 'transparentBackground', label: 'Transparent background', type: 'checkbox' },
			{ key: 'background', label: 'Background colour', type: 'color' },
		],
	},
];

function newPixelmapState()
{
	return { view: 'input', screen: '', folder: '', project: {}, defaults: {}, slices: {} };
}

// Lazily attached, so a project saved before pixelmaps existed picks one up on
// first use instead of needing a migration pass.
function pixelmapState()
{
	const p = project();
	if( !p )
		return null;
	if( !p.pixelmap || typeof p.pixelmap !== 'object' )
		p.pixelmap = newPixelmapState();
	const pm = p.pixelmap;
	if( pm.view !== 'output' ) pm.view = 'input';
	if( typeof pm.screen !== 'string' ) pm.screen = '';
	if( typeof pm.folder !== 'string' ) pm.folder = '';
	if( !pm.project || typeof pm.project !== 'object' ) pm.project = {};
	if( !pm.defaults || typeof pm.defaults !== 'object' ) pm.defaults = {};
	if( !pm.slices || typeof pm.slices !== 'object' ) pm.slices = {};

	// Drop the pre-percent keys wherever they were overridden. Left in place
	// they are inert -- nothing reads them -- but they would sit in the file
	// forever looking like live settings, and the number in them is a pixel
	// count that no longer means anything.
	dropLegacySizes( pm.defaults );
	for( const key of Object.keys( pm.slices ) )
		dropLegacySizes( pm.slices[ key ] );

	return pm;
}

function dropLegacySizes( bag )
{
	if( !bag )
		return;
	for( const old of Object.keys( SHORT_SIDE_PERCENT_KEYS ) )
		delete bag[ old ];
}

function has( obj, key )
{
	return !!obj && Object.prototype.hasOwnProperty.call( obj, key );
}

function projectProp( key )
{
	const pm = pixelmapState();
	if( has( pm && pm.project, key ) )
		return pm.project[ key ];
	return PROJECT_DEFAULTS[ key ];
}

// Three layers: this slice's own override, then the project's editable
// defaults, then the built-in defaults.
function sliceProp( sliceName, key )
{
	const pm = pixelmapState();
	if( !pm )
		return SLICE_DEFAULTS[ key ];
	if( has( pm.slices[ sliceName ], key ) )
		return pm.slices[ sliceName ][ key ];
	if( has( pm.defaults, key ) )
		return pm.defaults[ key ];
	return SLICE_DEFAULTS[ key ];
}

// ---------------------------------------------------------------------------
// Auto colour
//
// One hue per slice, spread evenly around the wheel in slice order. A wall of
// identically coloured test cards tells you nothing about WHICH card you are
// looking at from thirty metres away; a hue does, instantly, without reading
// the label.
//
// Color A and Color B are not bypassed -- they supply the starting hue and the
// two lightnesses, so the whole spread still follows them. That keeps both
// controls meaningful with Auto Color on, instead of leaving them dead.
// ---------------------------------------------------------------------------

function hexToHsl( hex )
{
	const m = /^#?([0-9a-f]{6})$/i.exec( String( hex || '' ).trim() );
	// Not a hex colour (a CSS name, or something the picker never wrote):
	// fall back to the built-in rather than producing NaN in every channel.
	const int = m ? parseInt( m[ 1 ], 16 ) : 0xc0295a;
	const r = ( ( int >> 16 ) & 255 ) / 255;
	const g = ( ( int >> 8 ) & 255 ) / 255;
	const b = ( int & 255 ) / 255;

	const max = Math.max( r, g, b ), min = Math.min( r, g, b );
	const l = ( max + min ) / 2;
	const d = max - min;
	if( d < 1e-6 )
		return { h: 0, s: 0, l };

	const s = l > 0.5 ? d / ( 2 - max - min ) : d / ( max + min );
	let h;
	if( max === r ) h = ( g - b ) / d + ( g < b ? 6 : 0 );
	else if( max === g ) h = ( b - r ) / d + 2;
	else h = ( r - g ) / d + 4;
	return { h: h * 60, s, l };
}

function hslToHex( h, s, l )
{
	h = ( ( h % 360 ) + 360 ) % 360;
	const c = ( 1 - Math.abs( 2 * l - 1 ) ) * s;
	const x = c * ( 1 - Math.abs( ( ( h / 60 ) % 2 ) - 1 ) );
	const m = l - c / 2;
	let rgb;
	if( h < 60 ) rgb = [ c, x, 0 ];
	else if( h < 120 ) rgb = [ x, c, 0 ];
	else if( h < 180 ) rgb = [ 0, c, x ];
	else if( h < 240 ) rgb = [ 0, x, c ];
	else if( h < 300 ) rgb = [ x, 0, c ];
	else rgb = [ c, 0, x ];
	const hex = rgb
		.map( v => Math.round( Math.min( 255, Math.max( 0, ( v + m ) * 255 ) ) ).toString( 16 ).padStart( 2, '0' ) )
		.join( '' );
	return '#' + hex;
}

// The two checkerboard colours a slice actually draws with.
function effectiveColors( sliceName )
{
	const a = sliceProp( sliceName, 'colorA' );
	const b = sliceProp( sliceName, 'colorB' );
	if( !sliceProp( sliceName, 'autoColor' ) )
		return [ a, b ];

	const all = projectSlices();
	const idx = all.findIndex( s => s.sliceName === sliceName );
	if( idx < 0 || all.length < 2 )
		return [ a, b ];

	// Descending, so the spread runs pink -> magenta -> blue -> green -> amber
	// the way the reference sheet does. Hidden slices stay in the count on
	// purpose: showing or hiding one must not recolour the whole wall.
	const base = hexToHsl( a );
	const dark = hexToHsl( b );
	const h = base.h - ( idx / all.length ) * 360;
	return [ hslToHex( h, base.s, base.l ), hslToHex( h, dark.s, dark.l ) ];
}

// ---------------------------------------------------------------------------
// Geometry
// ---------------------------------------------------------------------------

// Input uses InputRect (composition space), Output uses OutputRect (screen
// space). Both are kept as real 4-vertex quads because slices are genuinely
// rotated on a real rig -- see Chaser/CLAUDE.md.
function pixelmapQuad( s )
{
	const pm = pixelmapState();
	const verts = pm && pm.view === 'output' ? s.outputVertices : s.vertices;
	return Array.isArray( verts ) && verts.length >= 4 ? verts : null;
}

// The screens this project knows about, with their real output resolution.
// Slices captured before the parser reported it have no screenWidth, which is
// exactly the case the Output view has to explain rather than crash on.
function pixelmapScreens()
{
	const out = [];
	const seen = new Map();
	for( const s of projectSlices() )
	{
		const name = s.screenName || '';
		if( !seen.has( name ) )
		{
			const entry = { name, width: s.screenWidth || 0, height: s.screenHeight || 0 };
			seen.set( name, entry );
			out.push( entry );
		}
	}
	return out;
}

function currentScreen()
{
	const pm = pixelmapState();
	const screens = pixelmapScreens();
	if( screens.length === 0 )
		return null;
	return screens.find( s => s.name === ( pm ? pm.screen : '' ) ) || screens[ 0 ];
}

// True when the Output view has nothing to draw because this project's slice
// snapshot predates OutputRect being recorded. Checked explicitly so the view
// can say so instead of silently rendering an empty canvas.
function outputGeometryMissing()
{
	const pm = pixelmapState();
	if( !pm || pm.view !== 'output' )
		return false;
	const slices = projectSlices();
	if( slices.length === 0 )
		return false;
	return !slices.some( s => Array.isArray( s.outputVertices ) && s.outputVertices.length >= 4 );
}

// The size of the image being drawn: composition size for Input, the screen's
// own resolution for Output. Both fall back to the bounding box of whatever
// geometry there is, so an old snapshot still draws something sensible.
function pixelmapCanvasSize( screenName )
{
	const p = project();
	const pm = pixelmapState();
	if( pm && pm.view === 'output' )
	{
		const screens = pixelmapScreens();
		const sc = screenName != null ? screens.find( s => s.name === screenName ) : currentScreen();
		if( sc && sc.width > 0 && sc.height > 0 )
			return { w: sc.width, h: sc.height };
	}
	else if( p && p.compWidth > 0 && p.compHeight > 0 )
	{
		return { w: p.compWidth, h: p.compHeight };
	}

	let maxX = 1, maxY = 1;
	for( const s of projectSlices() )
	{
		const q = pixelmapQuad( s );
		if( !q )
			continue;
		for( const [ x, y ] of q )
		{
			maxX = Math.max( maxX, x );
			maxY = Math.max( maxY, y );
		}
	}
	return { w: Math.ceil( maxX ), h: Math.ceil( maxY ) };
}

function anchorUV( position )
{
	const inset = 0.02;
	let u = 0.5, v = 0.5, hAlign = 'center', vAlign = 'middle';
	if( position.endsWith( 'Left' ) ) { u = inset; hAlign = 'left'; }
	else if( position.endsWith( 'Right' ) ) { u = 1 - inset; hAlign = 'right'; }
	if( position.startsWith( 'Top' ) ) { v = inset; vAlign = 'top'; }
	else if( position.startsWith( 'Bottom' ) ) { v = 1 - inset; vAlign = 'bottom'; }
	return { u, v, hAlign, vAlign };
}

// ---------------------------------------------------------------------------
// Info values
// ---------------------------------------------------------------------------

function gcd( a, b )
{
	a = Math.round( a );
	b = Math.round( b );
	while( b )
	{
		const t = b;
		b = a % b;
		a = t;
	}
	return a || 1;
}

function aspectRatioText( w, h )
{
	const g = gcd( w, h );
	const rw = Math.round( w / g );
	const rh = Math.round( h / g );
	// A ratio like 1013:1519 is noise, not information -- fall back to a
	// decimal once the reduced form stops being readable.
	if( rw > 64 || rh > 64 )
		return `${ ( w / Math.max( 1, h ) ).toFixed( 2 ) } : 1`;
	return `${ rw }:${ rh }`;
}

// The label wording throughout is the reference card's, spelled-out rather than
// terse: "W 768 X H 1024" instead of "1008 x 1512", "X 0,Y 0" instead of a bare
// pair of numbers. On a wall carrying five different numeric facts at once, the
// prefix is what tells you which one you are looking at from across the room --
// two unlabelled numbers separated by a comma could be a position, a resolution
// or a physical size.

// Physical size = pixels * pixel pitch (mm). See the SLICE_DEFAULTS comment
// for why this multiplies rather than divides.
function physicalSizeText( widthPx, heightPx, pitchH, pitchV, units )
{
	const mmW = widthPx * pitchH;
	const mmH = heightPx * pitchV;
	if( units === 'Imperial' )
	{
		const fmt = ( mm ) => {
			const inches = mm / 25.4;
			const feet = Math.floor( inches / 12 );
			const rest = Math.round( inches - feet * 12 );
			return feet > 0 ? `${ feet }'${ rest }"` : `${ Math.round( inches ) }"`;
		};
		return `W ${ fmt( mmW ) } X H ${ fmt( mmH ) }`;
	}
	// Always metres to two decimals, never a switch to mm below 1m: a column of
	// labels whose unit changes with the slice can't be compared at a glance,
	// and half a metre reads fine as 0.50(m).
	const fmt = ( mm ) => `${ ( mm / 1000 ).toFixed( 2 ) }(m)`;
	return `W ${ fmt( mmW ) } X H ${ fmt( mmH ) }`;
}

// Square metres of actual LED -- the unit both the power and the weight figures
// are quoted in.
function sliceAreaSqm( widthPx, heightPx, pitchH, pitchV )
{
	return ( widthPx * pitchH * heightPx * pitchV ) / 1e6;
}

// Current per phase. Single phase is P/V; three phase is the standard
// P/(sqrt(3)*V), which is what reproduces the reference card's 10.84A exactly.
function powerText( areaSqm, wattsPerSqm, voltage, phases )
{
	const watts = areaSqm * Math.max( 0, wattsPerSqm );
	const v = Math.max( 1, voltage );
	const n = Math.min( 3, Math.max( 1, Math.round( phases ) ) );
	const divisor = n === 3 ? Math.sqrt( 3 ) * v : n * v;
	const amps = watts / divisor;
	return `${ amps.toFixed( 2 ) }A | ${ v }V | ${ n } Phase${ n === 1 ? '' : 's' }`;
}

function weightText( areaSqm, kgPerSqm, units )
{
	const kg = areaSqm * Math.max( 0, kgPerSqm );
	if( units === 'Imperial' )
		return `Weight: ${ ( kg * 2.20462 ).toFixed( 1 ) }lbs`;
	return `Weight: ${ kg.toFixed( 1 ) }kg`;
}

function columnLetters( index )
{
	// 0 -> A, 25 -> Z, 26 -> AA. Walls wider than 26 panels are ordinary.
	let n = index;
	let out = '';
	do
	{
		out = String.fromCharCode( 65 + ( n % 26 ) ) + out;
		n = Math.floor( n / 26 ) - 1;
	} while( n >= 0 );
	return out;
}

// Letter = row, number = column -- the reference's own grid reads A1 A2 A3
// across the first row and B1 on the second.
function coordinateLabel( mode, row, col )
{
	if( mode === 'Letter' ) return columnLetters( row );
	if( mode === 'Number' ) return String( col + 1 );
	if( mode === 'Number, Letter' ) return `${ col + 1 }${ columnLetters( row ) }`;
	return `${ columnLetters( row ) }${ col + 1 }`;
}

// ---------------------------------------------------------------------------
// Logo cache
//
// Images load asynchronously, and the preview and the export need opposite
// behaviour: the preview must never block (it kicks off a load and redraws on
// arrival), the export must wait (or the PNG comes out without the logo,
// depending on whether it happened to be cached -- a bug that only shows on a
// fresh page load).
// ---------------------------------------------------------------------------

const logoCache = new Map();

function logoEntry( name, onReady )
{
	let entry = logoCache.get( name );
	if( entry )
		return entry;

	const img = new Image();
	entry = { img, loaded: false, failed: false };
	logoCache.set( name, entry );
	img.addEventListener( 'load', () => {
		entry.loaded = true;
		if( onReady )
			onReady();
	} );
	img.addEventListener( 'error', () => { entry.failed = true; } );
	img.src = '/api/asset?name=' + encodeURIComponent( name );
	return entry;
}

function awaitLogo( name )
{
	return new Promise( ( resolve ) => {
		const entry = logoEntry( name );
		if( entry.loaded || entry.failed )
		{
			resolve();
			return;
		}
		entry.img.addEventListener( 'load', () => resolve() );
		entry.img.addEventListener( 'error', () => resolve() );
	} );
}

function logosInUse( slices )
{
	const names = new Set();
	for( const s of slices )
	{
		const name = sliceProp( s.sliceName, 'logo' );
		if( name )
			names.add( name );
	}
	return [ ...names ];
}

// ---------------------------------------------------------------------------
// The renderer
// ---------------------------------------------------------------------------

function fontSpec( sizePx, family )
{
	return `${ Math.max( 1, sizePx ) }px "${ family || 'Arial' }"`;
}

// One anchor, a vertical stack of items. Items are either a text label
// ({ text, size, invert }) or an image ({ img, w, h }).
//
// The stack exists because everything defaults to Center: the logo, the name
// and the two data lines all anchor there, and drawn independently they land
// exactly on top of each other -- which is precisely what a fresh pixelmap
// looked like. Stacking is also what the reference card does: logo, then the
// name badge, then the data line, as one column.
//
// At a middle anchor the logo, if there is one, is pinned to the anchor and the
// labels hang below it -- see the comment on `anchorIdx` below.
//
// Boxed text rather than plain: a label has to stay readable over any
// checkerboard colour, and the two shades of one hue are chosen for contrast
// with each other, not with white text.
function drawStack( ctx, items, x, y, hAlign, vAlign, family, angle )
{
	if( items.length === 0 )
		return;

	ctx.save();
	ctx.translate( x, y );
	if( angle )
		ctx.rotate( angle );

	ctx.textAlign = 'center';
	ctx.textBaseline = 'middle';

	// Measure first, lay out second: the block's height decides where the top
	// edge goes, and that isn't known until every item has been sized.
	const measured = [];
	for( const item of items )
	{
		if( item.img )
		{
			measured.push( { item, w: item.w, h: item.h, gap: 0 } );
			continue;
		}
		if( item.size < 3 )
			continue;// too small to read; drawing it would just be noise
		ctx.font = fontSpec( item.size, family );
		const padX = item.size * 0.3;
		const padY = item.size * 0.16;
		measured.push( {
			item,
			w: ctx.measureText( item.text ).width + padX * 2,
			h: item.size * 1.25 + padY,
			gap: padY,
		} );
	}
	if( measured.length === 0 )
	{
		ctx.restore();
		return;
	}

	const total = measured.reduce( ( sum, m ) => sum + m.h + m.gap, 0 );
	let top;
	if( vAlign === 'top' ) top = 0;
	else if( vAlign === 'bottom' ) top = -total;
	else top = -total / 2;

	// At a middle anchor the LOGO owns the anchor point, not the block. Centring
	// the whole column instead puts the logo above the slice's centre by half the
	// height of the labels under it -- and worse, moves it every time a label is
	// switched on or off, so the logo drifts as you configure the card. Pinning
	// the logo's own centre to the anchor makes its position depend only on the
	// anchor and its own size; the labels then hang off the bottom of it.
	//
	// Only the middle case. `Top ...` and `Bottom ...` mean "pack against this
	// edge", where a block that grows from the edge is exactly right.
	const anchorIdx = measured.findIndex( m => m.item.img );
	if( vAlign === 'middle' && anchorIdx >= 0 )
	{
		let before = 0;
		for( let i = 0; i < anchorIdx; ++i )
			before += measured[ i ].h + measured[ i ].gap;
		top = -before - measured[ anchorIdx ].h / 2;
	}

	for( const m of measured )
	{
		let left;
		if( hAlign === 'left' ) left = 0;
		else if( hAlign === 'right' ) left = -m.w;
		else left = -m.w / 2;

		if( m.item.img )
		{
			ctx.drawImage( m.item.img, left, top, m.w, m.h );
		}
		else
		{
			const cy = top + m.h / 2;
			ctx.font = fontSpec( m.item.size, family );
			ctx.fillStyle = m.item.invert ? '#000000' : '#ffffff';
			ctx.fillRect( left, top, m.w, m.h );
			ctx.fillStyle = m.item.invert ? '#ffffff' : '#000000';
			ctx.fillText( m.item.text, left + m.w / 2, cy );
		}
		top += m.h + m.gap;
	}

	ctx.restore();
}

function tracePoints( ctx, pts )
{
	ctx.beginPath();
	ctx.moveTo( pts[ 0 ][ 0 ], pts[ 0 ][ 1 ] );
	for( let i = 1; i < pts.length; ++i )
		ctx.lineTo( pts[ i ][ 0 ], pts[ i ][ 1 ] );
	ctx.closePath();
}

// tf maps map space -> target pixels: { scale, offsetX, offsetY }.
// opts: { mapW, mapH, screenName, preview }
function drawPixelmap( ctx, tf, opts )
{
	const pm = pixelmapState();
	if( !pm )
		return;

	const M = ( x, y ) => [ x * tf.scale + tf.offsetX, y * tf.scale + tf.offsetY ];

	const mapW = opts.mapW;
	const mapH = opts.mapH;
	const [ ox, oy ] = M( 0, 0 );
	const pxW = mapW * tf.scale;
	const pxH = mapH * tf.scale;

	if( !projectProp( 'transparentBackground' ) )
	{
		ctx.fillStyle = projectProp( 'background' );
		ctx.fillRect( ox, oy, pxW, pxH );
	}

	let slices = projectSlices().filter( s => !isHidden( s ) && pixelmapQuad( s ) );
	if( pm.view === 'output' && opts.screenName != null )
		slices = slices.filter( s => ( s.screenName || '' ) === opts.screenName );

	for( const s of slices )
		drawPixelmapSlice( ctx, tf, M, s, opts );

	drawProjectOverlay( ctx, tf, M, mapW, mapH, opts );

	if( projectProp( 'showBorder' ) )
	{
		ctx.strokeStyle = '#ffffff';
		ctx.lineWidth = Math.max( 1, 2 * tf.scale );
		ctx.strokeRect( ox, oy, pxW, pxH );
	}
}

function drawPixelmapSlice( ctx, tf, M, s, opts )
{
	const q = pixelmapQuad( s );
	const name = s.sliceName;
	const [ v0, v1, , v3 ] = q;

	// The panel grid runs along the SLICE's own axes, not the screen's, so a
	// rotated slice gets a rotated checkerboard.
	const ex = [ v1[ 0 ] - v0[ 0 ], v1[ 1 ] - v0[ 1 ] ];
	const ey = [ v3[ 0 ] - v0[ 0 ], v3[ 1 ] - v0[ 1 ] ];
	const lenX = Math.hypot( ex[ 0 ], ex[ 1 ] );
	const lenY = Math.hypot( ey[ 0 ], ey[ 1 ] );
	if( lenX < 1e-3 || lenY < 1e-3 )
		return;

	// Map-space point from unit coordinates inside the quad. Everything below
	// goes through this and then through M -- deliberately NOT ctx.transform(),
	// which would scale line widths out of their stated pixel units and shear
	// the coordinate text.
	const uv = ( u, v ) => M(
		v0[ 0 ] + u * ex[ 0 ] + v * ey[ 0 ],
		v0[ 1 ] + u * ex[ 1 ] + v * ey[ 1 ]
	);

	const sizeX = Math.max( 1, sliceProp( name, 'sizeX' ) );
	const sizeY = Math.max( 1, sliceProp( name, 'sizeY' ) );

	// `Fit to Slice` reads Size X/Y as a TARGET rather than a hard pixel size:
	// it takes the nearest whole number of panels and divides the slice by it,
	// so every cell comes out identical and none is a clipped sliver.
	//
	// 768x1024 at 200 is 3.84 x 5.12 panels. Exact Pixels draws 4 x 6 with a
	// 24px offcut along the bottom -- arithmetically honest, and useless as a
	// test card: the offcut reads as a mapping error at a glance, and its
	// coordinate label (F1, F2 ...) claims a row that isn't a row. Fit rounds
	// to 4 x 5 and spreads them, giving 192 x 204.8 cells.
	//
	// Rounding, not flooring or ceiling: it stays closest to the size actually
	// asked for. 5.12 -> 5 (cells a touch bigger), 5.6 -> 6 (a touch smaller).
	const fit = sliceProp( name, 'panelMode' ) !== 'Exact Pixels';
	const cellsU = Math.max( 1, fit ? Math.round( lenX / sizeX ) : Math.ceil( lenX / sizeX ) );
	const cellsV = Math.max( 1, fit ? Math.round( lenY / sizeY ) : Math.ceil( lenY / sizeY ) );
	const stepU = fit ? 1 / cellsU : sizeX / lenX;
	const stepV = fit ? 1 / cellsV : sizeY / lenY;

	// What a cell actually measures, which in Fit mode is not what was asked
	// for. Anything sized off a cell has to use this, or it silently keeps
	// scaling to the requested size instead of the drawn one.
	const cellW = lenX * stepU;
	const cellH = lenY * stepV;

	const [ colorA, colorB ] = effectiveColors( name );

	// Every size below that is "a percent" is a percent of THIS. Using the
	// shorter side rather than the area or the diagonal is what keeps a long
	// thin slice from getting a logo taller than the slice itself.
	const shortSide = Math.min( lenX, lenY );
	const pct = ( key ) => shortSide * ( sliceProp( name, key ) / 100 );

	// Checkerboard. The last cell in each direction is clipped at u/v = 1, so
	// a slice that isn't a whole number of panels wide keeps a partial column.
	for( let j = 0; j < cellsV; ++j )
	{
		const va = j * stepV;
		const vb = Math.min( 1, ( j + 1 ) * stepV );
		for( let i = 0; i < cellsU; ++i )
		{
			const ua = i * stepU;
			const ub = Math.min( 1, ( i + 1 ) * stepU );
			tracePoints( ctx, [ uv( ua, va ), uv( ub, va ), uv( ub, vb ), uv( ua, vb ) ] );
			ctx.fillStyle = ( i + j ) % 2 === 0 ? colorA : colorB;
			ctx.fill();
		}
	}

	// Grid
	const gridWidth = sliceProp( name, 'gridWidth' );
	if( gridWidth > 0 )
	{
		ctx.strokeStyle = sliceProp( name, 'gridColor' );
		ctx.lineWidth = Math.max( 0.5, gridWidth * tf.scale );
		ctx.beginPath();
		for( let i = 0; i <= cellsU; ++i )
		{
			const u = Math.min( 1, i * stepU );
			const a = uv( u, 0 ), b = uv( u, 1 );
			ctx.moveTo( a[ 0 ], a[ 1 ] );
			ctx.lineTo( b[ 0 ], b[ 1 ] );
		}
		for( let j = 0; j <= cellsV; ++j )
		{
			const v = Math.min( 1, j * stepV );
			const a = uv( 0, v ), b = uv( 1, v );
			ctx.moveTo( a[ 0 ], a[ 1 ] );
			ctx.lineTo( b[ 0 ], b[ 1 ] );
		}
		ctx.stroke();
	}

	// `Rotated` is the only case where text turns with the slice; everything
	// else stays upright regardless of how the quad sits.
	const angle = sliceProp( name, 'orientation' ) === 'Rotated'
		? Math.atan2( ex[ 1 ], ex[ 0 ] )
		: 0;
	const infoFont = sliceProp( name, 'infoFont' );

	// Coordinates
	const coordMode = sliceProp( name, 'coordinates' );
	if( coordMode !== "Don't Show" )
	{
		const coordPx = Math.min( cellW, cellH ) * ( sliceProp( name, 'coordFontPct' ) / 100 ) * tf.scale;
		if( coordPx >= 4 )
		{
			ctx.save();
			ctx.fillStyle = '#ffffff';
			ctx.font = fontSpec( coordPx, infoFont );
			ctx.textAlign = 'center';
			ctx.textBaseline = 'middle';
			for( let j = 0; j < cellsV; ++j )
			{
				const vc = ( j * stepV + Math.min( 1, ( j + 1 ) * stepV ) ) / 2;
				for( let i = 0; i < cellsU; ++i )
				{
					const uc = ( i * stepU + Math.min( 1, ( i + 1 ) * stepU ) ) / 2;
					const [ px, py ] = uv( uc, vc );
					ctx.save();
					ctx.translate( px, py );
					if( angle )
						ctx.rotate( angle );
					ctx.fillText( coordinateLabel( coordMode, j, i ), 0, 0 );
					ctx.restore();
				}
			}
			ctx.restore();
		}
	}

	// Logo. Not drawn here -- it joins the stack at its anchor below, so a
	// centred logo and centred labels form one column instead of a pile.
	let logoItem = null;
	const logoPos = sliceProp( name, 'logoPosition' );
	const logoName = sliceProp( name, 'logo' );
	if( logoName && logoPos !== "Don't Show" )
	{
		const entry = logoEntry( logoName, opts.preview ? render : null );
		if( entry.loaded && entry.img.naturalWidth > 0 )
		{
			const w = pct( 'logoSizePct' ) * tf.scale;
			logoItem = { img: entry.img, w, h: w * ( entry.img.naturalHeight / entry.img.naturalWidth ) };
		}
	}

	// Deco
	const decoColor = sliceProp( name, 'decoColor' );
	const lineWidth = sliceProp( name, 'lineWidth' );
	if( sliceProp( name, 'cross' ) && lineWidth > 0 )
	{
		ctx.strokeStyle = decoColor;
		ctx.lineWidth = Math.max( 0.5, lineWidth * tf.scale );
		ctx.beginPath();
		const a = uv( 0, 0 ), b = uv( 1, 1 ), c = uv( 1, 0 ), d = uv( 0, 1 );
		ctx.moveTo( a[ 0 ], a[ 1 ] ); ctx.lineTo( b[ 0 ], b[ 1 ] );
		ctx.moveTo( c[ 0 ], c[ 1 ] ); ctx.lineTo( d[ 0 ], d[ 1 ] );
		ctx.stroke();
	}
	if( sliceProp( name, 'circle' ) && lineWidth > 0 )
	{
		// Drawn as a polygon in the slice's own unit space, so on a rotated or
		// non-square quad it comes out as the correctly inscribed ellipse
		// rather than a screen-aligned circle.
		ctx.strokeStyle = decoColor;
		ctx.lineWidth = Math.max( 0.5, lineWidth * tf.scale );
		ctx.beginPath();
		const steps = 72;
		for( let i = 0; i <= steps; ++i )
		{
			const t = ( i / steps ) * Math.PI * 2;
			const [ px, py ] = uv( 0.5 + 0.5 * Math.cos( t ), 0.5 + 0.5 * Math.sin( t ) );
			if( i === 0 ) ctx.moveTo( px, py );
			else ctx.lineTo( px, py );
		}
		ctx.stroke();
	}
	// A TRUE circle, unlike the inscribed ellipse above. Its radius comes from
	// the shorter side and it is drawn straight in map space with arc(), so it
	// stays round on any slice aspect ratio and at any slice rotation (rotation
	// preserves lengths, and the map->pixel transform is a uniform scale).
	//
	// That is the whole point of having both. The ellipse is stretched to the
	// slice by construction, so it can never tell you anything about stretch --
	// it looks correct whatever the output does. A circle that is round here and
	// arrives on the wall as an oval says the output is being stretched, and
	// says it from across the room without measuring anything.
	if( sliceProp( name, 'innerCircle' ) && lineWidth > 0 )
	{
		const r = ( pct( 'innerCirclePct' ) / 2 ) * tf.scale;
		if( r > 0.2 )
		{
			const [ cx, cy ] = uv( 0.5, 0.5 );
			ctx.strokeStyle = decoColor;
			ctx.lineWidth = Math.max( 0.5, lineWidth * tf.scale );
			ctx.beginPath();
			ctx.arc( cx, cy, r, 0, Math.PI * 2 );
			ctx.stroke();
		}
	}
	if( sliceProp( name, 'corners' ) )
	{
		const r = ( sliceProp( name, 'dotSize' ) / 2 ) * tf.scale;
		if( r > 0.2 )
		{
			ctx.fillStyle = decoColor;
			for( const [ u, v ] of [ [ 0, 0 ], [ 1, 0 ], [ 1, 1 ], [ 0, 1 ] ] )
			{
				const [ px, py ] = uv( u, v );
				ctx.beginPath();
				ctx.arc( px, py, r, 0, Math.PI * 2 );
				ctx.fill();
			}
		}
	}

	// Info labels. Items sharing a position stack as lines in one block --
	// otherwise the four "Center" defaults would all land on top of each other.
	const xs = q.map( p => p[ 0 ] );
	const ys = q.map( p => p[ 1 ] );
	const display = sliceProp( name, 'name' ) || name;
	const nameSize = pct( 'nameFontPct' ) * tf.scale;
	const dataSize = pct( 'dataFontPct' ) * tf.scale;

	const topLeftPos = sliceProp( name, 'topLeftPos' );
	const resolutionPos = sliceProp( name, 'resolutionPos' );
	const topLeftText = `X ${ Math.round( Math.min( ...xs ) ) },Y ${ Math.round( Math.min( ...ys ) ) }`;
	const resolutionText = `W ${ Math.round( lenX ) } X H ${ Math.round( lenY ) }`;
	const areaSqm = sliceAreaSqm( lenX, lenY, sliceProp( name, 'pitchH' ), sliceProp( name, 'pitchV' ) );

	// Position and resolution read as one fact -- "this slice, this big, right
	// there" -- and the reference prints them on a single line. Only joined
	// when they actually share an anchor; split them apart and they go back to
	// being two independent labels.
	const joined = topLeftPos !== "Don't Show" && topLeftPos === resolutionPos;

	// Data lines are dark badges with light text; the name is the one label that
	// flips, so it stands out as the odd one in the column. Reversing the two
	// would make the name louder but the data harder -- and on a lit LED wall the
	// data lines are the ones read against a bright checkerboard, where a dark
	// badge holds up and a white one washes out.
	const items = [
		{ pos: sliceProp( name, 'powerPos' ), text: powerText( areaSqm, sliceProp( name, 'powerPerSqm' ), sliceProp( name, 'voltage' ), sliceProp( name, 'phases' ) ), size: dataSize, invert: true },
		{ pos: sliceProp( name, 'namePos' ), text: display, size: nameSize },
		joined
			? { pos: topLeftPos, text: `${ topLeftText } // ${ resolutionText }`, size: dataSize, invert: true }
			: { pos: topLeftPos, text: topLeftText, size: dataSize, invert: true },
		joined
			? { pos: "Don't Show" }
			: { pos: resolutionPos, text: resolutionText, size: dataSize, invert: true },
		{ pos: sliceProp( name, 'aspectPos' ), text: aspectRatioText( lenX, lenY ), size: dataSize, invert: true },
		{
			pos: sliceProp( name, 'physicalPos' ),
			text: physicalSizeText( lenX, lenY, sliceProp( name, 'pitchH' ), sliceProp( name, 'pitchV' ), sliceProp( name, 'units' ) ),
			size: dataSize,
			invert: true,
		},
		{ pos: sliceProp( name, 'weightPos' ), text: weightText( areaSqm, sliceProp( name, 'weightPerSqm' ), sliceProp( name, 'units' ) ), size: dataSize, invert: true },
	];

	// Grouped by anchor, in `items` order with the logo first: logo, power, name,
	// then the measurements. The power line sits ABOVE the name because that is
	// where the reference card puts it -- it is the figure an electrician wants
	// before knowing or caring which slice this is.
	const blocks = new Map();
	const blockAt = ( pos ) => {
		if( !blocks.has( pos ) )
			blocks.set( pos, [] );
		return blocks.get( pos );
	};
	if( logoItem )
		blockAt( logoPos ).push( logoItem );
	for( const item of items )
	{
		if( item.pos === "Don't Show" )
			continue;
		blockAt( item.pos ).push( item );
	}
	for( const [ pos, stack ] of blocks )
	{
		const a = anchorUV( pos );
		const [ px, py ] = uv( a.u, a.v );
		drawStack( ctx, stack, px, py, a.hAlign, a.vAlign, infoFont, angle );
	}
}

function drawProjectOverlay( ctx, tf, M, mapW, mapH, opts )
{
	const lines = [];
	if( projectProp( 'showScreenName' ) )
	{
		const label = opts.screenName != null ? opts.screenName : 'Input';
		if( label )
			lines.push( label );
	}
	if( projectProp( 'showProjectInfo' ) && projectProp( 'projectInfo' ) )
		lines.push( projectProp( 'projectInfo' ) );
	if( projectProp( 'showResolution' ) )
		lines.push( `${ Math.round( mapW ) } x ${ Math.round( mapH ) }` );
	if( projectProp( 'showAspectRatio' ) )
		lines.push( aspectRatioText( mapW, mapH ) );

	const pos = projectProp( 'position' );
	if( lines.length === 0 || pos === "Don't Show" )
		return;

	// The project block stays in absolute pixels: it belongs to the whole map,
	// not to any one slice, so there is no slice size to be a percent of.
	const size = projectProp( 'fontSize' ) * tf.scale;
	const a = anchorUV( pos );
	const [ px, py ] = M( a.u * mapW, a.v * mapH );
	drawStack( ctx, lines.map( text => ( { text, size } ) ), px, py, a.hAlign, a.vAlign, projectProp( 'font' ), 0 );
}

// ---------------------------------------------------------------------------
// Preview
// ---------------------------------------------------------------------------

// Fits the whole map rect (0,0)-(w,h) into the canvas. Deliberately NOT the
// slice bounding box the sequence view fits: a pixelmap is a picture of the
// composition/screen, and cropping it to the slices would hide the very
// margins you are checking.
function computePixelmapTransform()
{
	const { w, h } = pixelmapCanvasSize();
	// Same fit as the Sequences view, clear of the zoom controls (app.js).
	// PREVIEW only -- the export draws at identity and never calls this.
	if( typeof fitRect === 'function' )
		return fitRect( 0, 0, Math.max( 1, w ), Math.max( 1, h ) );
	const pad = 24 * devicePixelRatio;
	const availW = Math.max( 1, canvas.width - pad * 2 );
	const availH = Math.max( 1, canvas.height - pad * 2 );
	const scale = Math.max( 0.001, Math.min( availW / w, availH / h ) );
	return {
		scale,
		offsetX: pad + ( availW - w * scale ) / 2,
		offsetY: pad + ( availH - h * scale ) / 2,
	};
}

function canvasMessage( text )
{
	ctx.fillStyle = STAGE.message;
	ctx.font = `${ 14 * devicePixelRatio }px ${ STAGE.font }`;
	ctx.textAlign = 'center';
	ctx.textBaseline = 'middle';
	ctx.fillText( text, canvas.width / 2, canvas.height / 2 );
}

function renderPixelmapPreview()
{
	ctx.clearRect( 0, 0, canvas.width, canvas.height );

	const pm = pixelmapState();
	if( !pm )
		return;

	if( projectSlices().length === 0 )
	{
		canvasMessage( 'No slices in this project — hit Refresh to pull them from Resolume.' );
		return;
	}
	if( outputGeometryMissing() )
	{
		canvasMessage( 'This project was captured before output geometry was recorded — hit Refresh to pull it in.' );
		return;
	}

	const screen = currentScreen();
	const { w, h } = pixelmapCanvasSize();
	// Fit, then the viewer's zoom/pan (app.js). PREVIEW only: the export below
	// builds its own identity transform and never reads this.
	const tf = viewTransform( computePixelmapTransform() );

	drawPixelmap( ctx, tf, {
		mapW: w,
		mapH: h,
		screenName: pm.view === 'output' && screen ? screen.name : null,
		preview: true,
	} );

	// Selection outline, preview only -- never part of the exported image.
	// White, the canvas's selection colour, over a black keyline so it holds
	// up on a bright test card as well as a dark one.
	const selected = new Set( state.selection );
	if( selected.size > 0 )
	{
		ctx.save();
		for( const s of projectSlices() )
		{
			if( !selected.has( s.sliceName ) )
				continue;
			const q = pixelmapQuad( s );
			if( !q )
				continue;
			tracePoints( ctx, q.map( ( [ x, y ] ) => [ x * tf.scale + tf.offsetX, y * tf.scale + tf.offsetY ] ) );
			ctx.setLineDash( [] );
			ctx.strokeStyle = STAGE.gap;
			ctx.lineWidth = 4.5 * devicePixelRatio;
			ctx.stroke();
			ctx.strokeStyle = STAGE.select;
			ctx.lineWidth = 2 * devicePixelRatio;
			ctx.setLineDash( [ 7 * devicePixelRatio, 4 * devicePixelRatio ] );
			ctx.stroke();
		}
		ctx.restore();
	}

	if( state.lasso )
	{
		const { x0, y0, x1, y1 } = state.lasso;
		ctx.save();
		ctx.strokeStyle = STAGE.select;
		ctx.fillStyle = STAGE.selectFill;
		ctx.lineWidth = 1.5 * devicePixelRatio;
		ctx.fillRect( x0, y0, x1 - x0, y1 - y0 );
		ctx.strokeRect( x0, y0, x1 - x0, y1 - y0 );
		ctx.restore();
	}
}

// ---------------------------------------------------------------------------
// Export
// ---------------------------------------------------------------------------

function sanitiseFileName( text )
{
	return String( text ).replace( /[\/\\:*?"<>|]/g, '-' ).trim() || 'Pixelmap';
}

async function exportPixelmap()
{
	const p = project();
	const pm = pixelmapState();
	if( !p || !pm )
		return;

	if( outputGeometryMissing() )
	{
		uiAlert( 'This project has no output geometry yet.\n\nHit Refresh to pull it in from the screen setup, then export again.' );
		return;
	}

	// The output can be more than one screen, and each has its own resolution
	// and its own coordinate space -- which is exactly why the reference asks
	// for a folder rather than a file name.
	// Pogled pixelmapa: izvozijo se samo njegovi slici, ime datoteke ga nosi
	// (da ne povozi izvoza za All), pri Output pa se zasloni brez slicev v
	// pogledu izpustijo. Brez pogleda je vse natanko kot prej.
	const viewName = activeViewObject() ? pixelmapViewName( p ) : '';
	const screensInView = viewName
		? pixelmapScreens().filter( sc => projectSlices().some( s => ( s.screenName || '' ) === sc.name && !isHidden( s ) ) )
		: pixelmapScreens();
	const targets = ( pm.view === 'output'
		? screensInView.map( sc => ( { screenName: sc.name } ) )
		: [ { screenName: null } ] ).map( target => {
		const { w, h } = pixelmapCanvasSize( target.screenName );
		const label = target.screenName != null ? ( target.screenName || 'Screen' ) : 'Input';
		return {
			screenName: target.screenName,
			w,
			h,
			pxW: Math.max( 1, Math.round( w ) ),
			pxH: Math.max( 1, Math.round( h ) ),
			stem: viewName
				? `${ sanitiseFileName( p.name ) } - ${ sanitiseFileName( viewName ) } - ${ sanitiseFileName( label ) }`
				: `${ sanitiseFileName( p.name ) } - ${ sanitiseFileName( label ) }`,
		};
	} );

	// Say what is about to be written, and what it would overwrite, BEFORE
	// writing anything: an export into a folder of last week's maps used to
	// replace them without a word. The folder is captured once, here, so the
	// files checked are the files written.
	const folder = pm.folder || '';
	const check = await checkPixelmapFolder( folder, targets.map( t => `${ t.stem }.png` ) );
	const choice = await askExportDialog( targets, check );
	if( !choice || project() !== p )
		return;
	const suffix = choice.versioned && check ? `-v${ check.nextVersion }` : '';

	// Wait for every logo BEFORE drawing anything. Without this the PNG comes
	// out without the logo whenever it wasn't already cached.
	const used = logosInUse( projectSlices().filter( s => !isHidden( s ) ) );
	await Promise.all( used.map( awaitLogo ) );

	const written = [];
	const savedFolder = check ? check.displayFolder : ( folder || '~/Documents/Resolume Arena/Pixelmaps' );
	for( const target of targets )
	{
		const off = document.createElement( 'canvas' );
		off.width = target.pxW;
		off.height = target.pxH;
		const octx = off.getContext( '2d' );

		// Identity transform: same renderer, no fit-to-canvas scaling and none
		// of the preview's zoom/pan. This is the whole reason the export
		// matches the preview -- and stays byte-identical at any zoom.
		drawPixelmap( octx, { scale: 1, offsetX: 0, offsetY: 0 }, {
			mapW: target.w,
			mapH: target.h,
			screenName: target.screenName,
			preview: false,
		} );

		const name = `${ target.stem }${ suffix }.png`;

		const res = await fetch( '/api/pixelmap', {
			method: 'POST',
			headers: { 'Content-Type': 'application/json' },
			body: JSON.stringify( { name, dataUrl: off.toDataURL( 'image/png' ), folder } ),
		} );
		const data = await res.json().catch( () => ( {} ) );
		if( !res.ok || data.error )
		{
			uiAlert( `Could not save "${ name }":\n\n${ data.error || res.statusText }` +
				( written.length > 0 ? `\n\n${ written.length } other PNG${ written.length === 1 ? ' was' : 's were' } saved before it.` : '' ) );
			return;
		}
		written.push( name );
	}

	uiAlert( `Saved ${ written.length } PNG${ written.length === 1 ? '' : 's' } to ${ savedFolder }\n\n${ written.join( '\n' ) }` );
}

// Asks the server which of these file names already exist in the export
// folder, and which version number is the next free one for ALL of them. It
// only looks -- nothing is written -- and it takes base names only, exactly
// like the save itself. null when the server can't answer (one older than
// this page: static/ is served per request, server.py is not), and the dialog
// then says it could not check instead of claiming the files are new.
async function checkPixelmapFolder( folder, names )
{
	try
	{
		const res = await fetch( '/api/pixelmap/check', {
			method: 'POST',
			headers: { 'Content-Type': 'application/json' },
			body: JSON.stringify( { folder, names } ),
		} );
		if( !res.ok )
			return null;
		const data = await res.json();
		if( !data || !Array.isArray( data.exists ) || data.exists.length !== names.length )
			return null;
		return {
			exists: data.exists.map( Boolean ),
			nextVersion: Number( data.nextVersion ) >= 2 ? Number( data.nextVersion ) : 2,
			displayFolder: String( data.displayFolder || folder || '~/Documents/Resolume Arena/Pixelmaps' ),
		};
	}
	catch ( e )
	{
		return null;
	}
}

// The export dialog: every file that will be written, its size, and whether
// it is new or replaces one already there; plus "add a version number".
// Resolves { versioned } on Export, null on Cancel.
async function askExportDialog( targets, check )
{
	const body = document.createElement( 'div' );
	body.className = 'export-plan';

	const list = document.createElement( 'ul' );
	list.className = 'export-list';
	list.setAttribute( 'aria-label', 'Files to write' );
	body.appendChild( list );

	const versionLabel = document.createElement( 'label' );
	versionLabel.className = 'export-version';
	const versionBox = document.createElement( 'input' );
	versionBox.type = 'checkbox';
	versionBox.disabled = !check;
	const versionText = document.createElement( 'span' );
	versionLabel.appendChild( versionBox );
	versionLabel.appendChild( versionText );
	body.appendChild( versionLabel );

	function renderPlan()
	{
		const versioned = versionBox.checked && !!check;
		const suffix = versioned ? `-v${ check.nextVersion }` : '';
		list.replaceChildren();
		targets.forEach( ( t, i ) => {
			const li = document.createElement( 'li' );
			const name = document.createElement( 'span' );
			name.className = 'export-name';
			name.textContent = `${ t.stem }${ suffix }.png`;
			name.title = name.textContent;
			const size = document.createElement( 'span' );
			size.className = 'export-size';
			size.textContent = `${ t.pxW } × ${ t.pxH }`;
			const stamp = document.createElement( 'span' );
			let status = 'not checked';
			if( check )
				status = versioned || !check.exists[ i ] ? 'new' : 'overwrites';
			stamp.className = 'stamp' + ( status === 'overwrites' ? ' stamp-danger' : '' );
			stamp.textContent = status;
			li.appendChild( name );
			li.appendChild( size );
			li.appendChild( stamp );
			list.appendChild( li );
		} );
		versionText.textContent = check
			? `Add a version number (-v${ check.nextVersion }, the next free one)`
			: 'Add a version number — the server could not check the folder; quit and reopen the app';
		// The button says what pressing it does: when files are already
		// there it overwrites them, and "Export" hid that behind a stamp.
		const ok = body.closest ? body.closest( '.dialog' ) : null;
		const okBtn = ok ? ok.querySelector( '.dialog-ok' ) : null;
		if( okBtn )
		{
			// The label flips between Export and Overwrite with the version
			// tick, and the danger outline has to follow it.
			okBtn.textContent = exportOkLabel();
			okBtn.classList.toggle( 'danger', isDestructiveLabel( okBtn.textContent ) );
		}
	}

	const n = targets.length;
	function exportOkLabel()
	{
		const versioned = versionBox.checked && !!check;
		const over = check && !versioned ? check.exists.filter( Boolean ).length : 0;
		if( over === 0 )
			return n === 1 ? 'Export' : `Export ${ n }`;
		if( over === n )
			return n === 1 ? 'Overwrite' : `Overwrite ${ n }`;
		return `Export ${ n }, overwrite ${ over }`;
	}
	versionBox.addEventListener( 'change', renderPlan );
	renderPlan();

	const where = check ? check.displayFolder : 'the export folder';
	const ok = await uiDialog( `Export ${ n } PNG${ n === 1 ? '' : 's' } to ${ where }`, {
		body,
		okLabel: exportOkLabel(),
	} );
	return ok ? { versioned: versionBox.checked && !!check } : null;
}
