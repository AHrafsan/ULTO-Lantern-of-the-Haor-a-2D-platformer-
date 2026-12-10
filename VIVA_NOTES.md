# CSE 402 CGIP Lab Viva Preparation Guide: ULTO
*University Computer Graphics & Image Processing Lab (CSE 402)*  
*Comprehensive Technical Viva Notes & Mathematical Derivations*

This document provides complete plain-language and mathematical explanations for all computer graphics, physics, and procedural audio synthesis concepts in **ULTO: Lantern of the Haor**.

---

## 1. Seamless Concentric Lighting Overlay Geometry

### Plain-Language Explanation
In fixed-function OpenGL without programmable shaders, creating a darkness overlay with a circular clear cone is often naively attempted using a central triangle fan surrounded by 4 rectangular slabs (`GL_QUADS`). However, rectangular quads aligned to $X = X_{\text{light}} \pm R$ inevitably chop off the radial gradient, creating hard vertical cuts, diagonal seam wedges, and visible artifacts.

To eliminate all seams, **ULTO** constructs the entire overlay from a **single 96-segment concentric radial geometry** drawn in pure screen space:
1. **Core `GL_TRIANGLE_FAN`** ($r = 0 \rightarrow 0.45R$, $\alpha = 0.0 \rightarrow 0.05$): Center vertex is completely clear.
2. **Inner `GL_QUAD_STRIP` Ring** ($r = 0.45R \rightarrow 0.80R$, $\alpha = 0.05 \rightarrow 0.35$): Smooth transition zone.
3. **Edge `GL_QUAD_STRIP` Ring** ($r = 0.80R \rightarrow 1.00R$, $\alpha = 0.35 \rightarrow \text{DARK\_ALPHA} \ (0.62)$): Edge falloff.
4. **Outer `GL_QUAD_STRIP` Ring** ($r = 1.00R \rightarrow 2500\,\text{px}$, constant $\alpha = 0.62$): Covers the remainder of the viewport to infinity.

Because every ring shares the exact same 96 angular ray vectors ($\cos\theta_i, \sin\theta_i$), every inner vertex shares the exact coordinate of its neighbor ring. With `glShadeModel(GL_SMOOTH)`, Gouraud color/alpha interpolation produces a mathematically seamless 360-degree falloff with zero straight cuts.

### Associated Functions
- **`drawLightingOverlay()`**: Precomputes 96 trig ray vectors, switches to screen-space projection (`gluOrtho2D(0, 1000, 0, 600)`), and emits the concentric fan and quad strips.

---

## 2. Screen-Space vs. World-Space Coordinate Conversion

### Plain-Language Explanation
In 2D scrolling games, two coordinate spaces exist:
1. **World Space**: The global coordinate system of the level ($X \in [0, \text{mapWidth} \times 32]$, $Y \in [0, 576]$).
2. **Screen Space**: The visible logical viewport on the monitor ($X \in [0, 1000]$, $Y \in [0, 600]$).

With camera tracking ($X_{\text{cam}}$) and zoom ($Z = 1.4$), the transformation formulas are:
$$\text{worldToScreen}(X_{\text{world}}, Y_{\text{world}}) = \Big((X_{\text{world}} - X_{\text{cam}}) \cdot Z, \ Y_{\text{world}} \cdot Z\Big)$$
$$\text{screenToWorld}(X_{\text{screen}}, Y_{\text{screen}}) = \left(\frac{X_{\text{screen}}}{Z} + X_{\text{cam}}, \ \frac{Y_{\text{screen}}}{Z}\right)$$

### Why this matters:
- World elements (tiles, spikes, player, coins) are rendered under the camera modelview matrix (`glScalef(ZOOM, ZOOM, 1.0)`, `glTranslatef(-cameraX, 0, 0)`).
- The darkness overlay, HUD, and pause screen are rendered under a pristine Screen-Space projection with an identity modelview matrix.
- Mouse cursor input from window events is first inverted on $Y$ ($Y_{\text{logical}} = H - Y_{\text{window}}$), then mapped through `screenToWorld` so the lantern aim perfectly tracks the world cursor.

### Associated Functions
- **`worldToScreen(float wx, float wy, float& sx, float& sy)`**
- **`getLightCenterWorld(float& outX, float& outY)`**
- **`onMouseMove(int x, int y)`**

---

## 3. Real-Time Procedural Sound: Oscillators & Envelopes

### Plain-Language Explanation
Instead of loading static audio recordings, all sound effects are synthesized on-the-fly sample by sample at 48,000 Hz:
- **Sine Oscillator**: Produces pure tones via $y(t) = \sin(2\pi \cdot f \cdot t)$. Used for bells, jumps, and melodies.
- **Sawtooth Oscillator**: Produces rich harmonic overtones via $y(t) = 2(f \cdot t \pmod 1) - 1$. Used for the tanpura drone and saw buzzes.
- **White Noise Generator**: Pseudo-random number generator producing equal energy across all frequencies. When routed through a low-pass filter, it creates footstep clicks, landing thumps, whooshes, and water splashes.
- **Exponential Decay Envelope**: Natural physical sounds decay exponentially:
  $$E(t) = \exp\left(-\frac{t}{\tau}\right)$$
  Multiplying an oscillator by $E(t)$ creates percussive bells, thumps, and plucked notes.
- **One-Pole Low-Pass Filter**: Simulates acoustic dampening:
  $$y[n] = y[n-1] + \alpha \Big(x[n] - y[n-1]\Big)$$

### Associated Functions
- **`audioDataCallback(...)`**: Master real-time mixing loop.
- **`processLP(...)`**: One-pole low-pass filter.
- **`audioNoise(...)`**: Allocation-free pseudo-random noise generator.

---

## 4. Karplus-Strong Physical Modeling Synthesis

### Plain-Language Explanation
Karplus-Strong synthesis is an elegant algorithm that simulates the physical physics of a plucked vibrating string without solving complex partial differential equations:
1. **Excitation**: A delay buffer of length $N = \frac{f_s}{f_0}$ (where $f_s = 48000\,\text{Hz}$ and $f_0$ is the note frequency) is filled with a short burst of random white noise.
2. **Recirculation & Averaging Filter**: The buffer continuously loops. As each sample exits, it is averaged with the previous sample and multiplied by a feedback decay factor ($\approx 0.991$):
   $$y[n] = \frac{x[n] + x[n-1]}{2} \times \text{feedback}$$
3. **Acoustic Result**: The averaging acts as a low-pass filter that naturally dampens high-frequency harmonics faster than low frequencies—exactly like a real steel or nylon string on a sitar, dotara, or harp!

In **ULTO**, four independent Karplus-Strong string voices play generative South Asian pentatonic melodies in the key of D (Bhupali scale: D, E, F#, A, B) that drift into a spatial feedback delay line.

### Associated Functions
- **`triggerKarplusNote(int voiceIdx, float freq, float vol, float pan)`**
- **`KarplusVoice` struct**

---

## 5. Thread Safety, Mixing, Stereo Pan & The Lock-Free Queue

### Plain-Language Explanation
Modern operating systems execute audio callbacks on a high-priority real-time audio thread. If the audio thread is blocked by a mutex lock or stalls waiting for memory allocation (`malloc`/`new`), an audio glitch (underrun or "pop") occurs.

### Thread-Safe Communication:
- **Lock-Free SPSC Ring Buffer (`AudioRingBuffer`)**: The main game thread enqueues sound requests by advancing an atomic `head` index; the audio thread dequeues requests by advancing an atomic `tail` index using `std::memory_order_release` and `std::memory_order_acquire`. Zero mutexes, zero allocations.
- **Atomic Parameters**: Global state flags (`g_isMuted`, `g_masterVolume`, `g_audioGravityUp`, `g_audioNearestSawDist`) are declared as `std::atomic` variables for thread-safe cross-thread reads and writes.
- **Stereo Panning**: Panning shifts volume between left and right channels using constant-power panning:
  $$\text{Gain}_L = 0.5(1.0 - \text{pan}), \quad \text{Gain}_R = 0.5(1.0 + \text{pan})$$
- **Master Soft Limiter**: All audio voices and generative layers are summed and passed through the hyperbolic tangent function $\tanh(x)$ before writing to the sound card. Because $|\tanh(x)| < 1.0$ for all real numbers, digital clipping is mathematically impossible!

### Associated Functions
- **`AudioRingBuffer::push(const SfxEvent& e)`**
- **`AudioRingBuffer::pop(SfxEvent& e)`**
- **`sendAudioEvent(SoundId id, float vol, float pan, float pitch)`**

---

## 6. Hierarchical Matrix Transformations & Flip Inversion

### Plain-Language Explanation
The player character is constructed as an articulated tree of parts:
- Torso $\rightarrow$ Hood/Head $\rightarrow$ Blinking Eyes
- Left/Right Legs hinged at hip pivots
- Left/Right Arms hinged at shoulder pivots
- Lantern wire $\rightarrow$ Lantern cage $\rightarrow$ Glowing core hanging from front hand

### Transforming Hierarchy:
1. `glTranslatef(player.x + 10, player.y + 17, 0)`: Centers origin at player center.
2. `glRotatef(flipRotation, 1, 0, 0)`: Rotates character $180^\circ$ smoothly over $0.15\,\text{s}$ on gravity flip.
3. `glScalef(facingDirection, 1, 1)`: Mirrors horizontally when facing left.
4. `glScalef(squashX * 1.25, squashY * 1.25, 1.0)`: Scales character 1.25x with squash/stretch.
5. The lantern swings on an independent damped harmonic oscillator driven by velocity:
   $$\text{force} = -k(\theta - \theta_{\text{target}}) - c \dot{\theta}$$

### Associated Functions
- **`drawJointedPlayer()`**

---

## 7. Sequential X-then-Y AABB Collision Resolution

### Plain-Language Explanation
Updating $X$ and $Y$ simultaneously creates ambiguous 2D penetration vectors at corner tiles. Sequential resolution separates the axes:
1. **Move $X \rightarrow$ Resolve $X$**: Corrects horizontal penetration, snaps $X$ to tile edge, zeros $v_x$. Leaves vertical velocity $v_y$ untouched, guaranteeing zero wall sticking.
2. **Move $Y \rightarrow$ Resolve $Y$**: Corrects vertical penetration, snaps $Y$ to floor/ceiling edge, zeros $v_y$, and updates `isGrounded` relative to gravity sign.

### Associated Functions
- **`resolveCollisionX()`**
- **`resolveCollisionY()`**
- **`isTileSolid(int row, int col)`**

---

## Known Bugs and Limitations

1. **Fixed-Function Compatibility**: The project is implemented in Apple GLUT and fixed-function OpenGL (immediate mode/matrix stacks). It deliberately avoids modern GLSL shaders or VBOs to conform strictly with university CGIP lab syllabus specifications.
2. **Aspect Ratio Stretch**: Non-5:3 window resizing scales coordinates logically via `gluOrtho2D(0, 1000, 0, 600)`. Mouse inputs are normalized accordingly.
3. **Miniaudio Device Initialization**: If an external audio interface is disconnected during runtime, CoreAudio may restart the device; the audio thread handles device disconnects gracefully by operating in silent fallback mode.
