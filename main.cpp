#ifndef GL_SILENCE_DEPRECATION
#define GL_SILENCE_DEPRECATION
#endif

#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_DECODING
#include "miniaudio.h"

#ifdef __APPLE__
#include <GLUT/glut.h>
#include <mach-o/dyld.h>
#else
#include <GL/glut.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

// ============================================================================
// 1. CONSTANTS & PALETTE
// ============================================================================

// Logical viewport canvas dimensions
const float LOGICAL_WIDTH = 1000.0f;
const float LOGICAL_HEIGHT = 600.0f;

// Initial window dimensions in pixels
const int INITIAL_WINDOW_WIDTH = 1000;
const int INITIAL_WINDOW_HEIGHT = 600;

// Camera zoom factor (Stage A5: closer cinematic view)
const float ZOOM = 1.4f;

// Grid tile dimensions (18 rows tall: 18 * 32 = 576 px)
const float TILE_SIZE = 32.0f;
const int LEVEL_ROWS = 18;

// Physics and movement tuning constants
const float GRAVITY = 1300.0f;             // Gravitational acceleration (px/s^2)
const float JUMP_SPEED = 520.0f;           // Jump launch velocity opposing gravity (px/s)
const float MOVE_SPEED = 240.0f;           // Horizontal running velocity (px/s)
const float MAX_FALL_SPEED = 900.0f;       // Terminal vertical velocity clamp (px/s)
const float COYOTE_TIME = 0.12f;           // Grace period allowing jump after leaving ledge (s)
const float JUMP_BUFFER_TIME = 0.12f;      // Window remembering early jump input (s)

// Player collider bounding box dimensions (kept standard for rock-solid collision)
const float PLAYER_WIDTH = 20.0f;
const float PLAYER_HEIGHT = 34.0f;
const float PLAYER_DRAW_SCALE = 1.25f;     // Stage A4: Character rendered 1.25x larger

// Lantern and lighting parameters
const float LIGHT_RADIUS = 165.0f;         // Base radius of lantern light cone in pixels
const float MAX_AIM_OFFSET = 120.0f;       // Maximum mouse aim offset from player
const float DARK_ALPHA = 0.62f;            // Ambient darkness opacity (unlit level stays readable!)
const float GHOST_FADE_SPEED = 5.0f;       // Rate at which ghost tiles illuminate/fade per second
const float GHOST_SOLID_THRESHOLD = 0.50f; // Ghost tiles become solid when light value > 0.5

// Overlay color: deep indigo (0.02, 0.03, 0.10), not pure black
const float OVERLAY_R = 0.02f;
const float OVERLAY_G = 0.03f;
const float OVERLAY_B = 0.10f;

// Color Palette Constants
const float COLOR_BG_R = 0.04f, COLOR_BG_G = 0.04f, COLOR_BG_B = 0.10f;             // Deep indigo night sky
const float COLOR_TILE_BODY_R = 0.20f, COLOR_TILE_BODY_G = 0.22f, COLOR_TILE_BODY_B = 0.36f; // Mid-tone blue-violet solid tile
const float COLOR_TILE_TOP_R = 0.36f, COLOR_TILE_TOP_G = 0.42f, COLOR_TILE_TOP_B = 0.62f;   // Brighter top-edge highlight
const float COLOR_TILE_BOT_R = 0.12f, COLOR_TILE_BOT_G = 0.13f, COLOR_TILE_BOT_B = 0.22f;   // Darker bottom edge
const float COLOR_SPIKE_R = 0.98f, COLOR_SPIKE_G = 0.35f, COLOR_SPIKE_B = 0.15f;    // Bright red-orange spikes
const float COLOR_SPIKE_BASE_R = 0.22f, COLOR_SPIKE_BASE_G = 0.16f, COLOR_SPIKE_BASE_B = 0.18f; // Dark spike base
const float COLOR_GOLD_R = 1.00f, COLOR_GOLD_G = 0.85f, COLOR_GOLD_B = 0.25f;        // Bright warm coin & lantern gold
const float COLOR_CREAM_R = 0.96f, COLOR_CREAM_G = 0.93f, COLOR_CREAM_B = 0.84f;       // Pale cream character
const float COLOR_GHOST_R = 0.30f, COLOR_GHOST_G = 0.90f, COLOR_GHOST_B = 0.80f;       // Mint-teal ghost platforms
const float COLOR_WATER_TOP_R = 0.08f, COLOR_WATER_TOP_G = 0.42f, COLOR_WATER_TOP_B = 0.52f; // Wetland teal water surface
const float COLOR_WATER_BOT_R = 0.02f, COLOR_WATER_BOT_G = 0.12f, COLOR_WATER_BOT_B = 0.18f; // Deep water bottom

// Limits
const int MAX_PARTICLES = 250;
const double FIXED_DT = 1.0 / 60.0;        // 60 Hz simulation step

// Audio constants
const int AUDIO_SAMPLE_RATE = 48000;
const int MAX_SFX_VOICES = 32;
const int RING_BUFFER_SIZE = 128;

// Built-in fallback level 1 layout
const std::vector<std::string> EMBEDDED_LEVEL1 = {
    "############################################################################################",
    "#..........................................................................................#",
    "#....######..........######................................................................#",
    "#....#....................#................................................................#",
    "#..........................................................................................#",
    "#..........................................................................................#",
    "#.........#####............................................................................#",
    "#.............#............................................................................#",
    "#.............#............................................................................#",
    "#.............#............................................................................#",
    "#..................#####......................ggg....ggg....ggg............................#",
    "#..........................................................................................#",
    "#..........................................................................................#",
    "#.......................###................................................................#",
    "#.............###.......###................................................................#",
    "#.......###...###.......###..............................................................E.#",
    "#.P.....###...###.......###.........^^^^^^^^^^.............................................#",
    "############################################################################################"
};

// ============================================================================
// 2. STRUCTS & AUDIO TYPES
// ============================================================================

enum GameState {
    STATE_MENU,
    STATE_PLAYING,
    STATE_GAME_OVER,
    STATE_VICTORY
};

enum SoundId {
    SND_NONE = 0,
    SND_JUMP,
    SND_LAND,
    SND_FOOTSTEP,
    SND_COIN,
    SND_FLIP,
    SND_GHOST_ON,
    SND_GHOST_OFF,
    SND_DEATH,
    SND_SPLASH,
    SND_EXIT_RELIGHT,
    SND_MENU_SELECT,
    SND_GAME_OVER,
    SND_VICTORY
};

struct SfxEvent {
    SoundId id = SND_NONE;
    float volume = 1.0f;
    float pan = 0.0f; // -1.0 (left) to +1.0 (right)
    float pitch = 1.0f;
};

// Lock-free single-producer single-consumer ring buffer between game thread and audio thread
struct AudioRingBuffer {
    SfxEvent events[RING_BUFFER_SIZE];
    std::atomic<int> head{0};
    std::atomic<int> tail{0};

    bool push(const SfxEvent& e) {
        int currentHead = head.load(std::memory_order_relaxed);
        int nextHead = (currentHead + 1) % RING_BUFFER_SIZE;
        if (nextHead == tail.load(std::memory_order_acquire)) {
            return false; // Queue full
        }
        events[currentHead] = e;
        head.store(nextHead, std::memory_order_release);
        return true;
    }

    bool pop(SfxEvent& e) {
        int currentTail = tail.load(std::memory_order_relaxed);
        if (currentTail == head.load(std::memory_order_acquire)) {
            return false; // Queue empty
        }
        e = events[currentTail];
        tail.store((currentTail + 1) % RING_BUFFER_SIZE, std::memory_order_release);
        return true;
    }
};

// Synthesized SFX voice state
struct SfxVoice {
    bool active = false;
    SoundId id = SND_NONE;
    float volume = 1.0f;
    float pan = 0.0f;
    float pitch = 1.0f;
    float time = 0.0f;
    float duration = 0.5f;

    // Internal synth variables
    float phase1 = 0.0f;
    float phase2 = 0.0f;
    float filterState = 0.0f;
};

// Karplus-Strong string synthesis voice for sparse South Asian plucked melody
struct KarplusVoice {
    float delayBuffer[1024] = {0.0f};
    int length = 0;
    int index = 0;
    float prevSample = 0.0f;
    float feedback = 0.991f;
    float volume = 0.0f;
    float pan = 0.0f;
    bool active = false;
};

// Player entity
struct Player {
    float x = 70.0f;
    float y = 32.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    float width = PLAYER_WIDTH;
    float height = PLAYER_HEIGHT;
    float g = -GRAVITY;
    bool isGrounded = true;
    float coyoteTimer = 0.0f;
    float jumpBufferTimer = 0.0f;
    int facingDirection = 1;

    // Animation & Visual Polish state
    float walkTimer = 0.0f;
    float lastStepCycle = 0.0f;
    float flipRotation = 0.0f;             // Smooth 0 to 180 degree rotation on flip
    float squashX = 1.0f;                  // Squash & stretch scale X
    float squashY = 1.0f;                  // Squash & stretch scale Y
    float blinkTimer = 0.0f;               // Eye blinking cycle
    float lanternAngle = 0.0f;             // Damped spring lantern swing angle
    float lanternAngVel = 0.0f;
    float scarfPhase = 0.0f;

    float spawnX = 70.0f;
    float spawnY = 32.0f;
};

// Input state
struct InputState {
    bool left = false;
    bool right = false;
};

// Rotating saw entity
struct Saw {
    float baseX = 0.0f;
    float baseY = 0.0f;
    float currentX = 0.0f;
    float currentY = 0.0f;
    float angle = 0.0f;
    float patrolTimer = 0.0f;
    float radius = 14.0f;
};

// Collectible coin entity
struct Coin {
    int row = 0;
    int col = 0;
    float x = 0.0f;
    float y = 0.0f;
    bool collected = false;
    float bobTimer = 0.0f;
};

// Exit beacon post entity
struct ExitPost {
    int row = 0;
    int col = 0;
    float x = 0.0f;
    float y = 0.0f;
    bool relit = false;
    float shockwaveRadius = 0.0f;
    float shockwaveMax = 220.0f;
    float timer = 0.0f;
};

// Visual particle entity
struct Particle {
    float x = 0.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    float r = 1.0f, g = 1.0f, b = 1.0f;
    float alpha = 1.0f;
    float size = 2.0f;
    float life = 0.0f;
    float maxLife = 1.0f;
    int type = 0;                          // 0=dust, 1=sparkle, 2=death, 3=firefly, 4=flip, 5=splash
};

// Ambient firefly entity
struct Firefly {
    float x = 0.0f;
    float y = 0.0f;
    float baseX = 0.0f;
    float baseY = 0.0f;
    float speed = 1.0f;
    float phase = 0.0f;
    float glowPhase = 0.0f;
};

// Global application and state
static GameState g_gameState = STATE_MENU;
static Player g_player;
static InputState g_input;
static std::vector<std::string> g_levelMap;
static std::vector<std::vector<float>> g_ghostLight;
static std::vector<Saw> g_saws;
static std::vector<Coin> g_coins;
static ExitPost g_exitPost;
static std::vector<Particle> g_particles;
static std::vector<Firefly> g_fireflies;

static int g_currentLevelIndex = 1;
static int g_score = 0;
static int g_lives = 3;
static bool g_isPaused = false;

static int g_mapCols = 32;
static int g_mapRows = LEVEL_ROWS;
static float g_cameraX = 0.0f;
static float g_cameraY = 0.0f;
static float g_targetCameraX = 0.0f;
static float g_targetCameraY = 0.0f;

// Screen juice & transitions (Stage A6)
static float g_screenShakeTimer = 0.0f;
static float g_screenShakeIntensity = 0.0f;
static float g_screenFlashTimer = 0.0f;
static float g_hitStopTimer = 0.0f;        // 60 ms freeze on death
static float g_fadeAlpha = 1.0f;           // Fade transition to/from black
static float g_levelBannerTimer = 0.0f;    // Level title banner fade
static float g_controlsHintTimer = 8.0f;   // Fades out after 8 seconds

static int g_windowWidth = INITIAL_WINDOW_WIDTH;
static int g_windowHeight = INITIAL_WINDOW_HEIGHT;
static float g_mouseLogicalX = 500.0f;
static float g_mouseLogicalY = 300.0f;
static float g_globalTime = 0.0f;

static double g_previousTimeSeconds = 0.0;
static double g_timeAccumulator = 0.0;

// Miniaudio & Synthesis State
static ma_device g_audioDevice;
static bool g_audioInitialized = false;
static AudioRingBuffer g_audioRingBuffer;
static SfxVoice g_sfxVoices[MAX_SFX_VOICES];
static KarplusVoice g_karplusVoices[4];

// Atomic shared parameters between game and audio thread
static std::atomic<float> g_masterVolume{0.75f};
static std::atomic<bool> g_isMuted{false};
static std::atomic<bool> g_audioGravityUp{false};
static std::atomic<int> g_audioLevelIntensity{1};
static std::atomic<bool> g_audioIsPaused{false};
static std::atomic<float> g_audioNearestSawDist{9999.0f};
static std::atomic<float> g_audioNearestSawPan{0.0f};
static std::atomic<float> g_audioExitSwell{0.0f};

// Ghost sound throttle timer
static float g_ghostSoundThrottle = 0.0f;

// Forward declarations
void resolveCollisionX();
void resolveCollisionY();
bool isTileSolid(int row, int col);
void spawnParticles(float x, float y, int count, int type);
void killPlayer();
bool loadLevelIndex(int levelIdx);
void sendAudioEvent(SoundId id, float vol = 1.0f, float pan = 0.0f, float pitch = 1.0f);

// ============================================================================
// 3. SOUND SYNTHESIS & AUDIO CALLBACK (Part B)
// ============================================================================

// D Bhupali / Pentatonic note frequencies: D, E, F#, A, B
static const float BHUPALI_FREQS[] = {
    146.83f, // D3
    164.81f, // E3
    185.00f, // F#3
    220.00f, // A3
    246.94f, // B3
    293.66f, // D4
    329.63f, // E4
    369.99f, // F#4
    440.00f, // A4
    493.88f  // B4
};
static const int NUM_BHUPALI = 10;

// Low-pass filter helper
inline float processLP(float input, float& state, float cutoff) {
    float alpha = cutoff;
    if (alpha > 0.99f) alpha = 0.99f;
    state += alpha * (input - state);
    return state;
}

// Pseudo-random float [-1.0, 1.0] without malloc
inline float audioNoise() {
    static unsigned int seed = 22222;
    seed = (seed * 196314165 + 907633515);
    return (static_cast<float>(seed & 0xFFFF) / 32768.0f) - 1.0f;
}

// Trigger Karplus-Strong string pluck
void triggerKarplusNote(int voiceIdx, float freq, float vol, float pan) {
    if (voiceIdx < 0 || voiceIdx >= 4) return;
    KarplusVoice& kv = g_karplusVoices[voiceIdx];
    int len = static_cast<int>(AUDIO_SAMPLE_RATE / freq);
    if (len < 10) len = 10;
    if (len > 1020) len = 1020;
    kv.length = len;
    kv.index = 0;
    kv.prevSample = 0.0f;
    kv.feedback = 0.991f;
    kv.volume = vol;
    kv.pan = pan;
    for (int i = 0; i < len; ++i) {
        kv.delayBuffer[i] = audioNoise();
    }
    kv.active = true;
}

// The Real-Time Audio Callback: mixes music and active SFX voices
// Rules strictly obeyed: NO allocations, NO mutexes/locks, NO printf.
void audioDataCallback(ma_device* pDevice, void* pOutput, const void* pInput, ma_uint32 frameCount) {
    float* out = static_cast<float*>(pOutput);

    // Drain events from lock-free ring buffer
    SfxEvent evt;
    while (g_audioRingBuffer.pop(evt)) {
        // Find free voice slot
        for (int i = 0; i < MAX_SFX_VOICES; ++i) {
            if (!g_sfxVoices[i].active) {
                g_sfxVoices[i].active = true;
                g_sfxVoices[i].id = evt.id;
                g_sfxVoices[i].volume = evt.volume;
                g_sfxVoices[i].pan = evt.pan;
                g_sfxVoices[i].pitch = evt.pitch;
                g_sfxVoices[i].time = 0.0f;
                g_sfxVoices[i].phase1 = 0.0f;
                g_sfxVoices[i].phase2 = 0.0f;
                g_sfxVoices[i].filterState = 0.0f;

                // Configure durations
                if (evt.id == SND_JUMP) g_sfxVoices[i].duration = 0.14f;
                else if (evt.id == SND_LAND) g_sfxVoices[i].duration = 0.15f;
                else if (evt.id == SND_FOOTSTEP) g_sfxVoices[i].duration = 0.04f;
                else if (evt.id == SND_COIN) g_sfxVoices[i].duration = 0.40f;
                else if (evt.id == SND_FLIP) g_sfxVoices[i].duration = 0.35f;
                else if (evt.id == SND_GHOST_ON || evt.id == SND_GHOST_OFF) g_sfxVoices[i].duration = 0.45f;
                else if (evt.id == SND_DEATH) g_sfxVoices[i].duration = 0.60f;
                else if (evt.id == SND_SPLASH) g_sfxVoices[i].duration = 0.50f;
                else if (evt.id == SND_EXIT_RELIGHT) g_sfxVoices[i].duration = 1.20f;
                else if (evt.id == SND_MENU_SELECT) g_sfxVoices[i].duration = 0.06f;
                else if (evt.id == SND_GAME_OVER) g_sfxVoices[i].duration = 1.60f;
                else if (evt.id == SND_VICTORY) g_sfxVoices[i].duration = 1.80f;
                break;
            }
        }
    }

    // Audio parameters
    float masterVol = g_isMuted.load(std::memory_order_relaxed) ? 0.0f : g_masterVolume.load(std::memory_order_relaxed);
    bool isGravityUp = g_audioGravityUp.load(std::memory_order_relaxed);
    int intensity = g_audioLevelIntensity.load(std::memory_order_relaxed);
    bool isPaused = g_audioIsPaused.load(std::memory_order_relaxed);
    float nearestSawDist = g_audioNearestSawDist.load(std::memory_order_relaxed);
    float nearestSawPan = g_audioNearestSawPan.load(std::memory_order_relaxed);
    float exitSwell = g_audioExitSwell.load(std::memory_order_relaxed);

    // Generative Drone & Music internal static phases
    static float dronePhase1 = 0.0f;
    static float dronePhase2 = 0.0f;
    static float droneLP1 = 0.0f;
    static float droneLP2 = 0.0f;
    static float musicTimer = 0.0f;
    static float waterPhase = 0.0f;
    static float waterLP = 0.0f;
    static float sawBuzzPhase = 0.0f;

    // Delay line for generative plucks (echo effect)
    static float delayL[12000] = {0.0f};
    static float delayR[12000] = {0.0f};
    static int delayIdx = 0;

    float dt = 1.0f / static_cast<float>(AUDIO_SAMPLE_RATE);

    for (ma_uint32 f = 0; f < frameCount; ++f) {
        float mixL = 0.0f;
        float mixR = 0.0f;

        // -------------------------------------------------------------
        // Layer 1: Tanpura Drone on D2 (73.41 Hz) & A2 (110.0 Hz)
        // Upside-down gravity crossfades toward octave-higher shimmer
        // -------------------------------------------------------------
        float fD = isGravityUp ? 146.83f : 73.41f;
        float fA = isGravityUp ? 220.00f : 110.00f;

        dronePhase1 += fD * dt;
        if (dronePhase1 >= 1.0f) dronePhase1 -= 1.0f;
        dronePhase2 += fA * dt;
        if (dronePhase2 >= 1.0f) dronePhase2 -= 1.0f;

        float sawD = 2.0f * dronePhase1 - 1.0f;
        float sawA = 2.0f * dronePhase2 - 1.0f;
        float droneRaw = (sawD * 0.6f + sawA * 0.4f);

        // Breathing amplitude
        float droneTrem = 0.85f + 0.15f * std::sin(dronePhase1 * 0.2f);
        float droneFiltered = processLP(droneRaw, droneLP1, 0.035f) * droneTrem * 0.22f;

        // If exit relight is active, swell pad
        droneFiltered *= (1.0f + exitSwell * 1.5f);

        mixL += droneFiltered * 0.6f;
        mixR += droneFiltered * 0.6f;

        // -------------------------------------------------------------
        // Layer 2: Sparse Karplus-Strong plucked strings
        // -------------------------------------------------------------
        musicTimer += dt;
        float pluckInterval = (intensity == 1) ? 1.4f : (intensity == 2 ? 0.9f : 0.6f);
        if (musicTimer >= pluckInterval) {
            musicTimer = 0.0f;
            if (!isPaused && (rand() % 100) < 80) {
                int noteIdx = rand() % NUM_BHUPALI;
                float noteFreq = BHUPALI_FREQS[noteIdx];
                float notePan = ((rand() % 100) / 50.0f) - 1.0f;
                triggerKarplusNote(rand() % 4, noteFreq, 0.35f, notePan);
            }
        }

        float pluckOutL = 0.0f;
        float pluckOutR = 0.0f;
        for (int k = 0; k < 4; ++k) {
            KarplusVoice& kv = g_karplusVoices[k];
            if (kv.active && kv.length > 0) {
                float sample = kv.delayBuffer[kv.index];
                float nextSample = (sample + kv.prevSample) * 0.5f * kv.feedback;
                kv.delayBuffer[kv.index] = nextSample;
                kv.prevSample = sample;
                kv.index = (kv.index + 1) % kv.length;

                float panL = 0.5f * (1.0f - kv.pan);
                float panR = 0.5f * (1.0f + kv.pan);
                pluckOutL += sample * kv.volume * panL;
                pluckOutR += sample * kv.volume * panR;
            }
        }

        // Send plucks through a feedback delay line for spatial depth
        float delayedL = delayL[delayIdx];
        float delayedR = delayR[delayIdx];
        delayL[delayIdx] = pluckOutL + delayedL * 0.40f;
        delayR[delayIdx] = pluckOutR + delayedR * 0.40f;
        delayIdx = (delayIdx + 1) % 12000;

        mixL += pluckOutL + delayedL * 0.30f;
        mixR += pluckOutR + delayedR * 0.30f;

        // -------------------------------------------------------------
        // Layer 3: Haor wetland night ambience (gentle water & crickets)
        // -------------------------------------------------------------
        waterPhase += 0.0003f;
        float waterNoise = audioNoise();
        float waterSound = processLP(waterNoise, waterLP, 0.02f) * (0.04f + 0.02f * std::sin(waterPhase));
        mixL += waterSound;
        mixR += waterSound;

        // -------------------------------------------------------------
        // Saw Proximity Buzz
        // -------------------------------------------------------------
        if (nearestSawDist < 300.0f && !isPaused) {
            float sawVol = (1.0f - (nearestSawDist / 300.0f)) * 0.12f;
            sawBuzzPhase += 110.0f * dt;
            if (sawBuzzPhase >= 1.0f) sawBuzzPhase -= 1.0f;
            float buzz = (sawBuzzPhase < 0.5f ? 1.0f : -1.0f) * sawVol;
            float panL = 0.5f * (1.0f - nearestSawPan);
            float panR = 0.5f * (1.0f + nearestSawPan);
            mixL += buzz * panL;
            mixR += buzz * panR;
        }

        // -------------------------------------------------------------
        // Mix SFX Voices
        // -------------------------------------------------------------
        for (int i = 0; i < MAX_SFX_VOICES; ++i) {
            SfxVoice& v = g_sfxVoices[i];
            if (v.active) {
                v.time += dt;
                if (v.time >= v.duration) {
                    v.active = false;
                    continue;
                }

                float progress = v.time / v.duration;
                float env = std::exp(-progress * 4.5f);
                float sfxSample = 0.0f;

                switch (v.id) {
                    case SND_JUMP: {
                        // Rising sine sweep (180 Hz to 440 Hz)
                        float freq = (180.0f + 260.0f * progress) * v.pitch;
                        v.phase1 += freq * dt;
                        sfxSample = std::sin(v.phase1 * 6.2831853f) * env * 0.40f;
                        break;
                    }
                    case SND_LAND: {
                        // Low thump from low-pass filtered noise burst
                        float noise = audioNoise();
                        float lp = processLP(noise, v.filterState, 0.05f);
                        sfxSample = lp * env * 0.45f;
                        break;
                    }
                    case SND_FOOTSTEP: {
                        // Gentle click
                        float tick = (v.time < 0.01f) ? audioNoise() : 0.0f;
                        sfxSample = processLP(tick, v.filterState, 0.08f) * 0.15f;
                        break;
                    }
                    case SND_COIN: {
                        // Two-note bell (988 Hz [B5] & 1319 Hz [E6]) with exponential decay
                        float f1 = (v.time < 0.08f) ? 988.0f : 1319.0f;
                        v.phase1 += f1 * dt;
                        v.phase2 += (f1 * 2.0f) * dt;
                        float bell = std::sin(v.phase1 * 6.2831853f) + 0.3f * std::sin(v.phase2 * 6.2831853f);
                        sfxSample = bell * env * 0.35f;
                        break;
                    }
                    case SND_FLIP: {
                        // Resonant whoosh and falling pitch "wub"
                        float freq = (500.0f - 380.0f * progress);
                        v.phase1 += freq * dt;
                        float whoosh = processLP(audioNoise(), v.filterState, 0.08f);
                        sfxSample = (std::sin(v.phase1 * 6.2831853f) * 0.6f + whoosh * 0.4f) * env * 0.40f;
                        break;
                    }
                    case SND_GHOST_ON: {
                        // Glassy ascending shimmer
                        float freq = 1200.0f + 600.0f * progress;
                        v.phase1 += freq * dt;
                        sfxSample = std::sin(v.phase1 * 6.2831853f) * env * 0.22f;
                        break;
                    }
                    case SND_GHOST_OFF: {
                        // Quieter descending shimmer
                        float freq = 1800.0f - 600.0f * progress;
                        v.phase1 += freq * dt;
                        sfxSample = std::sin(v.phase1 * 6.2831853f) * env * 0.16f;
                        break;
                    }
                    case SND_DEATH: {
                        // Heavy thud + descending tone
                        float freq = 200.0f - 140.0f * progress;
                        v.phase1 += freq * dt;
                        float thud = processLP(audioNoise(), v.filterState, 0.04f);
                        sfxSample = (std::sin(v.phase1 * 6.2831853f) * 0.5f + thud * 0.7f) * env * 0.55f;
                        break;
                    }
                    case SND_SPLASH: {
                        // Liquid water splash
                        float noise = audioNoise();
                        float lp = processLP(noise, v.filterState, 0.06f);
                        sfxSample = lp * env * 0.50f;
                        break;
                    }
                    case SND_EXIT_RELIGHT: {
                        // Ascending bell arpeggio
                        float notes[] = {293.66f, 369.99f, 440.0f, 587.33f, 739.99f};
                        int noteIdx = std::min(4, static_cast<int>(progress * 5.0f));
                        v.phase1 += notes[noteIdx] * dt;
                        sfxSample = std::sin(v.phase1 * 6.2831853f) * env * 0.38f;
                        break;
                    }
                    case SND_MENU_SELECT: {
                        v.phase1 += 600.0f * dt;
                        sfxSample = std::sin(v.phase1 * 6.2831853f) * env * 0.20f;
                        break;
                    }
                    case SND_GAME_OVER: {
                        float notes[] = {220.0f, 185.0f, 146.8f, 138.6f};
                        int noteIdx = std::min(3, static_cast<int>(progress * 4.0f));
                        v.phase1 += notes[noteIdx] * dt;
                        sfxSample = std::sin(v.phase1 * 6.2831853f) * env * 0.35f;
                        break;
                    }
                    case SND_VICTORY: {
                        float notes[] = {293.66f, 329.63f, 369.99f, 440.0f, 587.33f};
                        int noteIdx = std::min(4, static_cast<int>(progress * 5.0f));
                        v.phase1 += notes[noteIdx] * dt;
                        sfxSample = std::sin(v.phase1 * 6.2831853f) * env * 0.38f;
                        break;
                    }
                    default:
                        break;
                }

                float panL = 0.5f * (1.0f - v.pan);
                float panR = 0.5f * (1.0f + v.pan);
                mixL += sfxSample * v.volume * panL;
                mixR += sfxSample * v.volume * panR;
            }
        }

        // Apply master volume and low-pass if paused
        if (isPaused) {
            static float pauseLPL = 0.0f, pauseLPR = 0.0f;
            mixL = processLP(mixL, pauseLPL, 0.05f);
            mixR = processLP(mixR, pauseLPR, 0.05f);
        }

        mixL *= masterVol;
        mixR *= masterVol;

        // Master soft saturation limiter (tanh) prevents any digital clipping!
        out[2 * f]     = std::tanh(mixL);
        out[2 * f + 1] = std::tanh(mixR);
    }
}

// Queue sound effect from game thread to audio thread
void sendAudioEvent(SoundId id, float vol, float pan, float pitch) {
    SfxEvent evt;
    evt.id = id;
    evt.volume = vol;
    evt.pan = pan;
    evt.pitch = pitch;
    g_audioRingBuffer.push(evt);
}

// Initialize audio device
void initAudioEngine() {
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format   = ma_format_f32;
    config.playback.channels = 2;
    config.sampleRate        = AUDIO_SAMPLE_RATE;
    config.dataCallback      = audioDataCallback;
    config.pUserData         = nullptr;

    if (ma_device_init(nullptr, &config, &g_audioDevice) == MA_SUCCESS) {
        ma_device_start(&g_audioDevice);
        g_audioInitialized = true;
        std::cout << "Miniaudio engine initialized successfully (48 kHz stereo)." << std::endl;
    } else {
        std::cerr << "Warning: Audio device initialization failed. Running in silent mode." << std::endl;
        g_audioInitialized = false;
    }
}

// Shutdown audio device
void shutdownAudioEngine() {
    if (g_audioInitialized) {
        ma_device_uninit(&g_audioDevice);
        g_audioInitialized = false;
    }
}

// ============================================================================
// 4. LEVEL LOADING
// ============================================================================

std::string getExecutableDir() {
#ifdef __APPLE__
    char path[1024];
    uint32_t size = sizeof(path);
    if (_NSGetExecutablePath(path, &size) == 0) {
        std::string s(path);
        size_t lastSlash = s.find_last_of('/');
        if (lastSlash != std::string::npos) {
            return s.substr(0, lastSlash);
        }
    }
#endif
    return ".";
}

void parseMapFromLines(const std::vector<std::string>& lines) {
    g_levelMap.clear();
    g_saws.clear();
    g_coins.clear();
    g_ghostLight.clear();

    for (int r = 0; r < (int)lines.size() && r < LEVEL_ROWS; ++r) {
        g_levelMap.push_back(lines[r]);
        std::vector<float> lightRow(lines[r].size(), 0.0f);
        g_ghostLight.push_back(lightRow);

        for (int c = 0; c < (int)lines[r].size(); ++c) {
            char ch = lines[r][c];
            float tileX = c * TILE_SIZE;
            float tileY = (17 - r) * TILE_SIZE;

            if (ch == 'P') {
                g_player.spawnX = tileX + (TILE_SIZE - g_player.width) * 0.5f;
                g_player.spawnY = tileY;
                g_player.x = g_player.spawnX;
                g_player.y = g_player.spawnY;
                g_player.vx = 0.0f;
                g_player.vy = 0.0f;
                g_player.g = -GRAVITY;
                g_player.isGrounded = true;
                g_player.flipRotation = 0.0f;
                g_player.squashX = 1.0f;
                g_player.squashY = 1.0f;
            } else if (ch == 'S') {
                Saw saw;
                saw.baseX = tileX + 16.0f;
                saw.baseY = tileY + 16.0f;
                saw.currentX = saw.baseX;
                saw.currentY = saw.baseY;
                saw.angle = 0.0f;
                saw.patrolTimer = static_cast<float>(c);
                saw.radius = 14.0f;
                g_saws.push_back(saw);
            } else if (ch == 'o') {
                Coin coin;
                coin.row = r;
                coin.col = c;
                coin.x = tileX + 16.0f;
                coin.y = tileY + 16.0f;
                coin.collected = false;
                coin.bobTimer = static_cast<float>(c);
                g_coins.push_back(coin);
            } else if (ch == 'E') {
                g_exitPost.row = r;
                g_exitPost.col = c;
                g_exitPost.x = tileX + 16.0f;
                g_exitPost.y = tileY;
                g_exitPost.relit = false;
                g_exitPost.shockwaveRadius = 0.0f;
                g_exitPost.timer = 0.0f;
            }
        }
    }

    g_mapRows = static_cast<int>(g_levelMap.size());
    g_mapCols = g_mapRows > 0 ? static_cast<int>(g_levelMap[0].size()) : 0;
    g_cameraX = 0.0f;
    g_cameraY = 0.0f;
    g_targetCameraX = 0.0f;
    g_targetCameraY = 0.0f;
    g_levelBannerTimer = 3.5f; // Show banner for 3.5s

    // Ambient fireflies (Stage A3: ~30 fireflies)
    g_fireflies.clear();
    for (int i = 0; i < 30; ++i) {
        Firefly f;
        f.baseX = (static_cast<float>(rand() % 1000) / 1000.0f) * (g_mapCols * TILE_SIZE);
        f.baseY = 60.0f + (static_cast<float>(rand() % 1000) / 1000.0f) * 460.0f;
        f.x = f.baseX;
        f.y = f.baseY;
        f.speed = 0.7f + (rand() % 100) / 100.0f;
        f.phase = static_cast<float>(rand() % 628) / 100.0f;
        f.glowPhase = static_cast<float>(rand() % 628) / 100.0f;
        g_fireflies.push_back(f);
    }
}

bool loadLevelIndex(int levelIdx) {
    g_currentLevelIndex = levelIdx;
    g_audioLevelIntensity.store(levelIdx, std::memory_order_relaxed);
    std::string filename = "levels/level" + std::to_string(levelIdx) + ".txt";

    std::vector<std::string> candidates = {
        filename,
        getExecutableDir() + "/" + filename,
        "/Users/abuhasanrafsan/Desktop/ULTO/" + filename,
        "../" + filename
    };

    std::ifstream file;
    for (const auto& path : candidates) {
        file.open(path);
        if (file.is_open()) {
            break;
        }
    }

    if (!file.is_open()) {
        std::cerr << "Warning: Could not open " << filename << ". Using embedded default." << std::endl;
        parseMapFromLines(EMBEDDED_LEVEL1);
        return false;
    }

    std::vector<std::string> lines;
    std::string line;
    while (std::getline(file, line) && (int)lines.size() < LEVEL_ROWS) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        lines.push_back(line);
    }
    file.close();

    if (lines.size() < 18) {
        parseMapFromLines(EMBEDDED_LEVEL1);
        return false;
    }

    parseMapFromLines(lines);
    return true;
}

void resetGame() {
    g_score = 0;
    g_lives = 3;
    loadLevelIndex(1);
    g_gameState = STATE_MENU;
    g_fadeAlpha = 0.0f;
}

// ============================================================================
// 5. UPDATE LOGIC & PHYSICS
// ============================================================================

double getTimeInSeconds() {
    using namespace std::chrono;
    static auto startTime = high_resolution_clock::now();
    auto now = high_resolution_clock::now();
    duration<double> elapsed = now - startTime;
    return elapsed.count();
}

void worldToScreen(float wx, float wy, float& sx, float& sy) {
    sx = (wx - g_cameraX) * ZOOM;
    sy = (wy - g_cameraY) * ZOOM;
}

void getLanternPosition(float& lx, float& ly) {
    lx = g_player.x + 10.0f + g_player.facingDirection * 14.0f;
    ly = g_player.y + 18.0f;
}

void getLightCenterWorld(float& outX, float& outY) {
    float lanternX, lanternY;
    getLanternPosition(lanternX, lanternY);

    float mouseWorldX = (g_mouseLogicalX / ZOOM) + g_cameraX;
    float mouseWorldY = (g_mouseLogicalY / ZOOM) + g_cameraY;

    float dx = mouseWorldX - lanternX;
    float dy = mouseWorldY - lanternY;
    float dist = std::hypot(dx, dy);

    if (dist > MAX_AIM_OFFSET) {
        dx = (dx / dist) * MAX_AIM_OFFSET;
        dy = (dy / dist) * MAX_AIM_OFFSET;
    }

    outX = lanternX + dx;
    outY = lanternY + dy;
}

void tryFlipGravity() {
    if (g_gameState != STATE_PLAYING || g_isPaused) return;
    if (g_player.isGrounded) {
        g_player.g = -g_player.g;
        g_player.isGrounded = false;
        g_player.coyoteTimer = 0.0f;
        g_player.vy = 0.0f;

        g_audioGravityUp.store(g_player.g > 0.0f, std::memory_order_relaxed);
        sendAudioEvent(SND_FLIP, 0.8f, 0.0f);
        spawnParticles(g_player.x + 10.0f, g_player.y + 17.0f, 14, 4); // Flip sparks
    }
}

void requestJump() {
    if (g_gameState == STATE_PLAYING && !g_isPaused) {
        g_player.jumpBufferTimer = JUMP_BUFFER_TIME;
    }
}

void updateGhostPlatforms(float dt) {
    float lightX, lightY;
    getLightCenterWorld(lightX, lightY);

    bool ghostActivated = false;
    bool ghostDeactivated = false;

    for (int r = 0; r < g_mapRows; ++r) {
        for (int c = 0; c < g_mapCols; ++c) {
            if (g_levelMap[r][c] == 'g') {
                float tileLeft = c * TILE_SIZE;
                float tileRight = (c + 1) * TILE_SIZE;
                float tileBottom = (17 - r) * TILE_SIZE;
                float tileTop = (18 - r) * TILE_SIZE;

                float nearX = std::max(tileLeft, std::min(lightX, tileRight));
                float nearY = std::max(tileBottom, std::min(lightY, tileTop));
                float dist = std::hypot(lightX - nearX, lightY - nearY);

                float target = (dist <= LIGHT_RADIUS) ? 1.0f : 0.0f;
                float prevLight = g_ghostLight[r][c];
                g_ghostLight[r][c] += (target - g_ghostLight[r][c]) * std::min(1.0f, dt * GHOST_FADE_SPEED);

                if (prevLight <= GHOST_SOLID_THRESHOLD && g_ghostLight[r][c] > GHOST_SOLID_THRESHOLD) {
                    ghostActivated = true;
                } else if (prevLight > GHOST_SOLID_THRESHOLD && g_ghostLight[r][c] <= GHOST_SOLID_THRESHOLD) {
                    ghostDeactivated = true;
                }
            }
        }
    }

    g_ghostSoundThrottle -= dt;
    if (g_ghostSoundThrottle <= 0.0f) {
        if (ghostActivated) {
            sendAudioEvent(SND_GHOST_ON, 0.45f);
            g_ghostSoundThrottle = 0.18f;
        } else if (ghostDeactivated) {
            sendAudioEvent(SND_GHOST_OFF, 0.35f);
            g_ghostSoundThrottle = 0.18f;
        }
    }
}

void killPlayer() {
    g_lives--;
    g_screenShakeTimer = 0.45f;
    g_screenShakeIntensity = 14.0f;
    g_screenFlashTimer = 0.30f;
    g_hitStopTimer = 0.06f; // Stage A6: 60 ms freeze frame on death

    sendAudioEvent(SND_DEATH, 0.9f);
    spawnParticles(g_player.x + 10.0f, g_player.y + 17.0f, 40, 2);

    if (g_lives <= 0) {
        g_gameState = STATE_GAME_OVER;
        sendAudioEvent(SND_GAME_OVER, 0.8f);
    } else {
        g_player.x = g_player.spawnX;
        g_player.y = g_player.spawnY;
        g_player.vx = 0.0f;
        g_player.vy = 0.0f;
        g_player.g = -GRAVITY;
        g_player.isGrounded = true;
        g_player.coyoteTimer = 0.0f;
        g_player.jumpBufferTimer = 0.0f;
        g_player.flipRotation = 0.0f;
        g_audioGravityUp.store(false, std::memory_order_relaxed);

        // Snap camera smoothly back to spawn area
        float visibleWorldW = LOGICAL_WIDTH / ZOOM;
        g_targetCameraX = std::max(0.0f, (g_player.spawnX + g_player.width * 0.5f) - (visibleWorldW * 0.5f));
        g_cameraX = g_targetCameraX;
        g_targetCameraY = 0.0f;
        g_cameraY = 0.0f;
    }
}

void updateHazardsAndItems(float dt) {
    float px = g_player.x;
    float py = g_player.y;
    float pw = g_player.width;
    float ph = g_player.height;

    // 1. Spikes
    int minCol = static_cast<int>(std::floor(px / TILE_SIZE));
    int maxCol = static_cast<int>(std::floor((px + pw) / TILE_SIZE));
    int minRow = 17 - static_cast<int>(std::floor((py + ph) / TILE_SIZE));
    int maxRow = 17 - static_cast<int>(std::floor(py / TILE_SIZE));

    for (int r = minRow; r <= maxRow; ++r) {
        for (int c = minCol; c <= maxCol; ++c) {
            if (r >= 0 && r < g_mapRows && c >= 0 && c < g_mapCols) {
                char tile = g_levelMap[r][c];
                float tileLeft = c * TILE_SIZE;
                float tileRight = (c + 1) * TILE_SIZE;
                float tileBottom = (17 - r) * TILE_SIZE;
                float tileTop = (18 - r) * TILE_SIZE;

                if (tile == '^') {
                    if (px + pw > tileLeft + 6.0f && px < tileRight - 6.0f &&
                        py < tileBottom + 20.0f && py + ph > tileBottom) {
                        killPlayer();
                        return;
                    }
                } else if (tile == 'v') {
                    if (px + pw > tileLeft + 6.0f && px < tileRight - 6.0f &&
                        py + ph > tileTop - 20.0f && py < tileTop) {
                        killPlayer();
                        return;
                    }
                }
            }
        }
    }

    // 2. Rotating Saws
    float nearestSawDist = 9999.0f;
    float nearestSawPan = 0.0f;

    for (auto& saw : g_saws) {
        saw.patrolTimer += dt;
        saw.currentX = saw.baseX + std::sin(saw.patrolTimer * 2.5f) * 64.0f;
        saw.angle += 380.0f * dt;

        float nearX = std::max(px, std::min(saw.currentX, px + pw));
        float nearY = std::max(py, std::min(saw.currentY, py + ph));
        float dist = std::hypot(saw.currentX - nearX, saw.currentY - nearY);

        if (dist < nearestSawDist) {
            nearestSawDist = dist;
            nearestSawPan = std::max(-1.0f, std::min(1.0f, (saw.currentX - (px + 10.0f)) / 250.0f));
        }

        if (dist < saw.radius) {
            killPlayer();
            return;
        }
    }

    g_audioNearestSawDist.store(nearestSawDist, std::memory_order_relaxed);
    g_audioNearestSawPan.store(nearestSawPan, std::memory_order_relaxed);

    // 3. Coins
    for (auto& coin : g_coins) {
        if (!coin.collected) {
            coin.bobTimer += dt;
            float coinY = coin.y + std::sin(coin.bobTimer * 4.0f) * 4.0f;
            float nearX = std::max(px, std::min(coin.x, px + pw));
            float nearY = std::max(py, std::min(coinY, py + ph));
            float dist = std::hypot(coin.x - nearX, coinY - nearY);

            if (dist < 15.0f) {
                coin.collected = true;
                g_score += 100;
                sendAudioEvent(SND_COIN, 0.7f, (coin.x - (g_cameraX + 500.0f)) / 500.0f);
                spawnParticles(coin.x, coinY, 16, 1); // Sparkle burst
            }
        }
    }

    // 4. Exit Lantern Post & Shockwave
    if (!g_exitPost.relit) {
        float nearX = std::max(px, std::min(g_exitPost.x, px + pw));
        float nearY = std::max(py, std::min(g_exitPost.y + 24.0f, py + ph));
        float dist = std::hypot(g_exitPost.x - nearX, (g_exitPost.y + 24.0f) - nearY);

        if (dist < 28.0f) {
            g_exitPost.relit = true;
            g_exitPost.timer = 0.0f;
            g_exitPost.shockwaveRadius = 0.0f;
            sendAudioEvent(SND_EXIT_RELIGHT, 0.9f);
            spawnParticles(g_exitPost.x, g_exitPost.y + 36.0f, 45, 1);

            // Stage A6: All ghost tiles briefly illuminate at full power!
            for (int r = 0; r < g_mapRows; ++r) {
                for (int c = 0; c < g_mapCols; ++c) {
                    if (g_levelMap[r][c] == 'g') {
                        g_ghostLight[r][c] = 1.0f;
                    }
                }
            }
        }
    } else {
        g_exitPost.timer += dt;
        g_exitPost.shockwaveRadius += dt * 320.0f;
        g_audioExitSwell.store(std::min(1.0f, g_exitPost.timer), std::memory_order_relaxed);

        if (g_exitPost.timer > 1.6f) {
            g_audioExitSwell.store(0.0f, std::memory_order_relaxed);
            if (g_currentLevelIndex < 3) {
                loadLevelIndex(g_currentLevelIndex + 1);
            } else {
                g_gameState = STATE_VICTORY;
                sendAudioEvent(SND_VICTORY, 0.9f);
            }
        }
    }

    // 5. Falling into the Haor wetland water
    if (g_player.y < 28.0f) {
        sendAudioEvent(SND_SPLASH, 0.8f);
        spawnParticles(g_player.x + 10.0f, 26.0f, 20, 5); // Splash droplets
        killPlayer();
    }
}

void updateParticles(float dt) {
    for (size_t i = 0; i < g_particles.size(); ) {
        Particle& p = g_particles[i];
        p.life += dt;
        if (p.life >= p.maxLife) {
            g_particles.erase(g_particles.begin() + i);
            continue;
        }

        p.x += p.vx * dt;
        p.y += p.vy * dt;
        if (p.type != 3) {
            p.vy -= 220.0f * dt;
        }
        p.alpha = 1.0f - (p.life / p.maxLife);
        ++i;
    }

    // Update ambient fireflies (Stage A3)
    for (auto& f : g_fireflies) {
        f.phase += dt * f.speed;
        f.glowPhase += dt * (f.speed * 2.2f);
        f.x = f.baseX + std::sin(f.phase) * 25.0f;
        f.y = f.baseY + std::cos(f.phase * 0.7f) * 16.0f;
    }
}

void spawnParticles(float x, float y, int count, int type) {
    for (int i = 0; i < count; ++i) {
        if ((int)g_particles.size() >= MAX_PARTICLES) {
            g_particles.erase(g_particles.begin());
        }

        Particle p;
        p.x = x;
        p.y = y;
        p.type = type;

        float angle = (static_cast<float>(rand() % 628) / 100.0f);
        float speed = 40.0f + static_cast<float>(rand() % 160);

        if (type == 0) {
            // Landing / step dust
            p.vx = std::cos(angle) * speed * 0.5f;
            p.vy = std::abs(std::sin(angle)) * speed * 0.4f;
            p.r = 0.55f; p.g = 0.65f; p.b = 0.75f;
            p.maxLife = 0.35f;
            p.size = 2.5f;
        } else if (type == 1) {
            // Coin gold sparkle
            p.vx = std::cos(angle) * speed;
            p.vy = std::sin(angle) * speed;
            p.r = COLOR_GOLD_R; p.g = COLOR_GOLD_G; p.b = COLOR_GOLD_B;
            p.maxLife = 0.50f;
            p.size = 3.0f;
        } else if (type == 2) {
            // Death explosion
            p.vx = std::cos(angle) * speed * 1.6f;
            p.vy = std::sin(angle) * speed * 1.6f;
            p.r = 1.0f; p.g = 0.35f; p.b = 0.35f;
            p.maxLife = 0.65f;
            p.size = 3.5f;
        } else if (type == 4) {
            // Gravity flip spark trail
            p.vx = std::cos(angle) * speed * 0.9f;
            p.vy = std::sin(angle) * speed * 0.9f;
            p.r = COLOR_GHOST_R; p.g = COLOR_GHOST_G; p.b = COLOR_GHOST_B;
            p.maxLife = 0.40f;
            p.size = 2.5f;
        } else if (type == 5) {
            // Water splash droplets
            p.vx = std::cos(angle) * speed * 0.8f;
            p.vy = std::abs(std::sin(angle)) * speed * 1.2f;
            p.r = 0.4f; p.g = 0.85f; p.b = 0.95f;
            p.maxLife = 0.55f;
            p.size = 3.0f;
        }

        p.life = 0.0f;
        p.alpha = 1.0f;
        g_particles.push_back(p);
    }
}

void updateSimulation(float dt) {
    g_globalTime += dt;

    if (g_gameState != STATE_PLAYING) {
        updateParticles(dt);
        return;
    }

    if (g_isPaused) return;

    // Stage A6: Hit-stop freeze on death
    if (g_hitStopTimer > 0.0f) {
        g_hitStopTimer -= dt;
        return;
    }

    // Timers
    if (g_levelBannerTimer > 0.0f) g_levelBannerTimer -= dt;
    if (g_controlsHintTimer > 0.0f) g_controlsHintTimer -= dt;
    if (g_screenShakeTimer > 0.0f) g_screenShakeTimer -= dt;
    if (g_screenFlashTimer > 0.0f) g_screenFlashTimer -= dt;

    // 1. Horizontal movement
    g_player.vx = 0.0f;
    if (g_input.left) {
        g_player.vx -= MOVE_SPEED;
        g_player.facingDirection = -1;
    }
    if (g_input.right) {
        g_player.vx += MOVE_SPEED;
        g_player.facingDirection = 1;
    }

    // 2. Walk cycle & footstep SFX / dust (Stage A4, B2)
    if (std::abs(g_player.vx) > 10.0f && g_player.isGrounded) {
        g_player.walkTimer += dt * 14.0f;
        if (g_player.walkTimer - g_player.lastStepCycle > 3.14159f) {
            g_player.lastStepCycle = g_player.walkTimer;
            sendAudioEvent(SND_FOOTSTEP, 0.18f);
            spawnParticles(g_player.x + 10.0f, g_player.y, 2, 0); // Footstep dust
        }
    } else {
        g_player.walkTimer += dt * 2.0f;
    }

    // 3. Smooth 180 degree rotation on flip (Stage A4)
    float targetRotation = (g_player.g < 0.0f) ? 0.0f : 180.0f;
    g_player.flipRotation += (targetRotation - g_player.flipRotation) * std::min(1.0f, dt * 14.0f);

    // 4. Squash & stretch decay (Stage A4)
    g_player.squashX += (1.0f - g_player.squashX) * std::min(1.0f, dt * 10.0f);
    g_player.squashY += (1.0f - g_player.squashY) * std::min(1.0f, dt * 10.0f);

    // 5. Eye blink timer (Stage A4)
    g_player.blinkTimer += dt;
    if (g_player.blinkTimer > 3.6f) {
        if (g_player.blinkTimer > 3.75f) {
            g_player.blinkTimer = 0.0f;
        }
    }

    // 6. Damped spring lantern swing (Stage A4)
    float targetLanternAngle = -g_player.vx * 0.12f;
    float springForce = (targetLanternAngle - g_player.lanternAngle) * 45.0f;
    g_player.lanternAngVel += (springForce - g_player.lanternAngVel * 7.0f) * dt;
    g_player.lanternAngle += g_player.lanternAngVel * dt;

    // 7. Coyote & Jump Buffer
    if (g_player.isGrounded) {
        g_player.coyoteTimer = COYOTE_TIME;
    } else if (g_player.coyoteTimer > 0.0f) {
        g_player.coyoteTimer -= dt;
    }

    if (g_player.jumpBufferTimer > 0.0f) {
        g_player.jumpBufferTimer -= dt;
    }

    // 8. Jump execution with stretch
    if (g_player.jumpBufferTimer > 0.0f && (g_player.isGrounded || g_player.coyoteTimer > 0.0f)) {
        float jumpSign = (g_player.g < 0.0f) ? 1.0f : -1.0f;
        g_player.vy = jumpSign * JUMP_SPEED;
        g_player.isGrounded = false;
        g_player.coyoteTimer = 0.0f;
        g_player.jumpBufferTimer = 0.0f;

        // Stage A4: stretch on jump
        g_player.squashY = 1.25f;
        g_player.squashX = 0.82f;

        sendAudioEvent(SND_JUMP, 0.7f);
        spawnParticles(g_player.x + 10.0f, g_player.y, 6, 0);
    }

    // 9. Move X and resolve X
    g_player.x += g_player.vx * dt;
    resolveCollisionX();

    // 10. Move Y and resolve Y
    g_player.vy += g_player.g * dt;
    if (g_player.vy < -MAX_FALL_SPEED) g_player.vy = -MAX_FALL_SPEED;
    if (g_player.vy > MAX_FALL_SPEED)  g_player.vy = MAX_FALL_SPEED;

    g_player.y += g_player.vy * dt;
    resolveCollisionY();

    // 11. Update ghost platforms, hazards, particles
    updateGhostPlatforms(dt);
    updateHazardsAndItems(dt);
    updateParticles(dt);

    // 12. Camera lerp and clamping in X and Y (Stage A5: closer ZOOM = 1.4)
    float visibleWorldW = LOGICAL_WIDTH / ZOOM;
    float playerCenterX = g_player.x + g_player.width * 0.5f;
    g_targetCameraX = playerCenterX - (visibleWorldW * 0.5f);
    float maxCamX = std::max(0.0f, (g_mapCols * TILE_SIZE) - visibleWorldW);
    g_targetCameraX = std::max(0.0f, std::min(g_targetCameraX, maxCamX));

    float visibleWorldH = LOGICAL_HEIGHT / ZOOM;
    float playerCenterY = g_player.y + g_player.height * 0.5f;
    // Keep ceiling (Y = 576) completely visible below the HUD with comfortable margin
    float maxCamY = std::max(0.0f, (LEVEL_ROWS * TILE_SIZE) - (530.0f / ZOOM));
    g_targetCameraY = playerCenterY - (visibleWorldH * 0.5f);
    g_targetCameraY = std::max(0.0f, std::min(g_targetCameraY, maxCamY));

    g_cameraX += (g_targetCameraX - g_cameraX) * std::min(1.0f, dt * 6.0f);
    g_cameraX = std::max(0.0f, std::min(g_cameraX, maxCamX));

    g_cameraY += (g_targetCameraY - g_cameraY) * std::min(1.0f, dt * 7.5f);
    g_cameraY = std::max(0.0f, std::min(g_cameraY, maxCamY));
}

void timerCallback(int value) {
    double currentTime = getTimeInSeconds();
    double frameTime = currentTime - g_previousTimeSeconds;
    g_previousTimeSeconds = currentTime;

    if (frameTime > 0.25) {
        frameTime = 0.25;
    }

    g_timeAccumulator += frameTime;
    while (g_timeAccumulator >= FIXED_DT) {
        updateSimulation(static_cast<float>(FIXED_DT));
        g_timeAccumulator -= FIXED_DT;
    }

    glutPostRedisplay();
    glutTimerFunc(16, timerCallback, 0);
}

// ============================================================================
// 6. COLLISION RESOLUTION (AABB)
// ============================================================================

bool isTileSolid(int row, int col) {
    if (g_mapRows <= 0 || g_mapCols <= 0) return false;
    if (row < 0 || row >= g_mapRows) return true;
    if (col < 0 || col >= g_mapCols) return true;

    char tile = g_levelMap[row][col];
    if (tile == '#') return true;
    if (tile == 'g') return g_ghostLight[row][col] > GHOST_SOLID_THRESHOLD;
    return false;
}

void resolveCollisionX() {
    float pBottom = g_player.y + 0.05f;
    float pTop = g_player.y + g_player.height - 0.05f;

    int minCol = static_cast<int>(std::floor(g_player.x / TILE_SIZE));
    int maxCol = static_cast<int>(std::floor((g_player.x + g_player.width - 0.001f) / TILE_SIZE));
    int minRow = 17 - static_cast<int>(std::floor((pTop - 0.001f) / TILE_SIZE));
    int maxRow = 17 - static_cast<int>(std::floor(pBottom / TILE_SIZE));

    for (int r = minRow; r <= maxRow; ++r) {
        for (int c = minCol; c <= maxCol; ++c) {
            if (isTileSolid(r, c)) {
                float tileLeft = c * TILE_SIZE;
                float tileRight = (c + 1) * TILE_SIZE;
                float tileBottom = (17 - r) * TILE_SIZE;
                float tileTop = (18 - r) * TILE_SIZE;

                if (g_player.x < tileRight && g_player.x + g_player.width > tileLeft &&
                    pBottom < tileTop && pTop > tileBottom) {
                    if (g_player.vx > 0.0f) {
                        g_player.x = tileLeft - g_player.width;
                        g_player.vx = 0.0f;
                    } else if (g_player.vx < 0.0f) {
                        g_player.x = tileRight;
                        g_player.vx = 0.0f;
                    }
                }
            }
        }
    }
}

void resolveCollisionY() {
    float pLeft = g_player.x + 0.05f;
    float pRight = g_player.x + g_player.width - 0.05f;

    int minCol = static_cast<int>(std::floor(pLeft / TILE_SIZE));
    int maxCol = static_cast<int>(std::floor((pRight - 0.001f) / TILE_SIZE));
    int minRow = 17 - static_cast<int>(std::floor((g_player.y + g_player.height - 0.001f) / TILE_SIZE));
    int maxRow = 17 - static_cast<int>(std::floor(g_player.y / TILE_SIZE));

    bool wasGrounded = g_player.isGrounded;
    g_player.isGrounded = false;

    if (g_player.vy <= 0.0f) {
        for (int r = minRow; r <= maxRow; ++r) {
            for (int c = minCol; c <= maxCol; ++c) {
                if (isTileSolid(r, c)) {
                    float tileLeft = c * TILE_SIZE;
                    float tileRight = (c + 1) * TILE_SIZE;
                    float tileBottom = (17 - r) * TILE_SIZE;
                    float tileTop = (18 - r) * TILE_SIZE;

                    if (pRight > tileLeft && pLeft < tileRight &&
                        g_player.y < tileTop && g_player.y + g_player.height > tileBottom) {
                        g_player.y = tileTop;

                        // Landing effects (Stage A4, B2)
                        if (!wasGrounded && g_player.vy < -180.0f) {
                            sendAudioEvent(SND_LAND, 0.6f);
                            spawnParticles(g_player.x + 10.0f, g_player.y, 8, 0);
                            g_player.squashY = 0.78f;
                            g_player.squashX = 1.22f;
                        }

                        g_player.vy = 0.0f;
                        if (g_player.g < 0.0f) {
                            g_player.isGrounded = true;
                        }
                    }
                }
            }
        }
    } else {
        for (int r = maxRow; r >= minRow; --r) {
            for (int c = minCol; c <= maxCol; ++c) {
                if (isTileSolid(r, c)) {
                    float tileLeft = c * TILE_SIZE;
                    float tileRight = (c + 1) * TILE_SIZE;
                    float tileBottom = (17 - r) * TILE_SIZE;
                    float tileTop = (18 - r) * TILE_SIZE;

                    if (pRight > tileLeft && pLeft < tileRight &&
                        g_player.y < tileTop && g_player.y + g_player.height > tileBottom) {
                        g_player.y = tileBottom - g_player.height;

                        if (!wasGrounded && g_player.vy > 180.0f) {
                            sendAudioEvent(SND_LAND, 0.6f);
                            spawnParticles(g_player.x + 10.0f, g_player.y + g_player.height, 8, 0);
                            g_player.squashY = 0.78f;
                            g_player.squashX = 1.22f;
                        }

                        g_player.vy = 0.0f;
                        if (g_player.g > 0.0f) {
                            g_player.isGrounded = true;
                        }
                    }
                }
            }
        }
    }
}

// ============================================================================
// 7. LIGHTING OVERLAY (Stage A1)
// ============================================================================

void drawLightingOverlay() {
    float lightWorldX, lightWorldY;
    getLightCenterWorld(lightWorldX, lightWorldY);

    float screenCenterX, screenCenterY;
    worldToScreen(lightWorldX, lightWorldY, screenCenterX, screenCenterY);

    float flicker = 1.0f + 0.025f * std::sin(g_globalTime * 17.0f) + 0.015f * std::cos(g_globalTime * 29.0f);
    float drawnR = LIGHT_RADIUS * flicker * ZOOM;

    // Switch to clean SCREEN space projection (0..W, 0..H)
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    gluOrtho2D(0.0, LOGICAL_WIDTH, 0.0, LOGICAL_HEIGHT);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glShadeModel(GL_SMOOTH);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    float r1 = 0.45f * drawnR;
    float r2 = 0.80f * drawnR;
    float r3 = 1.00f * drawnR;
    float rOuter = 2500.0f;

    const int SEGMENTS = 96;
    static float cosA[97];
    static float sinA[97];
    static bool trigInit = false;
    if (!trigInit) {
        for (int i = 0; i <= SEGMENTS; ++i) {
            float ang = (i * 2.0f * 3.14159265358979323846f) / SEGMENTS;
            cosA[i] = std::cos(ang);
            sinA[i] = std::sin(ang);
        }
        trigInit = true;
    }

    // 1. Core GL_TRIANGLE_FAN (radii 0 to 0.45R)
    glBegin(GL_TRIANGLE_FAN);
    glColor4f(OVERLAY_R, OVERLAY_G, OVERLAY_B, 0.0f);
    glVertex2f(screenCenterX, screenCenterY);

    glColor4f(OVERLAY_R, OVERLAY_G, OVERLAY_B, 0.05f);
    for (int i = 0; i <= SEGMENTS; ++i) {
        glVertex2f(screenCenterX + cosA[i] * r1, screenCenterY + sinA[i] * r1);
    }
    glEnd();

    // 2. Inner GL_QUAD_STRIP ring (radii 0.45R to 0.80R)
    glBegin(GL_QUAD_STRIP);
    for (int i = 0; i <= SEGMENTS; ++i) {
        glColor4f(OVERLAY_R, OVERLAY_G, OVERLAY_B, 0.05f);
        glVertex2f(screenCenterX + cosA[i] * r1, screenCenterY + sinA[i] * r1);

        glColor4f(OVERLAY_R, OVERLAY_G, OVERLAY_B, 0.35f);
        glVertex2f(screenCenterX + cosA[i] * r2, screenCenterY + sinA[i] * r2);
    }
    glEnd();

    // 3. Edge GL_QUAD_STRIP ring (radii 0.80R to 1.00R)
    glBegin(GL_QUAD_STRIP);
    for (int i = 0; i <= SEGMENTS; ++i) {
        glColor4f(OVERLAY_R, OVERLAY_G, OVERLAY_B, 0.35f);
        glVertex2f(screenCenterX + cosA[i] * r2, screenCenterY + sinA[i] * r2);

        glColor4f(OVERLAY_R, OVERLAY_G, OVERLAY_B, DARK_ALPHA);
        glVertex2f(screenCenterX + cosA[i] * r3, screenCenterY + sinA[i] * r3);
    }
    glEnd();

    // 4. Outer GL_QUAD_STRIP ring (radii 1.00R to 2500 px)
    glBegin(GL_QUAD_STRIP);
    for (int i = 0; i <= SEGMENTS; ++i) {
        glColor4f(OVERLAY_R, OVERLAY_G, OVERLAY_B, DARK_ALPHA);
        glVertex2f(screenCenterX + cosA[i] * r3, screenCenterY + sinA[i] * r3);

        glColor4f(OVERLAY_R, OVERLAY_G, OVERLAY_B, DARK_ALPHA);
        glVertex2f(screenCenterX + cosA[i] * rOuter, screenCenterY + sinA[i] * rOuter);
    }
    glEnd();

    // 5. Warm additive glow (fan of radius 0.9R, center alpha 0.28 gold, edge 0)
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBegin(GL_TRIANGLE_FAN);
    glColor4f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B, 0.28f);
    glVertex2f(screenCenterX, screenCenterY);

    glColor4f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B, 0.0f);
    for (int i = 0; i <= SEGMENTS; ++i) {
        glVertex2f(screenCenterX + cosA[i] * 0.90f * drawnR, screenCenterY + sinA[i] * 0.90f * drawnR);
    }
    glEnd();

    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // 6. Aiming ring
    glColor4f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B, 0.85f);
    glLineWidth(1.5f);
    glBegin(GL_LINE_LOOP);
    for (int i = 0; i < 24; ++i) {
        float a = (i * 2.0f * 3.14159265358979323846f) / 24.0f;
        glVertex2f(screenCenterX + std::cos(a) * 4.5f, screenCenterY + std::sin(a) * 4.5f);
    }
    glEnd();

    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

// ============================================================================
// 8. DRAWING & RENDERING (Part A Visual Polish)
// ============================================================================

int getTextWidth(void* font, const std::string& text) {
    return glutBitmapLength(font, reinterpret_cast<const unsigned char*>(text.c_str()));
}

// Draw text with shadow (Stage A5)
void drawShadowedText(float x, float y, const std::string& text, void* font, float r, float g, float b, float a = 1.0f) {
    // Drop shadow
    glColor4f(0.0f, 0.0f, 0.0f, 0.70f * a);
    glRasterPos2f(x + 1.5f, y - 1.5f);
    for (char c : text) glutBitmapCharacter(font, c);

    // Foreground text
    glColor4f(r, g, b, a);
    glRasterPos2f(x, y);
    for (char c : text) glutBitmapCharacter(font, c);
}

// Stage A3: Smooth Parallax Background with Moon, Stars, Tea Garden Hills, and Water
void drawParallaxBackground() {
    float camYParallax = g_cameraY * ZOOM;

    // 1. Far Starfield (two sizes, twinkling, celestial parallax)
    glPointSize(1.5f);
    glBegin(GL_POINTS);
    for (int i = 0; i < 45; ++i) {
        float sx = std::fmod((i * 47.0f) - g_cameraX * 0.05f * ZOOM, LOGICAL_WIDTH);
        if (sx < 0.0f) sx += LOGICAL_WIDTH;
        float sy = 220.0f + std::fmod(i * 37.0f, 360.0f) - camYParallax * 0.04f;
        float tw = 0.5f + 0.5f * std::sin(g_globalTime * 3.0f + i);
        glColor4f(0.85f, 0.88f, 1.0f, tw);
        glVertex2f(sx, sy);
    }
    glEnd();

    glPointSize(2.5f);
    glBegin(GL_POINTS);
    for (int i = 0; i < 20; ++i) {
        float sx = std::fmod((i * 97.0f) - g_cameraX * 0.05f * ZOOM, LOGICAL_WIDTH);
        if (sx < 0.0f) sx += LOGICAL_WIDTH;
        float sy = 280.0f + std::fmod(i * 53.0f, 300.0f) - camYParallax * 0.04f;
        float tw = 0.6f + 0.4f * std::sin(g_globalTime * 2.0f + i * 2.0f);
        glColor4f(1.0f, 0.95f, 0.85f, tw);
        glVertex2f(sx, sy);
    }
    glEnd();

    // 2. Large Soft Moon (Triangle fan glow)
    float moonScreenX = 820.0f - std::fmod(g_cameraX * 0.03f, 400.0f);
    float moonScreenY = 490.0f - camYParallax * 0.08f;

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE); // Additive halo
    glBegin(GL_TRIANGLE_FAN);
    glColor4f(0.95f, 0.95f, 0.85f, 0.35f);
    glVertex2f(moonScreenX, moonScreenY);
    glColor4f(0.95f, 0.95f, 0.85f, 0.0f);
    for (int i = 0; i <= 32; ++i) {
        float a = (i * 2.0f * 3.14159f) / 32;
        glVertex2f(moonScreenX + std::cos(a) * 60.0f, moonScreenY + std::sin(a) * 60.0f);
    }
    glEnd();

    // Moon disc
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBegin(GL_TRIANGLE_FAN);
    glColor4f(0.98f, 0.98f, 0.92f, 0.90f);
    glVertex2f(moonScreenX, moonScreenY);
    for (int i = 0; i <= 32; ++i) {
        float a = (i * 2.0f * 3.14159f) / 32;
        glVertex2f(moonScreenX + std::cos(a) * 24.0f, moonScreenY + std::sin(a) * 24.0f);
    }
    glEnd();

    // 3. Far Hills Silhouette (Lighter blue-violet, sum of sines)
    glColor3f(0.12f, 0.14f, 0.26f);
    glBegin(GL_TRIANGLE_STRIP);
    for (float x = 0.0f; x <= LOGICAL_WIDTH; x += 15.0f) {
        float wx = x + g_cameraX * 0.12f * ZOOM;
        float y = 180.0f + 45.0f * std::sin(wx * 0.003f + 1.0f) + 25.0f * std::sin(wx * 0.007f) - camYParallax * 0.18f;
        glVertex2f(x, 0.0f);
        glVertex2f(x, y);
    }
    glEnd();

    // 4. Mid Hills (Deep twilight purple-teal)
    glColor3f(0.08f, 0.11f, 0.20f);
    glBegin(GL_TRIANGLE_STRIP);
    for (float x = 0.0f; x <= LOGICAL_WIDTH; x += 15.0f) {
        float wx = x + g_cameraX * 0.28f * ZOOM;
        float y = 120.0f + 35.0f * std::sin(wx * 0.005f + 2.5f) + 20.0f * std::cos(wx * 0.011f) - camYParallax * 0.32f;
        glVertex2f(x, 0.0f);
        glVertex2f(x, y);
    }
    glEnd();

    // 5. Near Tea-Garden Hills with tea row contour stripes
    glColor3f(0.06f, 0.14f, 0.18f);
    glBegin(GL_TRIANGLE_STRIP);
    for (float x = 0.0f; x <= LOGICAL_WIDTH; x += 12.0f) {
        float wx = x + g_cameraX * 0.50f * ZOOM;
        float y = 70.0f + 30.0f * std::sin(wx * 0.008f) + 15.0f * std::sin(wx * 0.016f) - camYParallax * 0.45f;
        glVertex2f(x, 0.0f);
        glVertex2f(x, y);
    }
    glEnd();

    // Contour row stripes
    glColor4f(0.12f, 0.26f, 0.32f, 0.70f);
    glLineWidth(1.5f);
    glBegin(GL_LINE_STRIP);
    for (float x = 0.0f; x <= LOGICAL_WIDTH; x += 12.0f) {
        float wx = x + g_cameraX * 0.50f * ZOOM;
        float y = 55.0f + 30.0f * std::sin(wx * 0.008f) + 15.0f * std::sin(wx * 0.016f) - camYParallax * 0.45f;
        glVertex2f(x, y);
    }
    glEnd();

    // 6. Water Band below lowest floor (teal gradient, 2 animated waves, shimmer, lily pads)
    // Water smoothly tracks vertical camera position so it drops when climbing up
    float waterBaseY = -camYParallax;
    if (waterBaseY + 40.0f > 0.0f) {
        glBegin(GL_QUAD_STRIP);
        for (float x = 0.0f; x <= LOGICAL_WIDTH; x += 16.0f) {
            float wx = x + g_cameraX * ZOOM;
            float yWave = waterBaseY + 24.0f + 3.5f * std::sin(wx * 0.04f + g_globalTime * 2.8f)
                                + 2.0f * std::cos(wx * 0.09f - g_globalTime * 1.6f);
            glColor4f(COLOR_WATER_BOT_R, COLOR_WATER_BOT_G, COLOR_WATER_BOT_B, 0.85f);
            glVertex2f(x, 0.0f);
            glColor4f(COLOR_WATER_TOP_R, COLOR_WATER_TOP_G, COLOR_WATER_TOP_B, 0.85f);
            glVertex2f(x, yWave);
        }
        glEnd();

        // Wave surface lines
        glColor4f(0.40f, 0.85f, 0.95f, 0.85f);
        glLineWidth(2.0f);
        glBegin(GL_LINE_STRIP);
        for (float x = 0.0f; x <= LOGICAL_WIDTH; x += 16.0f) {
            float wx = x + g_cameraX * ZOOM;
            float yWave = waterBaseY + 24.0f + 3.5f * std::sin(wx * 0.04f + g_globalTime * 2.8f)
                                + 2.0f * std::cos(wx * 0.09f - g_globalTime * 1.6f);
            glVertex2f(x, yWave);
        }
        glEnd();

        // Moonlight shimmer streaks beneath moon
        float shimmerX = moonScreenX;
        glLineWidth(1.5f);
        glColor4f(0.95f, 0.95f, 0.85f, 0.65f);
        glBegin(GL_LINES);
        for (int i = 0; i < 6; ++i) {
            float sy = waterBaseY + 6.0f + i * 3.5f;
            if (sy < 0.0f) continue;
            float sw = 30.0f - i * 4.0f + std::sin(g_globalTime * 4.0f + i) * 8.0f;
            glVertex2f(shimmerX - sw, sy);
            glVertex2f(shimmerX + sw, sy);
        }
        glEnd();

        // Floating lily pads (bobbing ellipses)
        glColor4f(0.12f, 0.38f, 0.28f, 0.80f);
        for (int i = 0; i < 5; ++i) {
            float lx = std::fmod(i * 220.0f - g_cameraX * 0.7f * ZOOM, LOGICAL_WIDTH);
            if (lx < 0.0f) lx += LOGICAL_WIDTH;
            float ly = waterBaseY + 16.0f + std::sin(g_globalTime * 2.0f + i) * 2.0f;
            if (ly < -5.0f) continue;
            glBegin(GL_TRIANGLE_FAN);
            glVertex2f(lx, ly);
            for (int a = 0; a <= 16; ++a) {
                float ang = (a * 2.0f * 3.14159f) / 16;
                glVertex2f(lx + std::cos(ang) * 9.0f, ly + std::sin(ang) * 3.5f);
            }
            glEnd();
        }
    }
}

// Stage A2: World Tiles with Readability, 3-tone bevels, hash brightness variation, NO grid on empty air!
void drawWorldTiles() {
    float visibleWorldW = LOGICAL_WIDTH / ZOOM;

    for (int r = 0; r < g_mapRows; ++r) {
        for (int c = 0; c < g_mapCols; ++c) {
            char tile = g_levelMap[r][c];
            float x0 = c * TILE_SIZE;
            float x1 = (c + 1) * TILE_SIZE;
            float y0 = (17 - r) * TILE_SIZE;
            float y1 = (18 - r) * TILE_SIZE;

            if (x1 < g_cameraX - 40.0f || x0 > g_cameraX + visibleWorldW + 40.0f) continue;

            if (tile == '#') {
                // Per-tile subtle brightness variation from hash of (r, c)
                float hashVar = (((c * 7919 + r * 6271) % 100) - 50) / 1000.0f;

                // 1. Base body quad
                glColor3f(COLOR_TILE_BODY_R + hashVar, COLOR_TILE_BODY_G + hashVar, COLOR_TILE_BODY_B + hashVar);
                glBegin(GL_QUADS);
                glVertex2f(x0, y0);
                glVertex2f(x1, y0);
                glVertex2f(x1, y1);
                glVertex2f(x0, y1);
                glEnd();

                // 2. Brighter top-edge highlight
                glColor3f(COLOR_TILE_TOP_R + hashVar, COLOR_TILE_TOP_G + hashVar, COLOR_TILE_TOP_B + hashVar);
                glLineWidth(2.0f);
                glBegin(GL_LINES);
                glVertex2f(x0, y1 - 1.0f);
                glVertex2f(x1, y1 - 1.0f);
                glEnd();

                // 3. Darker bottom edge
                glColor3f(COLOR_TILE_BOT_R, COLOR_TILE_BOT_G, COLOR_TILE_BOT_B);
                glBegin(GL_LINES);
                glVertex2f(x0, y0 + 1.0f);
                glVertex2f(x1, y0 + 1.0f);
                glEnd();
            } else if (tile == 'g') {
                // Ghost platform: dim dashed outline when unlit, glowing mint-teal block when lit
                float lightVal = g_ghostLight[r][c];

                if (lightVal > 0.05f) {
                    glColor4f(COLOR_GHOST_R, COLOR_GHOST_G, COLOR_GHOST_B, 0.20f + 0.75f * lightVal);
                    glBegin(GL_QUADS);
                    glVertex2f(x0 + 1.0f, y0 + 1.0f);
                    glVertex2f(x1 - 1.0f, y0 + 1.0f);
                    glVertex2f(x1 - 1.0f, y1 - 1.0f);
                    glVertex2f(x0 + 1.0f, y1 - 1.0f);
                    glEnd();
                }

                glColor4f(0.55f, 1.0f, 0.90f, 0.35f + 0.65f * lightVal);
                glLineWidth(lightVal > 0.5f ? 2.5f : 1.5f);
                glBegin(GL_LINE_LOOP);
                glVertex2f(x0 + 1.0f, y0 + 1.0f);
                glVertex2f(x1 - 1.0f, y0 + 1.0f);
                glVertex2f(x1 - 1.0f, y1 - 1.0f);
                glVertex2f(x0 + 1.0f, y1 - 1.0f);
                glEnd();

                // Inner diamond rune
                glBegin(GL_LINE_LOOP);
                glVertex2f((x0 + x1) * 0.5f, y1 - 6.0f);
                glVertex2f(x1 - 6.0f, (y0 + y1) * 0.5f);
                glVertex2f((x0 + x1) * 0.5f, y0 + 6.0f);
                glVertex2f(x0 + 6.0f, (y0 + y1) * 0.5f);
                glEnd();
            }
        }
    }
}

void drawHazardsAndItems() {
    float visibleWorldW = LOGICAL_WIDTH / ZOOM;

    // 1. Spikes
    for (int r = 0; r < g_mapRows; ++r) {
        for (int c = 0; c < g_mapCols; ++c) {
            char tile = g_levelMap[r][c];
            float x0 = c * TILE_SIZE;
            float x1 = (c + 1) * TILE_SIZE;
            float y0 = (17 - r) * TILE_SIZE;
            float y1 = (18 - r) * TILE_SIZE;

            if (x1 < g_cameraX - 40.0f || x0 > g_cameraX + visibleWorldW + 40.0f) continue;

            if (tile == '^') {
                glColor3f(COLOR_SPIKE_BASE_R, COLOR_SPIKE_BASE_G, COLOR_SPIKE_BASE_B);
                glBegin(GL_QUADS);
                glVertex2f(x0 + 2.0f, y0);
                glVertex2f(x1 - 2.0f, y0);
                glVertex2f(x1 - 2.0f, y0 + 4.0f);
                glVertex2f(x0 + 2.0f, y0 + 4.0f);
                glEnd();

                glColor3f(COLOR_SPIKE_R, COLOR_SPIKE_G, COLOR_SPIKE_B);
                glBegin(GL_TRIANGLES);
                glVertex2f(x0 + 4.0f, y0 + 3.0f);
                glVertex2f(x0 + 16.0f, y0 + 26.0f);
                glVertex2f(x1 - 4.0f, y0 + 3.0f);
                glEnd();
            } else if (tile == 'v') {
                glColor3f(COLOR_SPIKE_BASE_R, COLOR_SPIKE_BASE_G, COLOR_SPIKE_BASE_B);
                glBegin(GL_QUADS);
                glVertex2f(x0 + 2.0f, y1 - 4.0f);
                glVertex2f(x1 - 2.0f, y1 - 4.0f);
                glVertex2f(x1 - 2.0f, y1);
                glVertex2f(x0 + 2.0f, y1);
                glEnd();

                glColor3f(COLOR_SPIKE_R, COLOR_SPIKE_G, COLOR_SPIKE_B);
                glBegin(GL_TRIANGLES);
                glVertex2f(x0 + 4.0f, y1 - 3.0f);
                glVertex2f(x0 + 16.0f, y1 - 26.0f);
                glVertex2f(x1 - 4.0f, y1 - 3.0f);
                glEnd();
            }
        }
    }

    // 2. Rotating Saws
    for (const auto& saw : g_saws) {
        glPushMatrix();
        glTranslatef(saw.currentX, saw.currentY, 0.0f);
        glRotatef(saw.angle, 0.0f, 0.0f, 1.0f);

        // Core circular blade
        glColor3f(0.78f, 0.82f, 0.88f);
        glBegin(GL_TRIANGLE_FAN);
        glVertex2f(0.0f, 0.0f);
        for (int i = 0; i <= 16; ++i) {
            float ang = (i * 2.0f * 3.14159f) / 16;
            glVertex2f(std::cos(ang) * 9.5f, std::sin(ang) * 9.5f);
        }
        glEnd();

        // 8 Radiating teeth with sharp crimson edges
        for (int t = 0; t < 8; ++t) {
            float a1 = (t * 2.0f * 3.14159f) / 8;
            float a2 = a1 + 0.35f;
            glColor3f(0.98f, 0.28f, 0.22f);
            glBegin(GL_TRIANGLES);
            glVertex2f(std::cos(a1) * 8.5f, std::sin(a1) * 8.5f);
            glVertex2f(std::cos(a1 + 0.18f) * 16.5f, std::sin(a1 + 0.18f) * 16.5f);
            glVertex2f(std::cos(a2) * 8.5f, std::sin(a2) * 8.5f);
            glEnd();
        }

        glColor3f(0.20f, 0.22f, 0.28f);
        glPointSize(4.0f);
        glBegin(GL_POINTS);
        glVertex2f(0.0f, 0.0f);
        glEnd();

        glPopMatrix();
    }

    // 3. Bobbing Golden Coins with Additive Glow (Stage A2)
    for (const auto& coin : g_coins) {
        if (!coin.collected) {
            float coinY = coin.y + std::sin(coin.bobTimer * 4.0f) * 4.0f;
            glPushMatrix();
            glTranslatef(coin.x, coinY, 0.0f);

            // Additive halo
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            glColor4f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B, 0.25f);
            glBegin(GL_TRIANGLE_FAN);
            glVertex2f(0.0f, 0.0f);
            for (int i = 0; i <= 16; ++i) {
                float ang = (i * 2.0f * 3.14159f) / 16;
                glVertex2f(std::cos(ang) * 14.0f, std::sin(ang) * 14.0f);
            }
            glEnd();
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

            // Gold coin body
            glColor3f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B);
            glBegin(GL_TRIANGLE_FAN);
            glVertex2f(0.0f, 0.0f);
            for (int i = 0; i <= 16; ++i) {
                float ang = (i * 2.0f * 3.14159f) / 16;
                glVertex2f(std::cos(ang) * 8.0f, std::sin(ang) * 8.0f);
            }
            glEnd();

            // Inner rim
            glColor3f(0.85f, 0.62f, 0.15f);
            glLineWidth(1.5f);
            glBegin(GL_LINE_LOOP);
            for (int i = 0; i <= 16; ++i) {
                float ang = (i * 2.0f * 3.14159f) / 16;
                glVertex2f(std::cos(ang) * 5.0f, std::sin(ang) * 5.0f);
            }
            glEnd();

            glPopMatrix();
        }
    }

    // 4. Exit Beacon Post & Expanding Shockwave
    glPushMatrix();
    glTranslatef(g_exitPost.x, g_exitPost.y, 0.0f);

    glColor3f(0.35f, 0.25f, 0.18f);
    glBegin(GL_QUADS);
    glVertex2f(-3.0f, 0.0f);
    glVertex2f(3.0f, 0.0f);
    glVertex2f(3.0f, 40.0f);
    glVertex2f(-3.0f, 40.0f);
    glEnd();

    glColor3f(0.20f, 0.20f, 0.25f);
    glBegin(GL_QUADS);
    glVertex2f(-8.0f, 40.0f);
    glVertex2f(8.0f, 40.0f);
    glVertex2f(8.0f, 44.0f);
    glVertex2f(-8.0f, 44.0f);
    glEnd();

    if (g_exitPost.relit) {
        glColor3f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B);
    } else {
        glColor3f(0.40f, 0.35f, 0.25f);
    }
    glBegin(GL_QUADS);
    glVertex2f(-6.0f, 44.0f);
    glVertex2f(6.0f, 44.0f);
    glVertex2f(4.0f, 56.0f);
    glVertex2f(-4.0f, 56.0f);
    glEnd();

    glColor3f(0.25f, 0.18f, 0.15f);
    glBegin(GL_TRIANGLES);
    glVertex2f(-8.0f, 56.0f);
    glVertex2f(0.0f, 62.0f);
    glVertex2f(8.0f, 56.0f);
    glEnd();

    // Stage A6: Expanding shockwave ring on relight
    if (g_exitPost.relit) {
        float rWave = g_exitPost.shockwaveRadius;
        if (rWave < g_exitPost.shockwaveMax) {
            float alpha = 1.0f - (rWave / g_exitPost.shockwaveMax);
            glColor4f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B, alpha);
            glLineWidth(2.5f);
            glBegin(GL_LINE_LOOP);
            for (int i = 0; i <= 32; ++i) {
                float a = (i * 2.0f * 3.14159f) / 32;
                glVertex2f(std::cos(a) * rWave, 50.0f + std::sin(a) * rWave);
            }
            glEnd();
        }
    }

    glPopMatrix();
}

// Stage A4: Character (1.25x larger, dark outline pass, blinking eyes, fluttering scarf, damped spring lantern, squash/stretch, 180 flip rotation)
void drawJointedPlayer() {
    float swing = std::sin(g_player.walkTimer) * 26.0f;

    glPushMatrix();
    // Center at player collision box middle
    glTranslatef(g_player.x + 10.0f, g_player.y + 17.0f, 0.0f);

    // Smooth 180 degree rotation on gravity flip
    glRotatef(g_player.flipRotation, 1.0f, 0.0f, 0.0f);

    // Facing direction
    glScalef(static_cast<float>(g_player.facingDirection), 1.0f, 1.0f);

    // Squash and stretch scale applied around center
    glScalef(g_player.squashX * PLAYER_DRAW_SCALE, g_player.squashY * PLAYER_DRAW_SCALE, 1.0f);

    // 1. Fluttering Scarf behind player (Stage A4: GL_TRIANGLE_STRIP)
    glColor3f(0.92f, 0.32f, 0.28f); // Bright red-coral scarf
    glBegin(GL_TRIANGLE_STRIP);
    for (int i = 0; i <= 6; ++i) {
        float segX = -3.0f - i * 3.5f;
        float wave = std::sin(g_globalTime * 14.0f + i * 0.8f) * (2.5f + std::abs(g_player.vx) * 0.015f);
        glVertex2f(segX, 8.0f + wave + 2.0f);
        glVertex2f(segX, 8.0f + wave - 2.0f);
    }
    glEnd();

    // 2. Dark Outline Pass for high contrast
    glColor3f(0.08f, 0.08f, 0.12f);
    glLineWidth(2.5f);
    glBegin(GL_LINE_LOOP);
    glVertex2f(-6.0f, -7.0f);
    glVertex2f(6.0f, -7.0f);
    glVertex2f(5.0f, 9.0f);
    glVertex2f(-5.0f, 9.0f);
    glEnd();

    // 3. Torso / Pale Cream Coat
    glColor3f(COLOR_CREAM_R, COLOR_CREAM_G, COLOR_CREAM_B);
    glBegin(GL_QUADS);
    glVertex2f(-5.0f, -6.0f);
    glVertex2f(5.0f, -6.0f);
    glVertex2f(4.0f, 8.0f);
    glVertex2f(-4.0f, 8.0f);
    glEnd();

    // Gold sash / belt
    glColor3f(COLOR_GOLD_R * 0.75f, COLOR_GOLD_G * 0.75f, COLOR_GOLD_B * 0.75f);
    glBegin(GL_QUADS);
    glVertex2f(-5.0f, -2.0f);
    glVertex2f(5.0f, -2.0f);
    glVertex2f(5.0f, 0.5f);
    glVertex2f(-5.0f, 0.5f);
    glEnd();

    // 4. Keeper Hood / Head
    glColor3f(0.18f, 0.24f, 0.34f);
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(0.0f, 13.5f);
    for (int i = 0; i <= 16; ++i) {
        float ang = (i * 2.0f * 3.14159f) / 16;
        glVertex2f(std::cos(ang) * 6.0f, 13.5f + std::sin(ang) * 6.0f);
    }
    glEnd();

    // Face skin
    glColor3f(COLOR_CREAM_R, COLOR_CREAM_G, COLOR_CREAM_B);
    glBegin(GL_QUADS);
    glVertex2f(1.0f, 11.5f);
    glVertex2f(5.5f, 11.5f);
    glVertex2f(5.5f, 14.5f);
    glVertex2f(1.0f, 14.5f);
    glEnd();

    // Two small eyes that blink! (Stage A4)
    bool eyesClosed = (g_player.blinkTimer > 3.6f);
    if (!eyesClosed) {
        glColor3f(0.10f, 0.10f, 0.15f);
        glPointSize(2.0f);
        glBegin(GL_POINTS);
        glVertex2f(2.5f, 13.2f);
        glVertex2f(4.5f, 13.2f);
        glEnd();
    } else {
        glColor3f(0.20f, 0.20f, 0.25f);
        glLineWidth(1.0f);
        glBegin(GL_LINES);
        glVertex2f(2.0f, 13.0f); glVertex2f(5.0f, 13.0f);
        glEnd();
    }

    // 5. Left Leg (Back leg)
    glPushMatrix();
    glTranslatef(-2.5f, -6.0f, 0.0f);
    glRotatef(-swing, 0.0f, 0.0f, 1.0f);
    glColor3f(0.16f, 0.20f, 0.28f);
    glBegin(GL_QUADS);
    glVertex2f(-2.0f, 0.0f);
    glVertex2f(1.5f, 0.0f);
    glVertex2f(1.0f, -11.0f);
    glVertex2f(-1.5f, -11.0f);
    glEnd();
    glPopMatrix();

    // 6. Right Leg (Front leg)
    glPushMatrix();
    glTranslatef(2.5f, -6.0f, 0.0f);
    glRotatef(swing, 0.0f, 0.0f, 1.0f);
    glColor3f(0.24f, 0.30f, 0.40f);
    glBegin(GL_QUADS);
    glVertex2f(-1.5f, 0.0f);
    glVertex2f(2.0f, 0.0f);
    glVertex2f(1.5f, -11.0f);
    glVertex2f(-1.0f, -11.0f);
    glEnd();
    glPopMatrix();

    // 7. Left Arm (Back arm)
    glPushMatrix();
    glTranslatef(-4.5f, 6.0f, 0.0f);
    glRotatef(swing * 0.7f, 0.0f, 0.0f, 1.0f);
    glColor3f(0.70f, 0.68f, 0.60f);
    glBegin(GL_QUADS);
    glVertex2f(-1.5f, 0.0f);
    glVertex2f(1.5f, 0.0f);
    glVertex2f(1.0f, -8.0f);
    glVertex2f(-1.0f, -8.0f);
    glEnd();
    glPopMatrix();

    // 8. Right Arm & Damped Spring Lantern (Stage A4)
    glPushMatrix();
    glTranslatef(4.5f, 6.0f, 0.0f);
    glRotatef(-swing * 0.5f + 15.0f, 0.0f, 0.0f, 1.0f);

    glColor3f(COLOR_CREAM_R, COLOR_CREAM_G, COLOR_CREAM_B);
    glBegin(GL_QUADS);
    glVertex2f(-1.5f, 0.0f);
    glVertex2f(1.5f, 0.0f);
    glVertex2f(1.0f, -8.0f);
    glVertex2f(-1.0f, -8.0f);
    glEnd();

    // Lantern pivot hanging on damped spring
    glTranslatef(0.0f, -8.0f, 0.0f);
    glRotatef(g_player.lanternAngle, 0.0f, 0.0f, 1.0f);

    // Wire
    glColor3f(0.25f, 0.25f, 0.25f);
    glLineWidth(1.5f);
    glBegin(GL_LINES);
    glVertex2f(0.0f, 0.0f);
    glVertex2f(0.0f, -5.0f);
    glEnd();

    // Lantern Cage
    glTranslatef(0.0f, -5.0f, 0.0f);
    glColor3f(0.35f, 0.28f, 0.20f);
    glLineWidth(1.5f);
    glBegin(GL_LINE_LOOP);
    glVertex2f(-4.0f, 0.0f);
    glVertex2f(4.0f, 0.0f);
    glVertex2f(3.5f, -8.0f);
    glVertex2f(-3.5f, -8.0f);
    glEnd();

    // Additive Halo around lantern
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glColor4f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B, 0.40f);
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(0.0f, -4.0f);
    for (int i = 0; i <= 16; ++i) {
        float a = (i * 2.0f * 3.14159f) / 16;
        glVertex2f(std::cos(a) * 12.0f, -4.0f + std::sin(a) * 12.0f);
    }
    glEnd();
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Bright Lantern Core
    glColor3f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B);
    glBegin(GL_QUADS);
    glVertex2f(-2.5f, -2.0f);
    glVertex2f(2.5f, -2.0f);
    glVertex2f(2.0f, -6.0f);
    glVertex2f(-2.0f, -6.0f);
    glEnd();

    glPopMatrix(); // End Right Arm

    glPopMatrix(); // End Player
}

void drawWorldParticles() {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    for (const auto& p : g_particles) {
        glColor4f(p.r, p.g, p.b, p.alpha);
        glPointSize(p.size);
        glBegin(GL_POINTS);
        glVertex2f(p.x, p.y);
        glEnd();
    }
}

// Stage A3: Drifting Fireflies drawn AFTER overlay so they glow brightly in darkness!
void drawFirefliesAfterOverlay() {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE); // Additive glowing in the dark

    for (const auto& f : g_fireflies) {
        float screenX, screenY;
        worldToScreen(f.x, f.y, screenX, screenY);

        if (screenX < -20.0f || screenX > LOGICAL_WIDTH + 20.0f) continue;

        float alpha = 0.45f + 0.45f * std::sin(f.glowPhase);
        // Outer glow
        glColor4f(0.4f, 1.0f, 0.6f, alpha * 0.4f);
        glPointSize(6.0f);
        glBegin(GL_POINTS);
        glVertex2f(screenX, screenY);
        glEnd();

        // Bright spark center
        glColor4f(0.8f, 1.0f, 0.9f, alpha);
        glPointSize(2.5f);
        glBegin(GL_POINTS);
        glVertex2f(screenX, screenY);
        glEnd();
    }

    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

// Stage A5: Modern Semi-Transparent Rounded HUD with Lantern & Coin Icons
void drawHUD() {
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    gluOrtho2D(0.0, LOGICAL_WIDTH, 0.0, LOGICAL_HEIGHT);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // 1. Top Panel (Dark rounded rectangle)
    glColor4f(0.04f, 0.06f, 0.12f, 0.78f);
    glBegin(GL_QUADS);
    glVertex2f(10.0f, 560.0f);
    glVertex2f(990.0f, 560.0f);
    glVertex2f(990.0f, 595.0f);
    glVertex2f(10.0f, 595.0f);
    glEnd();

    // 2. Score with shimmering Coin Icon
    float coinIconX = 35.0f, coinIconY = 578.0f;
    glColor3f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B);
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(coinIconX, coinIconY);
    for (int i = 0; i <= 16; ++i) {
        float a = (i * 2.0f * 3.14159f) / 16;
        glVertex2f(coinIconX + std::cos(a) * 7.0f, coinIconY + std::sin(a) * 7.0f);
    }
    glEnd();
    drawShadowedText(50.0f, 573.0f, "SCORE: " + std::to_string(g_score), GLUT_BITMAP_HELVETICA_12, COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B);

    // 3. Lives as Lantern Icons (gold when active, dim grey when lost)
    float lanternStartX = 240.0f;
    drawShadowedText(lanternStartX, 573.0f, "LIVES:", GLUT_BITMAP_HELVETICA_12, 0.85f, 0.88f, 0.95f);
    for (int i = 0; i < 3; ++i) {
        float lx = lanternStartX + 65.0f + i * 22.0f;
        float ly = 578.0f;
        bool hasLife = (i < g_lives);

        if (hasLife) {
            glColor3f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B);
        } else {
            glColor3f(0.35f, 0.38f, 0.45f); // Lost life
        }
        glBegin(GL_QUADS);
        glVertex2f(lx - 4.0f, ly - 5.0f);
        glVertex2f(lx + 4.0f, ly - 5.0f);
        glVertex2f(lx + 3.0f, ly + 4.0f);
        glVertex2f(lx - 3.0f, ly + 4.0f);
        glEnd();

        glColor3f(0.2f, 0.2f, 0.25f);
        glBegin(GL_TRIANGLES);
        glVertex2f(lx - 5.0f, ly + 4.0f);
        glVertex2f(lx, ly + 8.0f);
        glVertex2f(lx + 5.0f, ly + 4.0f);
        glEnd();
    }

    // 4. Gravity Status Badge with Direction Arrow Icon
    float badgeX = 520.0f, badgeY = 578.0f;
    bool isGravUp = (g_player.g > 0.0f);
    glColor3f(COLOR_GHOST_R, COLOR_GHOST_G, COLOR_GHOST_B);
    glBegin(GL_TRIANGLES);
    if (!isGravUp) {
        // Arrow pointing DOWN
        glVertex2f(badgeX - 6.0f, badgeY + 4.0f);
        glVertex2f(badgeX + 6.0f, badgeY + 4.0f);
        glVertex2f(badgeX, badgeY - 6.0f);
    } else {
        // Arrow pointing UP
        glVertex2f(badgeX - 6.0f, badgeY - 4.0f);
        glVertex2f(badgeX + 6.0f, badgeY - 4.0f);
        glVertex2f(badgeX, badgeY + 6.0f);
    }
    glEnd();
    std::string gravName = isGravUp ? "GRAVITY: INVERTED [F]" : "GRAVITY: NORMAL [F]";
    drawShadowedText(badgeX + 16.0f, 573.0f, gravName, GLUT_BITMAP_HELVETICA_12, COLOR_GHOST_R, COLOR_GHOST_G, COLOR_GHOST_B);

    // 5. Volume Speaker Icon & Status
    float spkX = 890.0f, spkY = 578.0f;
    bool muted = g_isMuted.load(std::memory_order_relaxed);
    float vol = g_masterVolume.load(std::memory_order_relaxed);
    glColor3f(0.85f, 0.88f, 0.95f);
    glBegin(GL_TRIANGLES);
    glVertex2f(spkX, spkY - 5.0f);
    glVertex2f(spkX + 7.0f, spkY);
    glVertex2f(spkX, spkY + 5.0f);
    glEnd();
    glBegin(GL_QUADS);
    glVertex2f(spkX - 5.0f, spkY - 3.0f);
    glVertex2f(spkX, spkY - 3.0f);
    glVertex2f(spkX, spkY + 3.0f);
    glVertex2f(spkX - 5.0f, spkY + 3.0f);
    glEnd();

    std::string volText = muted ? "MUTED [M]" : (std::to_string(static_cast<int>(vol * 100)) + "% [+/-]");
    drawShadowedText(spkX + 14.0f, 573.0f, volText, GLUT_BITMAP_HELVETICA_10, 0.85f, 0.88f, 0.95f);

    // 6. Level Title Fade-in Banner at level start
    if (g_levelBannerTimer > 0.0f) {
        float alpha = std::min(1.0f, g_levelBannerTimer);
        std::string lvlName = "LEVEL " + std::to_string(g_currentLevelIndex) + ": ";
        if (g_currentLevelIndex == 1) lvlName += "HAOR WETLAND";
        else if (g_currentLevelIndex == 2) lvlName += "TEA HILLS";
        else lvlName += "OLD BRIDGE";

        int tw = getTextWidth(GLUT_BITMAP_TIMES_ROMAN_24, lvlName);
        drawShadowedText((LOGICAL_WIDTH - tw) * 0.5f, 500.0f, lvlName, GLUT_BITMAP_TIMES_ROMAN_24, COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B, alpha);
    }

    // 7. Controls Hint Footer (Fades out after 8 seconds)
    if (g_controlsHintTimer > 0.0f) {
        float alpha = std::min(1.0f, g_controlsHintTimer);
        std::string hint = "[A/D] Run | [SPACE] Jump | [F] Flip Gravity | [Mouse] Aim Light | [P] Pause | [R] Menu | [ESC] Quit";
        int hw = getTextWidth(GLUT_BITMAP_HELVETICA_10, hint);
        drawShadowedText((LOGICAL_WIDTH - hw) * 0.5f, 10.0f, hint, GLUT_BITMAP_HELVETICA_10, 0.75f, 0.82f, 0.92f, alpha);
    }

    // 8. Dimmed PAUSED overlay (Stage A5)
    if (g_isPaused) {
        glColor4f(0.02f, 0.03f, 0.08f, 0.65f);
        glBegin(GL_QUADS);
        glVertex2f(0.0f, 0.0f);
        glVertex2f(LOGICAL_WIDTH, 0.0f);
        glVertex2f(LOGICAL_WIDTH, LOGICAL_HEIGHT);
        glVertex2f(0.0f, LOGICAL_HEIGHT);
        glEnd();

        std::string pauseStr = "P A U S E D";
        int pw = getTextWidth(GLUT_BITMAP_TIMES_ROMAN_24, pauseStr);
        drawShadowedText((LOGICAL_WIDTH - pw) * 0.5f, 320.0f, pauseStr, GLUT_BITMAP_TIMES_ROMAN_24, COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B);

        std::string sub = "Press [P] to Resume  |  [R] Menu  |  [M] Mute  |  [ESC] Quit";
        int sw = getTextWidth(GLUT_BITMAP_HELVETICA_12, sub);
        drawShadowedText((LOGICAL_WIDTH - sw) * 0.5f, 280.0f, sub, GLUT_BITMAP_HELVETICA_12, 0.85f, 0.88f, 0.95f);
    }

    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

// Stage A6: Animated Title Menu with Parallax, swinging lantern, and glowing title
void drawMenuScreen() {
    glClearColor(0.03f, 0.03f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    // Parallax background scene
    drawParallaxBackground();

    // Hanging swinging lantern from ceiling
    glPushMatrix();
    float swing = std::sin(g_globalTime * 2.2f) * 12.0f;
    glTranslatef(LOGICAL_WIDTH * 0.5f, 600.0f, 0.0f);
    glRotatef(swing, 0.0f, 0.0f, 1.0f);

    glColor3f(0.3f, 0.3f, 0.3f);
    glLineWidth(2.0f);
    glBegin(GL_LINES);
    glVertex2f(0.0f, 0.0f);
    glVertex2f(0.0f, -80.0f);
    glEnd();

    glTranslatef(0.0f, -80.0f, 0.0f);

    // Glowing halo
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glColor4f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B, 0.45f);
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(0.0f, 0.0f);
    for (int i = 0; i <= 24; ++i) {
        float a = (i * 2.0f * 3.14159f) / 24;
        glVertex2f(std::cos(a) * 35.0f, std::sin(a) * 35.0f);
    }
    glEnd();
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glColor3f(COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B);
    glBegin(GL_QUADS);
    glVertex2f(-10.0f, -12.0f);
    glVertex2f(10.0f, -12.0f);
    glVertex2f(8.0f, 10.0f);
    glVertex2f(-8.0f, 10.0f);
    glEnd();

    glPopMatrix();

    // Animated Title with pulse
    float titleGlow = 0.8f + 0.2f * std::sin(g_globalTime * 4.0f);
    std::string title = "U L T O";
    int tw = getTextWidth(GLUT_BITMAP_TIMES_ROMAN_24, title);
    drawShadowedText((LOGICAL_WIDTH - tw) * 0.5f, 430.0f, title, GLUT_BITMAP_TIMES_ROMAN_24, COLOR_GOLD_R * titleGlow, COLOR_GOLD_G * titleGlow, COLOR_GOLD_B * titleGlow);

    std::string subTitle = "LANTERN OF THE HAOR";
    int stw = getTextWidth(GLUT_BITMAP_HELVETICA_18, subTitle);
    drawShadowedText((LOGICAL_WIDTH - stw) * 0.5f, 395.0f, subTitle, GLUT_BITMAP_HELVETICA_18, COLOR_GHOST_R, COLOR_GHOST_G, COLOR_GHOST_B);

    std::string labTag = "CSE 402 - University CGIP Lab Project";
    int ltw = getTextWidth(GLUT_BITMAP_HELVETICA_10, labTag);
    drawShadowedText((LOGICAL_WIDTH - ltw) * 0.5f, 370.0f, labTag, GLUT_BITMAP_HELVETICA_10, 0.7f, 0.75f, 0.85f);

    std::vector<std::string> story = {
        "The sacred village lanterns have gone out across the flooded wetlands.",
        "As the lantern keeper, command the laws of gravity and illuminate ghost bridges.",
        "Reach the exit beacon post in each level to relight the sacred fire."
    };
    for (size_t i = 0; i < story.size(); ++i) {
        int w = getTextWidth(GLUT_BITMAP_HELVETICA_12, story[i]);
        drawShadowedText((LOGICAL_WIDTH - w) * 0.5f, 300.0f - i * 22.0f, story[i], GLUT_BITMAP_HELVETICA_12, 0.85f, 0.88f, 0.95f);
    }

    std::string controls = "CONTROLS: [A/D or Arrows] Move  |  [SPACE] Jump  |  [F] Flip Gravity  |  [Mouse] Aim Lantern";
    int cw = getTextWidth(GLUT_BITMAP_HELVETICA_12, controls);
    drawShadowedText((LOGICAL_WIDTH - cw) * 0.5f, 180.0f, controls, GLUT_BITMAP_HELVETICA_12, COLOR_CREAM_R, COLOR_CREAM_G, COLOR_CREAM_B);

    float pulse = 0.6f + 0.4f * std::sin(g_globalTime * 5.0f);
    std::string start = ">>> PRESS [ENTER] OR [SPACE] TO BEGIN <<<";
    int sw = getTextWidth(GLUT_BITMAP_HELVETICA_18, start);
    drawShadowedText((LOGICAL_WIDTH - sw) * 0.5f, 115.0f, start, GLUT_BITMAP_HELVETICA_18, COLOR_GOLD_R * pulse, COLOR_GOLD_G * pulse, COLOR_GOLD_B * pulse);
}

void drawGameOverScreen() {
    glClearColor(0.06f, 0.02f, 0.03f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    std::string go = "THE LANTERN HAS FADED...";
    int gow = getTextWidth(GLUT_BITMAP_TIMES_ROMAN_24, go);
    drawShadowedText((LOGICAL_WIDTH - gow) * 0.5f, 380.0f, go, GLUT_BITMAP_TIMES_ROMAN_24, COLOR_SPIKE_R, 0.35f, 0.35f);

    std::string sc = "FINAL SCORE: " + std::to_string(g_score);
    int scw = getTextWidth(GLUT_BITMAP_HELVETICA_18, sc);
    drawShadowedText((LOGICAL_WIDTH - scw) * 0.5f, 300.0f, sc, GLUT_BITMAP_HELVETICA_18, COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B);

    std::string ret = "PRESS [ENTER], [SPACE] OR [R] TO RETURN TO MENU";
    int rw = getTextWidth(GLUT_BITMAP_HELVETICA_12, ret);
    drawShadowedText((LOGICAL_WIDTH - rw) * 0.5f, 220.0f, ret, GLUT_BITMAP_HELVETICA_12, 0.85f, 0.88f, 0.95f);
}

void drawVictoryScreen() {
    glClearColor(0.02f, 0.05f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    std::string vic = "THE HAOR BEACON IS RELIT!";
    int vicw = getTextWidth(GLUT_BITMAP_TIMES_ROMAN_24, vic);
    drawShadowedText((LOGICAL_WIDTH - vicw) * 0.5f, 400.0f, vic, GLUT_BITMAP_TIMES_ROMAN_24, COLOR_GOLD_R, COLOR_GOLD_G, COLOR_GOLD_B);

    std::string vic2 = "The sacred light illuminates the wetlands once again. You have mastered CSE 402!";
    int vic2w = getTextWidth(GLUT_BITMAP_HELVETICA_12, vic2);
    drawShadowedText((LOGICAL_WIDTH - vic2w) * 0.5f, 340.0f, vic2, GLUT_BITMAP_HELVETICA_12, COLOR_GHOST_R, COLOR_GHOST_G, COLOR_GHOST_B);

    std::string sc = "TRIUMPH SCORE: " + std::to_string(g_score);
    int scw = getTextWidth(GLUT_BITMAP_HELVETICA_18, sc);
    drawShadowedText((LOGICAL_WIDTH - scw) * 0.5f, 280.0f, sc, GLUT_BITMAP_HELVETICA_18, COLOR_CREAM_R, COLOR_CREAM_G, COLOR_CREAM_B);

    std::string ret = "PRESS [ENTER], [SPACE] OR [R] TO PLAY AGAIN";
    int rw = getTextWidth(GLUT_BITMAP_HELVETICA_12, ret);
    drawShadowedText((LOGICAL_WIDTH - rw) * 0.5f, 180.0f, ret, GLUT_BITMAP_HELVETICA_12, 0.85f, 0.88f, 0.95f);
}

// Master display callback
void display() {
    if (g_gameState == STATE_MENU) {
        drawMenuScreen();
        glutSwapBuffers();
        return;
    } else if (g_gameState == STATE_GAME_OVER) {
        drawGameOverScreen();
        glutSwapBuffers();
        return;
    } else if (g_gameState == STATE_VICTORY) {
        drawVictoryScreen();
        glutSwapBuffers();
        return;
    }

    glClearColor(COLOR_BG_R, COLOR_BG_G, COLOR_BG_B, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    // Screen Shake on death / damage
    if (g_screenShakeTimer > 0.0f) {
        float offX = ((rand() % 100 - 50) / 50.0f) * g_screenShakeIntensity;
        float offY = ((rand() % 100 - 50) / 50.0f) * g_screenShakeIntensity;
        glTranslatef(offX, offY, 0.0f);
    }

    // 1. Multi-Layer Parallax Background
    drawParallaxBackground();

    // 2. Draw World with Camera Transform and ZOOM (Stage A5)
    glPushMatrix();
    glScalef(ZOOM, ZOOM, 1.0f);
    glTranslatef(-g_cameraX, -g_cameraY, 0.0f);

    drawWorldTiles();
    drawHazardsAndItems();
    drawJointedPlayer();
    drawWorldParticles();

    glPopMatrix();

    // 3. Screen-Space Lantern Lighting Overlay (Stage A1)
    drawLightingOverlay();

    // 4. Fireflies drawn AFTER overlay so they glow brightly in the dark (Stage A3)
    drawFirefliesAfterOverlay();

    // 5. Red screen flash on damage/death
    if (g_screenFlashTimer > 0.0f) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(1.0f, 0.2f, 0.2f, g_screenFlashTimer * 1.8f);
        glBegin(GL_QUADS);
        glVertex2f(0.0f, 0.0f);
        glVertex2f(LOGICAL_WIDTH, 0.0f);
        glVertex2f(LOGICAL_WIDTH, LOGICAL_HEIGHT);
        glVertex2f(0.0f, LOGICAL_HEIGHT);
        glEnd();
    }

    // 6. Modern Semi-Transparent Rounded HUD
    drawHUD();

    // 7. Fade to/from black transitions (Stage A6)
    if (g_fadeAlpha > 0.01f) {
        g_fadeAlpha -= 0.025f;
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(0.0f, 0.0f, 0.0f, g_fadeAlpha);
        glBegin(GL_QUADS);
        glVertex2f(0.0f, 0.0f);
        glVertex2f(LOGICAL_WIDTH, 0.0f);
        glVertex2f(LOGICAL_WIDTH, LOGICAL_HEIGHT);
        glVertex2f(0.0f, LOGICAL_HEIGHT);
        glEnd();
    }

    glutSwapBuffers();
}

void reshape(int width, int height) {
    g_windowWidth = width;
    g_windowHeight = height;

    glViewport(0, 0, width, height);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluOrtho2D(0.0, LOGICAL_WIDTH, 0.0, LOGICAL_HEIGHT);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

// ============================================================================
// 9. INPUT & MAIN
// ============================================================================

void onKeyDown(unsigned char key, int x, int y) {
    if (g_gameState == STATE_MENU) {
        if (key == 13 || key == ' ') {
            g_score = 0;
            g_lives = 3;
            loadLevelIndex(1);
            g_gameState = STATE_PLAYING;
            g_fadeAlpha = 1.0f; // Fade in from black
            sendAudioEvent(SND_MENU_SELECT);
        } else if (key == 27) {
            exit(0);
        }
        return;
    }

    if (g_gameState == STATE_GAME_OVER || g_gameState == STATE_VICTORY) {
        if (key == 13 || key == ' ' || key == 'r' || key == 'R') {
            resetGame();
            sendAudioEvent(SND_MENU_SELECT);
        } else if (key == 27) {
            exit(0);
        }
        return;
    }

    // Audio controls: M mute, + / = vol up, - vol down
    if (key == 'm' || key == 'M') {
        bool currentMute = g_isMuted.load(std::memory_order_relaxed);
        g_isMuted.store(!currentMute, std::memory_order_relaxed);
        return;
    }
    if (key == '+' || key == '=') {
        float v = g_masterVolume.load(std::memory_order_relaxed);
        v = std::min(1.0f, v + 0.1f);
        g_masterVolume.store(v, std::memory_order_relaxed);
        return;
    }
    if (key == '-' || key == '_') {
        float v = g_masterVolume.load(std::memory_order_relaxed);
        v = std::max(0.0f, v - 0.1f);
        g_masterVolume.store(v, std::memory_order_relaxed);
        return;
    }

    // Pause toggle (Stage A5)
    if (key == 'p' || key == 'P') {
        g_isPaused = !g_isPaused;
        g_audioIsPaused.store(g_isPaused, std::memory_order_relaxed);
        sendAudioEvent(SND_MENU_SELECT);
        return;
    }

    // Gameplay keys
    switch (key) {
        case 'a':
        case 'A':
            g_input.left = true;
            break;
        case 'd':
        case 'D':
            g_input.right = true;
            break;
        case ' ':
            requestJump();
            break;
        case 'f':
        case 'F':
            tryFlipGravity();
            break;
        case 'r':
        case 'R':
            resetGame();
            break;
        case 27: // ESC
            exit(0);
            break;
        default:
            break;
    }
}

void onKeyUp(unsigned char key, int x, int y) {
    switch (key) {
        case 'a':
        case 'A':
            g_input.left = false;
            break;
        case 'd':
        case 'D':
            g_input.right = false;
            break;
        default:
            break;
    }
}

void onSpecialDown(int key, int x, int y) {
    if (g_gameState != STATE_PLAYING || g_isPaused) return;
    switch (key) {
        case GLUT_KEY_LEFT:
            g_input.left = true;
            break;
        case GLUT_KEY_RIGHT:
            g_input.right = true;
            break;
        case GLUT_KEY_UP:
            requestJump();
            break;
        default:
            break;
    }
}

void onSpecialUp(int key, int x, int y) {
    switch (key) {
        case GLUT_KEY_LEFT:
            g_input.left = false;
            break;
        case GLUT_KEY_RIGHT:
            g_input.right = false;
            break;
        default:
            break;
    }
}

void onMouseMove(int x, int y) {
    if (g_windowWidth > 0 && g_windowHeight > 0) {
        g_mouseLogicalX = static_cast<float>(x) * (LOGICAL_WIDTH / static_cast<float>(g_windowWidth));
        g_mouseLogicalY = static_cast<float>(g_windowHeight - y) * (LOGICAL_HEIGHT / static_cast<float>(g_windowHeight));
    }
}

int main(int argc, char** argv) {
    glutInit(&argc, argv);
    // Multisampling and double buffering for butter-smooth visual edges (Stage A5)
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGBA | GLUT_MULTISAMPLE);
    glutInitWindowSize(INITIAL_WINDOW_WIDTH, INITIAL_WINDOW_HEIGHT);
    glutInitWindowPosition(100, 100);
    glutCreateWindow("ULTO: Lantern of the Haor");

    // Enable multisample antialiasing and line smoothing
    glEnable(GL_MULTISAMPLE);
    glEnable(GL_LINE_SMOOTH);
    glHint(GL_LINE_SMOOTH_HINT, GL_NICEST);

    // Initialize Miniaudio real-time synthesized sound & music engine (Part B)
    initAudioEngine();

    // Preload Level 1
    loadLevelIndex(1);
    g_gameState = STATE_MENU;

    // Register callbacks
    glutDisplayFunc(display);
    glutReshapeFunc(reshape);
    glutKeyboardFunc(onKeyDown);
    glutKeyboardUpFunc(onKeyUp);
    glutSpecialFunc(onSpecialDown);
    glutSpecialUpFunc(onSpecialUp);
    glutPassiveMotionFunc(onMouseMove);

    // Run fixed 60 Hz simulation loop
    g_previousTimeSeconds = getTimeInSeconds();
    glutTimerFunc(16, timerCallback, 0);

    // Ensure audio shutdown on normal exit
    std::atexit(shutdownAudioEngine);

    glutMainLoop();
    return 0;
}
