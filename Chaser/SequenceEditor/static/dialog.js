// In-page replacements for alert / confirm / prompt.
//
// The native three are synchronous and look like the host, not like the
// editor: in the WKWebView app they only exist at all because
// ChaserEditorApp.m implements their WKUIDelegate methods (unimplemented, they
// are silent no-ops and half the buttons go dead), and in a browser they are
// unstyled system sheets that also freeze the page -- Play stops ticking
// behind a "Delete sequence?" question. These are one small promise-based
// modal instead, identical in both hosts.
//
// Semantics match the native ones EXACTLY, because every call site was written
// against them:
//   uiAlert( msg )              -> Promise<undefined>
//   uiConfirm( msg, opts )      -> Promise<boolean>
//   uiPrompt( msg, default )    -> Promise<string|null>
//   uiDialog( msg, { body } )   -> Promise<boolean>, a confirm with extra content
//     (a node shown under the message -- the export dialog's file list). The
//     caller reads its own controls inside `body` once the promise settles.
//     OK returns the text as typed -- '' included, as native prompt() does.
//     Cancel / Esc returns null, never ''. Callers treat a falsy answer as
//     "backed out", and Set Folder tells null (cancel) from '' (use default).
//
// The WKUIDelegate methods in ChaserEditorApp.m stay regardless: init() still
// falls back to native alert() when THIS file is the one that failed to load,
// and the file input needs runOpenPanel either way.
//
// Dialogs queue rather than stack: a second request waits until the first one
// is answered, so two questions can never fight over the same Enter key.

let dialogQueue = Promise.resolve();
let dialogOpenCount = 0;

// True while a dialog is on screen. The editor's own keyboard shortcuts check
// this: Delete with focus on the dialog's OK button must not delete a step.
function isDialogOpen()
{
	return dialogOpenCount > 0;
}

// True from the moment a dialog is asked for until it is answered, including
// the microtask before it is on screen. A handler that may itself have just
// caused a question (leaving the Steps field can ask "shorten?") checks this
// synchronously, when isDialogOpen() is still false.
let dialogRequestCount = 0;
function isDialogRequested()
{
	return dialogRequestCount > 0;
}

function showDialog( { message, input = false, defaultValue = '', okLabel = 'OK', cancelLabel = 'Cancel', showCancel = true, body = null } )
{
	const run = () => new Promise( ( resolve ) => {
		++dialogOpenCount;
		const previousFocus = document.activeElement;

		const backdrop = document.createElement( 'div' );
		backdrop.className = 'dialog-backdrop';

		const box = document.createElement( 'div' );
		box.className = 'dialog';
		box.setAttribute( 'role', showCancel ? 'dialog' : 'alertdialog' );
		box.setAttribute( 'aria-modal', 'true' );

		const text = document.createElement( 'p' );
		text.className = 'dialog-message';
		text.id = 'dialogMessage';
		text.textContent = String( message );
		box.setAttribute( 'aria-labelledby', 'dialogMessage' );
		box.appendChild( text );
		if( body )
			box.appendChild( body );

		let field = null;
		if( input )
		{
			field = document.createElement( 'input' );
			field.type = 'text';
			field.className = 'dialog-input';
			field.value = defaultValue == null ? '' : String( defaultValue );
			field.setAttribute( 'aria-labelledby', 'dialogMessage' );
			box.appendChild( field );
		}

		const buttons = document.createElement( 'div' );
		buttons.className = 'dialog-buttons';
		let cancelBtn = null;
		if( showCancel )
		{
			cancelBtn = document.createElement( 'button' );
			cancelBtn.type = 'button';
			cancelBtn.className = 'dialog-cancel';
			cancelBtn.textContent = cancelLabel;
			buttons.appendChild( cancelBtn );
		}
		const okBtn = document.createElement( 'button' );
		okBtn.type = 'button';
		okBtn.className = 'dialog-ok';
		// Destructive answers look destructive. Read off the label the call
		// sites already pass, so no call site has to change. "Overwrite" (and
		// the export's "Export 3, overwrite 2") replaces files on disk, which
		// is as final as a delete: same outline, and Cancel starts focused.
		const destructive = isDestructiveLabel( okLabel );
		if( destructive )
			okBtn.classList.add( 'danger' );
		okBtn.textContent = okLabel;
		buttons.appendChild( okBtn );
		box.appendChild( buttons );
		backdrop.appendChild( box );

		let done = false;
		function finish( ok )
		{
			if( done )
				return;
			done = true;
			backdrop.remove();
			--dialogOpenCount;
			if( previousFocus && typeof previousFocus.focus === 'function' && document.body.contains( previousFocus ) )
				previousFocus.focus();
			if( input )
				resolve( ok ? field.value : null );
			else if( showCancel )
				resolve( !!ok );
			else
				resolve( undefined );
		}

		okBtn.addEventListener( 'click', () => finish( true ) );
		if( cancelBtn )
			cancelBtn.addEventListener( 'click', () => finish( false ) );

		// Every key stops here. The editor's shortcuts listen on window, and
		// Space/arrows/Delete aimed at this dialog must never reach them.
		backdrop.addEventListener( 'keydown', ( ev ) => {
			ev.stopPropagation();
			if( ev.key === 'Escape' )
			{
				ev.preventDefault();
				// An alert has only one answer, so Esc gives that one.
				finish( !showCancel );
			}
			else if( ev.key === 'Enter' && !ev.isComposing )
			{
				// Enter on the Cancel button means Cancel, as it would on any
				// focused button; everywhere else it means OK. Answered here
				// rather than left to the button's own activation: a synthetic
				// Enter (an automation tool, some assistive tech) reaches the
				// keydown without the keypress that activates a button, and the
				// destructive dialog then simply stayed open.
				if( ev.target === cancelBtn )
				{
					ev.preventDefault();
					finish( false );
					return;
				}
				ev.preventDefault();
				finish( true );
			}
			else if( ev.key === 'Tab' )
			{
				// Keep focus inside the dialog -- tabbing out onto the canvas
				// or a sidebar button behind the backdrop would let keys act
				// on things the dialog is covering.
				// Every enabled control in the box, in order -- the field and
				// the two buttons, plus whatever a `body` brought along.
				const stops = Array.from( box.querySelectorAll( 'input, select, button' ) ).filter( el => !el.disabled );
				const at = stops.indexOf( document.activeElement );
				ev.preventDefault();
				const next = ( at + ( ev.shiftKey ? stops.length - 1 : 1 ) ) % stops.length;
				stops[ next < 0 ? 0 : next ].focus();
			}
		} );
		// A click on the dimmed backdrop does nothing (not even Cancel): the
		// questions here are about deleting things, and a stray click beside
		// the box must not answer them either way.
		backdrop.addEventListener( 'mousedown', ( ev ) => {
			if( ev.target === backdrop )
				ev.preventDefault();
		} );

		document.body.appendChild( backdrop );
		if( field )
		{
			field.focus();
			field.select();
		}
		else if( destructive && cancelBtn )
		{
			// A destructive question starts on Cancel: an Enter typed out of
			// habit (or still held from the field that caused the question)
			// must not delete steps, a sequence, a view or an envelope.
			// Enter on the focused Cancel means Cancel, see the key handler.
			cancelBtn.focus();
		}
		else
		{
			okBtn.focus();
		}
	} );

	++dialogRequestCount;
	const result = dialogQueue.then( run );
	const settled = () => {
		--dialogRequestCount;
	};
	result.then( settled, settled );
	// The queue must survive a rejected dialog (it can't reject, but a bug
	// in one must not wedge every dialog after it).
	dialogQueue = result.catch( () => {} );
	return result;
}

function isDestructiveLabel( label )
{
	return /^(Delete|Clear|Replace|Overwrite)\b/.test( label ) || /\boverwrite\b/i.test( label );
}

function uiAlert( message )
{
	return showDialog( { message, showCancel: false } );
}

function uiConfirm( message, { okLabel = 'OK', cancelLabel = 'Cancel' } = {} )
{
	return showDialog( { message, okLabel, cancelLabel } );
}

function uiPrompt( message, defaultValue = '' )
{
	return showDialog( { message, input: true, defaultValue } );
}

function uiDialog( message, { body = null, okLabel = 'OK', cancelLabel = 'Cancel' } = {} )
{
	return showDialog( { message, body, okLabel, cancelLabel } );
}
