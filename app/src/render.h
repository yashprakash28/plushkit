// OpenGL 3.3 renderer. Kept light on purpose so it runs on integrated office graphics.
#pragma once
#include <cstdint>
#include <vector>
#include "character.h"

namespace px {

struct Camera {
    float yaw = 18, pitch = 8, distance = 3.7f;  // degrees, degrees, body heights
    Vec3 target{0, .50f, 0};
    float fov = 28;
};

// An off-screen picture we can draw into, show in the UI or read back.
struct Target {
    int w = 0, h = 0;
    unsigned msaaFbo = 0, msaaColor = 0, msaaDepth = 0;
    unsigned fbo = 0, color = 0;
};

struct RenderOptions {
    bool fur = true;
    bool ground = true;
    bool skeleton = false;
    Vec3 background{.925f, .895f, .860f};
    Vec3 floorTint{.885f, .845f, .800f};
};

class Renderer {
public:
    bool init(std::string* err);
    void upload(Character& ch);          // creates GPU buffers and textures
    void release(Character& ch);
    void resize(Target& t, int w, int h);
    void destroy(Target& t);
    void draw(Target& t, const Character& ch, const Skin& skin, const Camera& cam, const RenderOptions& opt);
    void clear(Target& t, Vec3 color);
    void beginScreen(int w, int h, Vec3 color);
    void beginTarget(Target& t, Vec3 color);       // draw straight into a target (no anti-aliasing)  // back to the window itself
    std::vector<uint8_t> readPixels(Target& t);  // RGBA, top row first
    unsigned makeTexture(const uint8_t* rgba, int w, int h);
    void deleteTexture(unsigned tex);

private:
    void drawParts(const Character& ch, unsigned program, bool shadowPass, bool fur);
    unsigned program_ = 0, shadowProgram_ = 0, groundProgram_ = 0, lineProgram_ = 0;
    unsigned shadowFbo_ = 0, shadowTex_ = 0;
    unsigned groundVao_ = 0, groundVbo_ = 0, lineVao_ = 0, lineVbo_ = 0, whiteTex_ = 0;
    static const int kShadowSize = 2048;
};

}  // namespace px
