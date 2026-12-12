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
coincident guide. Holding Square for two seconds while aiming clears the
locked and mounted guides on the current planet. A valid mount keeps its mounting point separate from the guide
geometry. The host supplies the aim and mount hits and routes the input events.

`ArchitectSurveyDraw` renders the trace over the scene and draws the haze as
depth-tested world geometry. A newly set guide flashes and eases to deep blue.
When the cursor aligns with a set guide, the shared trace pulses from deep blue
to cursor blue.
