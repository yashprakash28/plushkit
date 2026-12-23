// plush_example plush_data.json rig.json script.json [frames] [seed]  -> one line per frame, 10 numbers per joint
#include "plush_runtime.hpp"
#include <chrono>
#include <cstdio>
int main(int n, char** a) { if (n < 4) { std::puts("usage: plush_example plush_data.json rig.json script.json [frames] [seed]"); return 2; }
  try { plush::Runtime rt(plush::Data::load(a[1]), plush::Rig::parse(plush::Data::read(a[2])), n > 5 ? std::atoi(a[5]) : 1); rt.play(plush::Data::read(a[3])); int F = n > 4 ? std::atoi(a[4]) : 90; double us = 0;
    for (int f = 0; f < F; ++f) { auto t0 = std::chrono::steady_clock::now(); auto& p = rt.update(1/30.); us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now()-t0).count(); for (auto& j : p) { for (float x : j.t) std::printf("%.7g ", x); for (float x : j.r) std::printf("%.7g ", x); for (float x : j.s) std::printf("%.7g ", x); } std::puts(""); }
    std::fprintf(stderr, "%.1f us per frame\n", us/F); } catch (const std::exception& e) { std::fprintf(stderr, "error: %s\n", e.what()); return 1; } }
