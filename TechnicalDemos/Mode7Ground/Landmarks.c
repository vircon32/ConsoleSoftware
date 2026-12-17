// *********************************************************
    // include Vircon32 standard headers
    #include "video.h"
    #include "math.h"
    #include "misc.h"
    
    // include project headers
    #include "Mode7Ground.h"
    #include "IslandMap.h"
    #include "Landmarks.h"
// *********************************************************


// =========================================================
//      GLOBAL VARIABLES FOR LANDMARKS
// =========================================================


// Base heights in world units, before the global sprite scale is applied.
// Entries follow the Tiled marker order, starting at RegionLighthouse.
float[ LandmarkTypeCount ] LandmarkBaseHeights =
{
    LighthouseHeight,   // Lighthouse
    1.75,               // Palm
    0.85,               // Rock
    ShrubHeight,        // Shrub
    LighthouseHeight,   // Cape lighthouse
    TreeHeight,         // Pine
    TreeHeight,         // Oak
    2.95                // Lookout
};

// Ground radii in sprite texels, including room for the feather around the base.
// Multiply by the sprite scale so the radius follows the size of that landmark.
float[ LandmarkTypeCount ] LandmarkShadowRadii =
{
    32.0,   // Lighthouse base
    25.0,   // Palm trunk and canopy
    36.0,   // Rock base
    33.0,   // Shrub spread
    32.0,   // Cape lighthouse base
    27.0,   // Pine trunk and canopy
    31.0,   // Oak trunk and canopy
    33.0    // Lookout supports
};

LandmarkSize[ LandmarkTypeCount ] LandmarkSizes; // Dimensions indexed relative to RegionLighthouse.
float LandmarkRowPadding; // Maximum half width plus half a tile for row clipping.

ProjectedLandmark[ IslandLandmarkSlots ] ProjectedLandmarks;    // Visible sprites in map order.
int[ IslandLandmarkSlots ] LandmarkOrder;                       // Indices sorted far to near.
int[ IslandLandmarkSlots ] LandmarkShiftScratch;                // Temporary storage for moving a span of indices.
int VisibleLandmarkCount;                                       // Active entries in both buffers.


// =========================================================
//      FUNCTIONS TO PREPARE LANDMARKS
// =========================================================


// Insert a projected landmark into the stable back-to-front order used to draw sprites.
void InsertLandmarkByDepth( int index, float depth )
{
    // Keep equal-depth sprites in their original order. If the last sprite
    // already precedes the new one, append without searching or shifting.
    if( index == 0 || ProjectedLandmarks[LandmarkOrder[index - 1]].Depth >= depth )
    {
        LandmarkOrder[index] = index;
        return;
    }
    
    // Find the first shallower sprite with a binary search.
    int first = 0;
    int end = index - 1;
    
    while( first < end )
    {
        int middle = (first + end) / 2;
        
        if( ProjectedLandmarks[LandmarkOrder[middle]].Depth < depth )
          end = middle;
        else
          first = middle + 1;
    }
    
    // The SDK's block copy can move the suffix quickly. Use a scratch buffer
    // because the source and destination overlap inside LandmarkOrder.
    int count = index - first;
    memcpy(&LandmarkShiftScratch[0], &LandmarkOrder[first], count);
    memcpy(&LandmarkOrder[first + 1], &LandmarkShiftScratch[0], count);
    LandmarkOrder[first] = index;
}

// ---------------------------------------------------------

// Cache the shared sprite dimensions and the row margin used for landmark culling.
void PrepareLandmarkSizes()
{
    // Scale each type once and size the guard band for the widest sprite.
    LandmarkRowPadding = 0.5;

    for( int i = 0; i < LandmarkTypeCount; i++ )
    {
        float height = LandmarkBaseHeights[i] * LandmarkSizeMultiplier;
        float halfWidth = LandmarkSpriteHalfWidth * height / LandmarkSpriteHeight;
        LandmarkSizes[i].Height = height;
        LandmarkSizes[i].HalfWidth = halfWidth;
        LandmarkRowPadding = max(LandmarkRowPadding, halfWidth + 0.5);
    }
}

// ---------------------------------------------------------

// Define the landmark artwork in the background atlas.
void DefineLandmarkRegions()
{
    // Anchor the landmark sprites at their feet so they stay planted when scaled.
    select_texture(TextureBackground);
    select_region(RegionLighthouse);
    define_region(0, 284, 63, 377, 32, 377);
    select_region(RegionPalm);
    define_region(64, 284, 131, 377, 100, 377);
    select_region(RegionRock);
    define_region(132, 284, 195, 377, 164, 377);
    select_region(RegionShrub);
    define_region(196, 284, 255, 377, 226, 377);
    
    for( int i = 0; i < (RegionLookout - RegionCapeLighthouse + 1); i++ )
    {
        int x = 64 * i;
        select_region(RegionCapeLighthouse + i);
        define_region(x, 400, x + 63, 495, x + 32, 494);
    }
    
    // Center the shared shadow on the same ground point used by the sprite.
    select_region(RegionLandmarkShadow);
    define_region(272, 368, 304, 384, 288, 376);
}

// ---------------------------------------------------------

// Cull and project the visible landmarks for the shadow and sprite passes.
void CollectLandmarks()
{
    VisibleLandmarkCount = 0;
    
    // In world space, an anchor's Z offset is depth * cos(yaw) - side * sin(yaw).
    // With a 90-degree horizontal field of view, |side| is at most depth at the
    // screen edges. Bound this range out to the fade limit and pad it for sprites
    // that can enter the view even when their anchors are off-screen.
    float forwardZ = LandmarkFarDistance * YawCosine;
    float sideZ = LandmarkFarDistance * fabs(YawSine);
    int firstRow = max(0, floor(CameraZ + min(0.0, forwardZ - sideZ) - LandmarkRowPadding));
    int pastLastRow = min(IslandMapHeight, 1 + floor(CameraZ + max(0.0, forwardZ + sideZ) + LandmarkRowPadding));
    
    // Each row offset points to the first anchor on or after that row.
    // These two lookups select the entire candidate range, including empty rows.
    int pastLastLandmark = LandmarkRowStarts[pastLastRow];
    
    for( int i = LandmarkRowStarts[firstRow]; i < pastLastLandmark; i++ )
    {
        // Transform the anchor into camera space and check its depth.
        WorldLandmark* landmark = &IslandLandmarks[i];
        float offsetX = landmark->WorldX - CameraX, offsetZ = landmark->WorldZ - CameraZ;
        float depth = offsetX * YawSine + offsetZ * YawCosine;
        
        if( depth <= LandmarkNearDepth || depth >= LandmarkFarDistance )
          continue;
        
        // Use the shared type dimensions to widen the horizontal visibility test.
        float side = offsetX * YawCosine - offsetZ * YawSine;
        LandmarkSize* size = &LandmarkSizes[landmark->Region - RegionLighthouse];
        float halfWidth = size->HalfWidth;
        
        if( side < -depth - halfWidth || side > depth + halfWidth )
          continue;
        
        // Reject distant anchors before projecting the sprite down to its foot.
        float distanceSquared = offsetX * offsetX + offsetZ * offsetZ;
        
        if( distanceSquared >= LandmarkFarDistance * LandmarkFarDistance )
          continue;
        
        float projectionScale = Focal / depth;
        int footX = screen_width * 0.5 + 0.5 + projectionScale * side;
        int footY = Horizon + 0.5 + projectionScale * CameraHeight;
        float screenHeight = size->Height * projectionScale;
        float spriteScale = screenHeight / LandmarkSpriteHeight;
        
        if( footY - screenHeight >= screen_height )
          continue;
        
        // Nearby objects are opaque. Evaluate the fade curve only at long range.
        int alpha = 255;
        
        if( distanceSquared > LandmarkFullDistance * LandmarkFullDistance )
        {
            float opacity = 1.0 - SmoothWeight(distanceSquared, LandmarkFullDistance * LandmarkFullDistance,
                LandmarkFarDistance * LandmarkFarDistance);
            
            alpha = 255.0 * opacity + 0.5;
            if( alpha == 0 ) continue;
        }
        
        // Save the draw parameters for the current camera before changing the draw order.
        int index = VisibleLandmarkCount++;
        ProjectedLandmark* projected = &ProjectedLandmarks[index];
        projected->Region = landmark->Region;
        projected->FootX = footX;
        projected->FootY = footY;
        projected->Alpha = alpha;
        projected->SpriteScale = spriteScale;
        projected->Depth = depth;
    
        // Update the draw order without moving any projected sprite records.
        InsertLandmarkByDepth(index, depth);
    }
}


// =========================================================
//      FUNCTIONS TO DRAW LANDMARKS
// =========================================================


// Draw the upright sprites back to front so nearby scenery covers distant scenery.
void DrawLandmarks()
{
    // Alpha-blend the farthest billboards first so nearer sprites cover them.
    for( int i = 0; i < VisibleLandmarkCount; i++ )
    {
        ProjectedLandmark* landmark = &ProjectedLandmarks[LandmarkOrder[i]];
        select_region(landmark->Region);
        set_multiply_color(0x00ffffff | (landmark->Alpha << 24));
        set_drawing_scale(landmark->SpriteScale, landmark->SpriteScale);
        draw_region_zoomed_at(landmark->FootX, landmark->FootY);
    }
}

// ---------------------------------------------------------

// Project and blend each landmark's ground shadow before drawing the upright sprites.
void DrawLandmarkShadows()
{
    select_region(RegionLandmarkShadow);

    // All shadows have the same black color and lie on the ground. Draw them
    // before the sprites so nearby scenery can occlude more distant shadows.
    for( int i = 0; i < VisibleLandmarkCount; i++ )
    {
        ProjectedLandmark* landmark = &ProjectedLandmarks[i];
        
        // Approximate a projected ground disk around the sprite's existing foot.
        // Width falls as 1 / depth. Ground height falls as 1 / depth squared.
        float halfWidth = LandmarkShadowRadii[landmark->Region - RegionLighthouse] * landmark->SpriteScale;
        float halfHeight = halfWidth * CameraHeight / landmark->Depth;
        float drawHalfHeight = max(ShadowMinHalfHeight, halfHeight);
        
        if( landmark->FootX + halfWidth <= 0.0 || landmark->FootX - halfWidth >= screen_width
        ||  landmark->FootY - drawHalfHeight >= screen_height)
          continue;
        
        // A one-pixel ellipse centered at the sprite foot can sample only its
        // transparent edges. Keep at least two rows and reduce opacity by the
        // ratio of projected height to drawn height, on top of the sprite fade.
        int alpha = landmark->Alpha * min(1.0, halfHeight / ShadowMinHalfHeight) + 0.5;
        if( alpha == 0 ) continue;
        
        set_multiply_color(0x00ffffff | (alpha << 24));
        set_drawing_scale(halfWidth / ShadowTextureHalfWidth, drawHalfHeight / ShadowTextureHalfHeight);
        draw_region_zoomed_at(landmark->FootX, landmark->FootY);
    }
}
