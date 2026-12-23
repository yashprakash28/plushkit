#define GLAD_GL_IMPLEMENTATION
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <cstddef>
#include <cstdio>
#include <string>
#include "render.h"

namespace px {

namespace {

const char* kVertex = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNrm;
layout(location=2) in vec2 aUv;
layout(location=3) in vec3 aColor;
layout(location=4) in ivec4 aJoints;
layout(location=5) in vec4 aWeights;
uniform mat4 uBones[30];
uniform mat4 uViewProj;
uniform mat4 uLightVP;
uniform float uShell;      // 0 = the skin itself, up to 1 = tip of the fur
uniform float uFurLength;
out vec3 vWorld; out vec3 vNrm; out vec2 vUv; out vec3 vColor; out vec3 vRest; out vec4 vShadow;
void main() {
    mat4 skin = uBones[aJoints.x] * aWeights.x + uBones[aJoints.y] * aWeights.y
              + uBones[aJoints.z] * aWeights.z + uBones[aJoints.w] * aWeights.w;
    vec4 w = skin * vec4(aPos, 1.0);
    vec3 n = normalize(mat3(skin) * aNrm);
    w.xyz += n * (uShell * uFurLength);
    vWorld = w.xyz; vNrm = n; vUv = aUv; vColor = aColor; vRest = aPos;
    vShadow = uLightVP * w;
    gl_Position = uViewProj * w;
}
)";

const char* kFragment = R"(#version 330 core
in vec3 vWorld; in vec3 vNrm; in vec2 vUv; in vec3 vColor; in vec3 vRest; in vec4 vShadow;
uniform sampler2D uTex;
uniform sampler2DShadow uShadowMap;
uniform vec3 uEye;
uniform vec3 uLightDir;
uniform int uSurface;      // 0 plush, 1 glossy, 2 matte
uniform float uShell;
uniform float uFurDensity;
out vec4 frag;
float hash(vec3 p) { p = fract(p * 0.3183099 + 0.1); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float shadow() {
    vec3 p = vShadow.xyz / vShadow.w * 0.5 + 0.5;
    if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z > 1.0) return 1.0;
    float bias = 0.0025;
    float s = 0.0;
    vec2 texel = 1.0 / vec2(textureSize(uShadowMap, 0));
    for (int x = -2; x <= 2; ++x) for (int y = -2; y <= 2; ++y)
        s += texture(uShadowMap, vec3(p.xy + vec2(x, y) * texel * 1.4, p.z - bias));
    return s / 25.0;
}
void main() {
    // fur shells: keep only the "strands" that reach this far out
    if (uShell > 0.0) {
        vec3 cell = vRest * uFurDensity;
        float strand = hash(floor(cell));
        vec3 f = fract(cell) - 0.5;
        float reach = 0.25 + 0.75 * strand;                 // strands have different lengths
        if (uShell > reach) discard;
        if (dot(f, f) > 0.30 * (1.0 - uShell / reach) + 0.02) discard;   // and taper to a point
    }
    vec3 albedo = pow(vColor * texture(uTex, vUv).rgb, vec3(2.2));
    vec3 N = normalize(vNrm);
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(uEye - vWorld);
    vec3 L = normalize(uLightDir);
    float ndl = dot(N, L);
    float sh = shadow();
    vec3 sky = vec3(0.62, 0.66, 0.74), bounce = vec3(0.42, 0.36, 0.30);
    vec3 ambient = mix(bounce, sky, N.y * 0.5 + 0.5) * 0.62;
    vec3 key = vec3(1.0, 0.95, 0.86) * 1.05;
    vec3 color;
    if (uSurface == 0) {
        float wrap = clamp((ndl + 0.45) / 1.45, 0.0, 1.0);          // soft fabric lets light wrap round
        float weave = 0.93 + 0.14 * hash(floor(vRest * 260.0));      // fine speckle so it reads as cloth
        albedo *= weave;
        float depth = uShell > 0.0 ? 0.62 + 0.38 * uShell : 0.80;    // fur is darker near the skin
        color = albedo * depth * (ambient + key * wrap * mix(0.45, 1.0, sh));
        float rim = pow(1.0 - max(dot(N, V), 0.0), 2.6);
        color += (albedo * 0.5 + 0.12) * rim * 0.55 * mix(0.6, 1.0, sh);   // fuzzy edge glow
    } else if (uSurface == 1) {
        vec3 H = normalize(L + V);
        float spec = pow(max(dot(N, H), 0.0), 70.0);
        float fres = pow(1.0 - max(dot(N, V), 0.0), 4.0);
        color = albedo * (ambient + key * max(ndl, 0.0)) + vec3(1.0) * spec * 0.9 + sky * fres * 0.25;
    } else {
        color = albedo * (ambient + key * clamp(ndl * 0.5 + 0.5, 0.0, 1.0) * 0.7);
    }
    frag = vec4(pow(color, vec3(1.0 / 2.2)), 1.0);
}
)";

const char* kShadowFragment = R"(#version 330 core
in vec3 vWorld; in vec3 vNrm; in vec2 vUv; in vec3 vColor; in vec3 vRest; in vec4 vShadow;
void main() {}
)";

const char* kGroundVertex = R"(#version 330 core
layout(location=0) in vec3 aPos;
uniform mat4 uViewProj; uniform mat4 uLightVP;
out vec3 vWorld; out vec4 vShadow;
void main() { vWorld = aPos; vShadow = uLightVP * vec4(aPos, 1.0); gl_Position = uViewProj * vec4(aPos, 1.0); }
)";

const char* kGroundFragment = R"(#version 330 core
in vec3 vWorld; in vec4 vShadow;
uniform sampler2DShadow uShadowMap;
uniform vec3 uBackground; uniform vec3 uFloor; uniform vec3 uCentre;
out vec4 frag;
void main() {
    vec3 p = vShadow.xyz / vShadow.w * 0.5 + 0.5;
    float s = 1.0;
    if (p.x > 0.0 && p.x < 1.0 && p.y > 0.0 && p.y < 1.0 && p.z < 1.0) {
        s = 0.0;
        vec2 texel = 1.0 / vec2(textureSize(uShadowMap, 0));
        for (int x = -3; x <= 3; ++x) for (int y = -3; y <= 3; ++y)
            s += texture(uShadowMap, vec3(p.xy + vec2(x, y) * texel * 2.2, p.z - 0.002));
        s /= 49.0;
    }
    float d = length(vWorld.xz - uCentre.xz);
    vec3 color = mix(uFloor, uBackground, smoothstep(0.6, 3.2, d));
    color *= mix(0.66, 1.0, s);
    frag = vec4(color, 1.0);
}
)";

const char* kLineVertex = R"(#version 330 core
layout(location=0) in vec3 aPos;
uniform mat4 uViewProj;
void main() { gl_Position = uViewProj * vec4(aPos, 1.0); }
)";
const char* kLineFragment = R"(#version 330 core
uniform vec3 uColor; out vec4 frag;
void main() { frag = vec4(uColor, 1.0); }
)";

unsigned compile(const char* vs, const char* fs, std::string* err) {
    auto one = [&](GLenum type, const char* src) {
        unsigned s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        int ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) { char log[2048]; glGetShaderInfoLog(s, sizeof log, nullptr, log); if (err) *err += log; }
        return s;
    };
    unsigned v = one(GL_VERTEX_SHADER, vs), f = one(GL_FRAGMENT_SHADER, fs), p = glCreateProgram();
    glAttachShader(p, v); glAttachShader(p, f);
    glLinkProgram(p);
    int ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { char log[2048]; glGetProgramInfoLog(p, sizeof log, nullptr, log); if (err) *err += log; }
    glDeleteShader(v); glDeleteShader(f);
    return p;
}

Vec3 lightDirection() { return normalize(Vec3(-.45f, 1.0f, .75f)); }

Mat4 lightMatrix(Vec3 centre) {
    Vec3 dir = lightDirection();
    Vec3 focus = centre + Vec3(0, .55f, 0);
    return ortho(-1.25f, 1.25f, -1.25f, 1.25f, .1f, 8.f) * lookAt(focus + dir * 4.f, focus, {0, 1, 0});
}

}  // namespace

bool Renderer::init(std::string* err) {
    if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress)) { if (err) *err = "could not load OpenGL 3.3"; return false; }
    std::string log;
    program_ = compile(kVertex, kFragment, &log);
    shadowProgram_ = compile(kVertex, kShadowFragment, &log);
    groundProgram_ = compile(kGroundVertex, kGroundFragment, &log);
    lineProgram_ = compile(kLineVertex, kLineFragment, &log);
    if (!log.empty()) { if (err) *err = "shader error: " + log; return false; }

    glGenTextures(1, &shadowTex_);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, kShadowSize, kShadowSize, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    float border[4] = {1, 1, 1, 1};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glGenFramebuffers(1, &shadowFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTex_, 0);
    glDrawBuffer(GL_NONE); glReadBuffer(GL_NONE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    const float g = 8;
    const float quad[] = {-g, 0, -g, g, 0, -g, g, 0, g, -g, 0, -g, g, 0, g, -g, 0, g};
    glGenVertexArrays(1, &groundVao_); glGenBuffers(1, &groundVbo_);
    glBindVertexArray(groundVao_); glBindBuffer(GL_ARRAY_BUFFER, groundVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
    glGenVertexArrays(1, &lineVao_); glGenBuffers(1, &lineVbo_);
    glBindVertexArray(lineVao_); glBindBuffer(GL_ARRAY_BUFFER, lineVbo_);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
    glBindVertexArray(0);
    const uint8_t white[4] = {255, 255, 255, 255};
    whiteTex_ = makeTexture(white, 1, 1);
    return true;
}

unsigned Renderer::makeTexture(const uint8_t* rgba, int w, int h) {
    unsigned t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

void Renderer::deleteTexture(unsigned tex) {
    if (tex) glDeleteTextures(1, &tex);
}

void Renderer::upload(Character& ch) {
    release(ch);
    for (auto& img : ch.images) ch.textures.push_back(img.rgba.empty() ? 0 : makeTexture(img.rgba.data(), img.w, img.h));
    for (auto& p : ch.parts) {
        if (p.verts.empty()) continue;
        glGenVertexArrays(1, &p.vao); glGenBuffers(1, &p.vbo); glGenBuffers(1, &p.ebo);
        glBindVertexArray(p.vao);
        glBindBuffer(GL_ARRAY_BUFFER, p.vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(p.verts.size() * sizeof(Vertex)), p.verts.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, p.ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(p.indices.size() * 4), p.indices.data(), GL_STATIC_DRAW);
        const GLsizei stride = sizeof(Vertex);
        glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(Vertex, pos));
        glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(Vertex, nrm));
        glEnableVertexAttribArray(2); glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(Vertex, u));
        glEnableVertexAttribArray(3); glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(Vertex, r));
        glEnableVertexAttribArray(4); glVertexAttribIPointer(4, 4, GL_UNSIGNED_BYTE, stride, (void*)offsetof(Vertex, joints));
        glEnableVertexAttribArray(5); glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(Vertex, weights));
    }
    glBindVertexArray(0);
}

void Renderer::release(Character& ch) {
    for (auto& p : ch.parts) {
        if (p.vao) glDeleteVertexArrays(1, &p.vao);
        if (p.vbo) glDeleteBuffers(1, &p.vbo);
        if (p.ebo) glDeleteBuffers(1, &p.ebo);
        p.vao = p.vbo = p.ebo = 0;
    }
    for (unsigned t : ch.textures) deleteTexture(t);
    ch.textures.clear();
}

void Renderer::destroy(Target& t) {
    if (t.msaaFbo) glDeleteFramebuffers(1, &t.msaaFbo);
    if (t.fbo) glDeleteFramebuffers(1, &t.fbo);
    if (t.msaaColor) glDeleteRenderbuffers(1, &t.msaaColor);
    if (t.msaaDepth) glDeleteRenderbuffers(1, &t.msaaDepth);
    if (t.color) glDeleteTextures(1, &t.color);
    t = Target{};
}

void Renderer::resize(Target& t, int w, int h) {
    w = std::max(w, 16); h = std::max(h, 16);
    if (t.w == w && t.h == h && t.fbo) return;
    destroy(t);
    t.w = w; t.h = h;
    glGenFramebuffers(1, &t.msaaFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.msaaFbo);
    glGenRenderbuffers(1, &t.msaaColor);
    glBindRenderbuffer(GL_RENDERBUFFER, t.msaaColor);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, t.msaaColor);
    glGenRenderbuffers(1, &t.msaaDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, t.msaaDepth);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH_COMPONENT24, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t.msaaDepth);
    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glGenTextures(1, &t.color);
    glBindTexture(GL_TEXTURE_2D, t.color);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.color, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Renderer::clear(Target& t, Vec3 c) {
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glViewport(0, 0, t.w, t.h);
    glClearColor(c.x, c.y, c.z, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Renderer::beginScreen(int w, int h, Vec3 c) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, w, h);
    glClearColor(c.x, c.y, c.z, 1);
    glClear(GL_COLOR_BUFFER_BIT);
}

void Renderer::beginTarget(Target& t, Vec3 c) {
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glViewport(0, 0, t.w, t.h);
    glClearColor(c.x, c.y, c.z, 1);
    glClear(GL_COLOR_BUFFER_BIT);
}

void Renderer::drawParts(const Character& ch, unsigned program, bool shadowPass, bool fur) {
    int locSurface = glGetUniformLocation(program, "uSurface"), locShell = glGetUniformLocation(program, "uShell");
    for (auto& p : ch.parts) {
        if (!p.vao) continue;
        glBindVertexArray(p.vao);
        if (!shadowPass) {
            glUniform1i(locSurface, (int)p.surface);
            unsigned tex = p.image >= 0 && p.image < (int)ch.textures.size() && ch.textures[p.image] ? ch.textures[p.image] : whiteTex_;
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, tex);
        }
        glUniform1f(locShell, 0);
        glDrawElements(GL_TRIANGLES, (GLsizei)p.indices.size(), GL_UNSIGNED_INT, nullptr);
        if (fur && !shadowPass && p.surface == Surface::Plush) {
            const int shells = 12;
            for (int s = 1; s <= shells; ++s) {
                glUniform1f(locShell, (float)s / shells);
                glDrawElements(GL_TRIANGLES, (GLsizei)p.indices.size(), GL_UNSIGNED_INT, nullptr);
            }
        }
    }
    glBindVertexArray(0);
}

void Renderer::draw(Target& t, const Character& ch, const Skin& skin, const Camera& cam, const RenderOptions& opt) {
    Vec3 centre(skin[ROOT].at(0, 3), 0, skin[ROOT].at(2, 3));
    Mat4 lightVP = lightMatrix(centre);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    // 1. shadow map
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
    glViewport(0, 0, kShadowSize, kShadowSize);
    glClear(GL_DEPTH_BUFFER_BIT);
    glUseProgram(shadowProgram_);
    glUniformMatrix4fv(glGetUniformLocation(shadowProgram_, "uBones"), BONE_COUNT, GL_FALSE, skin[0].m);
    glUniformMatrix4fv(glGetUniformLocation(shadowProgram_, "uViewProj"), 1, GL_FALSE, lightVP.m);
    glUniformMatrix4fv(glGetUniformLocation(shadowProgram_, "uLightVP"), 1, GL_FALSE, lightVP.m);
    glUniform1f(glGetUniformLocation(shadowProgram_, "uFurLength"), 0);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.f, 4.f);
    drawParts(ch, shadowProgram_, true, false);
    glDisable(GL_POLYGON_OFFSET_FILL);

    // 2. the picture
    float yaw = rad(cam.yaw), pitch = rad(cam.pitch);
    Vec3 eye = cam.target + Vec3(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)) * cam.distance;
    Mat4 viewProj = perspective(cam.fov, (float)t.w / (float)t.h, .05f, 40.f) * lookAt(eye, cam.target, {0, 1, 0});
    glBindFramebuffer(GL_FRAMEBUFFER, t.msaaFbo);
    glViewport(0, 0, t.w, t.h);
    glClearColor(opt.background.x, opt.background.y, opt.background.z, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);

    if (opt.ground) {
        glUseProgram(groundProgram_);
        glUniformMatrix4fv(glGetUniformLocation(groundProgram_, "uViewProj"), 1, GL_FALSE, viewProj.m);
        glUniformMatrix4fv(glGetUniformLocation(groundProgram_, "uLightVP"), 1, GL_FALSE, lightVP.m);
        glUniform1i(glGetUniformLocation(groundProgram_, "uShadowMap"), 1);
        glUniform3f(glGetUniformLocation(groundProgram_, "uBackground"), opt.background.x, opt.background.y, opt.background.z);
        glUniform3f(glGetUniformLocation(groundProgram_, "uFloor"), opt.floorTint.x, opt.floorTint.y, opt.floorTint.z);
        glUniform3f(glGetUniformLocation(groundProgram_, "uCentre"), 0, 0, 0);
        glBindVertexArray(groundVao_);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }

    glUseProgram(program_);
    glUniformMatrix4fv(glGetUniformLocation(program_, "uBones"), BONE_COUNT, GL_FALSE, skin[0].m);
    glUniformMatrix4fv(glGetUniformLocation(program_, "uViewProj"), 1, GL_FALSE, viewProj.m);
    glUniformMatrix4fv(glGetUniformLocation(program_, "uLightVP"), 1, GL_FALSE, lightVP.m);
    glUniform1i(glGetUniformLocation(program_, "uTex"), 0);
    glUniform1i(glGetUniformLocation(program_, "uShadowMap"), 1);
    glUniform3f(glGetUniformLocation(program_, "uEye"), eye.x, eye.y, eye.z);
    Vec3 L = lightDirection();
    glUniform3f(glGetUniformLocation(program_, "uLightDir"), L.x, L.y, L.z);
    glUniform1f(glGetUniformLocation(program_, "uFurLength"), .013f * ch.rig.height);
    glUniform1f(glGetUniformLocation(program_, "uFurDensity"), 300.f / ch.rig.height);
    drawParts(ch, program_, false, opt.fur);

    if (opt.skeleton) {
        std::vector<float> lines;
        for (int b = 1; b < EYE_L; ++b) {
            Vec3 a = transformPoint(skin[b], ch.rig.rest[b]), e = transformPoint(skin[b], ch.rig.boneEnd(b));
            for (Vec3 p : {a, e}) { lines.push_back(p.x); lines.push_back(p.y); lines.push_back(p.z); }
        }
        glDisable(GL_DEPTH_TEST);
        glUseProgram(lineProgram_);
        glUniformMatrix4fv(glGetUniformLocation(lineProgram_, "uViewProj"), 1, GL_FALSE, viewProj.m);
        glUniform3f(glGetUniformLocation(lineProgram_, "uColor"), .1f, .55f, .95f);
        glBindVertexArray(lineVao_);
        glBindBuffer(GL_ARRAY_BUFFER, lineVbo_);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(lines.size() * 4), lines.data(), GL_STREAM_DRAW);
        glLineWidth(2);
        glDrawArrays(GL_LINES, 0, (GLsizei)(lines.size() / 3));
        glEnable(GL_DEPTH_TEST);
    }
    glBindVertexArray(0);

    // 3. resolve the anti-aliased picture into the texture the UI shows
    glBindFramebuffer(GL_READ_FRAMEBUFFER, t.msaaFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, t.fbo);
    glBlitFramebuffer(0, 0, t.w, t.h, 0, 0, t.w, t.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
}

std::vector<uint8_t> Renderer::readPixels(Target& t) {
    std::vector<uint8_t> raw((size_t)t.w * t.h * 4), out(raw.size());
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, t.w, t.h, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    for (int y = 0; y < t.h; ++y) std::copy(raw.begin() + (size_t)y * t.w * 4, raw.begin() + (size_t)(y + 1) * t.w * 4, out.begin() + (size_t)(t.h - 1 - y) * t.w * 4);
    return out;
}

}  // namespace px
