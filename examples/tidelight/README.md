# Tidelight Survey

Guide a field surveyor through three tidal sectors. Walk over the three
samples, then reach the relay to upload the survey. The HUD shows sector
entries, collected samples, field kit battery, both quests, and a live
minimap.

From this directory, run the game and open the HUD in the designer.
Use a development build of Blit with named blueprint nodes.

```sh
blit main.bl
blitui assets/ui/hud.ui
```

Move with WASD or the arrow keys. Press I to open the supply depot, R to
restart, or Escape to close the supply dialog or exit. Drag supplies between
the depot and the eight-slot field pack. The survey scanner stays in the
pack. Scroll through the 10,000 depot items and drag items within either
collection to reorder them.

Run `blit main.bl -- --smoke` to check the HUD, rendered minimap, and
inventory transfers on a graphics-capable system. Run `blit build` to
publish the game using the checked-in manifest.

## Edit the HUD

Run `blitui` here, or open `blit.project` in BlitUI. The two quest slots in
`assets/ui/hud.ui` link to `assets/ui/components/quest.ui`. Change the
shared component and save it to rebuild the HUD. Each instance owns its
own caption and progress. Name a control in the hierarchy and use the
same name in code. For example, `hud.nodes.samples.nodes.progress`
accesses the progress label in the samples instance. The game instantiates
`item.ui` for each pickup and removes it when the notification expires.
The field kit's title uses the Label's `text_runs` property to set an
accent color while inheriting the theme color for the rest of the line.

Open `assets/ui/inventory.ui` to edit the supply dialog. The depot GridView
and the pack ListView share `assets/ui/components/cargo.ui` as their row
template. The same blueprint supplies the drag preview. `inventory.bl`
loads the depot stock and enforces the pack limit using stable item IDs.

The theme is `assets/themes/survey.uitheme`. The frame and notification
use distinct regions of `assets/art/plates.png`. The frame tiles the
ninepatch edges and stretches its center. The notification tiles its
center. The CanvasView is part of the blueprint. The game draws into its
canvas as the surveyor moves or picks up an item.

`author.bl` reproduces the original binary files and atlas. Run
`blit author.bl` in a fresh copy when you want to regenerate the
originals, since it replaces edited assets.
