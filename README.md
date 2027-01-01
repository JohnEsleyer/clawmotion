# ClawMotion

ClawMotion is a native C11 motion-graphics engine and editor built around a small declarative `.cm` language. It ships with a CLI renderer, a validated project/module system, and two editor frontends: a native SDL2 studio (Clay.h layout + stb_truetype text) and an ANSI terminal studio that works without SDL2.

## Features

- **`.cm` language** — modules, imports, typed composition parameters, exportable constants and fonts, tracks/clips with transitions, layers with animated properties and easing.
- **AST evaluator & software renderer** — renders frames directly to BMP/PPM without external graphics dependencies: anti-aliased TrueType text (with 8x8 fallback), linear/radial gradients with alpha, rounded rects, rings, bursts, rotation, glow, and multi-keyframe property animations (`a -> ease(1s) b -> ease(0.5s) c`).
- **Native SDL2 editor** — Clay.h immediate-mode UI, smooth anti-aliased TrueType text, SDF-baked vector icons, HiDPI support, file explorer with toolbar actions, multi-tab code editor, live debounced recompile, viewport preview, diagnostics, and a multi-line AST timeline.
- **ANSI TUI editor** — full directory explorer, syntax-highlighted editor, timeline, diagnostics, and playback for headless/terminal-only environments.
- **CLI tooling** — scaffold projects, validate syntax/imports, inspect module graphs and ASTs, render single frames or image sequences.

## Requirements

- C11 compiler (`cc`, `gcc`, or `clang`)
- POSIX environment (Linux, macOS, or WSL)
- `make`
- Optional: SDL2 development libraries for the native GUI (`pkg-config sdl2` or `sdl2-config`)

`third_party/clay.h` and `third_party/stb_truetype.h` are fetched by `make deps` (or already present in the repo).

## Build & Install

```sh
# Fetch Clay and stb_truetype headers (if missing)
make deps

# Build with SDL2 GUI support (falls back to TUI automatically if SDL2 is absent)
make

# Build a TUI-only binary with no SDL2 dependency
make NO_SDL=1

# Run the smoke tests
make test

# Install to /usr/local (or ~/.local if not writable)
./install.sh

# Optional installer flags
./install.sh --prefix=$HOME/.local
./install.sh --tui
./install.sh --uninstall
```

The binary is written to `bin/clawmotion`.

## Quick Start

```sh
# Create and open a starter project
clawmotion init my-video
clawmotion my-video

# Open the bundled demo project
clawmotion examples/demo

# Force a specific editor backend
clawmotion examples/demo --gui
clawmotion examples/demo --tui

# Validate a project
clawmotion check examples/demo
```

## CLI Usage

```text
clawmotion .                      Open current directory in the editor
clawmotion <dir|file.cm>          Open project or file in the editor
clawmotion init [dir]             Scaffold a starter project
clawmotion check [dir]            Validate syntax, imports, and comps
clawmotion tree [dir]             Print project files and module graph
clawmotion ast <file.cm>          Print parsed AST for a .cm file
clawmotion render [dir] [opts]    Render frame(s) to BMP/PPM
clawmotion version                Show version and build backend
clawmotion help                   Show help
```

Render options:

| Option | Description |
| --- | --- |
| `-t <sec>` | Timestamp in seconds (default `1.9`) |
| `-f <frame>` | Frame index (overrides `-t`) |
| `-w <width>` | Output width (default `640`) |
| `-h <height>` | Output height (default `360`) |
| `-o <file.bmp\|file.ppm>` | Output file (default `out.bmp`) |
| `--seq <dir> --from <s> --to <s>` | Render an image sequence |
| `--step <sec>` | Sequence step override (default `1 / fps` from project output) |

Example:

```sh
clawmotion render examples/demo -t 2.8 -w 1280 -h 720 -o frame.bmp
clawmotion render examples/demo --seq out_frames --from 0 --to 6 --step 0.1
```

## Project Format

A ClawMotion project is a directory of `.cm` modules with a `main.cm` entry point.

```cm
// palette.cm
export const bg      = #030005
export const crimson = #EF4444
export const display = font("Inter", weight: 700)

// title.cm
import { crimson, ink, display } from "./palette.cm"

export comp TitleCard(text: string, accent: color) {
  duration 3.0s

  layer headline = Text(text) {
    font: display
    size: 96px
    color: ink
    pos: (0, 0) -> ease_out(0.8s) (0, -12)
    opacity: 0% -> cubic(0.6s) 100%
  }

  layer rule = Rect(240px, 4px) {
    fill: linear(accent, violet)
    pos: (0, 64)
    scale_x: 0% -> ease_out(0.7s) 100%
  }
}

// main.cm
import { bg, crimson } from "./palette.cm"
import { TitleCard } from "./title.cm"

output {
  size: 1920x1080
  fps: 60
  format: mp4
}

export comp Main() {
  duration 6.0s
  background: bg

  track intro {
    at 0.0s .. 3.0s -> TitleCard("ClawMotion", crimson)
  }

  track outro {
    at 2.6s .. 6.0s -> TitleCard("Built in C.")
      transition crossfade(0.4s)
  }
}
```

## Editors

### SDL2 Studio

Launch with `clawmotion <project>` (or `--gui`). The window has three columns and a transport bar:

- **Explorer** — directory tree with vector file/folder icons, modified dots, and a toolbar for new file/folder, rename, delete, refresh, and hidden-file toggle.
- **Center** — file tabs plus a segmented **Code / Timeline** switcher. The code view has line numbers, syntax highlighting, selection, and a blinking caret. The timeline shows AST-derived rows for tracks, clips, layers, animated properties and easing curves, with collapse toggles, zoom controls, a continuous playhead, and jump-to-code.
- **Preview + Diagnostics** — live rendered viewport for the current frame and syntax/import diagnostics.
- **Transport** — step, play/pause, scrubbable timeline bar, and frame/time readout.
- **Status bar** — messages, modal prompts, and cursor position.

Keyboard shortcuts:

| Shortcut | Action |
| --- | --- |
| `Ctrl/Cmd+1` / `Ctrl/Cmd+2` | Switch between Code and Timeline |
| `Ctrl/Cmd+S` | Save active file and reload project |
| `Ctrl/Cmd+Z` / `Ctrl/Cmd+Shift+Z` / `Ctrl/Cmd+Y` | Undo / Redo |
| `Ctrl/Cmd+C` / `Ctrl/Cmd+X` / `Ctrl/Cmd+V` | Copy / Cut / Paste selection |
| `Ctrl/Cmd+A` | Select all |
| `Ctrl/Cmd+Left` / `Right` (or `Alt+Left/Right`) | Move by word |
| `Shift+Arrows` / `Shift+Home/End` | Extend selection |
| `Tab` / `Shift+Tab` | Indent / outdent selection |
| `Ctrl/Cmd+N` | New file |
| `Ctrl/Cmd+W` | Close active tab |
| `Ctrl/Cmd+B` / `Ctrl/Cmd+P` | Toggle explorer / preview |
| `Ctrl/Cmd+R` | Refresh files and recompile |
| `Ctrl/Cmd+Q` | Quit |
| `Space` | Play/pause |
| `Left` / `Right` (timeline focus) | Step one frame (`Shift` = 10 frames) |
| `Enter` (timeline focus) | Jump selected item to its `.cm` source line |

Mouse: click and drag in the code view to select (auto-scrolls at edges), double-click selects a word, triple-click selects a line, `Shift+click` extends selection. Click the transport scrubber or timeline ruler to scrub frames. Use the mouse wheel to scroll; `Ctrl+wheel` zooms the timeline. In the explorer, use the toolbar buttons or keyboard shortcuts. In the timeline, click a chevron to collapse/expand a group and double-click a row to jump to code.

Fonts are discovered from standard system locations. Override them with:

```sh
export CLAWMOTION_UI_FONT=/path/to/UI-Regular.ttf
export CLAWMOTION_MONO_FONT=/path/to/Mono-Regular.ttf
```

### ANSI Terminal Studio

Used automatically when SDL2 is unavailable or when `NO_SDL=1` is set (or force it with `--tui`). It provides the explorer, tabs, syntax-highlighted code editor, timeline strip, diagnostics, and modal file management using the same editor state and shortcuts, adapted to terminal input:

- `Tab` cycles focus between explorer, editor, and timeline; `Esc` from the editor returns to the explorer.
- `Ctrl+Q` quit · `Ctrl+S` save · `Ctrl+B` explorer · `Ctrl+P` preview · `Ctrl+R` refresh/reload · `Ctrl+N` new file · `Ctrl+W` close tab
- Explorer keys: `j/k` or arrows move, `Enter`/`l` open or toggle folders, `h`/`Left` collapse, `n` new file, `N`/`f` new folder, `r` rename, `d`/`Del` delete, `.` toggle hidden, `R` refresh
- Timeline keys: `Space` play/pause, arrows/`h/l`/`[` `]` step, `Home`/`End` jump to start/end, up/down select rows

## Repository Layout

```text
src/
  main.c                 CLI entry point and argument handling
  core/
    common.{h,c}         Strings, buffers, paths, filesystem helpers
    lexer.{h,c}          .cm tokenizer
    ast.{h,c}            AST types and allocation
    parser.{h,c}         Recursive-descent parser + diagnostics
    project.{h,c}        Module loading, import resolution, validation
    evaluator.{h,c}      Scene evaluation and software framebuffer
    image_out.{h,c}      BMP/PPM output
    fs_tree.{h,c}        Editable project file tree
  editor/
    editor_state.{h,c}   Shared tabs/undo/selection/timeline/state
    editor_tui.{h,c}     ANSI terminal studio
    font_render.{h,c}    TrueType rasterization and text drawing
    clay_renderer_sdl.{h,c}  Clay → SDL2 renderer, SDF shapes/icons
    editor_sdl.{h,c}     Native SDL2 studio UI and event loop
third_party/
  clay.h                 Black-box immediate-mode UI layout library
  stb_truetype.h         TrueType font rasterizer
examples/demo/           Bundled example project
```

## Testing

```sh
make test
```

Runs version, project check/tree, and three demo frame renders to `/tmp`.

## Notes

- The `.cm` parser supports `import`/`export`, `const`, `font`, `output`, `comp`, `duration`, `background` (solid or `linear(c0, c1, angle)`), `track`/`at .. ->`, `transition`, and `layer` blocks with property animations, multi-keyframe chains, and easing. Layer kinds include `Text`, `Rect` (with `radius`), `Circle`, `Ring`, and `Burst`; properties include `pos`, `opacity`, `scale_x`/`scale_y`, `rotation`, `size`, `color`, `fill` (`linear`/`radial`), `font`, `glow`, and `glow_size`.
- The TUI and CLI build remains fully functional with `make NO_SDL=1`; `src/editor/editor_tui.c` is unchanged.
