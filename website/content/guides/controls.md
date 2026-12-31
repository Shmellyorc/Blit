## Audio playback

### Play a chime

Save [coin.wav](/assets/coin.wav) beside `main.bl`. Play the clip once, then wait for it to finish. You can release the sound as soon as you know you won’t play it again.

```blit
import audio

coin := audio.load("coin.wav")
voice := audio.play(coin, volume = 0.5)
done := audio.finished(voice)
free(coin)
await done
print("Chime finished")
```

Keep the sound if you want to play another chime later. Each call to `audio.play` gives you a separate voice. Stopping one won’t cut off the others.

### Mix without speakers

Use the same sound in offline mode. Rendering 480 stereo frames produces 960 interleaved samples.

```blit
import audio

audio.start(offline = true)
coin := audio.load("coin.wav")
voice := audio.play(coin, pan = -0.5)
samples := audio.render(480)
print(count(samples))
free(samples)
audio.stop(voice)
free(coin)
```

### Loop a streamed track

Use the same coin.wav as a small stand-in for a music file. Streaming keeps
decoding on demand. Start the voice in loop mode, pause and resume it from
the menu, then stop the voice before releasing the source. Offline rendering
lets you try the sequence without a sound device.

To restart at a checkpoint, save the cursor in seconds while the voice is
alive. You can seek while paused. The cursor shows the requested position
immediately and playback continues from there when you resume. The mixer
can be ahead of the speakers by the device’s output latency.

Try slowing the voice to half speed after saving the checkpoint, then
restore normal speed when resuming. Changing pitch preserves progress
between samples. For a one-shot effect, save `done := audio.finished(voice)`
and use `await done` as in the chime example. The cursor can reach the
sound length while the mixer finishes the last sample.

```blit
import audio

audio.start(offline = true)
music := audio.stream("coin.wav")
voice := audio.play(music, loop = true)
intro := audio.render(240)
free(intro)
checkpoint := audio.cursor(voice)
audio.set_pitch(voice, 0.5)
later := audio.render(480)
free(later)
audio.pause(voice)
audio.seek(voice, checkpoint)
assert(audio.cursor(voice) == checkpoint)
audio.set_pitch(voice, 1)
audio.resume(voice)
samples := audio.render(480)
assert(count(samples) == 960)
free(samples)
audio.stop(voice)
free(music)
```

### Position a sound in the world

For a moving actor, update the listener and the position of its sound.
The near and far distances are measured in world coordinates. The mixer
attenuates the voice as the distance increases. Fade it out before switching
rooms, or stop it immediately when the room is destroyed.

```blit
import audio

audio.start(offline = true)
coin := audio.load("coin.wav")
voice := audio.play(coin, loop = true)
player := vec2(900000000, 32)
audio.listener(player)
audio.spatial(voice, player + vec2(48, 0), near = 8, far = 96)
audio.listener(player + vec2(24, 0))
audio.fade(voice, 0, 0.1)
samples := audio.render(480)
free(samples)
audio.stop(voice)
free(coin)
```

The coin stays in place while the player moves closer. Only update the
coin with `audio.spatial` when its position or distances change. Blit
computes the difference before passing the position to the mixer. Keep
track of small movements while the coordinates still have enough precision
to represent them.

### Read an offline stereo pair

Advance past the first 800 frames and keep the next block to inspect
both channels. A direct indexed read works for one sample and advances
the clock again.

```blit
import audio

audio.start(offline = true)
coin := audio.load("coin.wav")
voice := audio.play(coin, loop = true)
audio.render(800)
block := audio.render(800)
print(block[0], block[1])
free(block)
left := audio.render(800)[0]
print(left)
audio.stop(voice)
free(coin)
```

Blit releases the two anonymous blocks. The stored block belongs to
the caller until it is freed.

## Audio playback / Audio buses

### Route a sound

Make a bus for effects so one gain control can adjust every sound routed through it.

```blit
import audio

audio.start(offline = true)
audio.bus_create("Effects")
audio.bus_volume("Effects", 0.4)
coin := audio.load("coin.wav")
voice := audio.play(coin, bus = "Effects")
print(audio.voice_bus(voice))
audio.stop(voice)
free(coin)
```

### Toggle an effect

Keep the returned effect ID so you can remove the echo without removing the bus.

```blit
import audio

audio.start(offline = true)
audio.bus_create("Cave")
echo := audio.bus_echo("Cave", seconds = 0.2)
print(audio.bus_parent("Cave"))
audio.bus_effect_remove("Cave", echo)
audio.bus_remove("Cave")
```

## Input

### Read a key press

Save this as `main.bl`. Tap Space to print once per press. Hold the right arrow to move the dot.

```blit
import window
import draw
import input

window.create(320, 180, "Keys")
x := 16.0

fn update(delta : number)
    if input.key_pressed("Space") then
        print("Jump")
    end
    if input.key_down("Right") then x += 80 * delta end
end

fn draw()
    draw.clear(#101113)
    draw.circle(vec2(x, 90), 8, #1488ff)
end
```

## Input / Input recording and replay

### Record a short session

Run the keyboard example, press Space and close the window to finish the recording.

```sh
blit --record-input session.inp main.bl
```

### Repeat the input

Keep the script unchanged. Replay supplies the recorded inputs to the program.
For text input, it replays both committed UTF-8 and the input method's
provisional text, caret, and selection.

```sh
blit --virtual-time --replay-input session.inp main.bl
```

## Input / Gamepads

### Detect controllers

This also works with no controller plugged in. A count of zero lets you offer keyboard controls.

```blit
import input

input.poll()
pads := input.gamepads()
print(count(pads))
free(pads)
```

### Stop vibration when a round ends

A hit can trigger a short pulse. To cancel an active pulse on the same
controller, pass zero seconds. This stops both motors even with nonzero
strengths. Earlier versions could request vibration without an expiry
when the duration rounded to zero.

```blit
import input

fn hit(pad)
    input.gamepad_rumble(pad, 0.75, 0.25, seconds = 0.15)
end

fn end_round(pad)
    input.gamepad_rumble(pad, 0, 0, seconds = 0)
end
```

Use a connected controller that reports rumble support. Positive durations
round to the nearest millisecond with a minimum of one millisecond.
The controller and polling rate determine when you feel the pulse.

### Show the active controller button

Hold Space or the bottom face button to open the hatch. Moving a stick
gradually also switches the hint to the controller. A small wobble around
a held position leaves the hint alone.

```blit
import draw
import input
import window

fn enter()
    window.create(320, 180, "Open the hatch")
    input.bind("open", ["key:Space", "pad:south"])
end

fn draw()
    pad := input.device_gamepad()
    label := "Space"
    if pad != nil then
        label = input.gamepad_label(pad, "south")
    end
    draw.clear(#14263a)
    if input.action_down("open") then
        draw.text("Hatch open", vec2(24, 72), size = 20)
    else
        draw.text("Hold {label} to open", vec2(24, 72), size = 20)
    end
end
```

`input.device_gamepad()` gives the ID of the last controller used, or
`nil` for keyboard and mouse. Look up the button label on that controller
so each player sees a familiar name. If the active controller disconnects,
the hint falls back to Space. In a two-player game, use each player's
assigned controller ID for separate hints.

## Input / Actions and contexts

### Share an action

The game can ask for `jump` whether the player uses a keyboard or a
gamepad. The binding call copies the list of control names so a
settings screen can discard the list it used to edit the mapping.
The list returned for inspection is a separate snapshot.

```blit
import input

keys := ["key:Space", "pad:south"]
input.bind("jump", keys)
free(keys)
saved := input.bindings("jump")
print(saved)
free(saved)
```

### Buffer a jump until landing

A press can arrive between simulation steps or just before a landing.
If the game checks only on the exact landing frame, it can miss what
the player meant. Here the landing check runs first and only a grounded
step can claim the press. Press Space just before touching down. Land
within 80 milliseconds and the character jumps. Holding Space still
gives one jump. Press R to reset and discard a queued jump.

```blit
import draw
import input
import window

height := 90.0
speed := 0.0

fn enter()
    window.create(320, 180, "Jump practice")
    input.bind("jump", ["key:Space", "pad:south"])
end

fn fixed_update(delta : number)
    if input.key_pressed("R") then
        input.clear_press("jump")
        height = 90.0
        speed = 0.0
        return
    end
    speed -= 720 * delta
    height += speed * delta
    if height <= 0 then
        height = 0.0
        speed = 0.0
        if input.consume_press("jump", 0.08) then speed = 330 end
    end
end

fn draw()
    draw.clear(#16213d)
    draw.rect(rect(0, 150, 320, 30), #529b88)
    draw.rect(rect(150, 130 - height, 20, 20), #ffd579)
end
```

Only the latest press for that action, context and player is kept. A
successful call consumes it once across all updates and scenes. Omit the
duration to accept only the current poll. The window uses unscaled time
sampled at each poll. Focus loss cancels the request. Use
`input.action_pressed` when several listeners should see the same edge.

### Pause gameplay controls

Disable one context while leaving another active.

```blit
import input

input.context_enable("game", false)
input.context_enable("menu", true)
print(input.context_enabled("game"))
print(input.context_enabled("menu"))
```

## Input / Saving and rebinding controls

### Save a new key binding

Change the first binding to J and save it in the project directory.

```blit
import input

keys := ["key:Space"]
input.bind("jump", keys)
free(keys)
input.capture_defaults()
input.rebind("jump", 0, "key:J")
input.save_bindings("controls.json")
input.restore_defaults()
print(input.load_bindings("controls.json"))
```

## Input / Pointer controls, text and touch

### Follow the pointer

Use logical window coordinates so the marker follows the pointer even after resizing.

```blit
import window
import draw

window.create(320, 180, "Pointer")

fn draw()
    draw.clear(#101113)
    draw.circle(window.mouse(), 6, #ffe9c8)
end
```

### Count active touches

Poll before reading a snapshot. A desktop with no touch contacts prints zero.

```blit
import input

input.poll()
contacts := input.touches()
print(count(contacts))
free(contacts)
```
