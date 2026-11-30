#ifndef PSR_VIDEO_H
#define PSR_VIDEO_H
/* User video options (psr_gpu.c), switched from the touch screen in
 * psr_main_3ds.c. Kept out of psr_gfx.h so toggling them does not rebuild
 * every file that includes the renderer interface. */
#include <stdbool.h>

/* Stretch the 320x240 guest image across the full 400x240 top screen instead
 * of letterboxing it. Takes effect at the next frame. */
void psr_gpu_set_stretch(bool on);
bool psr_gpu_stretch(void);
/* Opt-in stereoscopic replay. The slider and render budget also gate each eye. */
void psr_gpu_set_stereo(bool on);
/* 640x480 screens on RGB565 surfaces (default; off: RGBA8, twice the VRAM). */
void psr_gpu_set_display_565(bool on);
bool psr_gpu_stereo(void);
/* FULL 3D: with the stretch on, widen the perspective frustum by the same
 * 1.25 so models keep their shape and more of the scene is visible. Full
 * screen 3D effects then stop at the guest's own 4:3 edges, which is why it
 * is a separate mode rather than part of the stretch. */
void psr_gpu_set_wide(bool on);
bool psr_gpu_wide(void);
/* Overscan: widen the picture so 16 of the 320 guest columns on each side
 * fall off the screen, as on a TV. Off by default; the main loop turns it
 * on in the Golbat minigame. */
void psr_gpu_set_overscan(bool on);
/* Small clamped textures share one atlas so menu text draws in few batches
 * (on by default; sin-atlas.txt in the game folder turns it off). */
void psr_gpu_set_atlas(bool on);
/* Texto nítido: las texturas de texto (IA/I de los rectángulos de 320) se
 * suben x2 y se filtran con el estirado (on by default; texto-suave.txt in
 * the game folder turns it off). */
void psr_gpu_set_text_prescale(bool on);
/* Fuente de 640 redibujada para 400x240 (psr_font640.h; on by default,
 * fuente-original.txt in the game folder turns it off). */
void psr_gpu_set_font640(bool on);
/* Fade copies of the screen reduced on the CPU instead of the PICA
 * (fundido-cpu.txt in the game folder). */
void psr_gpu_set_display_convert_cpu(bool on);
/* Test: skip the fades' previous-frame rectangles (fundido-off.txt). */
void psr_gpu_set_fade_skip(bool on);
/* Fade copies always reduced into RDRAM too (fundido-rdram.txt). */
void psr_gpu_set_fade_rdram(bool on);
/* Fade copies by GPU DMA into the frame texture: off by default (it hung
 * on "Checking Pokemon"); con-dma.txt turns it on for testing. */
void psr_gpu_set_frame_dma(bool on);
/* Frame-rate readout, drawn by the port menu on the bottom screen: the
 * graphics tasks the game submitted and the frames actually shown, as
 * "game/present", in tenths. Fed by the main loop. */
void psr_gpu_set_fps_overlay(bool on);
bool psr_gpu_fps_overlay(void);
void psr_gpu_set_fps(unsigned game_tenths, unsigned present_tenths);
void psr_gpu_fps(unsigned* game_tenths, unsigned* present_tenths);
/* The rest of the readout, per window of the main loop (~0.5 s): busy
 * percent of the game core (0) and of the drawing core (2, interpreter +
 * PICA waits + audio when it runs there), GPU drawing time, memory in use
 * (malloc heap + linear heap), and the core of the audio thread. psr_gpu_set_fps keeps the
 * last PSR_FPS_HISTORY game rates (30 s) for the graph; `serial` changes with
 * every window. */
enum { PSR_FPS_HISTORY = 60 };
typedef struct { unsigned cpu_game, cpu_draw, ram, audio_core, serial; } PsrPerfStats;
void psr_gpu_set_perf(const PsrPerfStats* s);
void psr_gpu_perf(PsrPerfStats* s);
/* Oldest first into out[PSR_FPS_HISTORY] (tenths); returns how many. */
unsigned psr_gpu_fps_history(unsigned short* out);
/* Developer overlay on the bottom screen while the game runs (port menu
 * option, saved in video.cfg). */
void psr_video_set_dev_overlay(bool on);
bool psr_video_dev_overlay(void);
/* For the developer overlay (psr_gpu.c). */
typedef struct { unsigned frame_us,tex_kib,tex_budget_kib,tex_entries,targets; } PsrGpuDevStats;
void psr_gpu_dev_stats(PsrGpuDevStats* s);
/* Cycles 4:3 -> FULL -> experimental 3D and saves. */
void psr_video_cycle_mode(void);
void psr_video_step_mode(int dir);
const char* psr_video_mode_name(void);
/* Writes the video settings to video.cfg (psr_main_3ds.c). */
void psr_video_save_options(void);

#endif
