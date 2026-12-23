"""Rebuild sdk/plush_data.json after editing plushmotion/data/*.json"""
import json, os
H = os.path.dirname(os.path.abspath(__file__)); D = os.path.join(H, "..", "plushmotion", "data")
def r(n):
    with open(os.path.join(D, n + ".json"), encoding="utf-8") as f: return json.load(f)
with open(os.path.join(H, "plush_data.json"), "w", encoding="utf-8") as f: json.dump({n: r(n) for n in ("controls", "actions", "emotions")}, f, separators=(",", ":"))
print("wrote sdk/plush_data.json")
