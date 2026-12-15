# Controller-free input design: head gaze + hand gestures + voice commands

> Version: 2026-12-05 · Status: **design draft, implementation not started** · Target platform: Meta Quest 3 (standalone)

## 1. Goals and scope

**Goal**: play through one campaign mission without controllers, using only head gaze, hand gestures and voice (the tutorial is the first acceptance test). Controller input stays. The three new inputs are a second, parallel way to play, not a replacement.

**Division of work**:
- **Head gaze** says "where": the target ship, the target position.
- **Hand gestures** do "confirm" and continuous actions: click select, box select, drag.
- **Voice** says "what to do": commands and their parameters, especially actions that used to need hotkeys or key combinations (guard, dock, formation, tactics, groups).

**Out of scope**: eye tracking (Quest 3 has none); an always-on microphone with a wake word; voice in multiplayer.

## 2. Constraints

| Constraint | Details | Impact |
|---|---|---|
| No eye tracking | Quest 3 has only the head pose | "Gaze" = a ray along the head direction, less precise than eye tracking; needs target snapping and smoothing |
| CPU is the bottleneck | 4b-11 conclusion: rendering is CPU-bound; the mission 16 battle has about 4–5 ms headroom per frame (`Docs/devlog/2026-12-04.md`) | Speech recognition and model inference must not compete with the render thread for the big cores |
| CPU cores | XR2 Gen 2 is said to have 2 performance cores + 4 efficiency cores (external source, not verified on the device) | Put the inference thread on efficiency cores, or run it only briefly after a sentence is finished |
| Memory | 8 GB; the game itself uses little | A 0.6B model at 4-bit quantization is about 400–500 MB, which fits |
| System speech recognition | Since Horizon OS v210, `android.speech` supports on-device recognition on Quest 3 / 3S; the headset currently runs v210 (`Docs/devlog/2026-12-02.md`) | No need to bundle Whisper |

## 3. Overall structure

```
 Head pose ──► gaze ray ──► gaze target (ship / point in space) ──┐
                                                                   │
 Hand tracking ──► gesture recognition ──► click / box select / push-to-talk ──┼──► command layer ──► game's existing command entry points
                                                                   │   (one shared command structure)   (clWrap* etc.)
 Microphone ──► on-device speech recognition ──► text ──► command parsing ──┘
                                     (rules → classification + slots → LLM fallback)
```

Key point: **all three inputs end up in the same command structure**, which then calls the game's existing command functions (`clWrapAttack`, `clWrapMove`, `clWrapCollectResource` etc., see `Docs/input-controls.md`). No separate game logic is written for voice.

Command structure (sketch):

```json
{ "cmd": "attack", "units": {"type": "frigate", "scope": "selected"}, "target": "gaze" }
```

## 4. Head gaze

- The ray origin and direction come from the OpenXR head pose (`VIEW` space). The existing controller ray picking can be reused as is, only the ray source changes: in the main view a conversion like `rndXrPointerWorldRay`, in the sensors manager `smXrPickCompute`.
- **Target snapping**: the head ray jitters a lot. Snap to the nearest ship by angular distance on screen, with hysteresis (only switch targets after leaving by a certain angle), so the target doesn't flicker.
- **Smoothing**: low-pass filter the ray direction, but use the raw value at the moment of "locking", to avoid lag.
- **"That one / over there" in speech**: take the gaze target **at the moment speaking starts** and lock it. Turning the head while speaking doesn't affect that command.
- **Visualization**: a faint crosshair where the gaze lands; the snapped ship gets a highlight box (reusing the existing selection box drawing).

## 5. Hand gestures

> **Superseded (2026-12-15)** by `Docs/hand-gesture-design.md`: hand gestures are now designed on their own, to replace both controllers completely, ahead of head gaze and voice (postponed). The table below is kept for history.

Use the OpenXR hand tracking extension (`XR_EXT_hand_tracking`). The game is a native OpenXR program, so it can use the extension directly. Hand tracking is computed by the system and doesn't use the game thread.

Candidate mapping (to be tried in the headset, then decided):

| Gesture | Action | Original input |
|---|---|---|
| Pinch (thumb + index finger) tap | Click the gaze target | Left button / trigger |
| Pinch and drag | Box select | Left-button drag |
| Pinch and hold with the other hand | Push-to-talk | — |
| Two-hand pinch, pull apart / together | Scale the world | Stick up/down / mouse wheel |
| One-hand pinch, drag on empty space | Rotate the camera | Right-button drag / stick |
| Palm up | Open the XR menu | Long-press ☰ |

Note: pinch detection has false triggers, so click-type actions require the pinch to last a minimum time. "Adjust height" in move commands (Shift + drag in the original) becomes "hold the pinch + move the hand up/down".

## 6. Voice

### 6.1 Speech recognition

- Use the standard Android interface `SpeechRecognizer`, with `EXTRA_PREFER_OFFLINE` set in the intent to ask for on-device recognition.
- The game is a native SDL program: add a small wrapper in the Java layer of `android/apk` (the `SDLActivity` subclass) that hands the recognition result to the C side through JNI.
- Add the `RECORD_AUDIO` permission to the manifest and request it on first use.
- **Trigger: push-to-talk** (a gesture, see section 5); no always-on listening. Reason: always-on recognition drains the battery and triggers falsely, and the microphone picks up the game's own voices and music.
- Start with English recognition (the game UI and ship names are English).

### 6.2 Command parsing: three layers

Commands are a finite set (see 6.3), so **the main tool is classification, not generation**. From cheapest to most expensive:

**Layer 1: rule matching** (zero cost)
- Fixed phrases match directly: "select all", "stop", "pause", "sensors", formation names, tactics names, "group three".
- Normalize the text first: lower case, strip punctuation, number words to digits ("three" → 3).

**Layer 2: intent classification + slot filling** (the main layer; expected tens of milliseconds per sentence, to be measured)
- **Intent classification**: prepare 10–20 different phrasings per command as example sentences. A small sentence embedding model (MiniLM class, about 20–60 million parameters) precomputes vectors for the examples; the player's sentence is embedded and compared with the examples by cosine similarity, and the closest command wins. No training needed; adding example sentences extends the phrasings.
- **Slot filling**:
  - Ship type / group: fuzzy match against the **current game state**'s own ship types, group numbers and group names (edit distance + an alias table, e.g. "fighters" → all fighter types). This is what was earlier imagined as "retrieval": what is searched is the current game state, not a document store.
  - Target / position: pronouns like "that / there / this one" → the gaze target (section 4); when there is no pronoun and the command needs a target, the gaze target is the default too.
  - Formations, tactics: fixed vocabularies.
  - Scope: default "current selection"; naming a type means "that type within the selection"; saying "all" means every ship of that type.
- **Confidence**: similarity below a threshold, or a required slot missing → don't execute; show "Didn't understand: ..." on the subtitle panel, or hand over to layer 3.
- Runtime candidates: ONNX Runtime Mobile, or llama.cpp / ggml in embedding mode. Choose by package size and measured time.

**Layer 3: small model fallback (optional, depending on measurements)**
- Called only when the first two layers can't handle a sentence, mainly for **compound commands**: "half the frigates guard the mothership, the rest attack that carrier".
- Model: an instruction model of about 0.6B parameters (e.g. Qwen3-0.6B), 4-bit quantized, llama.cpp.
- Output is constrained by a grammar (GBNF) to a JSON array of command structures, which may only use the commands in the 6.3 table and names that exist in the current game state.
- The KV cache of the fixed prompt (command description, examples) is precomputed; each call processes only the few dozen new tokens.
- The inference thread runs on efficiency cores, only after a sentence is finished; not resident.
- Whether to build this layer is decided by the measurements in section 8.

### 6.3 Command table (first version)

Actions from `Docs/input-controls.md` that suit voice:

| Intent | Example sentences | Slots | Game entry point (reference) |
|---|---|---|---|
| Select | "select all frigates", "group two" | type / group number / all | selection set |
| Assign group | "make this group three" | group number | `Ctrl+number` |
| Attack | "attack that", "frigates attack the carrier" | units, target | `clWrapAttack` |
| Move | "move there", "go to that asteroid" | units, position | `clWrapMove` |
| Guard | "guard the mothership" | units, target | guard |
| Dock | "dock", "return to the carrier" | units, optional target | `D` / double-click |
| Harvest | "harvest", "collect that" | units, optional target | `H` / `clWrapCollectResource` |
| Special ability | "cloak", "salvage that" | units, optional target | `Z` |
| Formation | "wall formation", "next formation" | formation name | `Tab` |
| Tactics | "evasive", "aggressive" | tactics name | `[` / `]` |
| Focus | "focus", "focus on the mothership" | optional target | `F` / `Home` |
| Screens | "build", "research", "launch", "sensors" | — | `B` / `R` / `L` / `Space` |
| Cancel / undo | "cancel", "undo" | — | `Esc` / `` ` `` |
| Pause | "pause", "resume" | — | `P` |

**No voice for**: scuttle (`S`), kamikaze (`K`). The cost is too high and a misrecognition is unacceptable; if they are ever added, they must ask for confirmation.

### 6.4 Feedback

- The recognized text and the parse result are shown on the subtitle panel (reusing the subtitle layer built on 11-21), e.g. `ATTACK · 4 frigates → carrier`.
- A confirmation sound plays on success; when not understood, the original text is shown, so it is clear whether recognition or parsing went wrong.
- A wrong command can be undone by saying "undo" (`udLatestThingUndo`, the `` ` `` key).

## 7. Performance budget

| Stage | Expected time | Where it runs | Notes |
|---|---|---|---|
| Head gaze picking | about 0.1 ms per frame | game thread | same as controller ray picking |
| Gesture recognition | negligible | system | the game only reads joint poses |
| Speech recognition | 0.5–1 s (per sentence) | system service | not in the game process |
| Layer 1 and 2 parsing | tens of ms (per sentence) | worker thread on an efficiency core | **to be measured** |
| Layer 3 small model | estimated 1–2 s (per sentence) | efficiency core | **to be measured**; runs only as fallback |

Every estimate must be measured on the headset. Hard requirement: the mission 16 battle (`scripts/warp/Warp.script`) stays at 72 fps.

## 8. Implementation steps

| Step | Content | Acceptance |
|---|---|---|
| S0 measurements (about 1 day) | On the headset, measure: per-sentence time of the sentence embedding model; prompt processing and generation speed of the 0.6B model with `llama-bench`; how much the frame rate drops with inference running during the battle; offline availability and latency of system speech recognition | Numbers in hand; decide the layer 2 runtime and whether to build layer 3 |
| S1 head gaze + pinch | Head ray picking, target snapping, pinch click and box select | Finish tutorial lesson 3 (selection and focus) with head and hands only |
| S2 speech recognition + layer 1 | JNI wrapper, push-to-talk, rule matching, subtitle feedback | Saying "select all", "pause", "sensors" works |
| S3 layer 2 | Example sentence library, embedding classification, slot filling, gaze pronouns | Every command in the 6.3 table can be triggered by natural phrasing |
| S4 layer 3 (optional) | Small model fallback for compound commands | Decided by the S0 data |
| S5 acceptance | Finish the tutorial without controllers, then try mission 1 | Record misrecognition rate and average latency |

## 9. Open questions

- Layer 2 runtime, ONNX Runtime Mobile or ggml: depends on package size and S0 timings.
- Snapping angle and hysteresis for head gaze: tune in the headset in S1.
- Chinese voice support: English first; check the system recognizer's offline language packs.
- Does system speech recognition pop up system UI in immersive VR mode, does it take audio focus: verify in S0.
- Can hand gestures and controllers be enabled together (switch automatically when a controller is picked up): verify in S1.

## 10. References

- Meta docs: speech recognition for Android apps (on-device recognition on Quest 3, needs Horizon OS v210+): https://developers.meta.com/vr/documentation/android-apps/speech-recognition/
- Report on a community project running whisper.cpp locally on Quest 3: https://hackaday.com/2024/08/16/robust-speech-to-text-running-locally-on-quest-vr-headset
- Benchmark of running LLMs locally on XR devices (incl. Quest 3): https://arxiv.org/html/2502.15761v2
- Qualcomm's Snapdragon-optimized Qwen3-0.6B: https://huggingface.co/qualcomm/Qwen3-0.6B
- OpenXR hand tracking extension `XR_EXT_hand_tracking`: OpenXR specification
