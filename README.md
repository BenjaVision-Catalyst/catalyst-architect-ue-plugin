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

Use `ArchitectSurveyDraw` to review the radial, trace and haze through the
host's normal world projection. Locking adds a guide to the same set. A valid
mount consumes that set and keeps the mounting point separate from its guide
geometry. The host supplies the aim and mount hits and routes the input events.
