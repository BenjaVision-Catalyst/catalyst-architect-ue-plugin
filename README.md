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

## Survey control review

`FArchitectSurveySession` holds the body-fixed preview and locked set. An
aim session fixes the foot cell. The radial uses left for Single Plane and
right for Circle. The anchor snaps to the top centre of the foot cell. The
far rim and first brick seam snap to the centreline of the planet-grid
column where the reticle ray crosses the guide plane. The circle stays on
its current step until the reticle is closer to the next one. The anchor's
radial course determines the grid resolution. While aiming, R2 fires a
marker carrying the locked guides. It activates the guides when its spike
attaches to terrain or construction. A missed shot leaves the guides locked.

Tap Square while equipped to set the preview or remove the guide at the
cursor. Cross pins the guide under the reticle. Point at the same guide and
press Cross again to release it. While aiming with Circle active, Triangle
changes where the circle starts. Radius puts the centre at the foot anchor.
Diameter puts the near rim at the foot anchor, with the centre halfway to the
aimed rim. In both modes the readout shows the full rim-to-rim diameter.
Single Plane shows the length from the anchor to the snapped endpoint.
The upper-right reticle readout and the circle symbol stay visible outside aim.
A dash appears if there is no guide to measure. The readout counts whole column
steps on the anchor's radial layer. A diagonal step counts as one. The far rim
snaps to the column centreline, so the same count can span a different physical
width on another layer. Holding Square
for two seconds clears the guides loaded in the tool. Deployed markers keep
their guides. The marker's sphere is the light source. The guides keep the
geometry and positions set before firing.

Circle switches Move and Rotate whenever the projector is drawn and a guide is
available. Rotate uses the live preview or the guide pinned with Cross. It keeps
the guide's anchor and size fixed. Right-stick up/down tilts north/south and
left/right tilts east/west in 5° steps from −90° to +90°. The reticle shows both
angles and the guide updates immediately. Square sets a rotated preview, and
edits to a pinned guide take effect in place.

`ArchitectSurveyDraw` renders the trace over the scene and draws the haze as
depth-tested world geometry. The host theme supplies the white cursor and
bright-blue laser colours. A newly set guide flashes and eases to laser blue.
The line lights a feathered plane and the circle lights a cylindrical wall.
The haze compensates for camera exposure. Point at a saved
trace to temporarily use it as the cursor. The trace pulses between laser blue
and cursor white. Looking away restores the selected plane or circle preview.

## Surveyed brick playtest

Build a planet-grid wall first, or start on clear ground. Mount a circle or a
rotated line, stow the projector, and equip sandstone or granite. Aim at a
supporting surface near the blue trace and place with the usual hand trigger.
Point at the inner or outer face of a brick to place a concentric course. The
green outline shows the shape ready to place, including any cut against the
wall or another mounted guide's bricks. Across a subdivision, aim at either half of the face to select its
corresponding brick.

The guide freezes the centre, axis, angular seam and radius. The level
guide lies at the top of the first brick course. Each course is one metre wide and shares its curved boundary samples with the adjacent
course. Sector counts double outward as their width reaches the subdivision
threshold. The innermost course is a single cap. Placed bricks carry their
circle grid even if the projector guide is cleared. Rotated lines carry a
rotated copy of the planet grid. Each placed piece retains its grid frame
when the guide is rotated again.

In standalone play, cross-grid fitting subtracts nearby committed brick
geometry from the proposed piece before its inventory debit. A fully
obstructed slot or a cut without a single closed solid rejects placement.
Starting a guide against a committed block requires a shared contact patch.
Gameplay collision uses the fitted mesh. Circle courses use one axial layer,
and construction remains local to the play session.
