# Catalyst Architect for Unreal

ThatGame58 stages this runtime plugin through its plugin source lock. The
first playtest builds sandstone and granite blocks on the body-fixed planet
grid from the player's server Inventory. The plugin reserves a cell before
asking the host to debit the stack and gives it collision after confirmation.

Placed blocks live for the local play session. The
[Catalyst Architect server](https://github.com/BenjaVision-Catalyst/catalyst-architect)
owns the canonical grid. Streaming meshes and persistent construction
revisions are later stages.
