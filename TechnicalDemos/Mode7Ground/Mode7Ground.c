// Mode 7 ground tech demo for Vircon32
//
// The ground is a flat tilemap. Project its nearby cells as overlapping
// textured ellipses in map order, then sample distant ground one screen row at a time.
// The sky scrolls in layers. Upright sprites and soft shadows share ground anchors.
// Each camera view uses one position and heading and takes two console frames to draw.

#include "video.h"
#include "input.h"
#include "time.h"
#include "math.h"
#include "misc.h"
#include "Mode7Ground.h"

// The Vircon32 compiler builds the complete program from this source file.
#include "IslandMap.c"
#include "Landmarks.c"

// -----------------------------------------------------------------------------
// Render settings
// -----------------------------------------------------------------------------

#define texture_size 1024      // Width of each row of the background atlas, in texels.
#define IslandPanoramaWidth (2 * texture_size) // Two atlas rows form one island panorama.
#define IslandAtlasRowStride 74                // Distance between the two island strips in texels.

// Allow overlapping ellipses to reach into the rows covered by scanlines.
#define GroundFirstPatchRow 156      // First row with full patch coverage.
#define GroundLastPatchDepth 29.9409 // Depth limit with room for overlapping ellipses.
#define GroundBlendRows 6           // Rows over which scanlines fade out over patches.
#define HorizonSampleWidth 2        // Horizontal sample step before distance adjustments.
#define HorizonFirstScanline (Horizon + 5) // First row sampled from the map after the sea gradient begins.
#define HorizonScanlineCount (GroundFirstPatchRow + GroundBlendRows - HorizonFirstScanline) // Height of the sampled band.
#define HorizonGrainPeriodX screen_width // Width and horizontal repeat of the grain masks.
#define HorizonGrainSideScale 8.0 // Mask texels per world unit of sideways travel.

// Patch sizes and texture regions.
#define NearDepth 1.85              // Closest patch center admitted before projection.
#define SplatRadius 0.84            // Ground disk radius in tile units.
#define PatchDrawScale 1.10         // Fixed multiplier for the two projected radii.
#define DrawCropScaleArea 12.0      // Crop large patches above this product of X and Y scales.
#define CropPatchScaleArea 2.8      // Apply fractional Y placement below this scale product.
#define PhaseRegionStride 8         // Region slots reserved for each vertical hotspot shift.
#define MaxPhaseShift 8             // Maximum vertical hotspot shift in texels.
#define SplatAtlasStride 72         // Horizontal spacing between material patches in the atlas.
#define FirstSplatHotspotU 36       // Horizontal hotspot of the first material patch.
#define SplatHotspotV 18            // Shared vertical hotspot of the base material patches.
#define SplatHalfWidth 31           // Nontransparent horizontal extent in TerrainPatches.png.
#define SplatHalfHeight 15          // Nontransparent vertical extent in TerrainPatches.png.

// Patch buffer and work split.
#define MaxPatches 1250             // Capacity of the visible-patch buffer.
#define PatchesInFirstCycle 820     // Yield after this many patches to balance CPU work.

// -----------------------------------------------------------------------------
// Types
// -----------------------------------------------------------------------------

// Additional regions in the terrain atlas, after the base material regions.
enum TerrainPatchRegions
{
    RegionCroppedPatch = 32, // Scratch region for large patches clipped to the screen.
    RegionFirstPhase = 64    // First group of regions with shifted hotspots.
};

// Panorama and distant ground regions in the background atlas.
enum BackgroundRegions
{
    RegionPanorama = 10,     // Scratch region for a wrapped panorama segment.
    RegionGroundTexel = 19,  // Gray texel tinted by the scanline palette.
    RegionSeaGradient,      // Short vertical gradient at the horizon.
    RegionHorizonGrain      // Scratch region for a wrapped grain mask.
};

// A projected ellipse ready for the GPU. Assembly walks this six-word layout.
struct Patch
{
    int X, Y;               // Screen coordinates of the projected ellipse center.
    int Region;             // Atlas region for this tile's material and vertical phase.
    float ScaleX, ScaleY;   // Draw scales along the texture axes before rotation.
    float Angle;            // Orientation of the major axis in radians.
};

// A point on the world ground plane, used for corners of the visible tile area.
struct Point
{
    float X, Z;
};

// A clipping vertex relative to the patch hotspot, in texture pixels.
struct Texel
{
    float U, V;
};

// Inclusive interval of horizontal sample indices after clipping to the map.
struct SampleRange
{
    float First, Last;
};

// -----------------------------------------------------------------------------
// Global state
// -----------------------------------------------------------------------------

// The clipper alternates these buffers after each viewport edge.
Texel[8] ClipA, ClipB;

Patch[MaxPatches] Patches;     // Projected patches in tile traversal order.
Point[4] Frustum;              // Corners of the widened ground trapezoid.
float[4] EdgeSlope;            // Change in world X per unit Z along each edge.

// Counters also serve as diagnostics for emulator runs.
int PatchCount;          // Number of patches collected for the next image.
int PeakPatches;         // Highest patch count recorded across completed collections.
int CompletedFrames;     // Number of complete images submitted to the GPU.
int PatchOverflow;       // Number of collections cut short by the buffer limit.
int PreparedViews;       // Number of camera views that reached their first frame boundary.

// Camera state, shared by terrain, scenery, and parallax projection.
float CameraX = 18.25, CameraZ = 13.25;     // Starting point on the island road.
float Yaw;                                  // Heading from positive world Z toward positive X.
float YawSine, YawCosine;                   // Cached sine and cosine of the camera heading.

float HorizonGrainOffset; // Accumulated sideways texture offset, wrapped to one horizontal repeat.

// Multiply colors for the gray atlas texel, in packed 0x00BBGGRR order.
int[ TerrainMaterialCount ] FlatGroundColors =
{
    0x41704e, 0x544e4c, 0x75b4d7, 0x8a8738
};

// Four fogged variants of the material palette, one per scanline nearest the horizon.
int[ 16 ] IslandFogColors =
{
    0x4d7855, 0x5d5a53, 0x7ab3cd, 0x8d8c42,
    0x477451, 0x58534f, 0x77b4d3, 0x8c893c,
    0x43714f, 0x554f4d, 0x75b4d6, 0x8b8839,
    0x41704e, 0x544e4c, 0x75b4d7, 0x8a8738
};

// -----------------------------------------------------------------------------
// Projection, clipping, and drawing helpers
// -----------------------------------------------------------------------------

// Transform a camera-space corner into world coordinates for the ground visibility bounds.
void SetFrustumCorner( int index, float side, float depth )
{
    Frustum[index].X = CameraX + side * YawCosine + depth * YawSine;
    Frustum[index].Z = CameraZ - side * YawSine   + depth * YawCosine;
}

// Clip a texture-space polygon against one viewport edge to find the portion worth drawing.
int ClipToScreenEdge(Texel* vertices, Texel* clipped, int vertexCount, float edgeU, float edgeV, float edgeOffset)
{
    if (vertexCount == 0) return 0;
    
    // Start at the closing edge so every pair of neighboring vertices is tested.
    int clippedCount = 0;
    Texel* previous = &vertices[vertexCount - 1];
    float previousDistance = edgeU * previous->U + edgeV * previous->V + edgeOffset;
    
    for( int i = 0; i < vertexCount; i++ )
    {
        Texel* current = &vertices[i];
        float edgeDistance = edgeU * current->U + edgeV * current->V + edgeOffset;
        
        // A sign change crosses the clipping line. Add the interpolated vertex.
        if( edgeDistance * previousDistance < 0.0 )
        {
            float fraction = previousDistance / (previousDistance - edgeDistance);
            clipped[clippedCount].U = previous->U + fraction * (current->U - previous->U);
            clipped[clippedCount].V = previous->V + fraction * (current->V - previous->V);
            clippedCount++;
        }
        
        // Keep the original vertex if it lies on the visible side of the line.
        if( edgeDistance >= 0.0 )
          clipped[clippedCount++] = *current;
        
        previous = current;
        previousDistance = edgeDistance;
    }
    
    return clippedCount;
}

// ---------------------------------------------------------

// Find or define the smallest usable atlas region for a large patch at a viewport edge.
int VisiblePatchRegion( Patch* patch )
{
    // A conservative extent test avoids clipping patches fully inside the viewport.
    int upperEdge = 0;
    float extent = (SplatHalfWidth + 1.0) * patch->ScaleX + (SplatHalfHeight + 1.0) * patch->ScaleY;
    
    if( patch->X >= extent && patch->Y - extent >= upperEdge
    &&  patch->X + extent <= screen_width && patch->Y + extent <= screen_height )
      return patch->Region;
    
    // Measure the change in screen X and Y per texel along texture U and V.
    float cosine = cos(patch->Angle), sine = sin(patch->Angle);
    float xPerU = patch->ScaleX * cosine, xPerV = -patch->ScaleY * sine;
    float yPerU = patch->ScaleX * sine, yPerV = patch->ScaleY * cosine;
    
    // Test the tighter rotated bounds to find which screen edges can clip the patch.
    float extentX = (SplatHalfWidth + 1.0) * fabs(xPerU) + (SplatHalfHeight + 1.0) * fabs(xPerV);
    float extentY = (SplatHalfWidth + 1.0) * fabs(yPerU) + (SplatHalfHeight + 1.0) * fabs(yPerV);
    bool clipLeft = patch->X < extentX;
    bool clipRight = patch->X + extentX > screen_width;
    bool clipTop = patch->Y - extentY < upperEdge;
    bool clipBottom = patch->Y + extentY > screen_height;
    
    if( !clipLeft && !clipRight && !clipTop && !clipBottom )
      return patch->Region;
    
    // Start with the full texture rectangle in hotspot-relative coordinates.
    ClipA[0].U = -SplatHalfWidth;
    ClipA[0].V = -SplatHalfHeight;
    ClipA[1].U =  SplatHalfWidth  + 1;
    ClipA[1].V = -SplatHalfHeight;
    ClipA[2].U =  SplatHalfWidth  + 1;
    ClipA[2].V =  SplatHalfHeight + 1;
    ClipA[3].U = -SplatHalfWidth;
    ClipA[3].V =  SplatHalfHeight + 1;
    int count = 4;
    Texel* polygon = &ClipA[0];
    Texel* scratch = &ClipB[0];
    Texel* swap;
    
    // Intersect with the horizontal screen bounds, alternating the two buffers.
    if( clipLeft )
    {
        count = ClipToScreenEdge(polygon, scratch, count, xPerU, xPerV, patch->X);
        swap = polygon;
        polygon = scratch;
        scratch = swap;
    }
    
    if( clipRight )
    {
        count = ClipToScreenEdge(polygon, scratch, count, -xPerU, -xPerV, screen_width - patch->X);
        swap = polygon;
        polygon = scratch;
        scratch = swap;
    }
    
    // Intersect with the vertical screen bounds
    if( clipTop )
    {
        count = ClipToScreenEdge(polygon, scratch, count, yPerU, yPerV, patch->Y - upperEdge);
        swap = polygon;
        polygon = scratch;
        scratch = swap;
    }
    
    if( clipBottom )
    {
        count = ClipToScreenEdge(polygon, scratch, count, -yPerU, -yPerV, screen_height - patch->Y);
        polygon = scratch;
    }
    
    // discard any empty polygon
    if( count < 3 ) return -1;
    
    // The GPU charges for the scaled rectangle, including transparent texels
    // and off-screen portions within its size limits. Bound the clipped polygon
    // in texture space to reduce the submitted rectangle.
    float minU = polygon[0].U, maxU = polygon[0].U;
    float minV = polygon[0].V, maxV = polygon[0].V;
    
    for( int i = 1; i < count; i++ )
    {
        if( polygon[i].U < minU ) minU = polygon[i].U;
        if( polygon[i].U > maxU ) maxU = polygon[i].U;
        if( polygon[i].V < minV ) minV = polygon[i].V;
        if( polygon[i].V > maxV ) maxV = polygon[i].V;
    }
    
    // Include a texel of guard space around the clipped footprint for sampling at the edge.
    int firstU = max(-SplatHalfWidth , floor(minU) - 1), lastU = min( SplatHalfWidth, ceil(maxU));
    int firstV = max(-SplatHalfHeight, floor(minV) - 1), lastV = min(SplatHalfHeight, ceil(maxV));
    
    if (firstU == -SplatHalfWidth && lastU == SplatHalfWidth
    &&  firstV == -SplatHalfHeight && lastV == SplatHalfHeight)
      return patch->Region;
    
    // Redefine a scratch region around the visible texels and keep the original anchor.
    int hotspotU = FirstSplatHotspotU + patch->Region * SplatAtlasStride;
    select_region(RegionCroppedPatch);
    define_region(hotspotU + firstU, SplatHotspotV + firstV,
        hotspotU + lastU, SplatHotspotV + lastV, hotspotU, SplatHotspotV);
    
    return RegionCroppedPatch;
}

// ---------------------------------------------------------

// Draw a large patch after cropping its atlas region to reduce off-screen GPU work.
void DrawLargePatch(Patch* patch)
{
    // Clip the texture region before submitting this individually drawn patch.
    int region = VisiblePatchRegion(patch);
    if( region < 0 ) return;
    
    // Use the ellipse's original scale, angle, and screen position after clipping.
    select_region(region);
    set_drawing_scale(patch->ScaleX, patch->ScaleY);
    set_drawing_angle(patch->Angle);
    draw_region_rotozoomed_at(patch->X, patch->Y);
}

// Ease from zero to one between two bounds for distance and screen-row fades.
float SmoothWeight(float value, float first, float last)
{
    float progress = (value - first) / (last - first);
    if( progress <= 0.0 ) return 0.0;
    if( progress >= 1.0 ) return 1.0;
    return progress * progress * (3.0 - 2.0 * progress);
}

// Trim a scanline's sample interval to the land bounds along one map axis.
void ClipHorizonAxis(SampleRange* interval, float sampleOrigin, float sampleStep, float landMin, float landMax)
{
    // Clip to the land bounds with half a tile of water padding. The map uses
    // truncation toward zero, so both ends remain within the padded array.
    landMin -= 0.5;
    landMax += 0.5;
    
    // A ray parallel to the bounds either misses this axis or needs no clipping.
    if( fabs(sampleStep) < 0.00001 )
    {
        if (sampleOrigin < landMin || sampleOrigin > landMax) interval->Last = -1.0;
        return;
    }

    // Intersect this axis's valid sample range with the range from earlier axes.
    float hitAtMin = (landMin - sampleOrigin) / sampleStep;
    float hitAtMax = (landMax - sampleOrigin) / sampleStep;
    interval->First = max(interval->First, min(hitAtMin, hitAtMax));
    interval->Last = min(interval->Last, max(hitAtMin, hitAtMax));
}

// ---------------------------------------------------------

// Sample one distant ground row and draw consecutive matching materials as a single strip.
void DrawHorizonBand(float sampleX, float sampleZ, float stepX, float stepZ, int screenRow, int sampleWidth)
{
    // Choose the scanline color palette by screen row. Material IDs from the
    // shared grid index this palette. The alpha byte fades runs over the patches.
    int* palette = &FlatGroundColors[0];
    int* map = &GroundMaterialMap[0];
    
    if( screenRow < Horizon + 9 )
      palette = &IslandFogColors[4 * (screenRow - HorizonFirstScanline)];
    
    int alphaMask = 0xFF000000;
    
    if( screenRow >= GroundFirstPatchRow )
    {
        int opacity = 255.0 * (1.0 - SmoothWeight(screenRow, GroundFirstPatchRow - 1,
            GroundFirstPatchRow + GroundBlendRows)) + 0.5;
        alphaMask = opacity << 24;
    }
    
    // Find the samples that can touch land. A row outside those bounds is all water.
    SampleRange interval = { 0.0, screen_width / sampleWidth - 1.0 };
    ClipHorizonAxis(&interval, sampleX, stepX, HorizonLandMinX, HorizonLandMaxX);
    ClipHorizonAxis(&interval, sampleZ, stepZ, HorizonLandMinZ, HorizonLandMaxZ);
    int firstSample = ceil(interval.First), lastSample = floor(interval.Last);
    
    if( HorizonLandMaxX == 0 || firstSample > lastSample )
    {
        set_multiply_color(palette[3] | alphaMask);
        set_drawing_scale(screen_width, 1.0);
        draw_region_zoomed_at(0, screenRow);
        return;
    }
    
    // Start the walk in tile coordinates at the first sample that can touch land.
    int firstLandPixel = firstSample * sampleWidth;
    int pastLandPixel = (lastSample + 1) * sampleWidth;
    sampleX += firstSample * stepX;
    sampleZ += firstSample * stepZ;

    // Group adjacent samples of the same material into one GPU draw per run.
    asm
    {
        "mov R0, {screenRow}"
        "out GPU_DrawingPointY, R0"
        "mov R3, {sampleX}"
        "mov R4, {sampleZ}"
        "mov R5, {stepX}"
        "mov R6, {stepZ}"
        "mov R7, {firstLandPixel}"   // First screen pixel of the current sample.
        "mov R13, {pastLandPixel}"
        "mov R8, 0"   // First pixel of the current run.
        "mov R9, 3"   // current run starts with water
        "mov R10, {map}"
        "mov R11, {palette}"
        "mov R12, {sampleWidth}"
        
        // Fetch the material at the current position in the shared tile grid.
        "_subpixel_sample:"
        "mov R1, R3"
        "cfi R1"
        "mov R2, R4"
        "cfi R2"
        "shl R2, 7"   // The padded map uses a 128-word row stride.
        "iadd R2, R1"
        "iadd R2, R10"
        "mov R2, [R2]"
        
        // Finish the old run if the material changes, then start a new one.
        "mov R0, R2"
        "ine R0, R9"
        "jf R0, _subpixel_next"
        "mov R1, R7"
        "isub R1, R8"
        "jf R1, _subpixel_new_run"
        "jmp _subpixel_draw"
        
        "_subpixel_new_run:"
        "mov R8, R7"
        "mov R9, R2"
        
        // Advance the ray by one fixed sample step in both coordinate systems.
        "_subpixel_next:"
        "iadd R7, R12"
        "fadd R3, R5"
        "fadd R4, R6"
        "mov R0, R7"
        "ilt R0, R13"
        "jt R0, _subpixel_sample"
        
        // The part of the ray beyond the map is a single water run.
        "mov R0, R7"
        "ilt R0, 640"
        "jf R0, _subpixel_end"
        "mov R0, R9"
        "ieq R0, 3"
        "jt R0, _subpixel_end"
        "mov R1, R7"
        "isub R1, R8"
        "jmp _subpixel_draw"
        
        "_subpixel_end:"
        "mov R7, 640"
        "mov R1, R7"
        "isub R1, R8"
        
        // Stretch the palette-colored texel to fill the run and resume the ray.
        "_subpixel_draw:"
        "cif R1"
        "out GPU_DrawingPointX, R8"
        "out GPU_DrawingScaleX, R1"
        "mov R0, R9"
        "iadd R0, R11"
        "mov R0, [R0]"
        "mov R1, {alphaMask}"
        "or R0, R1"
        "out GPU_MultiplyColor, R0"
        "out GPU_Command, GPUCommand_DrawRegionZoomed"
        "mov R0, R7"
        "ilt R0, 640"
        "jf R0, _subpixel_done"
        "mov R0, R13"
        "ieq R0, R7"
        "jf R0, _subpixel_new_run"
        "mov R8, R7"
        "mov R9, 3"
        "jmp _subpixel_end"
        "_subpixel_done:"
    }
}

// Draw one horizontally wrapped grain mask across the distant scanline band.
void DrawHorizonGrainMask(int top, int offset)
{
    // Draw from the scroll offset to the right edge, then wrap to the start.
    int bottom = top + HorizonScanlineCount - 1;
    define_region_topleft(256 + offset, top, 256 + HorizonGrainPeriodX - 1, bottom);
    draw_region_at(0, HorizonFirstScanline);
    
    if( offset > 0 )
    {
        define_region_topleft(256, top, 256 + offset - 1, bottom);
        draw_region_at(HorizonGrainPeriodX - offset, HorizonFirstScanline);
    }
}

// -----------------------------------------------------------------------------
// Scene passes
// -----------------------------------------------------------------------------

// Project visible ground tiles into the patch buffer in map order for alpha blending.
void CollectGroundPatches()
{
    float nearDepth = NearDepth, farDepth = GroundLastPatchDepth;
    int stride = GroundMapStride;
    int* cells = &GroundMaterialMap[0];
    
    // Build the near and far edges of the camera's ground footprint. Widen it
    // sideways so patches with off-screen centers can contribute.
    float viewSlope = ( screen_width * 0.5 ) / Focal;
    float padding = 1.6;
    float nearSide = viewSlope * nearDepth + padding;
    float farSide = viewSlope * farDepth + padding;
    SetFrustumCorner( 0, -nearSide, nearDepth );
    SetFrustumCorner( 1,  nearSide, nearDepth );
    SetFrustumCorner( 2,   farSide,  farDepth );
    SetFrustumCorner( 3,  -farSide,  farDepth );
    
    // Find the rows to visit and precompute the slopes used to clip each row.
    float minZ = Frustum[0].Z, maxZ = Frustum[0].Z;
    
    for( int i = 0; i < 4; i++ )
    {
        int j = (i + 1) & 3;
        float deltaZ = Frustum[j].Z - Frustum[i].Z;
        EdgeSlope[i] = 0.0;
        
        if( deltaZ != 0.0 )
          EdgeSlope[i] = (Frustum[j].X - Frustum[i].X) / deltaZ;
        
        if( Frustum[i].Z < minZ ) minZ = Frustum[i].Z;
        if( Frustum[i].Z > maxZ ) maxZ = Frustum[i].Z;
    }
    
    // Keep the base radius for the projected center. Apply the draw multiplier
    // once per view to the terms that control the ellipse's size and bounds.
    float radius = SplatRadius;
    float radiusSquared = radius * radius;
    float focalRadius = Focal * radius * PatchDrawScale;
    float focalRadiusSquared = focalRadius * focalRadius;
    
    // Precompute the camera-space change for each step along world X.
    float sideStep = YawCosine, depthStep = YawSine;
    int lastRow = floor(maxZ - 0.5);
    int outsideMask = ~(stride - 1);
    
    // Visit map rows in increasing Z, then cells in increasing X. Reuse this
    // order for alpha blending so adjacent patches keep the same layering.
    for( int tileRow = ceil(minZ - 0.5); tileRow <= lastRow; tileRow++ )
    {
        // Intersect the expanded trapezoid with this row through the tile centers.
        float rowZ = tileRow + 0.5;
        float leftX = 9999.0, rightX = -9999.0;
        
        for( int i = 0; i < 4; i++ )
        {
            int j = (i + 1) & 3;
            float startZ = Frustum[i].Z, endZ = Frustum[j].Z;
            
            if( (rowZ < startZ && rowZ < endZ) || (rowZ >= startZ && rowZ >= endZ) )
              continue;
            
            float edgeX = Frustum[i].X + (rowZ - startZ) * EdgeSlope[i];
            if( edgeX < leftX  ) leftX  = edgeX;
            if( edgeX > rightX ) rightX = edgeX;
        }
        
        // Convert the row intersection to cell indices. Seed side and depth one
        // cell before the first candidate so the first increment lands on it.
        if( leftX > rightX ) continue;
        
        int firstColumn = ceil (leftX  - 0.5);
        int lastColumn  = floor(rightX - 0.5);
        float offsetX = firstColumn - 0.5 - CameraX, offsetZ = rowZ - CameraZ;
        float side  = offsetX * YawCosine - offsetZ * YawSine;
        float depth = offsetX * YawSine   + offsetZ * YawCosine;
        
        for( int tileColumn = firstColumn; tileColumn <= lastColumn; tileColumn++ )
        {
            // Advance the lateral position and forward depth in camera space.
            side += sideStep;
            depth += depthStep;
            
            // Project the center of the ellipse. The near side of the disk is
            // magnified more, so the center uses depth / (depth^2 - radius^2)
            // where the projection of a single point would use 1 / depth.
            float invDepthTerm = 1.0 / (depth * depth - radiusSquared);
            float centerScale = Focal * depth * invDepthTerm;
            int drawX = (screen_width * 0.5 + 0.5) + centerScale * side;
            float centerY = Horizon + centerScale * CameraHeight;
            int drawY = centerY + 0.5;
            
            // Compute the projected half-height and the sideways slant.
            float slantX = focalRadius * side * invDepthTerm;
            float halfHeight = focalRadius * CameraHeight * invDepthTerm;
            
            // Reject patches beyond the vertical patch band. Keep one pixel of
            // overlap at the transition to distant scanlines.
            if( drawY - halfHeight >= screen_height ) continue;
            if( drawY + halfHeight + 1.0 < GroundFirstPatchRow ) continue;
            
            // Check the squared half-width against either horizontal screen edge
            // when the center is off screen. This avoids a square root here.
            float baseHalfWidthSq = focalRadiusSquared * invDepthTerm;
            float halfWidthSq = baseHalfWidthSq + slantX * slantX;
            
            if( drawX < 0 && drawX * drawX > halfWidthSq )
              continue;
            
            int fromRightEdge = drawX - screen_width;
            
            if( fromRightEdge >= 0 && fromRightEdge * fromRightEdge >= halfWidthSq )
              continue;
            
            // Reserve a slot only after the visibility checks pass.
            if (PatchCount == MaxPatches)
            {
                PatchOverflow++;
                return;
            }
            
            Patch* patch = &Patches[PatchCount++];
            patch->X = drawX;
            patch->Y = drawY;
            
            // Recover the long radius, short radius, and tilt from the projected bounds.
            //   halfHeightSq = halfHeight^2
            //   extentDiff = halfWidthSq - halfHeightSq
            //   tiltTerm = 2 * slantX * halfHeight
            //   majorRadius = sqrt((sqrt(extentDiff^2 + tiltTerm^2) + halfWidthSq + halfHeightSq) / 2)
            //   minorRadius = sqrt(baseHalfWidthSq) * halfHeight / majorRadius
            //   angle = atan2(tiltTerm, extentDiff) / 2
            // The product of the squared radii is baseHalfWidthSq * halfHeight^2.
            // The GPU maps the texture affinely within the projected outline.
            asm
            {
                "mov R1, {patch}"
                "mov R2, {halfWidthSq}"
                "mov R3, {baseHalfWidthSq}"
                "mov R4, {halfHeight}"
                "mov R5, {slantX}"
                
                // Use the squared extents and sideways slant to find the long radius.
                "mov R6, R4"
                "fmul R6, R6"     // halfHeightSq
                "mov R7, R5"
                "fmul R7, R4"
                "fmul R7, 2.0"    // tiltTerm
                "mov R8, R2"
                "fsub R8, R6"     // extentDiff
                "mov R9, R8"
                "fmul R9, R9"
                "mov R0, R7"
                "fmul R0, R0"
                "fadd R9, R0"
                "mov R10, 0.5"
                "pow R9, R10"
                "fadd R9, R2"
                "fadd R9, R6"
                "fmul R9, R10"
                "pow R9, R10"     // major radius in pixels
                
                // Recover the short radius from the long radius and their known product.
                "pow R3, R10"
                "fmul R3, R4"
                "fdiv R3, R9"     // minor radius in pixels
                
                // Divide by the texture radii of 32 and 16 texels to get GPU scales.
                "fmul R9, 0.03125"
                "fmul R3, 0.0625"
                
                // Find the major-axis angle in radians and store the transform.
                "atan2 R7, R8"
                "fmul R7, R10"
                "mov [R1+3], R9"
                "mov [R1+4], R3"
                "mov [R1+5], R7"
            }
            
            // The tile's material selects its base region. Unmapped tiles are water.
            int region = RegionWater;
            
            if( ((tileColumn | tileRow) & outsideMask) == 0 )
              region = cells[tileRow * stride + tileColumn];
            
            // For thin ellipses, express the screen Y rounding error in texture
            // texels and use the region with the closest shifted hotspot.
            if( drawY < GroundFirstPatchRow + 25 && patch->ScaleX * patch->ScaleY < CropPatchScaleArea )
            {
                int offset = round((drawY - centerY) / patch->ScaleY);
                
                if( offset != 0 )
                  region += RegionFirstPhase + PhaseRegionStride *
                    (MaxPhaseShift + max(-MaxPhaseShift, min(MaxPhaseShift, offset)));
            }
            
            patch->Region = region;
            
            // Yield once, retaining the projected patches and the grid cursor.
            if( PatchCount == PatchesInFirstCycle )
            {
                PreparedViews++;
                end_frame();
            }
        }
    }
    
    // Keep the high-water mark available for headless tests.
    if( PatchCount > PeakPatches )
      PeakPatches = PatchCount;
}

// Draw a wrapping atlas strip to fill one scrolling background layer.
void DrawPanorama( int scrollOffset, int layerWidth, int screenY, int atlasY, int layerHeight )
{
    // Draw one atlas segment at a time, wrapping at the full layer width.
    int screenX = 0;
    
    while( screenX < screen_width )
    {
        // The second half of a wide panorama sits below the first in the atlas.
        int atlasX = scrollOffset % texture_size;
        int atlasTop = atlasY + IslandAtlasRowStride * (scrollOffset / texture_size);
        int width = min(screen_width - screenX, texture_size - atlasX);
        
        // Draw the part of this segment that fits on the screen.
        select_region(RegionPanorama);
        define_region_topleft(atlasX, atlasTop, atlasX + width - 1, atlasTop + layerHeight - 1);
        draw_region_at(screenX, screenY);
        
        // Advance the screen cursor and wrap the source offset independently.
        scrollOffset = (scrollOffset + width) % layerWidth;
        screenX += width;
    }
}

// Submit the ground buffer in map order, batching small patches and cropping large ones.
void DrawGroundPatches()
{
    // Submit the projected patches in the same fixed map order used to collect them.
    Patch* cursor = &Patches[0];
    Patch* end = &Patches[PatchCount];
    float cropScaleArea = DrawCropScaleArea;
    
    while( cursor < end )
    {
        // Send consecutive small patches directly to the GPU to avoid per-patch calls.
        asm
        {
            "mov R2, {cursor}"
            "mov R3, {end}"
            "mov R5, {cropScaleArea}"
            
            // Use ScaleX * ScaleY to decide if the patch is large enough to check for clipping.
            "_patch_batch_next:"
            "mov R0, [R2+3]"
            "mov R6, [R2+4]"
            "fmul R0, R6"
            "fge R0, R5"
            "jt R0, _patch_batch_stop"
            
            // Set the patch position and transform before issuing the draw.
            "mov R0, [R2]"
            "out GPU_DrawingPointX, R0"
            "mov R0, [R2+1]"
            "out GPU_DrawingPointY, R0"
            "mov R0, [R2+2]"
            "out GPU_SelectedRegion, R0"
            "mov R0, [R2+3]"
            "out GPU_DrawingScaleX, R0"
            "out GPU_DrawingScaleY, R6"
            "mov R0, [R2+5]"
            "out GPU_DrawingAngle, R0"
            "out GPU_Command, GPUCommand_DrawRegionRotozoomed"
            
            // Continue from the next index or return the large patch to the C path.
            "iadd R2, 6"  // One Patch is six words.
            "mov R0, R2"
            "ilt R0, R3"
            "jt R0, _patch_batch_next"
            "_patch_batch_stop:"
            "mov {cursor}, R2"
        }
        
        // Draw the large patch and resume small-patch batching after it.
        if (cursor < end) DrawLargePatch(cursor++);
    }
}

// Draw the sea gradient and inverse-project the scanlines that fill the distant ground.
void DrawHorizonRows()
{
    // Paint the strip of sea at the horizon before sampling the tilemap below it.
    select_region(RegionSeaGradient);
    set_drawing_scale(screen_width, 1.0);
    draw_region_zoomed_at(0, Horizon);
    
    // Each run stretches a single gray texel from the background atlas. Keep a few rows of overlap
    // below the transition so the scanline pass can fade over the patches.
    select_region(RegionGroundTexel);
    set_drawing_scale(1.0, 1.0);
    int firstRow = HorizonFirstScanline;
    int pastLastRow = GroundFirstPatchRow + GroundBlendRows;
    
    for( int screenRow = firstRow; screenRow < pastLastRow; screenRow++ )
    {
        // Invert screenY = Horizon + Focal * CameraHeight / depth.
        // At this depth one screen pixel spans depth / Focal world units.
        float depth = Focal * CameraHeight / (screenRow - Horizon + 0.5);
        float worldPerPixel = depth / Focal;
        
        // Sample less often in the fog and where the patch pass is almost opaque.
        int sampleWidth = HorizonSampleWidth;
        
        if( screenRow < Horizon + 9 || screenRow >= GroundFirstPatchRow + 3 )
          sampleWidth *= 2;
        
        // Rotate the sampling step and the leftmost sample back into world space.
        float stepX =  sampleWidth * worldPerPixel * YawCosine;
        float stepZ = -sampleWidth * worldPerPixel * YawSine;
        float leftSide = (sampleWidth * 0.5 - screen_width * 0.5) * worldPerPixel;
        float worldX = CameraX + depth * YawSine   + leftSide * YawCosine;
        float worldZ = CameraZ + depth * YawCosine - leftSide * YawSine;
        
        // World coordinates already use the sampler's tile units.
        DrawHorizonBand(worldX, worldZ, stepX, stepZ, screenRow, sampleWidth);
    }
}

// Accumulate the grain's horizontal offset from sideways camera movement.
void StrafeHorizonGrain(float deltaX, float deltaZ)
{
    // Use the sideways component of the actual camera movement after clamping.
    HorizonGrainOffset += HorizonGrainSideScale * (deltaX * YawCosine - deltaZ * YawSine);
    
    if( HorizonGrainOffset >= HorizonGrainPeriodX )
      HorizonGrainOffset -= HorizonGrainPeriodX;
    
    if( HorizonGrainOffset < 0.0 )
      HorizonGrainOffset += HorizonGrainPeriodX;
}

// Blend the two grain masks over the scanlines, scrolling with heading and sideways travel.
void DrawHorizonGrain()
{
    // A turn scrolls the source like a panorama. One revolution spans three repeats.
    int scrollOffset = Yaw * (3 * HorizonGrainPeriodX / (2.0 * pi)) + HorizonGrainOffset;
    int wrappedOffset = scrollOffset % HorizonGrainPeriodX;
    select_region(RegionHorizonGrain);
    
    // Both masks cover the full band and include the fade at its top and bottom.
    set_multiply_color(color_white);
    set_blending_mode(blending_add);
    DrawHorizonGrainMask(302, wrappedOffset);
    
    set_blending_mode(blending_subtract);
    DrawHorizonGrainMask(302 + HorizonScanlineCount, wrappedOffset);
    
    // Restore alpha blending before the landmark sprites are drawn.
    set_blending_mode(blending_alpha);
}


// =========================================================
//      MAIN FUNCTION
// =========================================================


void main()
{
    // Initialize the diagnostic counters and select the first controller.
    PeakPatches = 0;
    PatchOverflow = 0;
    CompletedFrames = 0;
    PreparedViews = 0;
    PrepareIslandMap();
    PrepareLandmarkSizes();
    select_gamepad(0);
    set_blending_mode(blending_alpha);
    
    // Define the base regions for the four ground materials.
    select_texture(TextureTerrain);
    
    for( int i = 0; i < TerrainMaterialCount; i++ )
    {
        select_region(i);
        int x = FirstSplatHotspotU + i * SplatAtlasStride;
        define_region(x - SplatHalfWidth, SplatHotspotV - SplatHalfHeight,
            x + SplatHalfWidth, SplatHotspotV + SplatHalfHeight, x, SplatHotspotV);
    }
    
    // Reuse the same texels with shifted hotspots for fractional Y placement.
    for( int shift = -MaxPhaseShift; shift <= MaxPhaseShift; shift++ )
    {
        if( shift == 0 )
          continue;
        
        for( int i = 0; i < TerrainMaterialCount; i++ )
        {
            select_region(RegionFirstPhase + PhaseRegionStride * (shift + MaxPhaseShift) + i);
            int x = FirstSplatHotspotU + i * SplatAtlasStride;
            
            define_region
            (
                x - SplatHalfWidth, SplatHotspotV - SplatHalfHeight,
                x + SplatHalfWidth, SplatHotspotV + SplatHalfHeight,
                x, SplatHotspotV + shift
            );
        }
    }
    
    DefineLandmarkRegions();
    
    // Reserve the gray texel used by the scanline palette and the short sea gradient.
    select_region(RegionGroundTexel);
    define_region_topleft(266, 284, 266, 284);
    select_region(RegionSeaGradient);
    define_region_topleft(266, 286, 266, 294);
    
    end_frame();
    
    // ---------------------------------------------------------
    // Main loop
    // ---------------------------------------------------------
    
    while( true )
    {
        // ---------------------------------------------------------
        // First frame: update the camera and begin projection
        // ---------------------------------------------------------
        
        // Apply heading input once per image and cache the camera's orientation.
        float turnSpeed = 0.03;
        float moveSpeed = 0.12; // Tiles per camera update.
        if( gamepad_right() > 0) Yaw += turnSpeed;
        if( gamepad_left()  > 0) Yaw -= turnSpeed;
        if( Yaw >= 2.0 * pi ) Yaw -= 2.0 * pi;
        if( Yaw < 0.0       ) Yaw += 2.0 * pi;
        YawSine   = sin(Yaw);
        YawCosine = cos(Yaw);
        
        // Convert local forward and sideways input into world movement.
        // Opposite inputs cancel, and diagonal motion keeps the same speed.
        int forward = (gamepad_up() > 0) - (gamepad_down() > 0);
        int strafe = (gamepad_button_r() > 0) - (gamepad_button_l() > 0);
        
        if( forward != 0 && strafe != 0 )
          moveSpeed *= 0.7071068;
        
        float previousX = CameraX, previousZ = CameraZ;
        CameraX += moveSpeed * (forward * YawSine   + strafe * YawCosine);
        CameraZ += moveSpeed * (forward * YawCosine - strafe * YawSine  );
        
        // Leave a quarter-tile margin at the map edges and project the upright scenery.
        if( CameraX < 0.25 ) CameraX = 0.25;
        if( CameraZ < 0.25 ) CameraZ = 0.25;
        if( CameraX > IslandMapWidth  - 0.25 ) CameraX = IslandMapWidth  - 0.25;
        if( CameraZ > IslandMapHeight - 0.25 ) CameraZ = IslandMapHeight - 0.25;
        
        if( strafe != 0)
          StrafeHorizonGrain(CameraX - previousX, CameraZ - previousZ);
        
        CollectLandmarks();
        
        // Start a new traversal for this camera position and heading.
        PatchCount = 0;
        CollectGroundPatches();
        
        // The visible framebuffer persists across console frames. If collection
        // did not already yield, wait here before beginning any scene draw.
        if( PatchCount < PatchesInFirstCycle )
        {
            PreparedViews++;
            end_frame();
        }
        
        // ---------------------------------------------------------
        // Second frame: present the complete image
        // ---------------------------------------------------------
        
        // Paint the sky and islands. The island layer scrolls twice as fast.
        clear_screen(color_black);
        select_texture(TextureBackground);
        set_multiply_color(color_white);
        int skyOffset = (float)texture_size * Yaw / (2.0 * pi);
        DrawPanorama((skyOffset + 704) % texture_size, texture_size, 0, 0, Horizon);
        DrawPanorama((2 * skyOffset + 1728) % IslandPanoramaWidth, IslandPanoramaWidth, 62, 136, 72);
        
        // Blend in map order so neighboring ellipses keep the same layering as the camera moves.
        select_texture(TextureTerrain);
        DrawGroundPatches();
        
        // Complete the ground with distant scanlines and grain before drawing shadows and sprites.
        set_multiply_color(color_white);
        select_texture(TextureBackground);
        DrawHorizonRows();
        DrawHorizonGrain();
        DrawLandmarkShadows();
        DrawLandmarks();
        
        // Present one complete image and wait before updating the camera again.
        CompletedFrames++;
        end_frame();
    }
}
