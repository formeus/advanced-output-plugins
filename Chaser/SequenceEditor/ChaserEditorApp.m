/* "Chaser Sequence Editor.app" -- the real macOS app around the editor.
 *
 * This started life as a shell script that opened a Chrome --app window.
 * Two things forced it to become a compiled Cocoa app instead, in this
 * order:
 *
 * 1. TCC. Both the editor and Resolume's preferences live under
 *    ~/Documents, a protected folder. When an .app's CFBundleExecutable is
 *    a shell script, the process doing the access is /bin/bash -- a system
 *    interpreter with no app identity -- and TCC denies it with EPERM and
 *    NO prompt the user could ever approve. It failed only from Finder and
 *    worked from the terminal (which already holds that permission), which
 *    is exactly the kind of bug that reads as "the app just does nothing".
 *    A Mach-O executable inside the bundle carries the bundle's identity,
 *    and everything it spawns (bash -> python3 -> the server) inherits it.
 *
 * 2. The Dock. A Chrome --app window belongs to *Chrome*: it has no Dock
 *    icon of its own, no entry in Cmd-Tab, and minimising it hides it under
 *    Chrome. The user's words: "hočem minimizirati oz. poslati program v
 *    ozadje vendar ga potem zgubim ker se ne pojavi spodaj". Only a real
 *    app bundle with a real window gets its own Dock icon.
 *
 * So: WKWebView pointing at the local server, with its own icon, its own
 * window, working minimise/Cmd-Tab/Cmd-Q. The page itself is unchanged --
 * the same one any browser gets.
 *
 * Built by install.sh, not by any CMake project:
 *   clang -fobjc-arc -framework Cocoa -framework WebKit \
 *         -DCHASER_LAUNCHER="/abs/path/to/chaser-editor" ChaserEditorApp.m
 */
#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>
/* Only for the logo open panel's file filter. NSOpenPanel's allowedFileTypes
 * would do the same job without this import, but has been deprecated since
 * macOS 12 and warns under -Wall. */
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#ifndef CHASER_LAUNCHER
#error "Define CHASER_LAUNCHER to the absolute path of the chaser-editor script"
#endif

static NSString* const kEditorURL = @"http://localhost:8765/";

/* A GUI app that fails to start its server has no console to complain to,
 * and "it just opens an empty window" is not a diagnosable bug report. So
 * everything this app does to the server is written here, next to the
 * server's own log. */
static void AppLog( NSString* format, ... )
{
	va_list args;
	va_start( args, format );
	NSString* message = [[NSString alloc] initWithFormat:format arguments:args];
	va_end( args );

	NSString* dir = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support/ChaserSequenceEditor"];
	[[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
	NSString* path = [dir stringByAppendingPathComponent:@"app.log"];

	NSDateFormatter* stamp = [[NSDateFormatter alloc] init];
	stamp.dateFormat = @"yyyy-MM-dd HH:mm:ss";
	NSString* line = [NSString stringWithFormat:@"%@  %@\n", [stamp stringFromDate:[NSDate date]], message];

	NSFileHandle* handle = [NSFileHandle fileHandleForWritingAtPath:path];
	if( !handle )
	{
		[line writeToFile:path atomically:NO encoding:NSUTF8StringEncoding error:nil];
		return;
	}
	[handle seekToEndOfFile];
	[handle writeData:[line dataUsingEncoding:NSUTF8StringEncoding]];
	[handle closeFile];
}

/* Runs `chaser-editor <verb>` and waits. Everything to do with finding
 * python, the pidfile and not starting a second server already lives in
 * that script; duplicating it here would mean two implementations of
 * "is it running" that could disagree. */
static int RunLauncher( NSString* verb )
{
	NSTask* task    = [[NSTask alloc] init];
	task.launchPath = @"/bin/bash";
	task.arguments  = @[ @CHASER_LAUNCHER, verb ];

	NSPipe* out = [NSPipe pipe];
	NSPipe* err = [NSPipe pipe];
	task.standardOutput = out;
	task.standardError  = err;

	NSError* error = nil;
	if( ![task launchAndReturnError:&error] )
	{
		AppLog( @"launcher '%@' could not start: %@", verb, error.localizedDescription );
		return -1;
	}

	/* Read before waiting: the launcher can out-write the pipe buffer and
	 * deadlock against waitUntilExit if we wait first. */
	NSData* outData = [out.fileHandleForReading readDataToEndOfFile];
	NSData* errData = [err.fileHandleForReading readDataToEndOfFile];
	[task waitUntilExit];

	NSString* outText = [[NSString alloc] initWithData:outData encoding:NSUTF8StringEncoding];
	NSString* errText = [[NSString alloc] initWithData:errData encoding:NSUTF8StringEncoding];
	AppLog( @"launcher '%@' exit=%d out=%@ err=%@",
			verb,
			task.terminationStatus,
			[outText stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]],
			[errText stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]] );
	return task.terminationStatus;
}

static BOOL ServerResponding( void )
{
	NSURL* url = [NSURL URLWithString:[kEditorURL stringByAppendingString:@"api/ping"]];
	NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:url];
	req.timeoutInterval = 1.5;
	req.cachePolicy     = NSURLRequestReloadIgnoringLocalCacheData;

	__block BOOL ok = NO;
	dispatch_semaphore_t done = dispatch_semaphore_create( 0 );
	NSURLSessionDataTask* task =
		[[NSURLSession sharedSession] dataTaskWithRequest:req
									   completionHandler:^( NSData* data, NSURLResponse* response, NSError* error ) {
										   NSHTTPURLResponse* http = (NSHTTPURLResponse*)response;
										   ok = ( error == nil && [http isKindOfClass:[NSHTTPURLResponse class]] && http.statusCode == 200 );
										   dispatch_semaphore_signal( done );
									   }];
	[task resume];
	dispatch_semaphore_wait( done, dispatch_time( DISPATCH_TIME_NOW, (int64_t)( 3 * NSEC_PER_SEC ) ) );
	return ok;
}

#pragma mark - Window

@interface ChaserWindowController : NSWindowController< WKUIDelegate, WKNavigationDelegate >
@property( nonatomic, strong ) WKWebView* webView;
@property( nonatomic, strong ) NSTextField* statusLabel;
- (void)loadEditor;
@end

@implementation ChaserWindowController

- (instancetype)init
{
	NSRect frame = NSMakeRect( 0, 0, 1280, 860 );
	NSWindow* window = [[NSWindow alloc]
		initWithContentRect:frame
				  styleMask:( NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
							  NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable )
					backing:NSBackingStoreBuffered
					  defer:NO];
	window.title = @"Chaser Sequence Editor";
	window.minSize = NSMakeSize( 900, 600 );
	/* Remembers size and position between launches, which a VJ moving
	 * between a laptop screen and a rig display will want. */
	window.frameAutosaveName = @"ChaserEditorWindow";
	[window center];

	self = [super initWithWindow:window];
	if( !self )
		return nil;

	WKWebViewConfiguration* config = [[WKWebViewConfiguration alloc] init];
	self.webView = [[WKWebView alloc] initWithFrame:frame configuration:config];
	self.webView.UIDelegate         = self;
	self.webView.navigationDelegate = self;
	self.webView.autoresizingMask   = NSViewWidthSizable | NSViewHeightSizable;

	self.statusLabel = [NSTextField labelWithString:@"Starting the editor…"];
	self.statusLabel.textColor = [NSColor secondaryLabelColor];
	self.statusLabel.alignment = NSTextAlignmentCenter;
	self.statusLabel.frame     = NSMakeRect( 0, frame.size.height / 2 - 12, frame.size.width, 24 );
	self.statusLabel.autoresizingMask = NSViewWidthSizable | NSViewMinYMargin | NSViewMaxYMargin;

	[window.contentView addSubview:self.webView];
	[window.contentView addSubview:self.statusLabel];
	return self;
}

- (void)loadEditor
{
	NSURLRequest* req = [NSURLRequest requestWithURL:[NSURL URLWithString:kEditorURL]
										 cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
									 timeoutInterval:10];
	[self.webView loadRequest:req];
}

- (void)showStatus:(NSString*)text
{
	self.statusLabel.stringValue = text;
	self.statusLabel.hidden      = ( text.length == 0 );
}

- (IBAction)reloadPage:(id)sender
{
	[self loadEditor];
}

/* Edit > Undo / Redo. The editor's undo lives in the page (app.js), not in
 * AppKit's NSUndoManager, so the menu has to ask the page.
 *
 * The KEY never comes through here while the editor has focus: WKWebView
 * hands Cmd-Z to the page first and only resends it to the menu when the page
 * did not preventDefault -- verified with a probe app that posted Cmd-Z and
 * Shift-Cmd-Z into a WKWebView under exactly this menu (page saw both
 * keydowns; with preventDefault the menu action never ran, without it it ran
 * after). So this path is for a mouse click on the menu item, which used to
 * send undo: to WebKit and visibly do nothing -- and for a key the page let
 * through because a text field has focus.
 *
 * The page answers "native" when a text field has focus (or when the page is
 * not the editor at all, e.g. still loading), and then the ordinary undo:
 * goes down the responder chain exactly as before, so text editing in the
 * editor's fields keeps its own undo. */
- (void)runEditorCommand:(NSString*)command fallback:(SEL)fallback sender:(id)sender
{
	NSString* js = [NSString stringWithFormat:
		@"(window.chaserEditor && window.chaserEditor.menuCommand) ? window.chaserEditor.menuCommand('%@') : 'native'", command];
	[self.webView evaluateJavaScript:js
				   completionHandler:^( id result, NSError* error ) {
					   if( error || ![result isKindOfClass:[NSString class]] || [result isEqualToString:@"native"] )
						   [NSApp sendAction:fallback to:nil from:sender];
				   }];
}

- (IBAction)editorUndo:(id)sender
{
	[self runEditorCommand:@"undo" fallback:@selector( undo: ) sender:sender];
}

- (IBAction)editorRedo:(id)sender
{
	[self runEditorCommand:@"redo" fallback:@selector( redo: ) sender:sender];
}

#pragma mark WKNavigationDelegate

- (void)webView:(WKWebView*)webView didFinishNavigation:(WKNavigation*)navigation
{
	[self showStatus:@""];
}

- (void)webView:(WKWebView*)webView didFailProvisionalNavigation:(WKNavigation*)navigation withError:(NSError*)error
{
	[self showStatus:[NSString stringWithFormat:@"Could not reach the editor at %@ — %@", kEditorURL, error.localizedDescription]];
}

#pragma mark WKUIDelegate
/* WKWebView silently swallows alert/confirm/prompt unless these are
 * implemented -- and the editor uses all three for naming and deleting
 * things. Without them, "+ New" would appear to do nothing at all.
 *
 * The file open panel is the same trap wearing a different hat: <input
 * type="file"> and .click() on it are no-ops until
 * runOpenPanelWithParameters exists, which is why the pixelmap logo button
 * did nothing for a whole release. All four stay or things break silently. */

- (void)webView:(WKWebView*)webView
	runJavaScriptAlertPanelWithMessage:(NSString*)message
					  initiatedByFrame:(WKFrameInfo*)frame
					 completionHandler:(void ( ^ )( void ))completionHandler
{
	NSAlert* alert = [[NSAlert alloc] init];
	alert.messageText = message;
	[alert addButtonWithTitle:@"OK"];
	[alert beginSheetModalForWindow:self.window
				  completionHandler:^( NSModalResponse response ) {
					  completionHandler();
				  }];
}

- (void)webView:(WKWebView*)webView
	runJavaScriptConfirmPanelWithMessage:(NSString*)message
						initiatedByFrame:(WKFrameInfo*)frame
					   completionHandler:(void ( ^ )( BOOL ))completionHandler
{
	NSAlert* alert = [[NSAlert alloc] init];
	alert.messageText = message;
	[alert addButtonWithTitle:@"OK"];
	[alert addButtonWithTitle:@"Cancel"];
	[alert beginSheetModalForWindow:self.window
				  completionHandler:^( NSModalResponse response ) {
					  completionHandler( response == NSAlertFirstButtonReturn );
				  }];
}

- (void)webView:(WKWebView*)webView
	runJavaScriptTextInputPanelWithPrompt:(NSString*)prompt
							  defaultText:(NSString*)defaultText
						 initiatedByFrame:(WKFrameInfo*)frame
						completionHandler:(void ( ^ )( NSString* ))completionHandler
{
	NSAlert* alert = [[NSAlert alloc] init];
	alert.messageText = prompt;
	[alert addButtonWithTitle:@"OK"];
	[alert addButtonWithTitle:@"Cancel"];

	NSTextField* input = [[NSTextField alloc] initWithFrame:NSMakeRect( 0, 0, 300, 24 )];
	input.stringValue  = defaultText ?: @"";
	alert.accessoryView = input;

	[alert beginSheetModalForWindow:self.window
				  completionHandler:^( NSModalResponse response ) {
					  /* Cancel must hand back nil, not "": the editor treats a
					   * falsy answer as "user backed out" and an empty string
					   * would otherwise create a nameless sequence. */
					  completionHandler( response == NSAlertFirstButtonReturn ? input.stringValue : nil );
				  }];
	[alert.window makeFirstResponder:input];
}

- (void)webView:(WKWebView*)webView
	runOpenPanelWithParameters:(WKOpenPanelParameters*)parameters
			  initiatedByFrame:(WKFrameInfo*)frame
			 completionHandler:(void ( ^ )( NSArray< NSURL* >* ))completionHandler
{
	NSOpenPanel* panel = [NSOpenPanel openPanel];
	panel.canChooseFiles          = YES;
	panel.canChooseDirectories    = NO;
	panel.allowsMultipleSelection = parameters.allowsMultipleSelection;
	panel.message                 = @"Choose a logo image";

	/* WKOpenPanelParameters does NOT expose the input's accept attribute, so
	 * the filter is hardcoded to what the only file input in the editor wants.
	 * uploadLogoFile() re-checks the extension anyway -- this is here so the
	 * picker greys out files that would only earn an error afterwards. */
	panel.allowedContentTypes = @[ UTTypePNG, UTTypeJPEG ];

	[panel beginSheetModalForWindow:self.window
				  completionHandler:^( NSModalResponse response ) {
					  /* Cancel must hand back nil rather than @[]: an empty
					   * array reads as "chose nothing successfully" and leaves
					   * the input in a state where picking the same file again
					   * fires no change event. */
					  completionHandler( response == NSModalResponseOK ? panel.URLs : nil );
				  }];
}

@end

#pragma mark - Application

@interface ChaserAppDelegate : NSObject< NSApplicationDelegate >
@property( nonatomic, strong ) ChaserWindowController* windowController;
@property( nonatomic, assign ) BOOL startedServer;
- (IBAction)reloadPage:(id)sender;
- (IBAction)editorUndo:(id)sender;
- (IBAction)editorRedo:(id)sender;
@end

@implementation ChaserAppDelegate

/* The Reload menu item targets the delegate explicitly rather than being
 * left to the responder chain. Relying on the chain looked fine and
 * silently did nothing whenever the window wasn't key -- AppKit disables a
 * menu item whose action nothing in the chain implements, so the click
 * registered and no reload happened. */
- (IBAction)reloadPage:(id)sender
{
	[self.windowController showWindow:nil];
	[self.windowController loadEditor];
}

/* Targeted at the delegate for the same reason as Reload: a responder-chain
 * action nothing implements is a disabled menu item. */
- (IBAction)editorUndo:(id)sender
{
	[self.windowController editorUndo:sender];
}

- (IBAction)editorRedo:(id)sender
{
	[self.windowController editorRedo:sender];
}

- (void)applicationDidFinishLaunching:(NSNotification*)note
{
	self.windowController = [[ChaserWindowController alloc] init];
	[self.windowController showWindow:nil];
	[NSApp activateIgnoringOtherApps:YES];

	/* Off the main thread: starting python and waiting for the port takes
	 * up to a second or two, and blocking here would show a beachball
	 * before the window had even drawn. */
	dispatch_async( dispatch_get_global_queue( QOS_CLASS_USER_INITIATED, 0 ), ^{
		AppLog( @"launched; launcher=%@", @CHASER_LAUNCHER );

		/* The app OWNS the server: launching starts a fresh one, quitting
		 * stops it. Requested explicitly by the user, and it also closes a
		 * bug that cost a full round of work.
		 *
		 * This used to ADOPT a server that was already responding and leave
		 * it alone -- "not ours to kill". The consequence was a server that
		 * outlived every launch: one started on a Monday was still serving
		 * on the Wednesday, from the source as it was at Monday's import.
		 * When pixelmap.js and inspector.js were added, that stale process
		 * 404'd both, the page came up empty, and nothing anywhere said why.
		 *
		 * So: stop whatever is there first, then start ours. Restarting a
		 * healthy server costs about a second at launch and makes "the app
		 * is running the current code" true by construction. */
		BOOL alreadyUp = ServerResponding();
		AppLog( @"server already up: %@ (restarting it either way)", alreadyUp ? @"yes" : @"no" );
		if( alreadyUp )
			RunLauncher( @"stop" );

		RunLauncher( @"serve" );
		self.startedServer = ServerResponding();

		dispatch_async( dispatch_get_main_queue(), ^{
			BOOL up = ServerResponding();
			AppLog( @"server responding after start: %@", up ? @"yes" : @"no" );
			if( up )
				[self.windowController loadEditor];
			else
				[self.windowController showStatus:@"The editor server did not start. Run `chaser status` in a terminal to see why."];
		} );
	} );
}

- (void)applicationWillTerminate:(NSNotification*)note
{
	/* Quitting the app takes the server with it. `startedServer` is now
	 * effectively always YES (see applicationDidFinishLaunching, which
	 * restarts any server it finds), and is kept only so a failed start
	 * doesn't send a pointless stop. */
	AppLog( @"terminating; stopping server: %@", self.startedServer ? @"yes" : @"no (never started)" );
	if( self.startedServer )
		RunLauncher( @"stop" );
}

/* Closing the window leaves the app in the Dock rather than quitting, and
 * clicking the Dock icon brings the window back -- the whole point of this
 * being a real app. Cmd-Q is what quits. */
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender
{
	return NO;
}

- (BOOL)applicationShouldHandleReopen:(NSApplication*)sender hasVisibleWindows:(BOOL)visible
{
	if( !visible )
		[self.windowController showWindow:nil];
	return YES;
}

@end

#pragma mark - Menu

static void InstallMenuBar( id target )
{
	NSString* appName = @"Chaser Sequence Editor";
	NSMenu*   menubar = [[NSMenu alloc] init];

	NSMenuItem* appMenuItem = [[NSMenuItem alloc] init];
	[menubar addItem:appMenuItem];
	NSMenu* appMenu = [[NSMenu alloc] init];
	[appMenu addItemWithTitle:[@"About " stringByAppendingString:appName]
					   action:@selector( orderFrontStandardAboutPanel: )
				keyEquivalent:@""];
	[appMenu addItem:[NSMenuItem separatorItem]];
	[appMenu addItemWithTitle:[@"Hide " stringByAppendingString:appName]
					   action:@selector( hide: )
				keyEquivalent:@"h"];
	[appMenu addItemWithTitle:@"Hide Others"
					   action:@selector( hideOtherApplications: )
				keyEquivalent:@""];
	[appMenu addItem:[NSMenuItem separatorItem]];
	[appMenu addItemWithTitle:[@"Quit " stringByAppendingString:appName]
					   action:@selector( terminate: )
				keyEquivalent:@"q"];
	appMenuItem.submenu = appMenu;

	NSMenuItem* editMenuItem = [[NSMenuItem alloc] init];
	[menubar addItem:editMenuItem];
	NSMenu* editMenu = [[NSMenu alloc] initWithTitle:@"Edit"];
	/* Copy/paste and friends have to be wired up by hand in a nib-less app,
	 * and the editor has text fields in its prompts. Undo/Redo go to the
	 * page's own history first -- see editorUndo: on the window controller. */
	NSMenuItem* undoItem = [editMenu addItemWithTitle:@"Undo" action:@selector( editorUndo: ) keyEquivalent:@"z"];
	undoItem.target = target;
	NSMenuItem* redoItem = [editMenu addItemWithTitle:@"Redo" action:@selector( editorRedo: ) keyEquivalent:@"Z"];
	redoItem.target = target;
	[editMenu addItem:[NSMenuItem separatorItem]];
	[editMenu addItemWithTitle:@"Cut" action:@selector( cut: ) keyEquivalent:@"x"];
	[editMenu addItemWithTitle:@"Copy" action:@selector( copy: ) keyEquivalent:@"c"];
	[editMenu addItemWithTitle:@"Paste" action:@selector( paste: ) keyEquivalent:@"v"];
	[editMenu addItemWithTitle:@"Select All" action:@selector( selectAll: ) keyEquivalent:@"a"];
	editMenuItem.submenu = editMenu;

	NSMenuItem* viewMenuItem = [[NSMenuItem alloc] init];
	[menubar addItem:viewMenuItem];
	NSMenu* viewMenu = [[NSMenu alloc] initWithTitle:@"View"];
	NSMenuItem* reloadItem = [viewMenu addItemWithTitle:@"Reload"
												 action:@selector( reloadPage: )
										  keyEquivalent:@"r"];
	reloadItem.target = target;
	viewMenuItem.submenu = viewMenu;

	NSMenuItem* windowMenuItem = [[NSMenuItem alloc] init];
	[menubar addItem:windowMenuItem];
	NSMenu* windowMenu = [[NSMenu alloc] initWithTitle:@"Window"];
	[windowMenu addItemWithTitle:@"Minimize" action:@selector( performMiniaturize: ) keyEquivalent:@"m"];
	[windowMenu addItemWithTitle:@"Zoom" action:@selector( performZoom: ) keyEquivalent:@""];
	/* Cmd-W closes the window without quitting -- the app stays in the Dock
	 * and clicking it brings the window back. */
	[windowMenu addItemWithTitle:@"Close" action:@selector( performClose: ) keyEquivalent:@"w"];
	windowMenuItem.submenu = windowMenu;

	NSApp.mainMenu   = menubar;
	NSApp.windowsMenu = windowMenu;
}

int main( int argc, const char* argv[] )
{
	@autoreleasepool
	{
		/* Headless mode for the login agent (`open -a … --args serve`):
		 * bring the server up and get out, without a window or a Dock icon.
		 * It still goes through this bundle rather than straight to python
		 * because of the TCC reason at the top of this file. */
		for( int i = 1; i < argc; ++i )
		{
			if( strcmp( argv[ i ], "serve" ) == 0 )
				return RunLauncher( @"serve" );
		}

		NSApplication* app = [NSApplication sharedApplication];
		app.activationPolicy = NSApplicationActivationPolicyRegular;

		ChaserAppDelegate* delegate = [[ChaserAppDelegate alloc] init];
		InstallMenuBar( delegate );
		app.delegate = delegate;
		[app run];
	}
	return 0;
}
