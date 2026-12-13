# Mode 7 ground demo on Vircon32

This is a tech demo that simulates a **mode 7 ground** in Vircon32. It uses pseudo-3D techniques to render an island using a tilemap imported from Tiled editor. The first layer of that tilemap defines the **ground materials**, and the second layer places **landmarks**. Those are upright objects such as trees and lighthouses. The sky and island backgrounds scroll horizontally as the camera turns. In the demo you can use the D-pad to move and turn, and also buttons L and R to move sideways.

This demo is written in **C language**. Some parts also use embedded assembly to optimize critical sections. Both the code and this documentation were written with the help of AI. Find the build process and licence info at the end of this file.

## Contents

- 1. Rendering overview
- 2. Map and camera
- 3. Frame pacing
- 4. Horizon and background
- 5. Nearby ground patches
  - 5.1 Find the candidate patches
  - 5.2 Project the center and reject hidden patches
  - 5.3 Recover the ellipse axes and angle
  - 5.4 Draw in fixed map order
- 6. Distant ground scanlines
- 7. Landmarks and shadows
  - 7.1 Ground shadows
- 8. Building from source code
- 9. License

## 1. Rendering overview

Vircon32's GPU can scale and rotate rectangular texture regions. If you align the camera with the texture and don't allow it to rotate, the GPU can draw a pseudo-3D ground plane by scaling horizontal strips according to the distance. But the GPU can do none of this can be done once the camera can turns freely. And while it would be possible to drawing the whole plane pixel by pixel this would require more CPU cycles than available. Those limits put a true Mode 7 ground plane with free camera rotation out of reach for this demo.

Instead, this demo draws the ground using a **tile-based approach**. However, using square tiles would mean that their shape needs to change with the camera angle. So instead, this demo places a **circular patch** at each tile center. In perspective it becomes an ellipse, and its semi-transparent edges overlap neighboring patches to cover the ground between them. The result resembles a simplified **2D Gaussian splatting**. To improve the perspective effect, the renderer also rotates each ellipse to follow the projected slant, especially near the sides of the screen.

The demo deliberately updates at **30 fps**, using two console frames per camera view. It renders each view in this order.

1. **Set the horizon and draw the background.** The horizon is where the level ground plane vanishes. Above it, the sky and islands scroll horizontally at different rates as the camera turns.
2. **Draw the nearby ground.** The renderer projects the visible patches and blends them in fixed map order. Neighboring patches keep the same layering as the camera moves, which stabilizes material boundaries.
3. **Fill the distant ground.** Close to the horizon, patches become too thin and crowded. This band uses scanlines sampled from the material map, with a texture overlay and a short fade into the patch area.
4. **Draw the landmarks.** Each marker anchors a sprite to the center of a tile. The renderer projects that point onto the ground, draws a soft shadow beneath it, and draws the upright sprites back to front.

## 2. Map and camera

In the island map (Maps/IslandMap.tmx), the X axis runs across the columns and the Z axis down the rows. World coordinates are measured in tiles. The map spans 96 × 80 units, and each tile center is at `(column + 0.5, row + 0.5)`. [IslandMap.h](IslandMap.h) declares the map dimensions, and [IslandMap.c](IslandMap.c) imports the two exported layers. At startup the renderer copies the ground material IDs into a 128 × 128 grid padded with water for fast indexing. Both ground passes read this grid.

Keep both layers in CSV format. Fill each ground cell with grass, asphalt, sand, or water. Place a marker on the landmarks layer to attach a sprite to a grass or sand tile. Erase the marker to remove the sprite. The map contains 75 markers and can hold up to 80. The exporter maps an empty ground cell to the same ID as the first material, grass.

The camera is level, two world units above the ground. Its focal length is 320 pixels on both axes, giving a 90° horizontal field of view. Opposite directions cancel, and diagonal movement has the same speed as movement along one axis.

## 3. Frame pacing

Vircon32 runs at 60 Hz. The demo updates the camera and begins projecting the scene in the first console frame, keeping the previous image on screen. Ground collection can yield after 820 patches. The second console frame finishes any remaining projection work and draws the complete view, giving the renderer enough time for the ground and scenery at 30 fps.

The Vircon32 GPU charges for the scaled texture rectangle, including transparent pixels and off-screen portions within its size limits. Scaling adds 15% to the cost, and rotation adds 25%. Three inline assembly blocks accelerate the ellipse calculation, small-patch submission, and horizon sampling.

## 4. Horizon and background

For a level camera, the farthest ground points converge on one horizontal line. The demo places this vanishing line at screen row 134. `DrawPanorama` wraps two horizontal layers from the background texture. Both use the camera heading for their offsets, and the islands scroll twice as fast as the sky to give a sense of depth.

## 5. Nearby ground patches

### 5.1 Find the candidate patches

Each patch is centered on a map tile. `CollectGroundPatches` builds the ground footprint of the camera frustum, a trapezoid between depths 1.85 and 29.9409 world units. Each side is padded by 1.6 world units to include patches that can reach the screen from outside the nominal field of view. The renderer transforms the four corners to world coordinates, intersects the trapezoid with each patch row it crosses, and visits only the cells between the two intersections. After a patch passes the visibility checks, its tile's material ID selects the base texture region.

`offsetX` and `offsetZ` are the tile center's world X and Z offsets from the camera. `yaw` is the camera heading in radians, measured from positive Z towards positive X. The transform gives `side`, the signed distance to the right of the camera, and `depth`, the signed distance along its forward axis. Both are in world units.

Moving one tile along world X adds one world unit to X. In camera space that changes `side` by `sideStep` and `depth` by `depthStep`. The code seeds the walk one tile before the first candidate so the first addition lands on that tile.

```text
side  = offsetX * cos(yaw) - offsetZ * sin(yaw)
depth = offsetX * sin(yaw) + offsetZ * cos(yaw)

sideStep  = cos(yaw)
depthStep = sin(yaw)
```

### 5.2 Project the center and reject hidden patches

The ground projection uses `Focal`, the focal length in pixels, and `CameraHeight`, the elevation above the ground in world units. The screen origin for the projection is at `(320, Horizon)`, where 320 is the horizontal midpoint and `Horizon` is the horizon row. A single ground point projects with the scale `Focal / depth`.

For a disk, the part closer to the camera projects larger, shifting the center of the resulting ellipse. `radius` is the original ground disk radius in world units, set by `SplatRadius` (0.84 units). `invDepthTerm` is the reciprocal of the adjusted depth term. Multiplying it by `Focal * depth` gives `centerScale`, the projection scale for the ellipse center. `centerX` and `centerY` are the resulting screen coordinates before conversion to integers.

```text
radius       = SplatRadius
invDepthTerm = 1 / (depth² - radius²)
centerScale  = Focal * depth * invDepthTerm
centerX      = 320 + centerScale * side
centerY      = Horizon + centerScale * CameraHeight
```

For the footprint, `focalRadius` combines the focal length, the ground radius, and `PatchDrawScale`, the 1.10 factor that grows both drawing radii by 10%. The renderer applies that factor once per camera view. The center calculation still uses the original radius.

`halfHeight` is the projected half-height in pixels. `slantX` is the signed horizontal slant of an off-center disk, also in pixels. `baseHalfWidthSq` is the squared half-width before accounting for that slant. Adding `slantX²` gives `halfWidthSq`, the square of the ellipse's screen-aligned half-width.

```text
focalRadius     = Focal * radius * PatchDrawScale
slantX          = focalRadius * side * invDepthTerm
halfHeight      = focalRadius * CameraHeight * invDepthTerm
baseHalfWidthSq = focalRadius² * invDepthTerm
halfWidthSq     = baseHalfWidthSq + slantX²
```

First test the vertical span against the bottom of the screen and the start of the patch band at row 156, leaving a pixel of overlap at the band. If the rounded X center lies outside the screen, compare its squared distance to the edge with `halfWidthSq`. This tests the horizontal span without a square root. Only surviving patches get a buffer slot and go through the full scale and angle calculation.

### 5.3 Recover the ellipse axes and angle

The renderer uses the projected extents and sideways slant from section 5.2 to find the ellipse's long radius, short radius, and tilt. It divides the long radius by 32 and the short radius by 16, the corresponding radii of the source texture. Vircon32 draws the patch with those two scales and rotates it by the calculated angle. The resulting outline follows the projected disk, while the texture inside uses the GPU's scale and rotation approximation.

**Exact formulas**

`halfWidthSq` and `halfHeightSq` are the squares of the ellipse's screen-aligned half-width and half-height. `extentDiff` is the difference between those squares, and `tiltTerm` combines the sideways slant with the half-height.

`majorRadius` and `minorRadius` are the long and short radii in screen pixels. `scaleX` and `scaleY` are the GPU scales along the texture axes before rotation, in screen pixels per texel. `angle` is the tilt of the long axis from screen X, in radians. The two-argument arctangent `atan2` preserves the direction of the tilt.

```text
halfHeightSq = halfHeight²
extentDiff   = halfWidthSq - halfHeightSq
tiltTerm     = 2 * slantX * halfHeight
majorRadius  = sqrt((halfWidthSq + halfHeightSq + sqrt(extentDiff² + tiltTerm²)) / 2)
minorRadius  = sqrt(baseHalfWidthSq) * halfHeight / majorRadius
scaleX       = majorRadius / 32
scaleY       = minorRadius / 16
angle        = atan2(tiltTerm, extentDiff) / 2
```

The code computes the short radius from the long one to avoid subtracting two nearly equal values when the ellipse is very thin.

For thin patches near the horizon, `CollectGroundPatches` shifts the texture hotspot to compensate for rounding the center to an integer row. `drawY` is the drawing row and `centerY` is the unrounded center in screen pixels. The renderer divides their difference (`drawY - centerY`) by `scaleY`, then rounds the offset and limits it to −8 through +8 texels.

### 5.4 Draw in fixed map order

`DrawGroundPatches` submits visible patches in collection order, by increasing map Z and then X. Standard alpha blending composites each patch over the accumulated color, so swapping two overlapping patches can change the result. Using map order keeps that layering stable as camera movement changes the patches' screen positions and depths.

Patches whose draw scales (`scaleX` and `scaleY`) multiply to less than 12 go straight to the GPU in a batch. Larger patches go through `VisiblePatchRegion`. It checks the screen bounds, then clips the texture rectangle against any intersected viewport edges in texture space. The GPU receives a smaller bounding rectangle with the original hotspot, scales, and angle. Enlarging both scales by 10% increases their product by 21%, so more patches can take this clipping path. Larger footprints can also make additional patches visible. Both effects add CPU work even though the multiplier itself is applied only once per view.

## 6. Distant ground scanlines

Near the horizon, patch width falls roughly with inverse depth and patch height with inverse depth squared. The distant band uses a sea gradient at the horizon and scanlines below it. Starting at row 139, `DrawHorizonRows` takes `screenY` as the center of the row in screen pixels (`screenRow + 0.5`). It uses `Horizon` (row 134), `Focal` (320 pixels), and `CameraHeight` (two world units) to recover `depth`, the forward distance from the camera to the ground sampled by that row.

```text
depth = Focal * CameraHeight / (screenY - Horizon)
```

`DrawHorizonRows` computes the row's starting point and step in tile units. `DrawHorizonBand` samples the material grid and stretches a palette-tinted gray texel across each run of matching materials. The scanline pass fades over six rows starting at row 156, where the patches take over.

Since the ground near the horizon is drawn with solid colores, the lack of texture in that band is very noticeable. To mask that difference we draw a fake texture effect on top of it. `DrawHorizonGrain` textures the scanline band with a full-width additive mask and a subtractive mask. The baked texture effect represents a patch grid with the same radial alpha profile as the ground textures. It includes a soft edge fade and a slight darkening near the patch transition. Both masks scroll horizontally with heading and sideways travel. Forward and backward travel leave the mask offset fixed.

## 7. Landmarks and shadows

At startup the importer skips empty cells in `Landmarks.vmap` and builds a compact list of ground anchors and sprite regions. A table of row offsets lets `CollectLandmarks` skip rows outside the view before projecting sprites. The import yields every 16 map rows to stay within the console's CPU budget. Invalid exported IDs, anchors off grass or sand, and counts above 80 produce an on-screen import error.

`Landmarks.c` handles sprite projection, distance fading, draw order, and shadows. A marker selects the sprite, whose hotspot sits at its foot. `LandmarkBaseHeights` sets the size by sprite type. The renderer applies a shared 1.4 size multiplier and caches the resulting height and lateral extent for each type.

The renderer projects the anchor and scales the upright sprite with inverse depth. Landmarks stay opaque within 32 world units and fade to transparent by 60. A binary search and a block copy keep the visible sprites in stable back-to-front order.

### 7.1 Ground shadows

`DrawLandmarkShadows` centers a shared feathered ellipse on each visible sprite's foot. `shadowRadius` is the radius for that sprite type from `LandmarkShadowRadii`, in sprite texels. `spriteScale` is the sprite's projected size in screen pixels per texel. `CameraHeight` is the camera's elevation above the ground, and `depth` is the anchor's distance along the camera's forward axis, both in world units. `spriteOpacity` is the landmark's opacity after its distance fade, on a scale from 0 to 255.

`halfWidth` and `halfHeight` are the projected shadow radii in screen pixels. `drawHalfHeight` is the vertical radius used to draw the shadow after applying the one-pixel minimum, and `opacity` is the adjusted alpha on the same scale as `spriteOpacity`.

```text
halfWidth      = spriteScale * shadowRadius
halfHeight     = halfWidth * CameraHeight / depth
drawHalfHeight = max(1, halfHeight)
opacity        = spriteOpacity * halfHeight / drawHalfHeight
```

The sprite scale already contains the inverse depth factor. The extra division in `halfHeight` makes the shadow flatten with distance. A thin shadow spans at least two screen rows, giving the rasterizer room to sample inside the feathered ellipse. Reducing opacity preserves the gradual distance fade as the shadow gets thinner.

## 8. Building from source code

This code is written for the the standard Vircon32 C compiler. You will need to have the Vircon32 standard dev tools installed your system. On Windows you may need to add that install folder to your PATH.

Then, open a console and run the corresponding build script:

**Windows:**
```bat
Make.bat
```
**Linux or macOS:**
```bat
./Make.sh
```

## 9. License

The source code is licensed under the BSD 3-Clause License (`BSD-3-Clause`). [License text](https://spdx.org/licenses/BSD-3-Clause.html).

The demo graphics and Tiled maps in `Textures/` and `Maps/` were generated by AI, so they are offered to the public domain under CC0 1.0 Universal. [CC0 dedication](https://creativecommons.org/publicdomain/zero/1.0/).
