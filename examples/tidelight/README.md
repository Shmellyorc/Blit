# Tidelight Survey

Guide a field surveyor through three tidal sectors. Walk over the three
samples, then reach the relay to upload the survey. The HUD shows sector
entries, collected samples, field kit battery, both quests, and a live
minimap.

From this directory, run the game and open the HUD in the designer.

```sh
blit main.bl
blitui assets/ui/hud.ui
```

Move with WASD or the arrow keys. Press R to restart or Escape to exit.
Run `blit main.bl -- --smoke` to check the HUD and rendered minimap on a
graphics-capable system. Run `blit build` to publish the game using the
checked-in manifest.

## Edit the HUD

Open `tidelight.uiproject` in `blitui`. The two quest slots in
`assets/ui/hud.ui` link to `assets/ui/components/quest.ui`. Change the
shared component and save it to rebuild the HUD. Each instance owns its
own caption and progress. The game instantiates `item.ui` for each
pickup and removes it when the notification expires.

The theme is `assets/themes/survey.uitheme`. The frame and notification
use distinct regions of `assets/art/plates.png`. The frame tiles the
ninepatch edges and stretches its center. The notification tiles its
center. The CanvasView is part of the blueprint. The game draws into its
canvas as the surveyor moves or picks up an item.

`author.bl` reproduces the original binary files and atlas. Run
`blit author.bl` in a fresh copy when you want to regenerate the
originals, since it replaces edited assets.
