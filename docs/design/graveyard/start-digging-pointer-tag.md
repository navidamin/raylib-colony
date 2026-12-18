# START DIGGING as a tag on the pointer

**Lived:** `src/ui/dash_overlay.c`, the `SDP_PLANNED` branch of the cursor
overlay (`DashDrawTag(s->pointer, cap, "START DIGGING", amber)`) and
`DashOverFace`, which it used to pick its caption
**Removed:** A3 console layout
**Replaced by:** the pinned START DIGGING button at the foot of the DRILL
column (`Dash_Button`, `DASH_BTN_GO`), and the hole tag on the block
(`DashDrawHoleTag`)

## What it was

Once a hole was planned, an amber plate followed the pointer everywhere on
the console. It read TAP THE DRILL BAR over START DIGGING, or "46 m HOLE"
over START DIGGING when the pointer was on the drill bar's face. The only way
to start was to tap the drill bar.

## Why it went

It was an instruction to press something, drawn where nothing could be
pressed. Wherever the pointer went, the tag went too, so it covered whatever
the player was trying to read. The next act was named in a label instead of
being a control. The depth hand-off to the ruler had the same flaw (see
[console-depth-handoff.md](console-depth-handoff.md)): the console was
telling the player to look somewhere else.

## What survived

- **The words and the amber.** START DIGGING is now the label of the button
  it described. The button is amber while a hole is planned and turns into
  TAP TO DRIVE THE BIT, cyan, once the drill runs.
- **The plate.** The tag plate is now `DashDrawTag` with a `DashTagLook`. It
  is anchored to the hole instead of the pointer: ENDS IN FRACTURED / 46 m
  at the planned foot, then IN MEGAREGOLITH / 31 m of 46 at the bit.

## What would bring it back

Nothing. If the button is hard to reach on some device, move the button.
