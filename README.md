# Catalyst Architect for Unreal

ThatGame58 stages this runtime plugin through its plugin source lock. The
first playtest builds sandstone and granite blocks on the body-fixed planet
grid from the player's server Inventory. The plugin reserves a cell before
asking the host to debit the stack and gives it collision after confirmation.

Placed blocks live for the local play session. The
[Catalyst Architect server](https://github.com/BenjaVision-Catalyst/catalyst-architect)
owns the canonical grid. Streaming meshes and persistent construction
revisions are later stages.

## Survey control review

`FArchitectSurveySession` holds the body-fixed preview and locked set. An
aim session fixes the foot cell. The radial uses left for Single Plane and
right for Circle. The circle uses the foot cell as its centre and the reticle
to set the radius. It starts level. The guide also accepts an explicit tilt
for testing a sloped circle.

Tap Square while equipped to set the preview or remove the guide under the
reticle. Holding Square for two seconds clears the locked and mounted guides
on the current planet. A valid mount stores its mounting point separately
from the guide.

`ArchitectSurveyDraw` renders the trace over the scene and draws the haze as
depth-tested world geometry. The host theme supplies the white cursor and
bright-blue laser colours. A newly set guide flashes and eases to laser blue.
The circle guide's haze extends along its cylinder axis. Point at a saved
trace to temporarily use it as the cursor. The trace pulses between laser blue
and cursor white. Looking away restores the selected plane or circle preview.

To build a ground ring, mount a level circle, stow the projector and equip
blocks. Aim at terrain near the trace. The circle pulses when the reticle
snaps to it. Press or hold the equipped hand's trigger and work around the
circle to place grid blocks one at a time.
