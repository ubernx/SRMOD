# How the elevator bug works, and why only some flat floors allow it

A beginner's guide. Every claim below was checked against the engine code and the measurements of the elevator zone experiment. To see where the bug can start, type `tas_highlight_elevator_zone on` in the console.

## The short answer

The elevator is a missing "divide by zero" check, combined with a rounding rule that turns a tiny speed into exactly zero. For that, your sideways speed must fall to about 0.00000000000000000009 m/s without reaching zero. Friction gets it there only if nothing pushes it back up. The things that push it back are invisible: a floor tilted by a millionth, or the edge of a neighbouring collision triangle. The highlight shows where neither is present.

## 1. The bug

1. **The air brake.** After a jump, until you land, holding the key opposite to your sideways motion runs a brake. The brake divides by `vx*vx + vz*vz`, your squared sideways speed, without checking for zero (`xrGame/PHSimpleCharacter.cpp:764-767`). Walking off a ledge without jumping does not count.
2. **The vanishing number.** The game rounds any float result smaller than about 1.2e-38 down to exactly 0 ("flush to zero"). Any speed below about 1.08e-19 m/s therefore squares to exactly 0, although the speed itself is not 0.
3. **Infinity.** Dividing by that 0 gives an infinite force. The force limiter then computes infinity divided by infinity, which gives NaN (not a number).
4. **The safety net runs time backward.** The character code sees the broken state and restores the last valid velocity. It then sets the position to `last_position - last_velocity * 0.01 s` (`PHSimpleCharacter.cpp:1278-1290`). Normal physics adds the velocity to the position; this subtracts it.
5. **Why you go up.** Say you were falling at 3 m/s. Subtracting that velocity moves you 3 cm up, and your speed stays the same. You rise at your falling speed every tick you hold the key. The speed meter shows the vertical speed as negative while you rise.

## 2. The time window

- **Jump with no movement key held.** The jump copies your sideways ground speed times 1.2. A movement key held on the jump tick adds 0.2 m/s, which kills the lift (`PHActorCharacter.cpp:195`).
- **The speed must be tiny but not zero.** Each sideways speed component must be below about 9e-20 m/s on the ground. At exactly 0, the brake never runs.
- **How friction gets there.** After you release the keys, friction first stops you at about 0.5 m/s per tick, which takes 2 to 3 ticks from a crouch walk. Then the physics engine's slightly soft friction keeps about 1/81 of the speed each tick. Falling about 19 powers of ten takes about 10 more ticks.
- **Measured from a crouch walk:** the window opens 130 ms after the release and closes at about 220 ms. A faster arrival opens it later. "About 200 ms" is inside the window but close to its end; about 170 ms is safer. The speed meter shows 0 long before the window opens.
- **Landing lockout.** A jump is refused for 0.3 s after a landing, so release the keys about 0.1 s or more after touching down.

## 3. The recipe, explained

1. **Crouch walk, release, wait.** You let friction drive the speed into the window.
2. **Jump, then press the opposite key.** The lift needs a downward stored speed. The apex is the earliest moment, but any tick of the same jump works while you are falling. The falling speed at that moment becomes your lift speed. Pressing before the apex moves you down while you hold it; the lift is not lost.
3. **Spam to accelerate.** Every released tick is normal physics: gravity adds 0.196 m/s of falling speed, and you drop about 2 mm. Every held tick turns that speed into rising. Build speed first, then hold to gain height.
4. **Exit.** If you release the key for good, you keep falling at the stored speed plus gravity.

## 4. Why only exactly flat floors

- **Any tilt keeps a leftover speed.** On a tilted floor, part of gravity points down the slope, and the contact push leans with the floor. Together they leave a speed of about 0.004 m/s times the tilt that friction cannot remove.
- **The smallest real tilt is far too big.** One float step in one corner height (1.9e-6 m at 17 m height, over a 5 m triangle) gives a tilt of 3.8e-7. That holds the speed at 1.4e-9 m/s, ten powers of ten above the window.
- **There is no "almost flat".** The window would need a tilt below about 2e-17, which no real floor has.
- **Measured:** on 5 triangles that were not exactly flat, no run ever opened the window.
- **What "exactly flat" means:** all three corner heights of the collision triangle are the same float, bit for bit. Only then is the computed floor normal exactly vertical (`tri-colliderknoopc/dTriColliderMath.h:87-95`). The eye cannot see this, and that is the first hidden condition.

## 5. Why not every flat floor

- **You stand on a ball.** The actor's feet are a 0.35 m sphere that sinks a little into the floor. The ball touches each nearby collision triangle separately.
- **Edges push sideways.** Over the middle of your triangle, the push is straight up. If another triangle's edge is within reach, it adds a push from that edge toward the ball's centre. That push leans, so it feeds speed back and the window never opens.
- **Even a perfectly flat neighbour counts.** Floors are made of many triangles, so every seam between two of them pushes. The game draws no triangle edges, and that is the second hidden condition.
- **The reach depends on how deep the ball sits:** about 2 cm at rest, 5 to 7 cm after walking in, and about 10 cm at 1.5 cm of sink. That 10 cm is the margin the highlight draws.
- **Measured** on one seam, with the ball 4 to 5 mm deep: the lift stalled at 0.5 and 3.8 cm from the seam, came late at 5.7 cm, and was on time from 6.5 cm. That matches the formula to about 1 mm. On a box top the same held for a ball at rest (1 mm deep): a stall up to 2 cm from an edge, a lift from 3 cm. With the ball 15 mm deep the lift stalled 8.5 cm from an edge.
- **Walls:** stay about 35 cm away (distances count from the actor's centre line), which simply means not touching the wall.
- **A copy of your own triangle is not a neighbour.** Some levels contain a model twice, so the triangle under you exists a second time at exactly the same place. The ball touches both, both push straight up, and the lift works: it started in 27 runs on such a floor, the blue box in the trader's bunker on Cordon. The highlight counts such a copy as the floor itself.
- **A plate lying in your floor's own plane counts as floor while you stand on it.** In the Duty basement on the Bar, floor tiles lie on concrete at exactly the same height. Standing inside a tile, the ball touches both, both push straight up, and the lift works: it started inside 5 tiles. Just outside a tile its edge pushes like any seam, and inside it so does the tile's diagonal: the lift stalled 1.4 cm outside an edge and 1.2 to 1.3 cm from a diagonal. The highlight draws the inside of such a plate, and leaves out 10 cm outside its edge and along its diagonal, as for any seam.
- **What does not count:** triangles facing away from the ball (so the edge of a ledge is not a seam) and "passable" materials. Otherwise the material does not matter. Lifts worked on wood, concrete, gravel, earth and asphalt.
- **TAS versus normal play:** in normal play, leftover collision flags can skip a seam's push on some ticks, so attempts near a seam can vary between tries.

## 6. What a zone does not promise

- **A low roof deflects the jump.** A free apex needs about 2.33 m crouched, or about 2.63 m standing (computed, not measured). Zones are still drawn under roofs.
- **Physics objects slow the stop.** A movable object within about 0.7 m, even one standing still, cuts the ground friction. In the one measured case the window came 5 ticks late and the lift still worked.
- **Some areas have no exactly flat floor at all.** The scan around the Bar found none among 2,872 floor triangles.
- **Hard landings near a seam (measured only up to 21 mm of sink).** A full jump landing sinks the ball about 5 cm, and it is still 4 cm deep after 0.44 s. It loses about 40 % of its depth per second. By the same formula, a seam then reaches 16 to 18 cm, not 10 cm. After a hard landing, wait about 2.5 seconds, or stand about 8 cm further inside the drawn border wherever that border runs along a seam. The 2.5 seconds are computed from the measured rise of the ball; they were not measured after a real jump onto a box. On a small top such as a box, that can leave only a spot of a few centimetres right after the landing.
- **The body can fall asleep.** If you stand still, tap a movement key for an instant and wait, the physics engine may switch your body off before the speed is small enough. The speed then freezes far above the window, and no jump starts the lift. In the experiment a crouch walk of 0.6 s before the release reached the window on every valid run on clean floor.
