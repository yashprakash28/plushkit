# PlushKit (Plush Studio)

**Last updated:** 24 Dec 2026

| | |
|---|---|
| **What it is** | A native Windows app (C++) that makes plush characters from a prompt, keeps them in a library, and animates any of them from a prompt. Built as a proof of concept on how good AI-generated character motion can get |
| **Status** | prototype |
| **Owner of the work** | Yash. Built for a PoC at Yash's workplace: the concept was shared, no workplace code or data is in this folder |
| **Code** | GitHub: `yashprakash28/plushkit`. Animation work is on the branch `animation/iterative-blender-plan` |
| **Live link** | None |

## Where things are

| Need | Go to |
|---|---|
| How to run and build | [README.md](README.md) |
| **How animation works now: change a motion in plain words** | [docs/ANIMATION.md](docs/ANIMATION.md) |
| Connecting a language model: API key, internal key, or a command-line tool | [docs/PROVIDERS.md](docs/PROVIDERS.md) |
| The motion script format and controls | [docs/MOTION_SCRIPT.md](docs/MOTION_SCRIPT.md) |
| **The PoC report: answers to the brief, architecture, the AI algorithm, choices** | [docs/POC_REPORT.md](docs/POC_REPORT.md) and [docs/POC_REPORT.txt](docs/POC_REPORT.txt) |
| Shorter findings notes and the tool survey | [docs/FINDINGS.md](docs/FINDINGS.md) |
| The earlier Python kit | `legacy/` |

## Deliverables

| File | What |
|---|---|
| `dist/PlushStudio-win64.zip` | The app, ready to run |
| `dist/PlushStudio-source.zip` | Everything needed to build it |
| `tools/downloads/blender-4.2.23-windows-x64.zip` | Portable Blender for the "AI drives Blender" engine. Unzip into `tools/blender` next to the app |

## Checkpoints (git log)

| Checkpoint | Content |
|---|---|
| 0 | The Python MVP as it was |
| 1 | C++ core: skeleton, control rig, plush generator, skinning, face, renderer, GLB, auto-rigger |
| 2 | The studio app and the motion engines |
| 3 | Tested flows, fixes, docs and packaging |
| 4 | Live tests with Gemini and Tripo, Gemini as the default language and image model |
| 5 | Simple three-step screen with the two-approach switch, Advanced view, PoC report |
| 6 | Animation branch: Blender only, change a motion in words or with sliders, versions, command-line tool and internal-key access |

## Secrets

Keys live only in `config/keys.json` (git-ignored, not in either zip) or in environment variables.

## Money spent

Tripo credits from an existing balance: 3 generations, 70 credits (580 left on 22 Dec 2026). No new purchase.

## Open items

- The animation branch has not been run with a real language model, on a real Windows PC, or with real Gemini CLI or Codex CLI. See "What was tested" in [docs/ANIMATION.md](docs/ANIMATION.md).
- `PlushStudio.exe` in this folder was cross-compiled with MinGW. Build with `build.bat` on the office PC.
- This project is not yet listed in `projects/INDEX.md`, and the Tripo credits are not in `finance/expenses.csv`. Both left untouched on purpose.
