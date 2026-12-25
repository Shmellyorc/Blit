## draw
```blit
import window
import draw
window.create(320, 180, "Sunset")
fn draw()
    draw.clear(#1b2038)
    draw.circle(vec2(160, 90), 36, #ff972d)
end
```

## array
```blit
scores := [30, 10, 20]
scores.sort()
print(scores[0])
free(scores)
```

## dict
```blit
coins : dict[string, int] = {}
coins["gold"] = 4
print(coins.contains("gold"))
free(coins)
```

## color
```blit
gray := color(128, 200)
assert(gray == color.GRAY.with_alpha(200))
assert(color.RED.invert() == color.CYAN)
```

## string
```blit
choice := "Play"
print(choice.equals("play", ignore_case = true))
```

## draw.clear
```blit
import window
import draw
window.create(320, 180, "Night")

fn draw()
    draw.clear(#181c28)
end
```
