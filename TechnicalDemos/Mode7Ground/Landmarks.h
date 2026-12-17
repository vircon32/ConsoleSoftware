// *********************************************************
    // start include guard
    #ifndef LANDMARKS_H
    #define LANDMARKS_H
// *********************************************************


// =========================================================
//      DEFINITIONS FOR LANDMARKS
// =========================================================


#define LandmarkTypeCount (RegionLookout - RegionLighthouse + 1) // One entry per marker type.

// Billboards use world distance for visibility and camera depth for painter order.
#define LandmarkNearDepth 2.325         // Near plane for upright sprites.
#define LandmarkFullDistance 32.0       // World radius within which sprites are opaque.
#define LandmarkFarDistance 60.0        // World radius at which sprites finish fading out.
#define LandmarkSpriteHeight 94.0       // Reference height of the sprite art in texels.
#define LandmarkSpriteHalfWidth 36.0    // Conservative sprite extent to either side in texels.
#define LandmarkSizeMultiplier 1.4      // World scale applied above the anchor of every sprite.
#define LighthouseHeight 4.0            // Shared base height of both lighthouse sprites.
#define TreeHeight 2.2                  // Shared base height of pine and oak sprites.
#define ShrubHeight 1.45                // Base height shared by every shrub placement.
#define ShadowTextureHalfWidth 16.0     // Horizontal radius of the shadow art, in texels.
#define ShadowTextureHalfHeight 8.0     // Vertical radius of the shadow art, in texels.
#define ShadowMinHalfHeight 1.0         // Keep screen samples inside the feathered ellipse at long range.

// Sprite regions follow the order of the markers exported from Tiled.
enum LandmarkRegions
{
    RegionLighthouse = 1,
    RegionPalm,
    RegionRock,
    RegionShrub,
    RegionCapeLighthouse,
    RegionPine,
    RegionOak,
    RegionLookout,
    RegionLandmarkShadow = 23 // Shared feathered shadow under landmarks.
};


// =========================================================
//      DATA TYPES FOR LANDMARKS
// =========================================================


// Cached projection dimensions for a sprite type, shared by every placement.
struct LandmarkSize
{
    float Height;     // World height after applying the global scale.
    float HalfWidth;  // Conservative lateral extent for the visibility test.
};

// Draw data for a landmark that passed the visibility checks.
struct ProjectedLandmark
{
    int Region;       // Sprite atlas region.
    int FootX, FootY;  // Projected ground anchor in screen pixels.
    int Alpha;        // Opacity from the distance fade, in the range 0 to 255.
    float SpriteScale; // Uniform draw scale for the upright image.
    float Depth;      // Camera-space depth for sprite sorting and shadow projection.
};


// =========================================================
//      FUNCTIONS THAT PREPARE AND DRAW LANDMARKS
// =========================================================


// Cache dimensions by type and define the sprite and shadow atlas regions.
void PrepareLandmarkSizes();
void DefineLandmarkRegions();

// Project the visible anchors, then draw shadows and sprites in separate passes.
void CollectLandmarks();
void DrawLandmarkShadows();
void DrawLandmarks();


// *********************************************************
    // end include guard
    #endif
// *********************************************************
