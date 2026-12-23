# Connecting and swapping AI services

Plush Studio has no AI service built into the exe. Each job the app needs done is a **role**, and each role is one row in `config/providers.json`. Change a row and restart, or use the **Settings** tab, which edits the same file.

## The five roles

| Role | What it does in the app | Formats built in | Needed? |
|---|---|---|---|
| `llm` | Writes motion scripts and Blender commands | `anthropic`, `openai` | For free-form prompts |
| `vision` | Looks at rendered frames and reference videos | `anthropic`, `openai` | Optional. Empty = use `llm` |
| `mesh` | Builds the 3D model of a new character | `tripo` | For AI-made characters |
| `image` | Paints a concept picture before the 3D step | `openai`, `gemini` | Optional |
| `motion` | Text-to-motion model that returns BVH | `bvh-http` | Optional |

With nothing connected the app still runs: built-in shapes, built-in motions matched by keyword, GLB import and BVH import.

## One row

```json
"llm": {"api": "openai", "url": "https://gateway.example.com/v1", "model": "the-model-name", "key_env": "OFFICE_LLM_KEY"}
```

| Field | Meaning |
|---|---|
| `api` | The wire format, from the table above |
| `url` | Base address. For `openai` it is the part before `/chat/completions`. For `anthropic` it is the part before `/v1/messages` |
| `model` | The model name exactly as the service calls it |
| `key_env` | The **name** of the key, never the key itself |

## Where keys live

The app looks for the key named in `key_env` in two places, in this order:

1. `config/keys.json`, for example `{"OFFICE_LLM_KEY": "..."}`. The Settings tab writes this file when you press **Save key**.
2. An environment variable with the same name.

`config/keys.json` is git-ignored and is not included in the source zip. Keys are never written to `providers.json`, logs or saved motions.

## Swapping the language model

| You have | Set `api` | Set `url` | Notes |
|---|---|---|---|
| An Anthropic key | `anthropic` | `https://api.anthropic.com` | Default model is `claude-opus-5-5` |
| An OpenAI-compatible gateway (most company gateways) | `openai` | the gateway's `/v1` address | Any model the gateway offers |
| A gateway that speaks the Anthropic format | `anthropic` | the gateway address | Add `"auth": "bearer"` if it wants `Authorization: Bearer` |
| Ollama or another local server | `openai` | `http://127.0.0.1:11434/v1` | Leave `key_env` empty |

Optional extras for an `anthropic` row: `"max_tokens"` (default 16000), `"effort"` (`low` to `max`), `"version"` (the `anthropic-version` header), `"fallbacks": false` to stop the app asking Anthropic's own API to retry a declined request on a fallback model.

For reference videos and the "vision check", the model must accept pictures. If the language model does not, fill in the `vision` row with one that does.

## Adding a 3D service that is not built in

3D services share no common format, so each needs a small adapter. To add one:

1. Open `app/src/providers.cpp` and find `meshTripo`. Copy it, rename it, and change the three calls: start the task, poll it, download the GLB.
2. Add one line to `generateMesh` so your `api` name reaches your function.
3. Rebuild with `build.bat`.

The rest of the app does not change: whatever GLB comes back goes through the same automatic rigging.

## The motion model contract (`bvh-http`)

The app sends:

```
POST <url>
Content-Type: application/json
Authorization: Bearer <key>          (only if key_env is set)

{"prompt": "a slow, sleepy welcoming motion", "seconds": 6, "model": "<model>"}
```

The service may answer with any of these:

- the BVH text itself
- `{"bvh": "<BVH text>"}`
- `{"url": "<link to a .bvh file>"}`

The skeleton can be any human skeleton with recognisable joint names (Mixamo, SMPL, HumanML3D and similar). The app retargets by limb direction, so T-pose and A-pose rests both work.

No live motion service was available while building this, so this route was tested with motion-capture BVH files, not with a running service. The **Import a motion file (.bvh)** button in the Animate tab uses the same retargeting and needs no service.

## Blender

The "AI drives Blender" engine needs Blender 4.2 or newer. The app looks in this order: the path in Settings, `tools/blender/blender.exe` next to the app, then the usual install folder. The portable zip from blender.org works: unzip it to `tools/blender`. Nothing is installed.
