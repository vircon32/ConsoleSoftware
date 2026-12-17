// *********************************************************
    // start include guard
    #ifndef MODE7GROUND_H
    #define MODE7GROUND_H
// *********************************************************


// =========================================================
//      DEFINITIONS FOR RENDERING
// =========================================================


#define texture_size 1024                       // Width of each row of the background atlas, in texels.
#define IslandPanoramaWidth (2 * texture_size)  // Two atlas rows form one island panorama.
#define IslandAtlasRowStride 74                 // Distance between the two island strips in texels.

// Allow overlapping ellipses to reach into the rows covered by scanlines.
#define GroundFirstPatchRow 156             // First row with full patch coverage.
#define GroundLastPatchDepth 29.9409        // Depth limit with room for overlapping ellipses.
#define GroundBlendRows 6                   // Rows over which scanlines fade out over patches.
#define HorizonSampleWidth 2                // Horizontal sample step before distance adjustments.
#define HorizonFirstScanline (Horizon + 5)  // First row sampled from the map after the sea gradient begins.
#define HorizonScanlineCount (GroundFirstPatchRow + GroundBlendRows - HorizonFirstScanline) // Height of the sampled band.
#define HorizonGrainPeriodX screen_width    // Width and horizontal repeat of the grain masks.
#define HorizonGrainSideScale 8.0           // Mask texels per world unit of sideways travel.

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

// Equal focal lengths keep both axes in the same pixel units.
#define Focal 320.0             // Focal length in pixels on both screen axes.
#define CameraHeight 2.0        // Elevation above the flat ground in world units.
#define Horizon 134             // Screen row where the ground plane vanishes.


// =========================================================
//      DATA TYPES FOR THE RENDERER
// =========================================================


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


// =========================================================
//      DECLARE CARTRIDGE CONTENTS
// =========================================================


// Additional regions in the terrain atlas, after the base material regions.
enum TerrainPatchRegions
{
    RegionCroppedPatch = 32,    // Scratch region for large patches clipped to the screen.
    RegionFirstPhase = 64       // First group of regions with shifted hotspots.
};

// Panorama and distant ground regions in the background atlas.
enum BackgroundRegions
{
    RegionPanorama = 10,        // Scratch region for a wrapped panorama segment.
    RegionGroundTexel = 19,     // Gray texel tinted by the scanline palette.
    RegionSeaGradient,          // Short vertical gradient at the horizon.
    RegionHorizonGrain          // Scratch region for a wrapped grain mask.
};

// Texture order matches the cartridge definition in Mode7Demo.xml.
enum Textures
{
    TextureTerrain,
    TextureBackground
};


// =========================================================
//      SHARED GLOBAL VARIABLES
// =========================================================


// The landmark renderer uses the same camera as the ground passes.
extern float CameraX, CameraZ;      // Camera position in tile units.
extern float YawSine, YawCosine;    // Sine and cosine of the camera heading.


// =========================================================
//      SHARED FUNCTIONS
// =========================================================


// Ease from zero to one between two bounds for distance and screen-row fades.
float SmoothWeight( float value, float first, float last );


// *********************************************************
    // end include guard
    #endif
// *********************************************************
