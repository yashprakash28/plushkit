# Connecting a language model and the other AI services

Plush Studio has no AI service built in. Each job is a **role**, one row in `config/providers.json`. Change a row in **Settings**, or in the file, then restart.

| Role | What it does | Formats | Needed? |
|---|---|---|---|
| `llm` | Plans motions and their changes | `openai`, `anthropic`, `cli` | For animating |
| `vision` | Looks at a reference video | `openai`, `anthropic` | Optional. Empty = use `llm` |
| `mesh` | Builds the 3D model of a new character | `tripo` | For AI-made characters |
| `image` | Paints a concept picture before the 3D step | `openai`, `gemini` | Optional |

There are three ways to give the app a language model. Pick the one your office allows.

| You have | Use | Section |
|---|---|---|
| A public API key (Gemini, OpenAI, Anthropic) | The matching preset | [1](#1-a-public-api-key) |
| A key for an internal tool or gateway | An "Office gateway" preset | [2](#2-an-internal-tools-key) |
| No key, but a command-line AI tool you are signed in to | A "CLI" preset | [3](#3-no-key-a-command-line-tool) |

## Where keys live

The app looks for the key named in `key_env` in `config/keys.json`, then in an environment variable of that name. **Save key** in Settings writes `config/keys.json`. That file is git-ignored. Keys are never written to `providers.json`, logs or saved motions.

## 1. A public API key

1. Press **Settings**.
2. Under **Language model**, choose the service.
3. Paste the key, press **Save key**, then **Test**.
4. Press **Save and close**.

## 2. An internal tool's key

First find out four things from whoever runs the tool:

| Question | Example answer |
|---|---|
| Which request format does it accept? | "OpenAI chat completions" or "Anthropic messages" |
| What is the address? | `https://ai.office.example/v1` |
| What is the model called? | `office-large` |
| Which header carries the key? | `Authorization: Bearer <key>` is the usual one |

### In the app

1. Press **Settings**.
2. Under **Language model**, choose **Office gateway (OpenAI-compatible)**, or the Anthropic one.
3. Open **More (format, address, model)**.
4. **Address:** the address up to and including `/v1` for OpenAI format. For Anthropic format, the part before `/v1/messages`.
5. **Model:** the model name exactly as the tool calls it.
6. **Key name:** leave `OFFICE_LLM_KEY`, or any name you like.
7. Paste the key, press **Save key**, then **Test**. It should say "working".
8. Press **Save and close**.

### Or in the files

`config/providers.json`:

```json
"llm": {"api": "openai", "url": "https://ai.office.example/v1", "model": "office-large", "key_env": "OFFICE_LLM_KEY"}
```

`config/keys.json` (or set an environment variable `OFFICE_LLM_KEY` instead):

```json
{"OFFICE_LLM_KEY": "the key"}
```

### A tool with its own header or path

Two optional fields, in the file only:

| Field | Meaning |
|---|---|
| `headers` | Extra headers for every request. `{key}` is replaced by the key. If a header carries the key, the standard `Authorization` header is left out |
| `path` | Replaces the standard path (`/chat/completions`, or `/v1/messages`). An address that already ends with the standard path is used as it is |

```json
"llm": {"api": "openai",
        "url": "https://ai.office.example/openai/deployments/tv-ux",
        "path": "/chat/completions?api-version=THE-VERSION-YOUR-TOOL-NAMES",
        "headers": {"api-key": "{key}", "x-team": "tv-ux"},
        "model": "office-large", "key_env": "OFFICE_LLM_KEY"}
```

For the Anthropic format, `"auth": "bearer"` sends `Authorization: Bearer` instead of `x-api-key`. Other extras for that format: `max_tokens` (default 16000), `effort`, `version`, `fallbacks`.

If the tool speaks neither format, it needs a small adapter: copy `chatOpenAI` in `app/src/providers.cpp`, change the request and the place the reply text is read from, and add one line to `llmChat`.

## 3. No key: a command-line tool

For an office where API keys are not given out, but a command-line AI tool is installed and you are signed in to it.

**How it works:** for every request the app runs the command you give, hidden. The whole request goes to the tool's standard input. What the tool prints is the reply. The app has no key: the tool uses its own sign-in.

### Steps

1. Install the tool and sign in, by running it once in a terminal.
2. Check that it answers without a window. In a terminal:

       echo Say hello | gemini -p "Answer the request given on standard input."

3. In the app, press **Settings**.
4. Under **Language model**, choose **Gemini CLI (no key)**, **Codex CLI (no key)** or **Claude Code CLI (no key)**.
5. Press **Test**. It should say "working". A command-line tool takes longer to start than an API call.
6. Press **Save and close**.

To change the command, open **More** and edit **Command**.

### Or in the file

```json
"llm": {"api": "cli", "command": "gemini -p \"Answer the request given on standard input. Reply with the JSON object only.\"", "model": "", "key_env": ""}
```

| Field | Meaning |
|---|---|
| `command` | The command line. It is run through `cmd.exe`, so `.cmd` launchers work |
| `model` | Optional. Replaces `{model}` in the command, for example `gemini -m {model} -p "..."` |
| `key_env` | Leave empty. If you do set it and save a key, the tool gets the key as an environment variable of that name |
| `timeout` | Optional, seconds. Default 300 |

### The presets

| Preset | Command |
|---|---|
| Gemini CLI | `gemini -p "Answer the request given on standard input. Reply with the JSON object only."` |
| Codex CLI | `codex exec "Answer the request given on standard input. Reply with the JSON object only."` |
| Claude Code CLI | `claude -p "Answer the request given on standard input. Reply with the JSON object only."` |

These follow each tool's documentation for running without a window, as read in December 2026. **They were tested here with a stand-in tool, not with the real ones.** Flags change between versions: if Test fails, run the command in a terminal and adjust it.

### Limits

- **No reference video.** A command-line tool cannot be sent pictures. Connect a `vision` model for that.
- **Slower.** Each request starts the tool afresh.
- **The tool may act like an agent.** It runs in `library/.cli`, a folder that holds only the request and the reply, so it has nothing to look around in. Do not add flags that let it change files without asking.
- Any text around the reply is fine. The app picks the JSON object out of it, also when the tool wraps its answer as `{"response": "..."}`.

### If it fails

| Message | Likely cause |
|---|---|
| "The command printed no answer (exit code 9009)" | Windows cannot find the command. Give the full path, or check PATH |
| "The command printed no answer ... It said: ..." | The tool's own error follows. Often it is not signed in |
| "did not finish within 300 seconds" | It is waiting for a question on screen. Run it in a terminal to see |
| "did not produce usable Blender commands" | It answered, but not with a plan. Look at `library/.cli/reply.txt` |

## A 3D service that is not built in

3D services share no common format, so each needs a small adapter: copy `meshTripo` in `app/src/providers.cpp`, change its three calls (start, poll, download), and add one line to `generateMesh`. Whatever GLB comes back goes through the same automatic rigging.

## Blender

Animating needs Blender 4.2 or newer. The app looks in this order: the path in Settings, `tools/blender/blender.exe` next to the app, then the usual install folder. The portable zip from blender.org works: unzip it to `tools/blender`.
