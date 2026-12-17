// *********************************************************
    // start include guard
    #ifndef ISLANDMAP_H
    #define ISLANDMAP_H
// *********************************************************


// =========================================================
//      DEFINITIONS FOR THE ISLAND MAP
// =========================================================


#define FirstLandmarkMarker 4   // First exported ID in the landmark tileset.

#define IslandMapWidth 96        // Authored tile columns in IslandMap.tmx.
#define IslandMapHeight 80       // Authored tile rows in IslandMap.tmx.
#define GroundMapStride 128     // Row stride and height of the water-padded render grid.
#define IslandLandmarkSlots 80   // Maximum number of nonempty landmark markers.


// =========================================================
//      DATA TYPES FOR THE ISLAND MAP
// =========================================================


// Material IDs match the four base regions in the terrain atlas.
enum TerrainMaterials
{
    RegionGrass,
    RegionAsphalt,
    RegionSand,
    RegionWater,
    TerrainMaterialCount    // Number of consecutive material IDs.
};

// Upright sprite with an atlas region and a ground anchor in world units.
struct WorldLandmark
{
    int Region;             // Sprite region selected by the marker.
    float WorldX, WorldZ;   // Ground anchor in world coordinates.
};


// =========================================================
//      GLOBAL VARIABLES FOR THE ISLAND MAP
// =========================================================


// Padded material grid shared by both ground passes.
extern int[GroundMapStride * GroundMapStride] GroundMaterialMap;
extern int HorizonLandMinX, HorizonLandMinZ; // First column and row containing land.
extern int HorizonLandMaxX, HorizonLandMaxZ; // Exclusive end of the columns and rows containing land.
extern WorldLandmark[IslandLandmarkSlots] IslandLandmarks; // Compact list in map order.
extern int[IslandMapHeight + 1] LandmarkRowStarts; // First anchor per row and final count.


// =========================================================
//      MAIN FUNCTION TO PREPARE THE ISLAND MAP
// =========================================================


// Validate the embedded layers and prepare the grid and landmark anchors.
void PrepareIslandMap();


// *********************************************************
    // end include guard
    #endif
// *********************************************************
