// Shared camera and texture definitions for the renderer modules.
#ifndef MODE7_DEMO_H
#define MODE7_DEMO_H

// Equal focal lengths keep both axes in the same pixel units.
#define Focal 320.0             // Focal length in pixels on both screen axes.
#define CameraHeight 2.0        // Elevation above the flat ground in world units.
#define Horizon 134             // Screen row where the ground plane vanishes.

// Texture order matches the cartridge definition in Mode7Demo.xml.
enum Textures
{
    TextureTerrain,
    TextureBackground
};

// The landmark renderer uses the same camera as the ground passes.
extern float CameraX, CameraZ; // Camera position in tile units.
extern float YawSine, YawCosine; // Sine and cosine of the camera heading.

// Ease from zero to one between two bounds for distance and screen-row fades.
float SmoothWeight(float value, float first, float last);

#endif
