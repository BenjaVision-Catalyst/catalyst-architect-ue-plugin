# Catalyst Architect for Unreal

ThatGame58 stages this runtime plugin through its plugin source lock. The
first playtest builds sandstone and granite blocks on the body-fixed planet
grid from the player's server Inventory. The plugin reserves a cell before
asking the host to debit the stack and gives it collision after confirmation.

Placed blocks live for the local play session. The
[Catalyst Architect server](https://github.com/BenjaVision-Catalyst/catalyst-architect)
owns the canonical grid. Block visuals use ThatGame's terrain chart while
native geometry supplies collision and placement. Blocks stay eligible for
visibility at any distance in the supported view. Streaming meshes and
persistent construction revisions are later stages.

## Planetary plot geometry

Use `FArchitectCell::At` on body centimetres, or start from an existing
planet cell. `PlotAnchor()`, `PlotBelow()`, `PlotsAbove()` and
`PlotNeighbour()` accept any member cell. The anchor is the low-U, low-V
cell on the innermost course, preserving the eight-column footprint through
all subdivisions. The core and radii 1–4 form one spherical plot. A plot
starting at radius 5 touches sixteen plots above, since both radii 6 and 11
change resolution. Never assume a fixed number of outward contacts.

`PlotCorners()` returns the inner four body points in centimetres in
low/low, high/low, high/high, low/high order followed by the corresponding
outer four. These are points on concentric shells. Straight chords between
corners do not describe the curved surfaces. The core has no corners.
These operations require valid planet cells. Transform attached-grid
geometry into the planet frame before resolving coverage.

### Comparing with live GT

Run `Catalyst.Architect.Plots` in ThatGame59 editor automation. The
regression test uses the contact transcript checksum from catalyst-architect
f350967. For a full comparison pass `-ArchitectPlotReference` with two
fresh data files in the project's Saved/Verification directory. Generate
both through GT MCP using BVCArchitectPlanetGridTest's referenceGrid.

* **architect-gt-plots.txt** follows the test's Visit order, skipping repeat
  input cells. Each row contains input, plotAnchorFor:, plotBelow:, the
  four plotNeighbourOf:across: results (+U, −U, +V, −V), then plotsAbove:do:
  in enumeration order. Encode a cell as four decimal integers, zero-based
  face in grid faces order, course + 1, U and V. Use four zeros for core,
  a single −1 for absence, one ASCII space after every integer and LF per row.
* **architect-gt-corners.txt** has one row per distinct non-core anchor.
  Follow its four integers with eight XYZ triples in centimetres, separated
  by spaces. For each cap select the four extreme cells at that course and
  take the corresponding corner from cornersOf:atOuterBoundary:. On the
  outer cap use course + 7 and scale the footprint by its resolution ratio
  before selecting cells. This checks UE's projection independently.

## Survey control review

`FArchitectSurveySession` holds the body-fixed preview and locked set. An
aim session fixes the foot cell. The radial uses left for Line/Plane,
right for Circle/Cylinder and up for Circle/Sphere. The anchor snaps to the top centre of the foot cell. The
far rim and first brick seam snap to the centreline of the planet-grid
column where the reticle ray crosses the guide plane. The circle stays on
its current step until the reticle is closer to the next one. The anchor's
radial course determines the grid resolution. While aiming, R2 fires a
marker carrying the locked guides. It activates the guides when its spike
attaches to terrain or construction. A missed shot leaves the guides locked.

Tap Square while equipped to set the preview or remove the guide at the
cursor. Cross pins the guide under the reticle. Point at the same guide and
press Cross again to release it. While aiming with either round guide active,
Triangle switches Radius and Diameter. Radius puts the centre at the foot anchor.
Diameter puts the near rim at the foot anchor, with the centre halfway to the
aimed rim. In both modes the readout shows the full rim-to-rim diameter.
Single Plane shows the length from the anchor to the snapped endpoint.
The upper-right reticle readout and the circle symbol stay visible outside aim.
A dash appears if there is no guide to measure. For the plane and cylinder, the readout counts whole column
steps on the anchor's radial layer. A diagonal step counts as one. The far rim
snaps to the column centreline, so the same count can span a different physical
width on another layer. The sphere rounds its radius to a whole one-metre
shell in its own grid and displays the full diameter. Holding Square
for two seconds clears the guides loaded in the tool. Deployed markers keep
their guides. The marker's sphere is the light source. The guides keep the
geometry and positions set before firing.

Circle switches Move and Rotate whenever the projector is drawn and a guide is
available. Rotate uses the live preview or the guide pinned with Cross. It keeps
the guide's size fixed. The sphere rotates its grid around its fixed centre.
Right-stick up/down tilts north/south and
left/right tilts east/west in 5° steps from −90° to +90°. The reticle shows both
angles and the guide updates immediately. Square sets a rotated preview, and
edits to a pinned guide take effect in place.

`ArchitectSurveyDraw` renders the trace over the scene and draws the haze as
depth-tested world geometry. The host theme supplies the white cursor and
bright-blue laser colours. A newly set guide flashes and eases to laser blue.
The line lights a feathered plane, Circle/Cylinder lights a cylindrical wall,
and Circle/Sphere traces an equator and two fainter meridians.
The haze compensates for camera exposure. Point at a saved
trace to temporarily use it as the cursor. The trace pulses between laser blue
and cursor white. Looking away restores the current preview.

## Surveyed brick playtest

Build a planet-grid wall first, or start on clear ground. Mount a circle or a
rotated line, stow the projector, and equip sandstone or granite. Aim at a
supporting surface near the blue trace and place with the usual hand trigger.
Point at the inner or outer face to place a concentric course, or at the top
or bottom face to add a layer. The green outline shows the new brick and any
cut against another grid. At a vertical split, aim at either half of the top
face to choose one of the two finer bricks.

The guide freezes the reference centre, axis, angular seam and radius. Its
rim sits at the top of layer zero. Level circles preserve the same angular
footprint as they climb. The radius grows along rays from the planet centre,
and the sector count doubles when the bricks get too wide. The two layers
use the same fine triangles on their shared face. Rotated circles stack in
their survey frame at a constant diameter. Ring boundaries share their
curved samples and the innermost ring is a single cap. Placed bricks retain
their guide frame after the projector is edited or cleared.

For a dome or shell, mount a Circle/Sphere whose projected surface intersects
the ground or a wall. Stow the tool and place the first brick against the
support. It sits inside the projected radius. Place against side faces to
extend around the shell and against inner or outer faces to change shells.
When the grid doubles in resolution, the four quadrants of a coarse brick
lead to four different finer bricks. The cube faces and successive shells
share their boundary vertices using the same rules as the planet grid.

In standalone play, cross-grid fitting subtracts nearby committed brick
geometry from the proposed piece before its inventory debit. A fully
obstructed slot or a cut without a single closed solid rejects placement.
Starting a guide against a committed block requires a shared contact patch.
Gameplay collision uses the fitted mesh. Construction remains local to the
play session.
