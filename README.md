<div align="center">

# Eclipse

**A 2D animation program for Windows — hand-drawn and cut-out, from the first sketch to the finished movie.**

[![Download](https://img.shields.io/github/v/release/MeyouVA/Eclipse?label=download&style=for-the-badge&color=2a8a96)](https://github.com/MeyouVA/Eclipse/releases)
&nbsp;
![Windows](https://img.shields.io/badge/Windows-10%20%7C%2011-0078D6?style=for-the-badge&logo=windows)
&nbsp;
![C++20 / Qt 6](https://img.shields.io/badge/C%2B%2B20-Qt%206-41CD52?style=for-the-badge&logo=qt&logoColor=white)
&nbsp;
[![zlib licence](https://img.shields.io/badge/licence-zlib-lightgrey?style=for-the-badge)](LICENSE)

<img src="docs/images/bounce.gif" alt="A ball bouncing across the hills, animated in Eclipse" width="560">

<sub>A short demo scene, drawn, timed and rendered in Eclipse.</sub>

</div>

![Eclipse's main window showing the demo scene in the Render View](docs/images/main-window.png)

> **Early days.** Eclipse is under active development. Expect rough edges, and please report what you find.

---

## ⬇️ Get it

1. Download the latest build from the **[Releases page](https://github.com/MeyouVA/Eclipse/releases)**.
2. Unzip it anywhere.
3. Run `Eclipse.exe`. Nothing has to be installed.

Movies, extra image formats, USD files and the Python console use the bundled tools in `thirdparty/` — they come with the release.

## Storyboard project folders

Open the `.ecb` file inside its project folder. It holds scenes, panel timing, camera keys, and captions. Panel and Library drawings are stored in `elements/drawings/`, pictures in `elements/pictures/`, and the soundtrack in `audio/`. The folder also includes `frames/` and `palette-library/`.

To enable double-click opening in Windows Explorer, run `.\register_storyboard_file_type.ps1` in PowerShell beside the packaged `Eclipse.exe`. In a source checkout, run `.\scripts\register_storyboard_file_type.ps1` after building. Run it again after moving Eclipse so Explorer uses the new location.

Move or copy the whole folder to keep its artwork and sound with the project. **File → Save and Pack** turns the board into a single `.ecbz` packed project, and **Back Up Storyboard** writes a dated ZIP copy.

Projects in folders Eclipse cannot write to open in a View only player. You can navigate and play the saved board without changing its files or opening packed recovery data. A project already open in another editor is still locked.

A packed project opens into a private cache. **Save** writes to the cache, and **Save and Pack** commits the cache to the `.ecbz` file. Closing asks you to pack any saved changes. If Eclipse stops before you pack, it offers to recover the cached changes at the next start. Only one editor can open a packed project at a time. **Save As** can also save to the packed type, and **Restore and Open Backup** unpacks a `.ecbz` or ZIP into a normal project folder.

When you open an older single-file board, **Convert Project** updates the current `.ecb` in place and stores its artwork in the existing folder. If you choose **Open Original**, you can convert it later under **File → Project Management** or update it by saving.

**File → Project Management → Clean Up Project Assets** checks the open board, its undo history, other saved versions in the same folder and recovery copies. It lists the drawings, pictures and sound files nothing uses, then moves them into a `Recovered Assets` folder inside the project folder, keeping their original relative paths.

**Restore Recovered Assets** in the same menu puts a recovery folder's files back. Files the project already has are kept, and the folder is removed once it is empty. If a board needs a file that cleanup moved, opening it offers to put the file back first.

## Storyboard workspace

Each view has a title with a **+** menu of its own commands, **Float View** and **Close View**. Double-click a title to float or dock it, and drag views together to tab them. **Windows → Views** turns each view on or off, **Windows → Toolbars** shows, hides and customizes the toolbars, and the **Show** commands open and focus a view even when it is closed or floating. The layout is kept for the next start and is the same for every project. **Restore Default Workspace** puts every view back.

**View** turns the Stage (**V** and **C**), flips it, and resets zoom, rotation, pan or the whole view. These only change how the Stage is shown: drawing, the camera and exports are unaffected. The selected panel and the Stage view are saved with the project when you save, so a project reopens where you left it. Closing without saving keeps the last saved view.

## Objects view

The **Objects** view lists everything in the current drawing of the chosen layer, one row per line, painted area, text or picture, grouped by art layer from the top of the stack down. Each row shows a thumbnail and has an eye and a lock. A hidden object is left out of the view and of exports. A locked object cannot be selected, erased or repainted. A locked outline can still bound a new area of paint. **Alt**-click an eye to show that object alone. Choosing a row selects the object on the Stage. Double-click a name (or press **F2**) to rename it. Drag rows, or use the arrows, **Bring to Front** and **Send to Back**, to restack them. **Group** and **Ungroup** gather objects into folders. Every change is one step of undo and is saved with the drawing. In the Storyboard it is a tab beside Panel Layers. In the default Animation workspace it opens beside Tool Properties. Reopen it from the **Windows** menu if you close it.

## Snapping

The Camera view's toolbar and the top of the Storyboard Stage have snapping controls. The grid button turns grid snapping on or off, and the number beside it picks the grid size. With it on, whatever you drag lands on the grid: a selection, contour points and handles, shape corners, a layer moved with the Transform tool, its pivot, and deformer points. Grid snapping goes by the grid alone. Turn on **Snap and Align** as well to line a selection up with the edges and centres of the other art. The rotate button and its angle do the same for turning. Hold **Ctrl** while dragging to snap with the buttons off, or to drag freely with them on.

Layer Properties shows **Art Position** under Position: where the art itself sits in the layer (the centre of the selection, or of the whole drawing when nothing is selected). Moving art with the Select tool changes Art Position, not the layer's own Position. Type a number to move the art there.

Drag left or right on a number box in Tool Properties or Layer Properties to change its value (**Shift** for bigger steps, **Alt** for smaller). In Tool Properties, settings change as you drag. Selection moves, scaling, rotation and Reposition offsets apply once when you release the mouse. In Layer Properties, changes made to one box by dragging, the mouse wheel or the arrow keys are one step of undo while the pointer stays on that box.

## Lines and their paint

Paint made inside lines (with the Paint tool or Auto Fill) goes with them. Moving, scaling or turning a line can also carry its paint on another art layer of the same drawing. Click the paint on its own to recolour or delete just the paint. Dragging the paint takes its lines along. Locked and hidden objects stay in place.

---

## ✨ Highlights

<table>
<tr>
<td width="50%" valign="top">

### ✏️ Draw
Vector brush, pencil, shapes, text, paint bucket and more. Lines keep their points, so you can reshape them later. Four art layers in every drawing, linked colour palettes with gradients and picture textures, guides, onion skin and a light table.

</td>
<td width="50%" valign="top">

### 🎞️ Time it
A **Timeline** and an **Xsheet** side by side, with exposure commands (hold, extend, fill, cycle, sequence). Drawings can be named and typed straight into the sheet.

</td>
</tr>
<tr>
<td colspan="2"><img src="docs/images/editing.png" alt="Editing the ball with the Transform tool"></td>
</tr>
<tr>
<td width="50%" valign="top">

### 🦴 Animate
Pegs, bones, deformers, inverse kinematics, morphing and pose controllers — plus **Master Controllers**, whose own scripts put sliders and pads in the Camera view.

</td>
<td width="50%" valign="top">

### 📈 Shape the motion
Every value has a curve in the **Function** view: ease, linear, held — edited point by point.

</td>
</tr>
<tr>
<td><img src="docs/images/xsheet.png" alt="The Xsheet"></td>
<td><img src="docs/images/function-view.png" alt="The Function view"></td>
</tr>
<tr>
<td width="50%" valign="top">

### 🧩 Composite
Over forty animatable effects (blur, glow, shadow, particles, colour, mattes…) and a **Node View** for wiring layers, effects and composites by hand.

</td>
<td width="50%" valign="top">

### 🖊️ Fine-tune your lines
The **Pencil Editor** puts thickness points on a line: click to add one, type a number to size it, pick how it blends into the next.

</td>
</tr>
<tr>
<td><img src="docs/images/node-view.png" alt="The Node View"></td>
<td><img src="docs/images/pencil-editor.png" alt="Thickness points in the Pencil Editor"></td>
</tr>
<tr>
<td width="50%" valign="top">

### 🎥 Work in depth
Layers at different distances from the camera, several cameras, and Top, Side and **Perspective** views.

</td>
<td width="50%" valign="top">

### 🔊 Sound and lip-sync
Sound layers with scrubbing, a sound element editor, and lip-sync detected from the sound or the words.

</td>
</tr>
<tr>
<td><img src="docs/images/perspective-view.png" alt="The Perspective view"></td>
<td><img src="docs/images/lip-sync-view.png" alt="The Lip-Sync view"></td>
</tr>
</table>

<p align="center"><img src="docs/images/timeline.png" alt="The Timeline"></p>

---

## 📦 Files in and out

| | |
|---|---|
| **Scenes** | Saved as `.ecl` |
| **Movies out** | MP4, MOV, AVI, MKV, WebM, GIF and more, with ProRes, DNxHD and transparent formats |
| **Pictures** | PNG, JPEG, TIFF, layered PSD, EXR, WebP, HEIC, AVIF and dozens more, in and out |
| **Animation** | Maya ATOM and USD (`.usda`, `.usdc`, `.usdz`) keyframes, in and out |
| **Flash** | SWF in and out; FLA documents in, as a rig or frame by frame |
| **Also in** | Sound, movies, 3D models (OBJ), SVG and PDF artwork, scanners, editing timelines (EDL, Final Cut XML, OpenTimelineIO) |

<details>
<summary><b>The full list of what Eclipse can do</b></summary>

#### Drawing
- Brush, pencil, eraser, line, rectangle, ellipse and polyline tools; paint bucket and ink tool; text, cutter, dropper and stamp tools.
- Perspective and envelope tools to reshape a selection; pencil and smooth editors; a tool that repositions every drawing of a layer at once.
- Overlay, line art, colour art and underlay layers in every drawing.
- Palettes linked to the artwork (change a colour and everything painted with it changes), gradients, picture textures (placed and scaled with the Edit Gradient tool), palettes shared between scenes.
- Guides: rulers, grids, 1-, 2- and 3-point perspective, and a symmetry axis.
- Clean-up: remove dirt and stray lines, close gaps, protected colours.

#### Animating
- Keyframes with ease, motion and stop-motion keys; position, scale, rotation, skew, depth and opacity all animate.
- Key, breakdown and in-between drawings; coloured frame marks; tagged layers.
- Pegs, layer hierarchies, bones, curve, envelope and point deformers, glue at the joints, and inverse kinematics.
- Morphing guided by hints.
- Pose and Master Controllers; split positions; constraints and springs.
- 3D models on layers of their own, turned in space with the layer.

#### Sound and playback
- Sound layers, scrubbing, clips, loops, gain envelopes and audio effects.
- Lip-sync from the sound or from typed words, mapped onto mouth drawings.
- Forward and backward playback with ranges and speeds; a Playback Viewer for picture sequences and movies.

#### Effects and scripting
- Blurs, colour corrections, glow, shadow, bloom, particles, mattes, cutters and field charts — each animatable.
- Script (JavaScript run on the picture) and External (any program run on it) effects.
- A Script Editor (JavaScript) and a Python console that work on the scene.

#### Command-line programs
- `eclipse-batch` renders and runs scripts without the window; `eclipse-convert`, `eclipse-info`, `eclipse-config` and `eclipse-services` handle files, settings and render queues.

#### Help
- Built-in help pages (Help > Eclipse Help, F1) and context help for every view.

</details>

---

## 🛠️ Building from source

You need **Visual Studio 2022+** (Desktop development with C++), **CMake 3.21+** with **Ninja**, and **Qt 6.8** (MSVC 64-bit).

```bat
build.bat
```

The program is built into `out\`. Run `out\Eclipse.exe`.

If Qt is not under `C:\Qt`, say where first:

```bat
set QT_ROOT=D:\Qt\6.8.3\msvc2022_64
build.bat
```

To make a folder you can copy to another computer:

```bat
package.bat
```

<details>
<summary><b>Third-party tools (FFmpeg, ImageMagick, Python, USD)</b></summary>

The pinned list is in `scripts/thirdparty.json`. Preview it without downloading anything:

```bat
scripts\install_thirdparty.bat
```

Then install:

```bat
scripts\install_thirdparty.bat -Install
```

- Every download is checked against its size and SHA-256 before it is unpacked.
- Packages go into the ignored `thirdparty/` folder, with their licences gathered in `thirdparty/LICENSES.md`.
- `package.bat` copies what the program needs at run time into `Release/thirdparty`.
- On ARM64 Windows, packages built only for x64 (USD) are left out.

</details>

<details>
<summary><b>Building by hand with CMake</b></summary>

From an "x64 Native Tools Command Prompt for VS":

```bat
cmake -S . -B out -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64
cmake --build out
```

Then run `windeployqt` once on `out\Eclipse.exe` and its DLLs to copy the Qt files beside them.

</details>

---

## 🗂️ How the code is laid out

| Module | Folder | What's in it |
|---|---|---|
| `EclipseColour` | `src/colour` | Colour spaces, OpenColorIO, LUTs and ICC profiles |
| `EclipseModel` | `src/model` | The scene: layers, drawings, keyframes, and undoable changes |
| `EclipseAudio` | `src/audio` | Reading, mixing and playing sound; lip-sync |
| `EclipseFormats` | `src/formats` | Other programs' files: Flash, ATOM, USD, zip |
| `EclipseRender` | `src/render` | Rendering and layer effects |
| `EclipseActions` | `src/actions` | Menus, toolbars, shortcuts and the look |
| `EclipseCanvas` | `src/canvas` | The Camera and Drawing views and their tools |
| `EclipseUi` | `src/animation/ui` | The Animation main window and its views |
| `EclipseBoardModel` | `src/board/model` | Project files for the Storyboard app |
| `EclipseBoardUi` | `src/board/ui` | The Storyboard main window |
| `EclipseLauncher` | `src/launcher` | The shared Welcome window |
| `Eclipse.exe` | `src/app` | Starts the chosen app (plus entry points for the command-line programs) |

Menus, toolbars, shortcuts and icons live in `resources/` and are read at start-up, so they can be changed without rebuilding.

---

## 📄 Licence

Eclipse is free to use, change and share — including in commercial work — under the [zlib licence](LICENSE). Just don't claim you wrote the original, and mark changed versions as changed.
