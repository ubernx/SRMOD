# World effects in the demo editor

Open a take with `srm_demos_editor`. Press **F7** or click **Effects** in the top bar. The panel replaces the inspector until you close it. Start with **GI → Ray traced GI** or **Reflect → World reflections**. Each effect has its own switch and starts off.

- Drag a number field or enter a value. Use the arrows to cycle choices. Scroll inside a group to reach the remaining controls.
- Use **Preview bypass** to compare the same frame with the original. **Reset group** restores only the displayed group. Ctrl+Z and Ctrl+Y undo and redo changes.
- Save with **Ctrl+S**. Settings apply to the whole project. Open **Render** with **F5** for the film. Preview bypass and inspection views stay out of exports.

## Choose which effect goes on top

Open **F7 → Order**. The first row runs first. The last enabled row gets the finished image from everything above it. Use **Earlier** or **Later** to move an effect. For example, put Curves before HDR to change which highlights trigger bloom, or put Curves last to grade the bloom along with the picture. The list includes disabled effects so you can arrange the stack before switching them on.

**Reset order** restores GI → Reflections → AO → HDR → Curves without changing any sliders or switches. Ctrl+Z and Ctrl+Y also work here. The project saves a custom stack as a single `effect_order` line. Older projects use the default stack. Rays and Surface configure the lighting and have no separate image to move.

## Tuning a shot

| Group | What to try |
| --- | --- |
| Rays | Leave **Ray backend** on Auto. Start with a 450p **Ray grid**. Try 1080p for close-ups or 1440p and 2160p (4K) for fine detail. **Ray distance** limits secondary rays. Use **Inspect rays** to check bounce and occlusion separately, or inspect reflections, material, wetness or depth. |
| GI | Start with **Bounce radius** at 6 m. Increase **Distant bounce** to pick up more light from distant walls. Adjust **Bounce light** and **Occlusion** independently. Turn up **Texture detail** to retain the surface's colour and fine shading under strong bounce light. At 1 the bounce light keeps the true contrast and colour of the paint. The default 0.75 lifts dark wood, asphalt and rust a little. Diffuse and specular quality each select 0, 1, 2, 4 or 8 samples. Surface bias moves rays away from the face in centimetres. |
| Reflect | Leave **FOV** at 0 to follow the shot. Tune intensity, Fresnel, fade and relief. Increase **Texture detail** to keep fine variations on weathered surfaces. **Rays per sample**, jitter and spread growth distribute rays around a central mirror ray. Spread growth needs at least 3 rays per sample. Depth tolerance and filter radius control how samples blend along silhouettes. World reflections with nonzero intensity take priority over GI specular. |
| Surface | Earth, foliage, masonry, asphalt, wood, metal, glass and water each have intensity, Fresnel, roughness and wet gain. Dry earth, masonry, asphalt, wood and metal reflect only up close and at a flat angle. If a slider seems to do nothing, move closer, lower the roughness or try the shot in rain. Glass and water have no such limit. Foliage has zero intensity and wet gain by default. In rain, exposed upward-facing surfaces can become smoother and brighter. A roof blocks the wet response. Use **Material** and **Wetness** in Rays to check classification and exposure. |
| AO | Screen-space contact shading with 4–48 samples and full, half or quarter resolution. Use **Show raw AO** to check the radius in metres. Reduce the amount when GI already provides enough contact shadow. |
| HDR | Start with matching inverse and output curves. Choose Reinhard, Lottes, Unreal 3, ACES fitted, Filmic or Baking Lab ACES independently. Input EV affects highlights and bloom. Output EV tunes the final image. Inspect bloom while adjusting size, brightness, saturation and the blend of the two blur widths. Adaptation follows demo time. At the default **Adapt maximum** of 1 it only darkens. Raise it to let dark scenes brighten. **Focus X/Y** work once **Focus precision** is above 0. |
| Curves | Pick luma for contrast with little colour change, chroma for colour separation or both for a per-channel curve. Try the 11 shapes with positive or negative contrast. The game's gamma control stays independent. |

For smooth GI, start at the default **450p**, **Medium** diffuse quality and **High** filter. High combines nearby lighting samples and then checks a wider area of the same surface. It gives contact shadows a narrower footprint. This leaves the game texture and reflection image alone. **Smoothness** controls the final blend at display resolution. It matters with the **Low** filter or a coarse grid and is barely visible with **High**. Use **Ray blending** there. The **Bounce** and **Occlusion** inspection views deliberately show the noisy samples before denoising. Switch **Inspect rays** back to Off to judge the result.

The default **Bounce light** of 3 is brighter than real bounce light close to a surface. For a more physical picture set it to about 1.3 and **Distant bounce** to 1. Lower it further if a dark room looks evenly lit.

For stronger smoothing in shadows, open **F7 → GI → Ray blending**, directly above **Filter quality**. Type a whole number from **0 to 32** or drag the field. Try **12** first. Compare the same paused shot at **3** and **12**, watching the edge of a light pool as well as the darker wall next to it.

| Ray blending | Effect | Extra passes |
|---|---|---:|
| 0 (default) | Off | 0 |
| 1–3 | Light smoothing between neighbouring samples | 1 |
| 4–12 | Wider smoothing. 12 is enough for most shots with the High filter | 2 |
| 13–32 | One more, wider pass. Useful with the Low filter, or in a dark room lit through a doorway. In other shots the change is hardly visible | 3 |

For grain, raise **Diffuse quality** to High before going above 12.

Each pass blends diffuse light between nearby points of the same surface, even where the material changes. Glass, water and moving objects stay separate. It leaves contact occlusion and reflection samples intact and casts no extra rays. **High** filter quality allows wider spacing and protects sharp changes in brightness. With **Low** filter quality, the first pass uses adjacent samples because individual ray hits are sparse. If a small light pool gets too soft, reduce Ray blending. The same value applies to preview and export. Raw inspection, disabled diffuse GI and zero **Bounce light** skip blending.

The project saves a nonzero value as `effect giBlend N`.

**Moving preview** controls the cost of playback and camera movement. Fast caps the grid at 270p. With High filtering, Fast uses one diffuse ray per sample while moving. Raw inspection and Low filtering keep the selected sample count. Balanced caps the grid at 450p and keeps the selected sample count. Full keeps both settings. A lower selected grid stays lower. Pausing with a stationary camera and exporting use the selected grid, filter and sample count in all three modes. The status shows the traced grid height, adapter and CPU time spent in the effects pass, including any wait for rays. Hover for the full text.

**1440p and 2160p (4K)** can trace above the size of the picture. At 1920×1080, the 4K setting traces four positions per output pixel. The GPU combines samples from matching surfaces before transferring the lighting back to the game. A 3840×2160 film receives the full 4K grid. This setting changes the lighting resolution only. Set the film size separately in F5. A 4K grid costs four times as many primary rays as 1080p at 16:9. Use Fast or Balanced for editing and check fine detail while paused.

For a detailed 1080p export use full dynamic lighting (`renderer_r2`), Extreme, full texture detail, 16× anisotropic filtering and sun shadows. In Effects try 1080p rays, High diffuse quality, three reflection samples and full-rate AO with 24 samples. This is expensive. The first use builds the level scene and a paused frame can reuse it.

## Reflections on wet floors

**Reflect works on its own.** Leave GI off to reflect the game's normal lighting. With GI enabled, put GI before Reflections in **F7 → Order** to include its bounce light in the reflected scene. Reversing the order lets GI light the floor after the reflection is applied. Turning GI off also disables its saved ambient, sky, bias and input colour settings for Reflect.

On a smooth floor, each ray locates the reflected object. If its depth matches what the camera sees, Reflect takes the colour from the full-resolution image at that point. The floor's texture and viewing angle affect how much of that image shows through. Hidden and off-screen surfaces still use the traced lighting estimate. Colour and detail can change near the edge of the frame, on thin objects and around lights drawn later by the game.

On wet ground, look for gaps between trees and the sky above buildings. Reflect uses the current weather textures even behind the camera. It follows the sky rotation, weather blend and R2 exposure. Where a reflection sample straddles a branch, the open part can still pick up the sky colour. Moving cloud layers, flares and rain streaks drawn separately by the game can differ from the reflection.

**Ray distance** limits how far the tracer shades objects. A more distant hillside still blocks the sky. When the game supplies the weather textures, the reflection shows the fog in front of that hillside. Raise the distance to see surface detail farther away. A nearby roof still blocks the sky at a short ray distance.

Start with the default filter and a 450p or 720p grid. Raise the grid if outlines break up. When enlarging a grid, a **Filter radius** of 0 to 0.5 reconstructs each reflection from the four surrounding samples. Each reflected surface checks its own depth at a silhouette. Wider filters soften rough reflections.

For a lamp that breaks into bright specks on the floor, try **F7 → Reflect → Ray blending**, directly above **Filter radius**. Type a whole number from **0 to 32** or drag the field. Start at **3** for a small glint or **12** for scattered light. Higher values spread the highlight farther and can soften reflected lettering and thin lines. Keep **0** for a deliberate mirror, because blending also softens clear mirrors. Above 12 the extra softening is small. This setting is independent of **GI → Ray blending**.

At **0** (the default), the original reflection pass runs unchanged. At **1–3**, the renderer resolves the reflection colour on the ray grid and blends neighbouring samples. **4–12** and **13–32** each add one wider pass. The filter checks surface orientation, plane depth and material, and keeps reflection coverage and the underlying surface texture separate. No extra rays are traced. Preview and export use the same setting. **Inspect rays** still shows the raw result.

Projects save a nonzero value as `effect reflBlend N`.

Use **Rays → Inspect rays → Wetness** in a rainy take. A roof keeps the ground dry. Some indoor floors still look wet because the material itself is reflective. Where the level blends dirt and asphalt, reflections follow the blend mask. **Material** shows the dominant surface. Adjust the **Asphalt** and **Earth** settings in **Surface** to tune each side of the transition.

## Lamps and windows

On R2, place **Reflect** before AO, HDR and Curves to use the game's opaque highlight buffer. A lamp can clip to white in the normal image. The extra range lets the floor reflect its original colour. R2 can also recover detail from a moving object when its recorded bounds and visible depth agree.

A recorded lamp with an active light and an identifiable glowing part can stay bright in a reflection after it leaves the picture. In crowded scenes this covers lamps up to about 50 m away. The tracer uses the part's pose and dimensions and the colour of the matching light. An arbitrary point light has no visible shape of its own. For small, bright reflections in motion, keep **Rays per sample** at 2 or higher and leave some **Ray jitter**. On glossy surfaces the tracer then takes extra samples close to a reflected bulb. Fine details such as wire cages still depend on the grid.

R2 identifies glowing parts from the emissive shader pass. R1 lacks that tag. It recognises the stock alarm and white lamp glass models when each has one visible part and a matching powered light. The reflection uses R1's normal display range, so it can look dimmer than the R2 highlight.

To check a pane, look across it at an angle and adjust **Surface → Glass intensity**. On R2, thin blended window panes can reflect the room while letting light pass through. The level's opaque window meshes still block light.

## Reflections on metal

Start with **Reflect → World reflections** and the default **Surface** settings. Stand beside a metal panel and look along it. Turning to face it directly should hide the reflection. The effect also fades as you move away. On every dry solid surface at its default roughness, the fade starts 0.5 m from the plane and finishes at 2.4 m. A floor is always further from the camera, so it keeps the share it has at standing height up to 3 m and loses it by 6 m. Looking along a long wall can still show a reflection at the far end. **Fade distance** sets the overall depth limit for the shot.

Use **Rays → Inspect rays → Material** to check how the level was classified. **Reflections** shows the raw world estimate weighted by its strength, before Reflect samples the weather textures and visible colours from the game. Black means no contribution or a dark reflected surface. Turn inspection off to judge the result.

- **For a deliberate mirror**, set **Surface → Metal roughness** to 0 and raise **Metal intensity** and **Reflect → Intensity** to 1. This applies to every metal surface in the project. Set **Filter radius** to 0 at a matching grid and output size for maximum sharpness. Smaller ray grids still need reconstruction. A zero-width reflection lobe traces a single ray regardless of the sample slider.
- **For worn metal**, keep the default roughness or increase it to weaken and spread the reflection. **Relief height** controls surface distortion. On solid surfaces **Relief scale** multiplies the local texture slope. On water it controls wave spacing. Only water gets procedural waves. Wetness can restore a reflection on an exposed rough surface.
- **For curved metal**, the tracer follows the level's vertex normals. Hard edges and flat panels keep their geometric planes. Missing normals, coarse geometry and low-resolution source textures can still limit fine detail.

## What gets rendered

The pass runs on world frames in preview and each film sub-frame, before the recorded 2D HUD, timer and editor panels. With Magic HDR off, export can skip the effects on hidden intermediate warm-up frames. The game still warms up its own lighting and exposure. The exporter's gamma and marking stages remain separate.

Projects without saved effect settings open with all effects off. Only non-default settings are written as `effect name value` lines in the `.srproj`. The original `.srdm` and the game graphics profile are unchanged. Keep a copy of the project if you also edit it with older builds.

GI samples up to two diffuse bounces. Consider a doorway where the sun lights the pavement. The pavement lights the inside wall, which can then tint the floor around the corner. Each segment needs a real surface hit. A ray that escapes to the sky adds no diffuse bounce. **Occlusion** measures contact on the first segment only. **Bounce light** controls the combined light that returns to the receiver. In open daylight most rays reach the sky, so GI mainly adds contact shadow there and costs more than it shows. It is meant for interiors, doorways and night scenes. In daylight use AO, or lower the ray grid.

When a ray hits a visible opaque surface, R2 can reuse the colour the game rendered there before any demo effects. The depth and surface normal must match the hit. With **sRGB input** enabled, R2 also checks how much direct light reaches the surface before exposure, taking the stronger signal in each colour channel once. Moving GI after Curves or HDR changes how it blends with the picture, while the source stays the same.

If a wall looks grainy, judge it with **Rays → Inspect rays** at **Off**. The **Bounce** and **Occlusion** views always show raw samples, so filters, **Ray blending** and **Smoothness** change nothing there. Set **GI → Filter quality** to **High**, then try **Ray blending** at 12. If grain remains, raise **Ray grid** to 1080p first, then **Diffuse quality** to High or Ultra. If it stays with **Bounce light** at 0, it comes from the texture or from contact shadow.

Every sub-frame of a film has its own ray pattern. A film with 16 or more sub-frames averages the grain by itself and looks cleaner than the paused preview. Two exports of the same range can still differ in a few hundred scattered pixels per frame. The game renderer causes this, with or without effects.

If the light is smooth but the wall itself looks too sharp, lower **GI → Texture detail**. With R2 and **sRGB input** enabled, this slider also restores fine shading from the original picture where bounce light would flatten it. **Reflect → Texture detail** controls the texture beneath partial reflections on solid objects. Full mirrors and glass skip that extra detail.

Recorded characters and props can block light. For a character with a compatible skeleton, the tracer follows the recorded pose with 18 rounded shapes. Light can pass between the legs and under the arms. Crates, doors, barrels and similar props use the boxes and cylinders of their physics shape, up to six per object. Anything else uses a single ellipsoid. These shapes approximate shadows and reflected silhouettes, so details such as fingers, equipment and clothing can differ from the picture.

On R2, GI uses the underlying surface to decide where diffuse light lands. For visible recorded props and characters it estimates the surface tilt from nearby depth samples. On level geometry it uses the traced face. The original full-resolution shading still shows wood grain, fabric and other fine detail. This keeps a deep groove in a normal map from cutting a dark hole in the bounce light when you view a surface at a steep angle.

With **Specular quality** off, the diffuse pass can also recover light at a thin silhouette from a nearby ray at the right depth. If no ray sees the foreground surface, the pixel keeps the original game shading. Raising **Ray blending** smooths the light on a surface, but cannot fill in missing geometry.

For hidden surfaces, GI estimates lighting from the world, including the sun and lamps behind the camera. R2 excludes disabled legacy lamps before choosing the nearest 64 lights. A lamp can shine out of its own recorded fixture while other objects still cast shadows. **Ambient level** and **Sky light** affect the diffuse world estimate only where a ray can reach the sky. Samples check both overhead and oblique openings. Reducing **Ray distance** keeps a high roof in the visibility test. R1 uses the world estimate for bounce and the game's baked lighting on the receiving surface. World reflections keep their own ambient estimate and can show the sky.

To check a dark room, choose **Rays → Inspect rays → Bounce**. **Lighting** also shows visibility and can look grey with no bounce. For a comparison in the final picture, turn inspection off and set **Bounce light** to zero to leave just GI occlusion. Inspection skips work that does not affect the selected view. Turn it off when timing the full effect.

### Why a low grid can still look smooth

The ray grid controls where lighting is sampled. The final image still uses the game's full-resolution surface detail. Neighbouring samples trace different directions. High filtering combines their lighting in two passes and rejects samples across changes in depth and orientation. It uses only the current frame so you can jump straight to a shot without building up a history of earlier frames.

With the **High** filter and **Medium** diffuse quality, each 2×2 block checks two directions per pixel for contact shadows. Five of those eight paths can reach distant surfaces and one can bounce again. The shorter paths save tracing time without reducing contact detail. The pattern stays fixed while paused. **High** and **Ultra** diffuse quality trace all four or eight first paths per pixel and continue one or two of them. The **Low** filter keeps the full first-path count at every quality.

When enlarging a High-filtered diffuse grid, each output pixel looks up the four surrounding rays. **Smoothness** controls the transition across the grid. The separate GI specular lobe, Low filter and native grid keep a wider reconstruction filter.

For comparison, [iMMERSE Pro RTGI](https://guides.martysmods.com/shaders/immersepro/rtgidiffuse/) works from camera-visible surfaces. Its [Launchpad](https://guides.martysmods.com/shaders/immerse/launchpad/) pass estimates motion so it can also reuse lighting from earlier frames. A smooth result alone tells you very little about how many rays ran in a single frame.

### Renderer and hardware

When you update the mod, replace `XR_3DA.exe`, `xrRender_R1.dll`, `xrRender_R2.dll`, `xrGame.dll` and `srm_rays.exe` together. They only work as a set from the same build.

**Auto** tries DXR 1.1 and Shader Model 6.5 in the game first. Some drivers expose DXR only to 64-bit programs. For those the game starts and stops a 64-bit helper itself. Keep `srm_rays.exe` beside `XR_3DA.exe` and look for `(x64 helper)` in the game's `SRM rays` log line. If neither DXR path works, Auto uses Compute and the F7 status says why the helper failed. Choosing **Compute** directly keeps the triangle traversal on the GPU in the game process.

If the graphics device is lost, the tracer rebuilds its scene and repeats the frame. After a second loss Auto continues with Compute. The film is complete, but the rest of it can take about ten times as long. The log and the F7 status name the reason. If F7 still shows a ray error, switch off GI and Reflect, on R1 also AO, then switch them on again.

The displayed world and post-processing stay on Direct3D 9. By default R2 applies rays to opaque surfaces before particles, using the full-resolution diffuse colour, gloss, direct light, depth and normals. Glass and water reuse the same ray map later. If you move a ray effect after AO, HDR or Curves, it runs over the resulting picture, including particles. R2 saves the original surface colour and gloss for that pass. GI and world reflections use separate full-screen passes and share the same trace. R1 uses the displayed image and a ray-derived guide, so it also needs D3D12 for AO. HDR and Curves work independently. An unavailable requested effect reports an error in the panel and fails the affected export.

R2 diffuse bounce reads back up to 480×270 opaque samples per sub-frame. This can add a GPU wait, even in paused preview. Fine emitters can fall between samples. Near the edge of the picture, the tracer blends back to the world estimate. If the readback fails, the preview uses the world estimate and the F7 status shows `world lighting only`. An export stops with an error instead.

The 180p through 1080p choices keep their original limits of 1920×1080 and the current frame dimensions. The higher choices trace up to 3840 pixels across. Larger films use edge-aware reconstruction. The scene uses up to 3.2 million static triangles, 64 lights and the 96 moving objects that look largest from the camera. That fits every stock level. On a larger modded level leaves are dropped first and the F7 status shows `geometry limit`. The scene uses lower detail for trees and estimates material from shader and texture names. If visual geometry is unavailable, the collision mesh supplies a coarser scene and the status shows `collision mesh`.

World rays sample filtered 64×64 colour tiles. A single terrain texture can cover a whole level. The tracer can use 64 spare tiles per terrain blend for a shared 512×512 image. R2 folds the average colours of the detail layers into this image when loading the level. This keeps light bouncing off a sunlit path distinct from light bouncing off the surrounding grass. The atlas still holds at most 1,024 tiles (16 MiB). Ordinary colours, cutouts and road masks have priority. Terrain keeps its smaller image if space runs out. Missing or unsupported textures use a colour for the material.

For leaves, wire fences and other alpha-tested materials, a separate 256×256 coverage mask lets rays through the gaps. Use **Rays → Inspect rays → Material** to check the silhouette. Masks share the 1,024-tile budget with colour tiles. A masked face without usable texture coordinates or mask data is omitted from the ray scene. Small twigs, wind animation and fine grilles can still differ from the displayed geometry. Moving characters and particles lack detailed mirror images. Rain follows the current weather without a persistent puddle simulation. Magic HDR reconstructs highlight range from the game image and outputs the usual SDR film.
