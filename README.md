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

Tap Square while equipped to set the guide under the cursor or remove a
matching guide. The anchor, shape and selected size identify the guide.
Holding Square for two seconds clears the locked and mounted guides on the
current planet. A valid mount stores its mounting point separately and
preserves the guide and its standing position.

`ArchitectSurveyDraw` renders the trace over the scene and draws the haze as
depth-tested world geometry. A newly set guide flashes and eases to deep blue.
The circle guide's haze extends along its cylinder axis. A small ring marks
where the player stood when setting a guide. When the cursor matches a set
guide, the shared trace pulses from deep blue to cursor blue.
