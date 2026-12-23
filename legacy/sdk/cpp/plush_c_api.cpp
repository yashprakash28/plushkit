#define PLUSH_BUILD
#include "plush_c_api.h"
#include "plush_runtime.hpp"
struct plush_handle { plush::Runtime rt; };
static thread_local std::string err;
static_assert(sizeof(plush::Joint) == 40, "layout");
extern "C" {
plush_handle* plush_create(const char* d, const char* r, unsigned seed) { try { return new plush_handle{plush::Runtime(plush::Data::parse(d), plush::Rig::parse(r), seed)}; } catch (const std::exception& e) { err = e.what(); return nullptr; } }
int plush_play(plush_handle* h, const char* s) { try { h->rt.play(s); return 0; } catch (const std::exception& e) { err = e.what(); return 1; } }
int plush_joint_count(const plush_handle* h) { return (int)h->rt.rig().names.size(); }
const char* plush_joint_name(const plush_handle* h, int i) { return i < 0 || i >= plush_joint_count(h) ? "" : h->rt.rig().names[i].c_str(); }
const float* plush_update(plush_handle* h, double dt) { try { return h->rt.update(dt)[0].t; } catch (const std::exception& e) { err = e.what(); return nullptr; } }
int plush_done(const plush_handle* h) { return h->rt.done(); }
const char* plush_last_error(void) { return err.c_str(); }
void plush_destroy(plush_handle* h) { delete h; }
}
