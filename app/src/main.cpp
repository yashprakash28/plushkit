// Entry point. With no arguments it opens the studio. A few command-line modes exist for
// testing and for making pictures without a window:
//   PlushStudio --shot out.png [--species bear] [--script file.json] [--t 1.5] [--size 900x900]
#include <GLFW/glfw3.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include "stb_image_write.h"
#include "character.h"
#include "fit.h"
#include "http.h"
#include "motion.h"
#include "render.h"
#include "studio.h"

using namespace px;

int runStudio(int argc, char** argv);  // app.cpp

static int shotMode(std::map<std::string, std::string>& a) {
    if (!glfwInit()) return 2;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* win = glfwCreateWindow(64, 64, "shot", nullptr, nullptr);
    if (!win) { std::fprintf(stderr, "no OpenGL 3.3 window\n"); return 2; }
    glfwMakeContextCurrent(win);
    Renderer r;
    std::string err;
    if (!r.init(&err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }

    Character ch;
    std::string glb = a["--glb"];
    if (a.count("--fit")) {
        if (!loadRawGlb(ch, a["--fit"], &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        if (!err.empty()) std::fprintf(stderr, "note: %s\n", err.c_str());
        FitOptions fo; FitReport rep;
        fo.flipFront = a.count("--flip") > 0;
        fo.addFace = !a.count("--noface");
        if (!autoFit(ch, fo, rep)) { std::fprintf(stderr, "fit failed: %s\n", rep.error.c_str()); return 2; }
        for (auto& n : rep.notes) std::printf("fit note: %s\n", n.c_str());
        std::printf("fit: %s\n", rep.metrics.dump().c_str());
        if (a.count("--save")) saveCharacterGlb(ch, a["--save"], &err);
    } else if (!glb.empty()) {
        if (!loadCharacterGlb(ch, glb, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
    } else {
        buildPlushBody(speciesByName(a.count("--species") ? a["--species"] : "bear"), ch);
        computeSkinWeights(ch);
        addFace(ch);
    }
    r.upload(ch);

    int w = 900, h = 900;
    if (a.count("--size")) std::sscanf(a["--size"].c_str(), "%dx%d", &w, &h);
    Camera cam;
    if (a.count("--yaw")) cam.yaw = (float)std::atof(a["--yaw"].c_str());
    if (a.count("--pitch")) cam.pitch = (float)std::atof(a["--pitch"].c_str());
    if (a.count("--dist")) cam.distance = (float)std::atof(a["--dist"].c_str());
    RenderOptions opt;
    opt.fur = !a.count("--nofur");
    opt.skeleton = a.count("--skeleton") > 0;
    Target target;
    r.resize(target, w, h);

    Clip clip;
    bool haveClip = false;
    if (a.count("--script")) {
        json s;
        if (!extractJson(px::readFile(a["--script"]), s)) { std::fprintf(stderr, "no JSON object in %s\n", a["--script"].c_str()); return 3; }
        ScriptCheck chk = validateScript(s);
        for (auto& p : chk.problems) std::fprintf(stderr, "problem: %s\n", p.c_str());
        for (auto& p : chk.notes) std::fprintf(stderr, "note: %s\n", p.c_str());
        if (!chk.problems.empty()) return 3;
        clip = bakeScript(ch.rig, chk.clean);
        haveClip = true;
        std::printf("clip: %.1f s, %zu keys\n", clip.duration(), chk.clean["keys"].size());
    } else if (a.count("--clipjson")) {  // a clip saved by the app, with baked frames
        json j = json::parse(px::readFile(a["--clipjson"]), nullptr, false);
        if (!j.is_object() || !j.contains("frames")) { std::fprintf(stderr, "no frames in clip file\n"); return 3; }
        for (auto& row : j["frames"]) {
            Pose pose;
            for (int b = 0; b < BONE_COUNT; ++b) {
                auto v = [&](int k) { return row[b * 10 + k].get<float>(); };
                pose[b].t = {v(0), v(1), v(2)}; pose[b].r = {v(3), v(4), v(5), v(6)}; pose[b].s = {v(7), v(8), v(9)};
            }
            clip.frames.push_back(pose);
        }
        haveClip = true;
        std::printf("clip: %.1f s\n", clip.duration());
    } else if (a.count("--bvh")) {
        if (!retargetBvh(px::readFile(a["--bvh"]), ch.rig, clip, &err)) { std::fprintf(stderr, "bvh: %s\n", err.c_str()); return 3; }
        haveClip = true;
        std::printf("bvh clip: %.1f s\n", clip.duration());
    }
    auto poseAt = [&](float t) {
        if (a.count("--rest")) return ch.rig.restPose();
        return haveClip ? clip.sample(t) : solvePose(ch.rig, restControls(), t);
    };
    int sheet = a.count("--sheet") ? std::atoi(a["--sheet"].c_str()) : 0;
    if (sheet > 0 && haveClip) {
        // a contact sheet: frames evenly spaced over the clip, in reading order
        int cols = a.count("--cols") ? std::atoi(a["--cols"].c_str()) : 6, rows = (sheet + cols - 1) / cols;
        std::vector<uint8_t> all((size_t)cols * w * rows * h * 4, 255);
        for (int i = 0; i < sheet; ++i) {
            Skin skin;
            ch.rig.skinMatrices(poseAt(clip.duration() * (float)i / (float)(sheet - 1)), skin);
            r.draw(target, ch, skin, cam, opt);
            auto px = r.readPixels(target);
            for (int y = 0; y < h; ++y)
                std::copy(px.begin() + (size_t)y * w * 4, px.begin() + (size_t)(y + 1) * w * 4, all.begin() + ((size_t)((i / cols) * h + y) * cols * w + (size_t)(i % cols) * w) * 4);
        }
        stbi_write_png(a["--shot"].c_str(), cols * w, rows * h, 4, all.data(), cols * w * 4);
    } else {
        Skin skin;
        ch.rig.skinMatrices(poseAt(a.count("--t") ? (float)std::atof(a["--t"].c_str()) : 0), skin);
        r.draw(target, ch, skin, cam, opt);
        auto px = r.readPixels(target);
        stbi_write_png(a["--shot"].c_str(), w, h, 4, px.data(), w * 4);
    }
    std::printf("wrote %s (%zu triangles)\n", a["--shot"].c_str(), ch.triangles());
    glfwTerminate();
    return 0;
}

int main(int argc, char** argv) {
    std::map<std::string, std::string> args;
    for (int i = 1; i < argc; ++i) {
        std::string k = argv[i];
        if (k.rfind("--", 0) == 0) {
            if (i + 1 < argc && std::strncmp(argv[i + 1], "--", 2) != 0) args[k] = argv[++i];
            else args[k] = "1";
        }
    }
    if (args.count("--videoframes")) {  // test: pull frames out of a video file
        std::vector<Picture> frames; float seconds = 0; std::string err;
        if (!extractVideoFrames(args["--videoframes"], 8, frames, &seconds, &err)) { std::fprintf(stderr, "video: %s\n", err.c_str()); return 3; }
        for (size_t i = 0; i < frames.size(); ++i) writeFile(args["--out"] + std::to_string(i) + ".jpg", frames[i].bytes);
        std::printf("%zu frames, %.1f s\n", frames.size(), seconds);
        return 0;
    }
    if (args.count("--shot")) return shotMode(args);
    return runStudio(argc, argv);
}
