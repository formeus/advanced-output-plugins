#!/bin/bash
#
# Installs the two ways of launching the Chaser Sequence Editor:
#
#   1. a `chaser` command on your PATH
#   2. a double-clickable "Chaser Sequence Editor.app" in ~/Applications
#      (so Spotlight and the Dock find it)
#
# Both are thin wrappers around ./chaser-editor in this folder -- they're
# symlinks and a two-line launcher, not copies, so editing chaser-editor or
# the web app takes effect immediately with no reinstall. Moving the repo
# elsewhere is the one thing that needs a re-run.
#
# Installs nothing outside your home folder except the /usr/local/bin
# symlink, needs no sudo (you're in the admin group), and does NOT enable
# autostart -- that's opt-in via `chaser autostart on`.
#
# Uninstall:  ./install.sh --uninstall

set -uo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"
LAUNCHER="${HERE}/chaser-editor"

APP_NAME="Chaser Sequence Editor"
APP_DIR="${HOME}/Applications/${APP_NAME}.app"
CMD_NAME="chaser"

C_OK=$'\033[32m'; C_WARN=$'\033[33m'; C_ERR=$'\033[31m'; C_DIM=$'\033[2m'; C_B=$'\033[1m'; C_OFF=$'\033[0m'
ok()   { printf '  %s✓%s %s\n' "$C_OK" "$C_OFF" "$*"; }
warn() { printf '  %s!%s %s\n' "$C_WARN" "$C_OFF" "$*"; }
err()  { printf '  %s✗%s %s\n' "$C_ERR" "$C_OFF" "$*" >&2; }
dim()  { printf '  %s%s%s\n' "$C_DIM" "$*" "$C_OFF"; }

# Pick the first PATH directory we can actually write to, rather than
# assuming /usr/local/bin exists and is ours.
pick_bin_dir() {
	local candidate
	for candidate in /usr/local/bin /opt/homebrew/bin "${HOME}/.local/bin" "${HOME}/bin"; do
		if [ -d "$candidate" ] && [ -w "$candidate" ]; then
			printf '%s' "$candidate"
			return 0
		fi
	done
	return 1
}

on_path() {
	case ":${PATH}:" in
		*":$1:"*) return 0 ;;
		*) return 1 ;;
	esac
}

uninstall() {
	printf '\n%sRemoving Chaser Sequence Editor launchers%s\n\n' "$C_B" "$C_OFF"

	if [ -x "$LAUNCHER" ]; then
		"$LAUNCHER" autostart off >/dev/null 2>&1
		"$LAUNCHER" stop >/dev/null 2>&1
	fi

	local candidate removed=0
	for candidate in /usr/local/bin /opt/homebrew/bin "${HOME}/.local/bin" "${HOME}/bin"; do
		if [ -L "${candidate}/${CMD_NAME}" ]; then
			rm -f "${candidate}/${CMD_NAME}" && { ok "removed ${candidate}/${CMD_NAME}"; removed=1; }
		fi
	done
	[ "$removed" -eq 0 ] && dim "no ${CMD_NAME} command was installed"

	if [ -d "$APP_DIR" ]; then
		rm -rf "$APP_DIR"
		ok "removed ${APP_DIR}"
	else
		dim "no app bundle was installed"
	fi

	printf '\n  The editor itself (this folder) is untouched.\n\n'
}

build_icon_if_missing() {
	local icns="${HERE}/AppIcon.icns"
	[ -f "$icns" ] && return 0

	local png="${HERE}/AppIcon.png"
	if [ ! -f "$png" ]; then
		command -v python3 >/dev/null 2>&1 || return 1
		( cd "$HERE" && python3 make_icon.py >/dev/null 2>&1 ) || return 1
	fi
	command -v iconutil >/dev/null 2>&1 || return 1

	local iconset
	iconset="$(mktemp -d)/AppIcon.iconset"
	mkdir -p "$iconset"
	local s d
	for s in 16 32 128 256 512; do
		d=$(( s * 2 ))
		sips -z "$s" "$s" "$png" --out "${iconset}/icon_${s}x${s}.png" >/dev/null 2>&1
		sips -z "$d" "$d" "$png" --out "${iconset}/icon_${s}x${s}@2x.png" >/dev/null 2>&1
	done
	iconutil -c icns "$iconset" -o "$icns" >/dev/null 2>&1
	rm -rf "$(dirname "$iconset")"
	[ -f "$icns" ]
}

install_app() {
	rm -rf "$APP_DIR"
	mkdir -p "${APP_DIR}/Contents/MacOS" "${APP_DIR}/Contents/Resources"

	# A real app, not a launcher: its own window, its own Dock icon, working
	# minimise and Cmd-Tab. NSAllowsLocalNetworking is what lets WKWebView
	# load http://localhost at all -- App Transport Security blocks plain
	# HTTP otherwise, and the page would come up blank with no explanation.
	cat >"${APP_DIR}/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleName</key>
	<string>${APP_NAME}</string>
	<key>CFBundleDisplayName</key>
	<string>${APP_NAME}</string>
	<key>CFBundleExecutable</key>
	<string>ChaserSequenceEditor</string>
	<key>CFBundleIdentifier</key>
	<string>com.gregorkunc.ChaserSequenceEditor</string>
	<key>CFBundleIconFile</key>
	<string>AppIcon</string>
	<key>CFBundlePackageType</key>
	<string>APPL</string>
	<key>CFBundleShortVersionString</key>
	<string>1.0</string>
	<key>CFBundleVersion</key>
	<string>1</string>
	<key>LSMinimumSystemVersion</key>
	<string>11.0</string>
	<key>NSHighResolutionCapable</key>
	<true/>
	<key>NSAppTransportSecurity</key>
	<dict>
		<key>NSAllowsLocalNetworking</key>
		<true/>
	</dict>
</dict>
</plist>
PLIST

	# The bundle executable must be a compiled binary, not a shell script:
	# see the comment at the top of ChaserEditorApp.m. A script here gets
	# EPERM from TCC the moment it touches ~/Documents, with no prompt to
	# approve, and it would have no Dock icon either.
	if ! command -v clang >/dev/null 2>&1; then
		err "clang not found — install Xcode Command Line Tools: xcode-select --install"
		rm -rf "$APP_DIR"
		return 1
	fi
	if ! clang -O2 -Wall -fobjc-arc \
		-framework Cocoa -framework WebKit -framework UniformTypeIdentifiers \
		-DCHASER_LAUNCHER="\"${LAUNCHER}\"" \
		-o "${APP_DIR}/Contents/MacOS/ChaserSequenceEditor" \
		"${HERE}/ChaserEditorApp.m" 2>&1
	then
		err "failed to build the app"
		rm -rf "$APP_DIR"
		return 1
	fi

	if build_icon_if_missing; then
		cp "${HERE}/AppIcon.icns" "${APP_DIR}/Contents/Resources/AppIcon.icns"
	else
		warn "couldn't build the icon — the app works, it just gets the generic one"
	fi

	# Ad-hoc signature: gives the bundle a stable identity for TCC and stops
	# Gatekeeper treating a freshly written unsigned binary as damaged.
	codesign --force -s - "$APP_DIR" >/dev/null 2>&1

	# Nudge LaunchServices so Spotlight finds it now rather than eventually.
	/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister \
		-f "$APP_DIR" >/dev/null 2>&1

	ok "${APP_DIR}"
}

main() {
	printf '\n%sInstalling Chaser Sequence Editor launchers%s\n\n' "$C_B" "$C_OFF"

	if [ ! -f "${HERE}/server.py" ]; then
		err "server.py not found next to install.sh — run this from inside Chaser/SequenceEditor/"
		exit 1
	fi
	chmod +x "$LAUNCHER"

	local bin_dir
	if bin_dir="$(pick_bin_dir)"; then
		ln -sf "$LAUNCHER" "${bin_dir}/${CMD_NAME}"
		ok "${bin_dir}/${CMD_NAME}  ->  ${LAUNCHER}"
		if ! on_path "$bin_dir"; then
			warn "${bin_dir} isn't on your PATH. Add this to ~/.zshrc:"
			dim "export PATH=\"${bin_dir}:\$PATH\""
		fi
	else
		warn "no writable directory on PATH — skipping the \`${CMD_NAME}\` command"
		dim "run it directly instead:  ${LAUNCHER}"
	fi

	install_app

	printf '\n%sDone.%s\n\n' "$C_B" "$C_OFF"
	printf '  Terminal:   %schaser%s              start + open the editor\n' "$C_B" "$C_OFF"
	printf '              %schaser stop%s         stop the server\n' "$C_B" "$C_OFF"
	printf '              %schaser --help%s       everything else\n' "$C_B" "$C_OFF"
	printf '  Spotlight:  %s%s%s\n' "$C_B" "$APP_NAME" "$C_OFF"
	printf '\n  Optional — keep it running from login so it is always there:\n'
	printf '              %schaser autostart on%s\n\n' "$C_B" "$C_OFF"
}

case "${1:-}" in
	--uninstall|uninstall) uninstall ;;
	"") main ;;
	*) err "Usage: ./install.sh [--uninstall]"; exit 1 ;;
esac
