# ULTO: Lantern of the Haor
**University CGIP Lab Project (CSE 402)**  
*Fixed-Function OpenGL & GLUT 2D Gravity Platformer in C++17 with Real-Time Procedural Audio*

---

## 1. Overview & Concept

**ULTO: Lantern of the Haor** is an atmospheric 2D platformer set in a flooded nocturnal wetland (*haor*). The player assumes the role of a lone lantern keeper on a sacred quest to relight three extinguished beacon posts across **Haor Wetland**, **Tea Hills**, and **Old Bridge**.

### Core Gameplay Mechanics
1. **Signed Gravity Inversion**: The player can invert the pull of gravity at will (`F` key) while standing on a surface, turning ceilings into navigable floors.
2. **Ghost Platforms**: Ancient spectral platforms that only become solid when illuminated by the player's lantern beam. The player aims the lantern cone freely in 360 degrees using the mouse.
3. **Real-Time Procedurally Synthesized Audio**: Every single sound effect (jumps, footsteps, bell coins, water splashes, saw buzzes, relight arpeggios) and generative South Asian ambient music (tanpura drone, Karplus-Strong plucked strings, water ambience) is synthesized in code in real time using raw mathematics. Zero external audio files or asset packs!

---

## 2. Compilation & Execution

### Environment
- **Platform**: macOS (Apple Silicon M1/M2/M3 or Intel).
- **Language**: C++17.
- **Graphics**: Built-in fixed-function OpenGL & Apple GLUT (no shaders, no textures, primitive quads/fans/strips/lines only).
- **Audio**: Built-in `miniaudio.h` driving macOS CoreAudio.

### Build Command (Terminal)
```bash
clang++ -std=c++17 -O2 -DGL_SILENCE_DEPRECATION main.cpp -o ulto -framework OpenGL -framework GLUT -framework CoreFoundation -framework CoreAudio -framework AudioToolbox
```

### Run Command
```bash
./ulto
```

---

## 3. Game Controls

| Key / Control | Action |
| :--- | :--- |
| **A / D** or **Left / Right** | Run left and right |
| **SPACE** or **Up Arrow** | Jump (launches opposing active gravity direction) |
| **F** | Flip gravity (when standing on a floor or ceiling) |
| **Mouse Cursor** | Aim lantern light beam (clamped to max radius) |
| **P** | Pause / unpause game (dimmed pause screen) |
| **M** | Mute / unmute audio |
| **+** / **=** | Increase master volume |
| **-** / **_** | Decrease master volume |
| **ENTER / SPACE** | Start game from menu / Retry from Game Over or Victory |
| **R** | Reset game back to main menu |
| **ESC** | Cleanly exit game |

---

## 4. Visual Polish Highlights (Part A)

- **Seamless Concentric Lighting**: 96-segment unified concentric geometry (central fan and concentric quad strips extending to 2500 px). Zero straight cuts, zero rectangular seams, and smooth Gouraud alpha falloff.
- **Deep Indigo Ambient Reading**: Tinted overlay with `DARK_ALPHA = 0.62`, ensuring all unlit platforms, spikes, and hazards remain visible.
- **Enhanced Readability & Palette**: 3-tone bevels on solid stone blocks (bright top highlight, mid body, dark bottom), per-tile hash brightness variation, and zero empty-tile grid lines.
- **Articulated Character Model**: Rendered 1.25x larger with dark outline pass, blinking eyes, fluttering red scarf built from `GL_TRIANGLE_STRIP`, damped-spring swinging lantern, squash-and-stretch on landing/jumping, and smooth 180° rotation on gravity flips.
- **Multi-Layer Parallax Background**: Soft glowing moon, twinkling stars, far mountains, near rolling tea hills with contour row stripes, and animated bottom wetland water with moonlight shimmer streaks and bobbing lily pads.
- **Modern Rounded HUD**: Semi-transparent dark panels, lives as lantern icons (gold active, grey lost), score with coin icon, gravity direction arrow badge, level title banner fade, and drop shadows on all text.
- **Juice & Transitions**: 0.4s fade-to-black transitions, hit-stop freeze (60 ms) on death, screen shake, and expanding shockwave ring on beacon relight.

---

## 5. Procedural Audio Engine (Part B)

All sounds and music in **ULTO** are generated in real-time float samples at 48,000 Hz:
- **No external MP3s, WAVs, or audio files**: 100% mathematical synthesis.
- **Real-Time Thread Safety**: Game thread queues events via a lock-free single-producer single-consumer ring buffer (`AudioRingBuffer`) using `std::atomic`. Zero heap allocation, zero mutex locks, and zero I/O inside the audio callback.
- **Soft Saturation Limiter**: Master output is passed through `tanh(x)` soft clipping to guarantee zero harsh digital clipping.
- **Interactive South Asian Music ("Haor Night")**:
  - *Tanpura Drone*: Detuned D2 (73.4 Hz) and A2 (110 Hz) saws through a low-pass filter with breathing tremolo; cross-fades an octave higher when gravity is inverted.
  - *Karplus-Strong Plucked Strings*: Physical modeling delay-line synthesis playing generative D Bhupali / pentatonic melodies (D, E, F#, A, B) through spatial delay.
  - *Nocturnal Wetlands Ambience*: Band-pass filtered water lap and cricket chirps.
- **Dynamic SFX**: Pitch-swept sine jump, filtered noise land thumps, footsteps, two-note bell coins (988 Hz & 1319 Hz), gravity flip whoosh & wub, glassy ghost shimmer, water splash, and stereo-panned saw proximity buzz.

---

## 6. Level Walkthrough & Solvability

- **Level 1 ("Haor Wetland", 92 tiles wide)**: Teaches basic movement, jumps, coin collection, and introduces the first gravity flip to cross a flooded gap along ceiling rafters, followed by a ghost platform bridge over water.
- **Level 2 ("Tea Hills", 96 tiles wide)**: Features ceiling and floor spikes requiring quick flips, a patrolling saw blade with proximity buzz, and an ascending staircase of ghost platforms that must be illuminated with the mouse while jumping.
- **Level 3 ("Old Bridge", 100 tiles wide)**: High-speed climax featuring ceiling-mounted saws, inverted spikes, long ghost chasms over spike pits, and the Great Beacon Tower.
