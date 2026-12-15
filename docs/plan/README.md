# PhoneCam plan

PhoneCam turns an Android phone into a Wi-Fi webcam and microphone for a Windows 10/11 PC, and can also send the PC's own desktop as the webcam picture.

These files are the build plan for Claude Code Web. Copy this folder into the new repository as `docs/plan/` and start the first session with `claude-code-initial-prompt.md`.

| File | What it holds |
|---|---|
| `PRD.md` | What the product does, for whom, and how we know it works |
| `architecture.md` | Components, wire protocol, crypto, capture, mixer, filter IPC |
| `decisions.md` | Decisions already made and why; do not reopen without the owner |
| `milestones.md` | Ordered milestones with tasks, acceptance checks and manual tests |
| `claude-code-initial-prompt.md` | The prompt for the first Claude Code Web session |
| `claude-code-switch-to-kotlin.md` | The prompt to move an existing Expo/React Native phone app to plain Kotlin + Compose |

Research behind these decisions: the "Phone as a Wi-Fi webcam and mic" review page (December 2026).
