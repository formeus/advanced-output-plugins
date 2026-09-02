#!/usr/bin/env python3
"""Chaser Sequence Editor -- lightweight local web tool for building Chaser
chase sequences by clicking real slices (read straight from Resolume's
Advanced Output ScreenSetup XML) instead of typing slice names by hand.

Deliberately Python standard library only (http.server, xml.etree,
json) -- no pip install, runs on any macOS with system Python 3. Fully
decoupled from the FFGL Chaser plugin: this only ever reads the same
screensetup XML and writes ChaserSequences.json; the plugin reads that JSON
independently and has zero runtime dependency on this server being alive.

Two files are involved, and the split is the whole design:

  ChaserProjects.json   the editor's own file. Several named projects, each
                        with its own snapshot of the slice layout, its own
                        hand-built sequences and its own hidden-slice list.
                        The plugins never read this.

  ChaserSequences.json  the plugins' file, exactly the shape it has always
                        been. Written from whichever project is active, with
                        the generated pattern sequences (L-R, PINGPONG, ...)
                        merged in. No FFGL code changed for any of this: the
                        C++ parser already skips object keys it doesn't know,
                        so the "generated" tag rides along invisibly.

Usage:
    python3 server.py [--screensetup PATH] [--sequences PATH]
                      [--projects PATH] [--port 8765]
    Then open http://localhost:8765 in a browser.
"""
import argparse
import base64
import binascii
import json
import os
import sys
import xml.etree.ElementTree as ET
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

STATIC_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "static")

# Anything in static/ with one of these extensions is served, resolved per
# request. This used to be a hand-written {path: filename} table, and that was
# a trap: every other edit under static/ takes effect the moment you reload the
# page, but ADDING a file also needed the Python process restarted, because the
# table was built at import time. Splitting pixelmap.js and inspector.js out of
# app.js hit exactly that -- a long-running server 404'd the two new scripts, so
# they never loaded, and the page came up with no projects, no slices, and a
# dead "+ New" button. Nothing in the UI could have explained that.
STATIC_TYPES = {
    ".html": "text/html; charset=utf-8",
    ".js": "application/javascript; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".svg": "image/svg+xml",
    ".png": "image/png",
}


def resolve_static(path):
    """(filename, content_type) for a request path, or None.

    basename() only and an extension whitelist, so a crafted path can't walk
    out of static/ -- same reasoning as resolve_source(). This only ever
    listens on 127.0.0.1, but the page is HTML served to a browser and getting
    it right costs one function call."""
    if path in ("/", "/index.html"):
        name = "index.html"
    else:
        name = os.path.basename(path)
    ext = os.path.splitext(name)[1].lower()
    if ext not in STATIC_TYPES:
        return None
    if not os.path.isfile(os.path.join(STATIC_DIR, name)):
        return None
    return name, STATIC_TYPES[ext]


def default_screensetup_path():
    return os.path.expanduser("~/Documents/Resolume Arena/Preferences/AdvancedOutput.xml")


def default_sequences_path():
    return os.path.expanduser("~/Documents/Resolume Arena/Preferences/ChaserSequences.json")


def default_projects_path():
    return os.path.expanduser("~/Documents/Resolume Arena/Preferences/ChaserProjects.json")


def assets_dir():
    """Logos dropped into the pixelmap editor. Kept as real files next to
    the editor's own JSON rather than base64 inside it: a logo is easily
    100 KB, and ChaserProjects.json is read on every page load."""
    return os.path.expanduser("~/Documents/Resolume Arena/Preferences/ChaserAssets")


def default_pixelmap_dir():
    return os.path.expanduser("~/Documents/Resolume Arena/Pixelmaps")


def screensetup_presets_dirs():
    """Where Resolume puts screen setups saved from the dropdown in the top
    left of the Advanced Output window. Reading these directly is what lets a
    project be edited without Arena having that setup loaded -- otherwise
    every project switch would mean a round trip through Resolume.

    Both known locations are scanned rather than one: Arena 7 uses
    "Presets/Advanced Output", while resolume.com's own docs still document
    the Arena 5 "presets/screensetup" path. Guessing wrong would show an
    empty source list with nothing to explain it, and scanning a folder that
    doesn't exist costs nothing."""
    base = os.path.expanduser("~/Documents/Resolume Arena")
    return [
        os.path.join(base, "Presets", "Advanced Output"),
        os.path.join(base, "Presets", "screensetup"),
    ]


def list_screensetups(live_path):
    sources = [
        {
            "id": "",
            "name": "Resolume (live)",
            "path": live_path,
            "mtime": file_mtime(live_path),
        }
    ]
    seen = set()
    for directory in screensetup_presets_dirs():
        try:
            names = sorted(os.listdir(directory))
        except OSError:
            continue
        for name in names:
            if not name.lower().endswith(".xml") or name in seen:
                continue
            seen.add(name)
            path = os.path.join(directory, name)
            sources.append(
                {
                    "id": name,
                    "name": os.path.splitext(name)[0],
                    "path": path,
                    "mtime": file_mtime(path),
                }
            )
    return sources


def resolve_source(source_id, live_path):
    """Maps a source id from the client to a path. Empty id means the live
    Advanced Output. Anything else is taken as a *file name* inside one of
    the presets folders -- basename() so a crafted id can't walk out of
    them, even though this only ever listens on 127.0.0.1."""
    if not source_id:
        return live_path
    safe = os.path.basename(str(source_id))
    if not safe.lower().endswith(".xml"):
        return None
    for directory in screensetup_presets_dirs():
        path = os.path.join(directory, safe)
        if os.path.exists(path):
            return path
    return None


def resolve_geometry_path(path, _depth=0):
    """The file that actually holds the slice geometry for `path`.

    Loading a *named* screen setup in Arena collapses
    Preferences/AdvancedOutput.xml to a ~220-byte pointer:

        <ScreenSetup name="ScreenSetup" presetFile="Test slices">
          <versionInfo .../>
        </ScreenSetup>

    No <screens>, no geometry -- that now lives in the preset file. Only
    followed when this file has nothing of its own, so an unsaved, edited
    setup (which does carry <screens>) still wins over a stale preset name.
    """
    if _depth > 1:
        return path
    try:
        tree = ET.parse(path)
    except (ET.ParseError, OSError):
        return path

    root = tree.getroot()
    setup_el = root if root.tag == "ScreenSetup" else root.find(".//ScreenSetup")
    if setup_el is None:
        return path
    if setup_el.find("screens") is not None:
        return path

    preset_name = setup_el.get("presetFile")
    if not preset_name:
        return path
    for directory in screensetup_presets_dirs():
        candidate = os.path.join(directory, preset_name + ".xml")
        if os.path.exists(candidate):
            return resolve_geometry_path(candidate, _depth + 1)
    return path


def read_rect_vertices(rect_el):
    """The 4 <v> vertices of an InputRect/OutputRect, in the order Resolume
    stores them. Kept in original order rather than collapsed to a bounding
    box: these quads are genuinely rotated on a real rig, and the pixelmap
    draws them rotated."""
    xs, ys = [], []
    for v_el in rect_el.findall("v"):
        if len(xs) >= 4:
            break
        try:
            x = float(v_el.get("x"))
            y = float(v_el.get("y"))
        except (TypeError, ValueError):
            continue
        xs.append(x)
        ys.append(y)
    return xs, ys


def parse_screensetup(path, out_comp_size=None):
    """Mirrors Chaser/src/ScreenSetupParser.cpp's tag walk
    (ScreenSetup > screens > Screen > layers > Slice > InputRect > v) --
    an independent Python re-implementation (different language/process),
    not shared code. Never raises: any failure yields an empty list."""
    slices = []
    path = resolve_geometry_path(path)
    try:
        tree = ET.parse(path)
    except (ET.ParseError, OSError):
        return slices

    # Two shapes to cope with, and they are NOT the same file format:
    #
    #   Preferences/AdvancedOutput.xml   <ScreenSetup> ... <screens>
    #   a saved screen setup preset      <XmlState><ScreenSetup> ... <screens>
    #
    # Resolume wraps presets in an <XmlState name="..."> envelope, so looking
    # for <screens> directly under the root silently found nothing and the
    # preset looked like an empty setup. Search for the ScreenSetup element
    # wherever it is rather than assuming a depth.
    root = tree.getroot()
    setup_el = root if root.tag == "ScreenSetup" else root.find(".//ScreenSetup")
    if setup_el is None:
        setup_el = root

    if out_comp_size is not None:
        size_el = setup_el.find("CurrentCompositionTextureSize")
        if size_el is not None:
            try:
                out_comp_size["width"] = float(size_el.get("width") or 0)
                out_comp_size["height"] = float(size_el.get("height") or 0)
            except (TypeError, ValueError):
                pass

    screens_el = setup_el.find("screens")
    if screens_el is None:
        return slices

    for screen_el in screens_el.findall("Screen"):
        screen_name = screen_el.get("name", "")
        layers_el = screen_el.find("layers")
        if layers_el is None:
            continue

        # The screen's own output resolution, for the Output pixelmap's
        # canvas size. Composition size is the right canvas for the Input
        # map; the output can be a completely different resolution.
        screen_w, screen_h = 0.0, 0.0
        device_el = screen_el.find("OutputDevice")
        if device_el is not None:
            for child in device_el:
                try:
                    screen_w = float(child.get("width") or 0)
                    screen_h = float(child.get("height") or 0)
                except (TypeError, ValueError):
                    screen_w, screen_h = 0.0, 0.0
                if screen_w or screen_h:
                    break

        for slice_el in layers_el.findall("Slice"):
            rect_el = slice_el.find("InputRect")
            if rect_el is None:
                continue

            # InputRect can be genuinely rotated on a real rig (non-zero
            # `orientation`, non-axis-aligned vertices) -- keep the 4
            # vertices in original order (mirrors ScreenSetupParser.cpp),
            # not just an axis-aligned bounding box, so the UI can draw and
            # hit-test the real rotated shape.
            xs, ys = read_rect_vertices(rect_el)
            if len(xs) < 3:
                continue

            min_x, max_x = min(xs), max(xs)
            min_y, max_y = min(ys), max(ys)

            if len(xs) == 4:
                vertices = list(zip(xs, ys))
            else:
                # Exactly 3 valid vertices: can't trust a rotated quad
                # reconstructed from 3 points, degrade to the axis-aligned
                # bounding box as the 4 corners instead of guessing.
                vertices = [
                    (min_x, min_y),
                    (max_x, min_y),
                    (max_x, max_y),
                    (min_x, max_y),
                ]

            slice_name = "Slice"
            params_el = slice_el.find("Params")
            if params_el is not None:
                for param_el in params_el.findall("Param"):
                    if param_el.get("name") == "Name":
                        value = param_el.get("value")
                        if value:
                            slice_name = value
                        break

            # OutputRect is the same shape on the physical-panel side. The
            # sequencing side never uses it (see ScreenSetupParser.h), but
            # the pixelmap's Output view is exactly a drawing of it.
            output_vertices = []
            out_el = slice_el.find("OutputRect")
            if out_el is not None:
                oxs, oys = read_rect_vertices(out_el)
                if len(oxs) == 4:
                    output_vertices = list(zip(oxs, oys))

            slices.append(
                {
                    "screenName": screen_name,
                    "sliceName": slice_name,
                    "vertices": vertices,
                    "outputVertices": output_vertices,
                    "screenWidth": screen_w,
                    "screenHeight": screen_h,
                    "minX": min_x,
                    "minY": min_y,
                    "maxX": max_x,
                    "maxY": max_y,
                }
            )

    return slices


def file_mtime(path):
    """Lets the UI notice that Arena rewrote its Advanced Output and nudge
    you to hit Refresh, without re-parsing the XML on every poll."""
    try:
        return os.path.getmtime(path)
    except OSError:
        return 0.0


def load_sequences(path):
    if not os.path.exists(path):
        return {"sequences": [], "hiddenSlices": []}
    try:
        with open(path, "r", encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, json.JSONDecodeError):
        return {"sequences": [], "hiddenSlices": []}
    if not isinstance(data, dict) or not isinstance(data.get("sequences"), list):
        return {"sequences": [], "hiddenSlices": []}
    # hiddenSlices is optional and was added later; normalise it so the UI
    # and the plugins can both assume the key exists.
    if not isinstance(data.get("hiddenSlices"), list):
        data["hiddenSlices"] = []
    return data


def save_json(path, data):
    # Atomic write (temp file + os.replace) so the FFGL plugin, which
    # polls ChaserSequences.json's mtime every frame, never reads a
    # half-written file mid-save.
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp_path = path + ".tmp"
    with open(tmp_path, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2)
    os.replace(tmp_path, path)


PROJECT_FILE_PREFIX = "ChaserSequences - "


def project_file_name(project_name):
    """File name a plugin's Project dropdown will show, minus the prefix.

    Project names are free text and can contain "/" or ":", so they can't go
    into a path as they are. Sanitised the same way the pixelmap export
    sanitises its file names."""
    safe = "".join("-" if c in '/\\:*?"<>|' else c for c in str(project_name)).strip()
    return PROJECT_FILE_PREFIX + (safe or "Project") + ".json"


def write_per_project_sequences(sequences_path, project_plugins, healthy):
    """One ChaserSequences file per project, so a plugin instance can be
    pointed at a project other than the one the editor happens to have open.

    The plugins stay dumb players of ONE flat sequence list -- these files
    have exactly the same shape as ChaserSequences.json. Only *which file* a
    plugin reads changes; SequenceFileParser.cpp is untouched, in all four
    copies. Teaching the parser about projects was considered and rejected
    for the reason already in Chaser/CLAUDE.md.

    ChaserSequences.json itself keeps meaning "whatever the editor has open",
    so every existing plugin instance goes on working with no change at all.

    Only projects the user has ticked "in plugins" are here: with a dozen
    projects, Resolume's own option control turns into an unreadable row of
    slivers, so which ones are worth offering is the editor's decision.

    `healthy` says whether this save came from a fully loaded editor. An EMPTY
    project_plugins is legitimate -- it means nothing is ticked -- but only if
    the save is otherwise sound. That distinction matters: a broken save must
    never turn into a delete (the editor destroyed real work exactly once, by
    writing an empty state over a real one).
    """
    if not isinstance(project_plugins, list) or not healthy:
        return

    directory = os.path.dirname(sequences_path)
    wanted = {}
    for entry in project_plugins:
        if not isinstance(entry, dict):
            continue
        name = entry.get("name")
        payload = entry.get("plugin")
        if not name or not isinstance(payload, dict):
            continue
        if not isinstance(payload.get("sequences"), list):
            continue
        if not isinstance(payload.get("hiddenSlices"), list):
            payload["hiddenSlices"] = []
        # Two projects whose names sanitise to the same file: first wins and
        # the second is skipped rather than silently overwriting it.
        wanted.setdefault(project_file_name(name), payload)

    for file_name, payload in wanted.items():
        save_json(os.path.join(directory, file_name), payload)

    # Drop files for projects that no longer exist. Safe because they are
    # purely derived from ChaserProjects.json -- deleting a project in the
    # editor is already an explicit, confirmed action, and leaving the file
    # behind would keep offering a dead project in every plugin's dropdown.
    try:
        existing = os.listdir(directory)
    except OSError:
        return
    for file_name in existing:
        if file_name.startswith(PROJECT_FILE_PREFIX) and file_name.endswith(".json") and file_name not in wanted:
            try:
                os.remove(os.path.join(directory, file_name))
            except OSError:
                pass


def load_projects(path):
    """Returns None when there is no projects file yet, which is the signal
    for the client to migrate whatever is in ChaserSequences.json into a
    first project rather than starting empty. A corrupt file returns None
    too -- the client then rebuilds from the plugin file, which is the only
    other copy of the user's work."""
    if not os.path.exists(path):
        return None
    try:
        with open(path, "r", encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, json.JSONDecodeError):
        return None
    if not isinstance(data, dict) or not isinstance(data.get("projects"), list):
        return None
    return data


def make_handler(screensetup_path, sequences_path, projects_path):
    class Handler(BaseHTTPRequestHandler):
        def _send_json(self, obj, status=200):
            body = json.dumps(obj).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def _send_static(self, filename, content_type):
            full_path = os.path.join(STATIC_DIR, filename)
            try:
                with open(full_path, "rb") as f:
                    body = f.read()
            except OSError:
                self.send_response(404)
                self.end_headers()
                return
            self.send_response(200)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            parsed = urlparse(self.path)
            path = parsed.path
            query = parse_qs(parsed.query)
            source_id = query.get("source", [""])[0]

            static = resolve_static(path) if not path.startswith("/api/") else None
            if static:
                self._send_static(static[0], static[1])
            elif path == "/api/asset":
                # Serves a logo back to the canvas. Basename only, and the
                # extension whitelist keeps this from turning into a
                # read-anything endpoint.
                name = os.path.basename(query.get("name", [""])[0])
                ext = os.path.splitext(name)[1].lower()
                if not name or ext not in (".png", ".jpg", ".jpeg"):
                    self.send_response(404)
                    self.end_headers()
                    return
                full = os.path.join(assets_dir(), name)
                try:
                    with open(full, "rb") as f:
                        body = f.read()
                except OSError:
                    self.send_response(404)
                    self.end_headers()
                    return
                self.send_response(200)
                self.send_header("Content-Type", "image/png" if ext == ".png" else "image/jpeg")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            elif path == "/api/screensetups":
                self._send_json({"sources": list_screensetups(screensetup_path)})
            elif path == "/api/slices":
                # Either the live Advanced Output or a saved screen setup
                # preset. Each project keeps its own snapshot of the result,
                # so the editor still works on a project whose setup isn't
                # the one currently loaded in Arena.
                resolved = resolve_source(source_id, screensetup_path)
                if resolved is None:
                    self._send_json({"error": "unknown source", "slices": []}, status=404)
                    return
                # Report the mtime of the file the geometry really came
                # from: when this is the live output pointing at a saved
                # preset, editing that preset is the only thing that moves,
                # and watching the pointer would never show a change.
                comp = {}
                slices = parse_screensetup(resolved, comp)
                self._send_json(
                    {
                        "slices": slices,
                        "compWidth": comp.get("width", 0.0),
                        "compHeight": comp.get("height", 0.0),
                        "path": resolve_geometry_path(resolved),
                        "mtime": file_mtime(resolve_geometry_path(resolved)),
                    }
                )
            elif path == "/api/ping":
                # Deliberately the cheapest endpoint here: the UI polls it
                # every few seconds only to light up the "output changed"
                # dot, so it must not parse XML or read JSON.
                resolved = resolve_source(source_id, screensetup_path)
                self._send_json(
                    {"screensetupMtime": file_mtime(resolve_geometry_path(resolved)) if resolved else 0.0}
                )
            elif path == "/api/sequences":
                self._send_json(load_sequences(sequences_path))
            elif path == "/api/state":
                self._send_json(
                    {
                        "projects": load_projects(projects_path),
                        # Only meaningful when "projects" is null: the client
                        # migrates this into a first project so an existing
                        # ChaserSequences.json is never left behind.
                        "legacy": load_sequences(sequences_path),
                        "screensetupPath": screensetup_path,
                        "screensetupMtime": file_mtime(screensetup_path),
                        "sources": list_screensetups(screensetup_path),
                    }
                )
            else:
                self.send_response(404)
                self.end_headers()

        def do_POST(self):
            path = urlparse(self.path).path
            if path not in ("/api/sequences", "/api/state", "/api/asset", "/api/pixelmap"):
                self.send_response(404)
                self.end_headers()
                return

            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length)
            try:
                data = json.loads(raw.decode("utf-8"))
            except (json.JSONDecodeError, UnicodeDecodeError):
                self._send_json({"error": "invalid JSON"}, status=400)
                return
            if not isinstance(data, dict):
                self._send_json({"error": "expected an object"}, status=400)
                return

            if path in ("/api/asset", "/api/pixelmap"):
                # Both take {name, dataUrl}. The browser can't write files,
                # and in the WKWebView app a <a download> would need a
                # download delegate -- handing the bytes to the server that
                # already owns these folders sidesteps both.
                name = os.path.basename(str(data.get("name", "")))
                data_url = str(data.get("dataUrl", ""))
                if not name or "," not in data_url:
                    self._send_json({"error": "expected {name, dataUrl}"}, status=400)
                    return
                if os.path.splitext(name)[1].lower() not in (".png", ".jpg", ".jpeg"):
                    self._send_json({"error": "only .png/.jpg"}, status=400)
                    return
                try:
                    raw = base64.b64decode(data_url.split(",", 1)[1])
                except (ValueError, binascii.Error):
                    self._send_json({"error": "bad data URL"}, status=400)
                    return

                target_dir = assets_dir() if path == "/api/asset" else str(data.get("folder") or default_pixelmap_dir())
                target_dir = os.path.expanduser(target_dir)
                try:
                    os.makedirs(target_dir, exist_ok=True)
                    full = os.path.join(target_dir, name)
                    with open(full, "wb") as f:
                        f.write(raw)
                except OSError as exc:
                    self._send_json({"error": str(exc)}, status=500)
                    return
                self._send_json({"ok": True, "path": full})
                return

            if path == "/api/sequences":
                if not isinstance(data.get("sequences"), list):
                    self._send_json({"error": "expected {sequences: [...]}"}, status=400)
                    return
                if not isinstance(data.get("hiddenSlices"), list):
                    data["hiddenSlices"] = []
                save_json(sequences_path, data)
                self._send_json({"ok": True})
                return

            # /api/state -- the editor's own save. Writes both files, and
            # writes the editor's file FIRST: if the process dies between the
            # two, the user's authored work is on disk and only the derived
            # plugin file is stale, which the next save fixes. The other
            # order could lose work.
            projects = data.get("projects")
            plugin = data.get("plugin")
            if not isinstance(projects, list) or not isinstance(plugin, dict):
                self._send_json({"error": "expected {projects: [...], plugin: {...}}"}, status=400)
                return
            if not isinstance(plugin.get("sequences"), list):
                self._send_json({"error": "plugin.sequences must be a list"}, status=400)
                return
            if not isinstance(plugin.get("hiddenSlices"), list):
                plugin["hiddenSlices"] = []

            # Refuse to write an empty project list over a real one. The editor
            # never legitimately has zero projects -- it always loads or
            # migrates at least one, and deleting the last is refused -- so an
            # empty list means the client is in a broken state. It already
            # destroyed the user's work exactly once that way (see
            # Chaser/CLAUDE.md); the client now guards it too, and this is the
            # second lock on the same door, because the cost of being wrong
            # here is somebody's whole show.
            if not projects and load_projects(projects_path):
                self._send_json(
                    {"error": "refusing to overwrite existing projects with an empty list"},
                    status=409,
                )
                return

            save_json(
                projects_path,
                {
                    "activeProject": data.get("activeProject", ""),
                    "projects": projects,
                },
            )
            save_json(sequences_path, plugin)
            # A non-empty project list is the "this save came from a loaded
            # editor" signal; the per-project list itself may legitimately be
            # empty when nothing is ticked for the plugins.
            write_per_project_sequences(sequences_path, data.get("projectPlugins"), healthy=bool(projects))
            self._send_json({"ok": True})

        def log_message(self, fmt, *args):
            pass  # keep the console quiet -- this is a local dev tool

    return Handler


def main():
    parser = argparse.ArgumentParser(description="Chaser Sequence Editor -- lightweight local web tool")
    parser.add_argument("--screensetup", default=default_screensetup_path(), help="Path to Resolume's AdvancedOutput.xml")
    parser.add_argument("--sequences", default=default_sequences_path(), help="Path to ChaserSequences.json (the plugins read this)")
    parser.add_argument("--projects", default=default_projects_path(), help="Path to ChaserProjects.json (the editor's own file)")
    parser.add_argument("--port", type=int, default=8765)
    args = parser.parse_args()

    handler = make_handler(args.screensetup, args.sequences, args.projects)
    httpd = ThreadingHTTPServer(("127.0.0.1", args.port), handler)

    print(f"Chaser Sequence Editor: http://localhost:{args.port}")
    print(f"  Screensetup: {args.screensetup}")
    print(f"  Sequences:   {args.sequences}")
    print(f"  Projects:    {args.projects}")
    print("Press Ctrl+C to stop.")

    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        print("\nStopped.")
        sys.exit(0)


if __name__ == "__main__":
    main()
