# TV integration

Two ways, use either:

1. **Play files.** Load `model.glb` and its clips in any engine that supports glTF skinning.
2. **Live runtime (recommended).** `sdk/cpp` turns a small script into a pose every frame, on the device. Blending, breathing, blinking and idle behaviour are included, so the character is never frozen.

        plush_handle* h = plush_create(data_json, rig_json, 1);   // contents of sdk/plush_data.json and rig.json
        plush_play(h, script_json);                                // "script" from POST /v1/motions
        const float* p = plush_update(h, dt);                      // per joint: position 3, rotation xyzw 4, scale 3

Copy each joint's values to the glTF node with the same name (`plush_joint_name`). Call `plush_play` at any time, the motion blends by itself. Only pass scripts returned by the server: it validates them, the C++ side only checks structure.

Build: `cmake -S sdk/cpp -B build && cmake --build build --config Release`, or add the two source files to your Tizen native project. Compiled and tested here with g++ on Linux x64. Not yet built with the Tizen toolchain or MSVC, or run on a TV.

Measured on a cloud x64 CPU: about 11 microseconds a frame. The C++ and Python poses match to better than 0.000001.

**Triangle budget:** a preset has about 37,000 body triangles plus 80,000 for the fur strands. For TV, drop the mesh named `fuzz` and use shell fur in your shader, or lower the strand count.
