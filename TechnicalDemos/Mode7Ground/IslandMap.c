// *********************************************************
    // include Vircon32 standard headers
    #include "video.h"
    #include "math.h"
    #include "misc.h"
    
    // include project headers
    #include "Landmarks.h"
    #include "IslandMap.h"
// *********************************************************


// =========================================================
//      GLOBAL VARIABLES FOR THE ISLAND MAP
// =========================================================


// Tile IDs are stored in row-major order by tiled2vircon. The first GID
// becomes zero, so ground materials are 0 through 3 and markers are 4 through 11.
embedded int[IslandMapWidth * IslandMapHeight] GroundTiles = "obj/Ground.vmap";
embedded int[IslandMapWidth * IslandMapHeight] LandmarkTiles = "obj/Landmarks.vmap";

// Both ground passes share this grid. Padding lets the sampler use a 128-word stride.
int[GroundMapStride * GroundMapStride] GroundMaterialMap;

int HorizonLandMinX, HorizonLandMinZ; // First column and row containing any land.
int HorizonLandMaxX, HorizonLandMaxZ; // Exclusive end of the columns and rows containing land.

WorldLandmark[IslandLandmarkSlots] IslandLandmarks; // Compact list of markers in map order.
int[IslandMapHeight + 1] LandmarkRowStarts; // First index at each row, with a final count entry.


// =========================================================
//      FUNCTIONS TO IMPORT THE ISLAND MAP
// =========================================================


// Display an import error and stop so invalid map data never reaches the renderer.
void ShowIslandMapError( int* message )
{
    // Keep an invalid map from reaching the renderer and show the reason on screen.
    clear_screen(color_black);
    set_multiply_color(color_white);
    print_at(24, 24, "ISLAND MAP IMPORT ERROR");
    print_at(24, 48, message);
    exit();
}

// ---------------------------------------------------------

// Validate the embedded tile layers and build the padded ground grid and landmark index.
void PrepareIslandMap()
{
    // Start with all water, then copy and validate the exported ground cells.
    memset(&GroundMaterialMap[0], RegionWater, GroundMapStride * GroundMapStride);
    HorizonLandMinX = IslandMapWidth;
    HorizonLandMinZ = IslandMapHeight;
    int* groundTile = &GroundTiles[0];
    int* markerTile = &LandmarkTiles[0];
    int landmarkCount = 0;
    
    for( int tileRow = 0; tileRow < IslandMapHeight; tileRow++ )
    {
        LandmarkRowStarts[tileRow] = landmarkCount;
        int* renderTile = &GroundMaterialMap[tileRow * GroundMapStride];
        
        for( int tileColumn = 0; tileColumn < IslandMapWidth; tileColumn++ )
        {
            // Track the land bounds so the horizon pass can skip open-water samples.
            int material = *groundTile++;
            
            if( material < RegionGrass || material > RegionWater )
              ShowIslandMapError( "Invalid material in the Ground layer." );
            
            *renderTile++ = material;
            
            if( material != RegionWater )
            {
                HorizonLandMinX = min(HorizonLandMinX, tileColumn);
                HorizonLandMinZ = min(HorizonLandMinZ, tileRow);
                HorizonLandMaxX = max(HorizonLandMaxX, tileColumn + 1);
                HorizonLandMaxZ = tileRow + 1;
            }
            
            // Only nonempty markers need a record. Their anchors sit at tile centers.
            int marker = *markerTile++;
            if( marker == 0) continue;
            
            if( marker < FirstLandmarkMarker || marker > FirstLandmarkMarker + LandmarkTypeCount - 1 )
              ShowIslandMapError( "Invalid tile in the Landmarks layer." );
            
            if( material != RegionGrass && material != RegionSand )
              ShowIslandMapError("Landmarks must be on grass or sand.");
            
            if( landmarkCount == IslandLandmarkSlots )
              ShowIslandMapError("Too many landmarks. The limit is 80.");
            
            WorldLandmark* landmark = &IslandLandmarks[landmarkCount++];
            landmark->Region = marker - (FirstLandmarkMarker - RegionLighthouse);
            landmark->WorldX = tileColumn + 0.5;
            landmark->WorldZ = tileRow + 0.5;
        }
        
        // Spread the one-time import across console frames to stay within the CPU budget.
        if( (tileRow & 15) == 15 && tileRow + 1 < IslandMapHeight )
          end_frame();
    }
    
    LandmarkRowStarts[IslandMapHeight] = landmarkCount;
}
