# REST API

Base URL `http://127.0.0.1:8760`. JSON in, JSON out. Errors are `{"error": "..."}` with 400, 401, 404, 413, 415 or 500.

The server listens only on this PC. To share it: set `PLUSH_TOKEN`, start with `--host 0.0.0.0`, and send `Authorization: Bearer <token>`. The browser studio does not send a token, so use the API directly in that mode. Put HTTPS and rate limits in front of it. It is a POC server, not a production one.

| Method and path | Purpose |
|---|---|
| `GET /v1/health` | What is connected |
| `GET /v1/vocabulary` | Emotions, actions and controls |
| `GET /v1/characters` | Approved characters. `?all=1` includes the rest |
| `GET /v1/characters/{id}/model.glb` | Mesh, skeleton and looping clips |
| `GET /v1/characters/{id}/rig.json` | Rig for the C++ runtime |
| `POST /v1/motions` | Prompt to motion |
| `POST /v1/jobs` | Start creating a character |
| `GET /v1/jobs/{id}` | Progress, log, result |
| `POST /v1/characters/{id}/review` | `{"approve": true}` |

## POST /v1/motions

    {"character": "bear", "prompt": "sulking because nobody played", "seed": 1}

Use `"script"` instead of `"prompt"` to play a script you already have. `"format"`:

- `json` (default): script plus 30 fps tracks for each joint
- `glb`: an animation-only GLB
- `script`: only the script. **Use this for TV**: a few hundred bytes, played by the C++ runtime

## POST /v1/jobs

    {"name": "Mochi", "prompt": "white bunny", "image_base64": "...", "mesh_base64": "...", "seed": 1, "face": true}

Give a prompt, an image or a GLB. Poll the job until `needs_review` or `failed`, then post the review. Set `face` to false when the mesh already has a painted face.
