#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include "ps2_rom.h"
#include "ps2_game.generated.h"
#ifdef PS2_TEXTURE_DIAGNOSTIC
#include "ps2_preview.h"
#endif
#ifdef PS2_MAIN_DIAGNOSTIC
#include "ps2_boot.h"
void ps2_boot_yield(void) { svcSleepThread(0); }
#endif
#ifdef PS2_ENTRY_DIAGNOSTIC
#include "ps2_entry.h"
void ps2_entry_yield(void) { svcSleepThread(0); }
#endif

/* Each diagnostic stops at its documented guest execution boundary. */
int main(void) {
    gfxInitDefault();
#ifdef PS2_TEXTURE_DIAGNOSTIC
    consoleInit(GFX_BOTTOM,NULL);
#else
    consoleInit(GFX_TOP,NULL);
#endif
    bool is_new=false;APT_CheckNew3DS(&is_new);
#ifdef PS2_SCENE_DRAW_DIAGNOSTIC
    printf("Pokemon Stadium 2 - DIBUJO ORIGINAL\n\n");
#elif defined(PS2_FRAME_SETUP_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - PRIMER CUADRO\n\n");
#elif defined(PS2_VIDEO_CYCLE_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - CICLO VIDEO\n\n");
#elif defined(PS2_VIDEO_SETUP_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - PREPARACION VIDEO\n\n");
#elif defined(PS2_VIDEO_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - HILO VIDEO\n\n");
#elif defined(PS2_AUDIO_QUEUE_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - COLAS AUDIO\n\n");
#elif defined(PS2_AUDIO_STATE_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - ESTADO AUDIO\n\n");
#elif defined(PS2_AUDIO_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - COMANDOS AUDIO\n\n");
#elif defined(PS2_SCENE_INIT_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - INICIO ESCENA\n\n");
#elif defined(PS2_SCENE_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - prueba de ESCENA\n\n");
#elif defined(PS2_FONTS_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - prueba de FUENTES\n\n");
#elif defined(PS2_TEXTURE_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - prueba de TEXTURA\n\n");
#elif defined(PS2_CATALOGS_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - prueba de CATALOGOS\n\n");
#elif defined(PS2_BUFFERS_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - prueba de BUFFERS\n\n");
#elif defined(PS2_OVERLAY_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - prueba de ENTRADA MODULO\n\n");
#elif defined(PS2_FRAGMENT_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - prueba de MODULO\n\n");
#elif defined(PS2_LOOP_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - prueba de BUCLE\n\n");
#elif defined(PS2_RESOURCES_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - prueba de RECURSOS\n\n");
#elif defined(PS2_GAME_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - prueba de GAME\n\n");
#elif defined(PS2_DMA_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - prueba de ROM/PI\n\n");
#elif defined(PS2_THREADS_DIAGNOSTIC)
    printf("Pokemon Stadium 2 - prueba de HILOS\n\n");
#else
    printf("Pokemon Stadium 2 - prueba de carga\n\n");
#endif
    printf("Consola: %s\n",is_new?"New 3DS":"3DS original");
    printf("A: cargar ROM    B: liberar memoria\nSTART: salir\n\n");
    printf("ROM: sdmc:/3ds/PokemonStadium2/\nbaserom.z64\n\n");
#ifdef PS2_SCENE_DRAW_DIAGNOSTIC
    printf("X: generar dibujo original aislado\n");
    printf("Logo estatico; envio GPU pendiente.\n\n");
#elif defined(PS2_FRAME_SETUP_DIAGNOSTIC)
    printf("X: preparar comandos del primer cuadro\n");
    printf("Logo arriba; render de escena pendiente.\n\n");
#elif defined(PS2_VIDEO_CYCLE_DIAGNOSTIC)
    printf("X: completar ciclo y reanudar Game\n");
    printf("Logo arriba; dibujo de escena pendiente.\n\n");
#elif defined(PS2_VIDEO_SETUP_DIAGNOSTIC)
    printf("X: consumir peticion y preparar video\n");
    printf("Logo arriba; pantalla pendiente.\n\n");
#elif defined(PS2_VIDEO_DIAGNOSTIC)
    printf("X: iniciar hilo y tarea de video\n");
    printf("Logo arriba; envio grafico pendiente.\n\n");
#elif defined(PS2_AUDIO_QUEUE_DIAGNOSTIC)
    printf("X: inicializar colas y enviar lote\n");
    printf("Logo arriba; sonido pendiente.\n\n");
#elif defined(PS2_AUDIO_STATE_DIAGNOSTIC)
    printf("X: actualizar estado original\n");
    printf("Logo arriba; motor audio pendiente.\n\n");
#elif defined(PS2_AUDIO_DIAGNOSTIC)
    printf("X: preparar comandos originales\n");
    printf("Logo arriba; sonido pendiente.\n\n");
#elif defined(PS2_SCENE_INIT_DIAGNOSTIC)
    printf("X: inicializar escena y video\n");
    printf("Logo arriba; audio pendiente.\n\n");
#elif defined(PS2_SCENE_DIAGNOSTIC)
    printf("X: cargar recurso de escena\n");
    printf("Logo arriba; logica pendiente.\n\n");
#elif defined(PS2_FONTS_DIAGNOSTIC)
    printf("X: cargar dos conjuntos de fuentes\n");
    printf("Logo arriba; escena pendiente.\n\n");
#elif defined(PS2_TEXTURE_DIAGNOSTIC)
    printf("X: cargar y mostrar el logo\n");
    printf("Vista previa arriba; juego pendiente.\n\n");
#elif defined(PS2_CATALOGS_DIAGNOSTIC)
    printf("X: cargar catalogos de recursos\n");
    printf("Texturas e imagen pendientes.\n\n");
#elif defined(PS2_BUFFERS_DIAGNOSTIC)
    printf("X: preparar memoria y buffers\n");
    printf("Imagen pendiente.\n\n");
#elif defined(PS2_OVERLAY_DIAGNOSTIC)
    printf("X: reubicar y entrar al modulo\n");
    printf("Pausa antes de recursos graficos.\n\n");
#elif defined(PS2_FRAGMENT_DIAGNOSTIC)
    printf("X: cargar el primer modulo\n");
    printf("Pausa antes de reubicar y ejecutar.\n\n");
#elif defined(PS2_LOOP_DIAGNOSTIC)
    printf("X: entrar al bucle y quinto hilo\n");
    printf("Primera escena pendiente.\n\n");
#elif defined(PS2_RESOURCES_DIAGNOSTIC)
    printf("X: cargar bancos y caracteres\n");
    printf("Cuatro hilos; imagen pendiente.\n\n");
#elif defined(PS2_GAME_DIAGNOSTIC)
    printf("X: iniciar Game hasta tabla ROM\n");
    printf("Cuatro hilos; imagen pendiente.\n\n");
#elif defined(PS2_DMA_DIAGNOSTIC)
    printf("X: probar trabajador y lecturas ROM\n");
    printf("Tres hilos; seis lecturas.\n\n");
#elif defined(PS2_THREADS_DIAGNOSTIC)
    printf("X: probar hilos y retrace\n");
    printf("Dos hilos; eventos simulados.\n\n");
#elif defined(PS2_IDLE_DIAGNOSTIC)
    printf("X: inicializar Idle y sus hilos\n");
    printf("Prueba aislada; juego pendiente.\n\n");
#elif defined(PS2_MAIN_DIAGNOSTIC)
    printf("X: ejecutar Main hasta primer hilo\n");
    printf("Pausa antes del hilo; juego pendiente.\n\n");
#elif defined(PS2_ENTRY_DIAGNOSTIC)
    printf("X: ejecutar arranque hasta Main\n");
    printf("No ejecuta aun el juego completo.\n\n");
#else
    printf("El motor del juego aun no se ejecuta.\n\n");
#endif
    Ps2Rom rom={0};uint8_t *ram=NULL;
#ifdef PS2_TEXTURE_DIAGNOSTIC
    uint32_t preview_address=0;unsigned preview_frames=2;
#endif
    while(aptMainLoop()) {
        hidScanInput();u32 keys=hidKeysDown();
        if(keys&KEY_START)break;
        if(keys&KEY_B) {
#ifdef PS2_TEXTURE_DIAGNOSTIC
            preview_address=0;preview_frames=2;
#endif
            ps2_rom_close(&rom);free(ram);ram=NULL;
            printf("Memoria liberada.\n");
        }
        if(keys&KEY_A) {
#ifdef PS2_TEXTURE_DIAGNOSTIC
            preview_address=0;preview_frames=2;
#endif
            ps2_rom_close(&rom);free(ram);ram=NULL;
            u64 start=osGetTime();
            bool ok=ps2_rom_init(&rom)&&ps2_rom_add(&rom,
                "sdmc:/3ds/PokemonStadium2/baserom.z64",0,PS2_ROM_SIZE);
            if(ok) { ram=calloc(1,PS2_RAM_SIZE);ok=ram!=NULL; }
            if(ok)ok=ps2_rom_prepare(&rom,ram,PS2_RAM_SIZE);
            uint8_t seam[16];
            if(ok)ok=ps2_rom_read(&rom,0x01fffff8,seam,sizeof(seam));
            if(ok) {
                printf("Carga OK: %llu ms\n",(unsigned long long)(osGetTime()-start));
                printf("RDRAM: 8 MiB; lector: 64 KiB\n");
                printf("Residente: %lu bytes; BSS: %lu\n",
                    (unsigned long)PS2_RESIDENT_SIZE,(unsigned long)PS2_BSS_SIZE);
                printf("Lectura en frontera 32 MiB: OK\n");
                printf("Datos cargados; juego pendiente.\n\n");
            } else {
                printf("Fallo: revisar ROM USA .z64, ruta\ny memoria disponible.\n\n");
                ps2_rom_close(&rom);free(ram);ram=NULL;
            }
        }
#ifdef PS2_ENTRY_DIAGNOSTIC
        if(keys&KEY_X) {
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                Ps2EntryResult result={0};u64 start=osGetTime();
                bool ok=ps2_entry_probe(ram,PS2_RAM_SIZE,&result);
                printf("Arranque recompilado: %s (%llu ms)\n",ok?"OK":"FALLO",
                    (unsigned long long)(osGetTime()-start));
                printf("BSS: %s; limites: %s\n",result.bss_zero?"OK":"FALLO",
                    result.guards_ok?"OK":"FALLO");
                printf("SP: %08lX; salto: %08lX\n",(unsigned long)result.stack,(unsigned long)result.target);
                printf("Pausa antes de Main; juego pendiente.\n\n");
            }
        }
#endif
#ifdef PS2_SCENE_DRAW_DIAGNOSTIC
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                preview_address=0;preview_frames=2;
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_scene_draw_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                bool preview_ready=false;
                if(ok){preview_address=r.texture_address;preview_ready=ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);}
                consoleClear();
                printf("Dibujo original: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Comandos: %lu / 329\n",(unsigned long)r.scene_draw_commands);
                printf("Franjas de textura: %lu / 28\n",(unsigned long)r.scene_draw_texture_rects);
                printf("Pixels textura: %lu bytes\n",(unsigned long)r.scene_draw_texture_bytes);
                printf("CRC lista: %08lX\n",(unsigned long)r.scene_draw_crc);
                printf("Hilos: %lu / 6; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Etapa: %s\nDetalle: %08lX\nPrueba aislada; envio GPU pendiente.\n\nX: repetir  B: liberar  START: salir\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/scene-draw-diagnostic.log","w");
                if(log){fprintf(log,"SceneDraw=%s\nscope=isolated original fragment15 logo draw invoked after verified frame setup; no warm-up transitions or controller loop executed; 329 commands and 28 texture strips verified; stop before graphics task finalization; no SP or DP completion simulated; static preview top; audio consumer and GPU renderer absent\nstage=%s\ndetail=%08lX\nscene_draw_ok=%lu\nscene_draw_started=%lu\nscene_draw_dl_end=%08lX\nscene_draw_commands=%lu\nscene_draw_crc=%08lX\nscene_draw_color_buffer=%08lX\nscene_draw_texture_rects=%lu\nscene_draw_texture_bytes=%lu\nscene_draw_calls=%lu\nframe_setup_ok=%lu\nframe_workspace_index=%lu\nframe_dl_start=%08lX\nframe_dl_end=%08lX\nframe_dl_commands=%lu\nframe_segment_commands=%lu\nframe_state_commands=%lu\nframe_null_segments=%lu\nframe_dl_crc=%08lX\nvideo_cycle_ok=%lu\nvideo_retrace_events=%lu\nvideo_handler_completed=%lu\nvideo_response_sent=%lu\nvideo_response_consumed=%lu\nvideo_response_pending=%lu\nvideo_vi_swap_ok=%lu\nvideo_vi_framebuffer=%08lX\nvideo_clear_color=%lu\nvideo_clear_pixels=%lu\nvideo_frame_retraces=%lu\nvideo_cycle_clock_hi=%08lX\nvideo_cycle_clock_lo=%08lX\nvideo_cycle_initial_clock_hi=%08lX\nvideo_cycle_initial_clock_lo=%08lX\nvideo_vi_state=%08lX\nvideo_setup_ok=%lu\nvideo_request_consumed=%lu\nvideo_profile_updates=%lu\nvideo_profile_address=%08lX\nvideo_selected_state=%08lX\nvideo_profile_clock_hi=%08lX\nvideo_profile_clock_lo=%08lX\nvideo_ok=%lu\nvideo_request_sent=%lu\nvideo_request_pending=%lu\nvideo_wait_started=%lu\nvideo_game_waiting=%lu\nvideo_worker_started=%lu\nvideo_worker_registered=%lu\nvideo_presets_ok=%lu\nvideo_task_ok=%lu\nvideo_task_address=%08lX\nvideo_thread=%08lX\nvideo_entry=%08lX\naudio_queue_ok=%lu\naudio_queue_count=%lu\naudio_batch_sent=%lu\naudio_batch_message=%08lX\naudio_queue_pending=%lu\naudio_full_rejected=%lu\naudio_submitted_index=%lu\naudio_consumed_index=%lu\naudio_state_ok=%lu\naudio_update_steps=%lu\naudio_slots_processed=%lu\naudio_flush_queue=%08lX\naudio_ok=%lu\naudio_commands=%lu\naudio_ring=%08lX\naudio_write_index=%lu\naudio_read_index=%lu\naudio_mode_value=%lu\naudio_init_flag=%lu\nscene_init_ok=%lu\nscene_reset_ok=%lu\noverlay_data_accesses=%lu\nscene_state_address=%08lX\nscene_video_context=%08lX\nscene_ok=%lu\nscene_decoded=%lu\nscene_source_bytes=%lu\nscene_bytes=%lu\nscene_address=%08lX\nscene_segment=%lu\nscene_crc=%08lX\nfonts_ok=%lu\nfont_sets=%lu\ntexture_ok=%lu\npreview_ready=%u\ngraphics_pool_free=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.scene_draw_ok,(unsigned long)r.scene_draw_started,(unsigned long)r.scene_draw_dl_end,(unsigned long)r.scene_draw_commands,(unsigned long)r.scene_draw_crc,(unsigned long)r.scene_draw_color_buffer,(unsigned long)r.scene_draw_texture_rects,(unsigned long)r.scene_draw_texture_bytes,(unsigned long)r.scene_draw_calls,
                    (unsigned long)r.frame_setup_ok,(unsigned long)r.frame_workspace_index,(unsigned long)r.frame_dl_start,(unsigned long)r.frame_dl_end,(unsigned long)r.frame_dl_commands,(unsigned long)r.frame_segment_commands,(unsigned long)r.frame_state_commands,(unsigned long)r.frame_null_segments,(unsigned long)r.frame_dl_crc,
                    (unsigned long)r.video_cycle_ok,(unsigned long)r.video_retrace_events,(unsigned long)r.video_handler_completed,(unsigned long)r.video_response_sent,(unsigned long)r.video_response_consumed,(unsigned long)r.video_response_pending,(unsigned long)r.video_vi_swap_ok,(unsigned long)r.video_vi_framebuffer,(unsigned long)r.video_clear_color,(unsigned long)r.video_clear_pixels,(unsigned long)r.video_frame_retraces,(unsigned long)r.video_cycle_clock_hi,(unsigned long)r.video_cycle_clock_lo,(unsigned long)r.video_cycle_initial_clock_hi,(unsigned long)r.video_cycle_initial_clock_lo,(unsigned long)r.video_vi_state,
                    (unsigned long)r.video_setup_ok,(unsigned long)r.video_request_consumed,(unsigned long)r.video_profile_updates,(unsigned long)r.video_profile_address,(unsigned long)r.video_selected_state,(unsigned long)r.video_profile_clock_hi,(unsigned long)r.video_profile_clock_lo,
                    (unsigned long)r.video_ok,(unsigned long)r.video_request_sent,(unsigned long)r.video_request_pending,(unsigned long)r.video_wait_started,(unsigned long)r.video_game_waiting,(unsigned long)r.video_worker_started,(unsigned long)r.video_worker_registered,(unsigned long)r.video_presets_ok,(unsigned long)r.video_task_ok,(unsigned long)r.video_task_address,(unsigned long)r.video_thread,(unsigned long)r.video_entry,
                    (unsigned long)r.audio_queue_ok,(unsigned long)r.audio_queue_count,(unsigned long)r.audio_batch_sent,(unsigned long)r.audio_batch_message,(unsigned long)r.audio_queue_pending,(unsigned long)r.audio_full_rejected,(unsigned long)r.audio_submitted_index,(unsigned long)r.audio_consumed_index,
                    (unsigned long)r.audio_state_ok,(unsigned long)r.audio_update_steps,(unsigned long)r.audio_slots_processed,(unsigned long)r.audio_flush_queue,
                    (unsigned long)r.audio_ok,(unsigned long)r.audio_commands,(unsigned long)r.audio_ring,(unsigned long)r.audio_write_index,(unsigned long)r.audio_read_index,(unsigned long)r.audio_mode_value,(unsigned long)r.audio_init_flag,
                    (unsigned long)r.scene_init_ok,(unsigned long)r.scene_reset_ok,(unsigned long)r.overlay_data_accesses,(unsigned long)r.scene_state_address,(unsigned long)r.scene_video_context,
                    (unsigned long)r.scene_ok,(unsigned long)r.scene_decoded,(unsigned long)r.scene_source_bytes,(unsigned long)r.scene_bytes,(unsigned long)r.scene_address,(unsigned long)r.scene_segment,(unsigned long)r.scene_crc,
                    (unsigned long)r.fonts_ok,(unsigned long)r.font_sets,(unsigned long)r.texture_ok,preview_ready?1u:0u,(unsigned long)r.graphics_pool_free,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_FRAME_SETUP_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                preview_address=0;preview_frames=2;
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_frame_setup_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                bool preview_ready=false;
                if(ok){preview_address=r.texture_address;preview_ready=ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);}
                consoleClear();
                printf("Primer cuadro: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Comandos: %lu / 35\n",(unsigned long)r.frame_dl_commands);
                printf("Segmentos: %lu / 16\n",(unsigned long)r.frame_segment_commands);
                printf("Estado grafico: %lu / 19; workspace: %lu\n",(unsigned long)r.frame_state_commands,(unsigned long)r.frame_workspace_index);
                printf("Retraces: %lu / 2; DONE: %s\n",(unsigned long)r.video_retrace_events,r.video_response_consumed?"OK":"pendiente");
                printf("Game reanudado: %s\n",r.video_response_consumed?"OK":"pendiente");
                printf("Hilos: %lu / 6; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Etapa: %s\nDetalle: %08lX\nEscena pendiente.\n\nX: repetir  B: liberar  START: salir\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/frame-setup-diagnostic.log","w");
                if(log){fprintf(log,"FrameSetup=%s\nscope=original first graphics workspace switch and 35 display-list setup commands verified after original video DONE; 16 segment and 19 pipeline or geometry commands; unmapped null segments use SDK -1; stop before scene loop; no SP or DP completion simulated; static logo top; audio consumer and renderer absent\nstage=%s\ndetail=%08lX\nframe_setup_ok=%lu\nframe_workspace_index=%lu\nframe_dl_start=%08lX\nframe_dl_end=%08lX\nframe_dl_commands=%lu\nframe_segment_commands=%lu\nframe_state_commands=%lu\nframe_null_segments=%lu\nframe_dl_crc=%08lX\nvideo_cycle_ok=%lu\nvideo_retrace_events=%lu\nvideo_handler_completed=%lu\nvideo_response_sent=%lu\nvideo_response_consumed=%lu\nvideo_response_pending=%lu\nvideo_vi_swap_ok=%lu\nvideo_vi_framebuffer=%08lX\nvideo_clear_color=%lu\nvideo_clear_pixels=%lu\nvideo_frame_retraces=%lu\nvideo_cycle_clock_hi=%08lX\nvideo_cycle_clock_lo=%08lX\nvideo_cycle_initial_clock_hi=%08lX\nvideo_cycle_initial_clock_lo=%08lX\nvideo_vi_state=%08lX\nvideo_setup_ok=%lu\nvideo_request_consumed=%lu\nvideo_profile_updates=%lu\nvideo_profile_address=%08lX\nvideo_selected_state=%08lX\nvideo_profile_clock_hi=%08lX\nvideo_profile_clock_lo=%08lX\nvideo_ok=%lu\nvideo_request_sent=%lu\nvideo_request_pending=%lu\nvideo_wait_started=%lu\nvideo_game_waiting=%lu\nvideo_worker_started=%lu\nvideo_worker_registered=%lu\nvideo_presets_ok=%lu\nvideo_task_ok=%lu\nvideo_task_address=%08lX\nvideo_thread=%08lX\nvideo_entry=%08lX\naudio_queue_ok=%lu\naudio_queue_count=%lu\naudio_batch_sent=%lu\naudio_batch_message=%08lX\naudio_queue_pending=%lu\naudio_full_rejected=%lu\naudio_submitted_index=%lu\naudio_consumed_index=%lu\naudio_state_ok=%lu\naudio_update_steps=%lu\naudio_slots_processed=%lu\naudio_flush_queue=%08lX\naudio_ok=%lu\naudio_commands=%lu\naudio_ring=%08lX\naudio_write_index=%lu\naudio_read_index=%lu\naudio_mode_value=%lu\naudio_init_flag=%lu\nscene_init_ok=%lu\nscene_reset_ok=%lu\noverlay_data_accesses=%lu\nscene_state_address=%08lX\nscene_video_context=%08lX\nscene_ok=%lu\nscene_decoded=%lu\nscene_source_bytes=%lu\nscene_bytes=%lu\nscene_address=%08lX\nscene_segment=%lu\nscene_crc=%08lX\nfonts_ok=%lu\nfont_sets=%lu\ntexture_ok=%lu\npreview_ready=%u\ngraphics_pool_free=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.frame_setup_ok,(unsigned long)r.frame_workspace_index,(unsigned long)r.frame_dl_start,(unsigned long)r.frame_dl_end,(unsigned long)r.frame_dl_commands,(unsigned long)r.frame_segment_commands,(unsigned long)r.frame_state_commands,(unsigned long)r.frame_null_segments,(unsigned long)r.frame_dl_crc,
                    (unsigned long)r.video_cycle_ok,(unsigned long)r.video_retrace_events,(unsigned long)r.video_handler_completed,(unsigned long)r.video_response_sent,(unsigned long)r.video_response_consumed,(unsigned long)r.video_response_pending,(unsigned long)r.video_vi_swap_ok,(unsigned long)r.video_vi_framebuffer,(unsigned long)r.video_clear_color,(unsigned long)r.video_clear_pixels,(unsigned long)r.video_frame_retraces,(unsigned long)r.video_cycle_clock_hi,(unsigned long)r.video_cycle_clock_lo,(unsigned long)r.video_cycle_initial_clock_hi,(unsigned long)r.video_cycle_initial_clock_lo,(unsigned long)r.video_vi_state,
                    (unsigned long)r.video_setup_ok,(unsigned long)r.video_request_consumed,(unsigned long)r.video_profile_updates,(unsigned long)r.video_profile_address,(unsigned long)r.video_selected_state,(unsigned long)r.video_profile_clock_hi,(unsigned long)r.video_profile_clock_lo,
                    (unsigned long)r.video_ok,(unsigned long)r.video_request_sent,(unsigned long)r.video_request_pending,(unsigned long)r.video_wait_started,(unsigned long)r.video_game_waiting,(unsigned long)r.video_worker_started,(unsigned long)r.video_worker_registered,(unsigned long)r.video_presets_ok,(unsigned long)r.video_task_ok,(unsigned long)r.video_task_address,(unsigned long)r.video_thread,(unsigned long)r.video_entry,
                    (unsigned long)r.audio_queue_ok,(unsigned long)r.audio_queue_count,(unsigned long)r.audio_batch_sent,(unsigned long)r.audio_batch_message,(unsigned long)r.audio_queue_pending,(unsigned long)r.audio_full_rejected,(unsigned long)r.audio_submitted_index,(unsigned long)r.audio_consumed_index,
                    (unsigned long)r.audio_state_ok,(unsigned long)r.audio_update_steps,(unsigned long)r.audio_slots_processed,(unsigned long)r.audio_flush_queue,
                    (unsigned long)r.audio_ok,(unsigned long)r.audio_commands,(unsigned long)r.audio_ring,(unsigned long)r.audio_write_index,(unsigned long)r.audio_read_index,(unsigned long)r.audio_mode_value,(unsigned long)r.audio_init_flag,
                    (unsigned long)r.scene_init_ok,(unsigned long)r.scene_reset_ok,(unsigned long)r.overlay_data_accesses,(unsigned long)r.scene_state_address,(unsigned long)r.scene_video_context,
                    (unsigned long)r.scene_ok,(unsigned long)r.scene_decoded,(unsigned long)r.scene_source_bytes,(unsigned long)r.scene_bytes,(unsigned long)r.scene_address,(unsigned long)r.scene_segment,(unsigned long)r.scene_crc,
                    (unsigned long)r.fonts_ok,(unsigned long)r.font_sets,(unsigned long)r.texture_ok,preview_ready?1u:0u,(unsigned long)r.graphics_pool_free,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_VIDEO_CYCLE_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                preview_address=0;preview_frames=2;
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_video_cycle_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                bool preview_ready=false;
                if(ok){preview_address=r.texture_address;preview_ready=ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);}
                printf("Ciclo video: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Retraces: %lu / 2; DONE: %s\n",(unsigned long)r.video_retrace_events,r.video_response_sent?"OK":"pendiente");
                printf("VI y linea: %s; pixels: %lu\n",r.video_cycle_ok?"OK":"pendiente",(unsigned long)r.video_clear_pixels);
                printf("Peticion consumida: %s; tiempos: %lu / 4\n",r.video_request_consumed?"OK":"pendiente",(unsigned long)r.video_profile_updates);
                printf("Estado seleccionado: %s\n",r.video_setup_ok?"OK":"pendiente");
                printf("Tarea grafica: %s; Game reanudado: %s\n",r.video_task_ok?"OK":"pendiente",r.video_response_consumed?"OK":"pendiente");
                printf("Peticion: %lu; registro hilo: %s\n",(unsigned long)r.video_request_pending,r.video_worker_registered?"OK":"pendiente");
                printf("Comandos: %lu / 12; datos: %s\n",(unsigned long)r.audio_commands,r.audio_state_ok?"OK":"pendiente");
                printf("Colas: %lu / 3; lote: %s\n",(unsigned long)r.audio_queue_count,r.audio_batch_sent?"OK":"pendiente");
                printf("Cola llena: %s; pendientes: %lu\n",r.audio_full_rejected?"OK":"pendiente",(unsigned long)r.audio_queue_pending);
                printf("Pasos: %lu / 4; slots: %lu / 2\n",(unsigned long)r.audio_update_steps,(unsigned long)r.audio_slots_processed);
                printf("Recurso: %lu bytes; segmento: %lu\n",(unsigned long)r.scene_bytes,(unsigned long)r.scene_segment);
                printf("Estado: %s; enlace video: %s\n",r.scene_reset_ok?"OK":"pendiente",r.scene_init_ok?"OK":"pendiente");
                printf("Datos y enlace: %s; fuentes: %s\n",r.scene_ok?"OK":"pendiente",r.fonts_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Hilos: %lu / 6; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nEscena pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/video-cycle-diagnostic.log","w");
                if(log){fprintf(log,"VideoCycle=%s\nscope=original blank-buffer VI cycle with two synthetic retraces through original coordinator; original DONE consumed by Game; VI context and 640-pixel row verified; stop before graphics workspace start; no SP or DP completion simulated; static logo top; audio consumer and game renderer absent\nstage=%s\ndetail=%08lX\nvideo_cycle_ok=%lu\nvideo_retrace_events=%lu\nvideo_handler_completed=%lu\nvideo_response_sent=%lu\nvideo_response_consumed=%lu\nvideo_response_pending=%lu\nvideo_vi_swap_ok=%lu\nvideo_vi_framebuffer=%08lX\nvideo_clear_color=%lu\nvideo_clear_pixels=%lu\nvideo_frame_retraces=%lu\nvideo_cycle_clock_hi=%08lX\nvideo_cycle_clock_lo=%08lX\nvideo_cycle_initial_clock_hi=%08lX\nvideo_cycle_initial_clock_lo=%08lX\nvideo_vi_state=%08lX\nvideo_setup_ok=%lu\nvideo_request_consumed=%lu\nvideo_profile_updates=%lu\nvideo_profile_address=%08lX\nvideo_selected_state=%08lX\nvideo_profile_clock_hi=%08lX\nvideo_profile_clock_lo=%08lX\nvideo_ok=%lu\nvideo_request_sent=%lu\nvideo_request_pending=%lu\nvideo_wait_started=%lu\nvideo_game_waiting=%lu\nvideo_worker_started=%lu\nvideo_worker_registered=%lu\nvideo_presets_ok=%lu\nvideo_task_ok=%lu\nvideo_task_address=%08lX\nvideo_thread=%08lX\nvideo_entry=%08lX\naudio_queue_ok=%lu\naudio_queue_count=%lu\naudio_batch_sent=%lu\naudio_batch_message=%08lX\naudio_queue_pending=%lu\naudio_full_rejected=%lu\naudio_submitted_index=%lu\naudio_consumed_index=%lu\naudio_state_ok=%lu\naudio_update_steps=%lu\naudio_slots_processed=%lu\naudio_flush_queue=%08lX\naudio_ok=%lu\naudio_commands=%lu\naudio_ring=%08lX\naudio_write_index=%lu\naudio_read_index=%lu\naudio_mode_value=%lu\naudio_init_flag=%lu\nscene_init_ok=%lu\nscene_reset_ok=%lu\noverlay_data_accesses=%lu\nscene_state_address=%08lX\nscene_video_context=%08lX\nscene_ok=%lu\nscene_decoded=%lu\nscene_source_bytes=%lu\nscene_bytes=%lu\nscene_address=%08lX\nscene_segment=%lu\nscene_crc=%08lX\nfonts_ok=%lu\nfont_sets=%lu\ntexture_ok=%lu\npreview_ready=%u\ngraphics_pool_free=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.video_cycle_ok,(unsigned long)r.video_retrace_events,(unsigned long)r.video_handler_completed,(unsigned long)r.video_response_sent,(unsigned long)r.video_response_consumed,(unsigned long)r.video_response_pending,(unsigned long)r.video_vi_swap_ok,(unsigned long)r.video_vi_framebuffer,(unsigned long)r.video_clear_color,(unsigned long)r.video_clear_pixels,(unsigned long)r.video_frame_retraces,(unsigned long)r.video_cycle_clock_hi,(unsigned long)r.video_cycle_clock_lo,(unsigned long)r.video_cycle_initial_clock_hi,(unsigned long)r.video_cycle_initial_clock_lo,(unsigned long)r.video_vi_state,
                    (unsigned long)r.video_setup_ok,(unsigned long)r.video_request_consumed,(unsigned long)r.video_profile_updates,(unsigned long)r.video_profile_address,(unsigned long)r.video_selected_state,(unsigned long)r.video_profile_clock_hi,(unsigned long)r.video_profile_clock_lo,
                    (unsigned long)r.video_ok,(unsigned long)r.video_request_sent,(unsigned long)r.video_request_pending,(unsigned long)r.video_wait_started,(unsigned long)r.video_game_waiting,(unsigned long)r.video_worker_started,(unsigned long)r.video_worker_registered,(unsigned long)r.video_presets_ok,(unsigned long)r.video_task_ok,(unsigned long)r.video_task_address,(unsigned long)r.video_thread,(unsigned long)r.video_entry,
                    (unsigned long)r.audio_queue_ok,(unsigned long)r.audio_queue_count,(unsigned long)r.audio_batch_sent,(unsigned long)r.audio_batch_message,(unsigned long)r.audio_queue_pending,(unsigned long)r.audio_full_rejected,(unsigned long)r.audio_submitted_index,(unsigned long)r.audio_consumed_index,
                    (unsigned long)r.audio_state_ok,(unsigned long)r.audio_update_steps,(unsigned long)r.audio_slots_processed,(unsigned long)r.audio_flush_queue,
                    (unsigned long)r.audio_ok,(unsigned long)r.audio_commands,(unsigned long)r.audio_ring,(unsigned long)r.audio_write_index,(unsigned long)r.audio_read_index,(unsigned long)r.audio_mode_value,(unsigned long)r.audio_init_flag,
                    (unsigned long)r.scene_init_ok,(unsigned long)r.scene_reset_ok,(unsigned long)r.overlay_data_accesses,(unsigned long)r.scene_state_address,(unsigned long)r.scene_video_context,
                    (unsigned long)r.scene_ok,(unsigned long)r.scene_decoded,(unsigned long)r.scene_source_bytes,(unsigned long)r.scene_bytes,(unsigned long)r.scene_address,(unsigned long)r.scene_segment,(unsigned long)r.scene_crc,
                    (unsigned long)r.fonts_ok,(unsigned long)r.font_sets,(unsigned long)r.texture_ok,preview_ready?1u:0u,(unsigned long)r.graphics_pool_free,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_VIDEO_SETUP_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                preview_address=0;preview_frames=2;
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_video_setup_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                bool preview_ready=false;
                if(ok){preview_address=r.texture_address;preview_ready=ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);}
                printf("Preparacion video: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Peticion consumida: %s; tiempos: %lu / 3\n",r.video_request_consumed?"OK":"pendiente",(unsigned long)r.video_profile_updates);
                printf("Estado seleccionado: %s\n",r.video_setup_ok?"OK":"pendiente");
                printf("Tarea grafica: %s; Game espera: %s\n",r.video_task_ok?"OK":"pendiente",r.video_game_waiting?"OK":"pendiente");
                printf("Peticion: %lu; registro hilo: %s\n",(unsigned long)r.video_request_pending,r.video_worker_registered?"OK":"pendiente");
                printf("Comandos: %lu / 12; datos: %s\n",(unsigned long)r.audio_commands,r.audio_state_ok?"OK":"pendiente");
                printf("Colas: %lu / 3; lote: %s\n",(unsigned long)r.audio_queue_count,r.audio_batch_sent?"OK":"pendiente");
                printf("Cola llena: %s; pendientes: %lu\n",r.audio_full_rejected?"OK":"pendiente",(unsigned long)r.audio_queue_pending);
                printf("Pasos: %lu / 4; slots: %lu / 2\n",(unsigned long)r.audio_update_steps,(unsigned long)r.audio_slots_processed);
                printf("Recurso: %lu bytes; segmento: %lu\n",(unsigned long)r.scene_bytes,(unsigned long)r.scene_segment);
                printf("Estado: %s; enlace video: %s\n",r.scene_reset_ok?"OK":"pendiente",r.scene_init_ok?"OK":"pendiente");
                printf("Datos y enlace: %s; fuentes: %s\n",r.scene_ok?"OK":"pendiente",r.fonts_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Hilos: %lu / 6; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nEscena pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/video-setup-diagnostic.log","w");
                if(log){fprintf(log,"VideoSetup=%s\nscope=original video request consumed, profiling records and state selection verified; stop before display handler; Game still awaits original response; no SP or DP completion simulated; static logo top diagnostics bottom; audio consumer and renderer absent\nstage=%s\ndetail=%08lX\nvideo_setup_ok=%lu\nvideo_request_consumed=%lu\nvideo_profile_updates=%lu\nvideo_profile_address=%08lX\nvideo_selected_state=%08lX\nvideo_profile_clock_hi=%08lX\nvideo_profile_clock_lo=%08lX\nvideo_ok=%lu\nvideo_request_sent=%lu\nvideo_request_pending=%lu\nvideo_wait_started=%lu\nvideo_game_waiting=%lu\nvideo_worker_started=%lu\nvideo_worker_registered=%lu\nvideo_presets_ok=%lu\nvideo_task_ok=%lu\nvideo_task_address=%08lX\nvideo_thread=%08lX\nvideo_entry=%08lX\naudio_queue_ok=%lu\naudio_queue_count=%lu\naudio_batch_sent=%lu\naudio_batch_message=%08lX\naudio_queue_pending=%lu\naudio_full_rejected=%lu\naudio_submitted_index=%lu\naudio_consumed_index=%lu\naudio_state_ok=%lu\naudio_update_steps=%lu\naudio_slots_processed=%lu\naudio_flush_queue=%08lX\naudio_ok=%lu\naudio_commands=%lu\naudio_ring=%08lX\naudio_write_index=%lu\naudio_read_index=%lu\naudio_mode_value=%lu\naudio_init_flag=%lu\nscene_init_ok=%lu\nscene_reset_ok=%lu\noverlay_data_accesses=%lu\nscene_state_address=%08lX\nscene_video_context=%08lX\nscene_ok=%lu\nscene_decoded=%lu\nscene_source_bytes=%lu\nscene_bytes=%lu\nscene_address=%08lX\nscene_segment=%lu\nscene_crc=%08lX\nfonts_ok=%lu\nfont_sets=%lu\ntexture_ok=%lu\npreview_ready=%u\ngraphics_pool_free=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.video_setup_ok,(unsigned long)r.video_request_consumed,(unsigned long)r.video_profile_updates,(unsigned long)r.video_profile_address,(unsigned long)r.video_selected_state,(unsigned long)r.video_profile_clock_hi,(unsigned long)r.video_profile_clock_lo,
                    (unsigned long)r.video_ok,(unsigned long)r.video_request_sent,(unsigned long)r.video_request_pending,(unsigned long)r.video_wait_started,(unsigned long)r.video_game_waiting,(unsigned long)r.video_worker_started,(unsigned long)r.video_worker_registered,(unsigned long)r.video_presets_ok,(unsigned long)r.video_task_ok,(unsigned long)r.video_task_address,(unsigned long)r.video_thread,(unsigned long)r.video_entry,
                    (unsigned long)r.audio_queue_ok,(unsigned long)r.audio_queue_count,(unsigned long)r.audio_batch_sent,(unsigned long)r.audio_batch_message,(unsigned long)r.audio_queue_pending,(unsigned long)r.audio_full_rejected,(unsigned long)r.audio_submitted_index,(unsigned long)r.audio_consumed_index,
                    (unsigned long)r.audio_state_ok,(unsigned long)r.audio_update_steps,(unsigned long)r.audio_slots_processed,(unsigned long)r.audio_flush_queue,
                    (unsigned long)r.audio_ok,(unsigned long)r.audio_commands,(unsigned long)r.audio_ring,(unsigned long)r.audio_write_index,(unsigned long)r.audio_read_index,(unsigned long)r.audio_mode_value,(unsigned long)r.audio_init_flag,
                    (unsigned long)r.scene_init_ok,(unsigned long)r.scene_reset_ok,(unsigned long)r.overlay_data_accesses,(unsigned long)r.scene_state_address,(unsigned long)r.scene_video_context,
                    (unsigned long)r.scene_ok,(unsigned long)r.scene_decoded,(unsigned long)r.scene_source_bytes,(unsigned long)r.scene_bytes,(unsigned long)r.scene_address,(unsigned long)r.scene_segment,(unsigned long)r.scene_crc,
                    (unsigned long)r.fonts_ok,(unsigned long)r.font_sets,(unsigned long)r.texture_ok,preview_ready?1u:0u,(unsigned long)r.graphics_pool_free,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_VIDEO_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                preview_address=0;preview_frames=2;
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_video_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                bool preview_ready=false;
                if(ok){preview_address=r.texture_address;preview_ready=ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);}
                printf("Hilo video: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Tarea grafica: %s; Game espera: %s\n",r.video_task_ok?"OK":"pendiente",r.video_game_waiting?"OK":"pendiente");
                printf("Peticion: %lu; registro hilo: %s\n",(unsigned long)r.video_request_pending,r.video_worker_registered?"OK":"pendiente");
                printf("Comandos: %lu / 12; datos: %s\n",(unsigned long)r.audio_commands,r.audio_state_ok?"OK":"pendiente");
                printf("Colas: %lu / 3; lote: %s\n",(unsigned long)r.audio_queue_count,r.audio_batch_sent?"OK":"pendiente");
                printf("Cola llena: %s; pendientes: %lu\n",r.audio_full_rejected?"OK":"pendiente",(unsigned long)r.audio_queue_pending);
                printf("Pasos: %lu / 4; slots: %lu / 2\n",(unsigned long)r.audio_update_steps,(unsigned long)r.audio_slots_processed);
                printf("Recurso: %lu bytes; segmento: %lu\n",(unsigned long)r.scene_bytes,(unsigned long)r.scene_segment);
                printf("Estado: %s; enlace video: %s\n",r.scene_reset_ok?"OK":"pendiente",r.scene_init_ok?"OK":"pendiente");
                printf("Datos y enlace: %s; fuentes: %s\n",r.scene_ok?"OK":"pendiente",r.fonts_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Hilos: %lu / 6; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nEscena pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/video-diagnostic.log","w");
                if(log){fprintf(log,"Video=%s\nscope=original video request and blocking Game receive; sixth original video worker prefix and task descriptor prepared; stop before initial display processing; no SP or DP submission; static logo top diagnostics bottom; audio consumer and game renderer absent\nstage=%s\ndetail=%08lX\nvideo_ok=%lu\nvideo_request_sent=%lu\nvideo_request_pending=%lu\nvideo_wait_started=%lu\nvideo_game_waiting=%lu\nvideo_worker_started=%lu\nvideo_worker_registered=%lu\nvideo_presets_ok=%lu\nvideo_task_ok=%lu\nvideo_task_address=%08lX\nvideo_thread=%08lX\nvideo_entry=%08lX\naudio_queue_ok=%lu\naudio_queue_count=%lu\naudio_batch_sent=%lu\naudio_batch_message=%08lX\naudio_queue_pending=%lu\naudio_full_rejected=%lu\naudio_submitted_index=%lu\naudio_consumed_index=%lu\naudio_state_ok=%lu\naudio_update_steps=%lu\naudio_slots_processed=%lu\naudio_flush_queue=%08lX\naudio_ok=%lu\naudio_commands=%lu\naudio_ring=%08lX\naudio_write_index=%lu\naudio_read_index=%lu\naudio_mode_value=%lu\naudio_init_flag=%lu\nscene_init_ok=%lu\nscene_reset_ok=%lu\noverlay_data_accesses=%lu\nscene_state_address=%08lX\nscene_video_context=%08lX\nscene_ok=%lu\nscene_decoded=%lu\nscene_source_bytes=%lu\nscene_bytes=%lu\nscene_address=%08lX\nscene_segment=%lu\nscene_crc=%08lX\nfonts_ok=%lu\nfont_sets=%lu\ntexture_ok=%lu\npreview_ready=%u\ngraphics_pool_free=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.video_ok,(unsigned long)r.video_request_sent,(unsigned long)r.video_request_pending,(unsigned long)r.video_wait_started,(unsigned long)r.video_game_waiting,(unsigned long)r.video_worker_started,(unsigned long)r.video_worker_registered,(unsigned long)r.video_presets_ok,(unsigned long)r.video_task_ok,(unsigned long)r.video_task_address,(unsigned long)r.video_thread,(unsigned long)r.video_entry,
                    (unsigned long)r.audio_queue_ok,(unsigned long)r.audio_queue_count,(unsigned long)r.audio_batch_sent,(unsigned long)r.audio_batch_message,(unsigned long)r.audio_queue_pending,(unsigned long)r.audio_full_rejected,(unsigned long)r.audio_submitted_index,(unsigned long)r.audio_consumed_index,
                    (unsigned long)r.audio_state_ok,(unsigned long)r.audio_update_steps,(unsigned long)r.audio_slots_processed,(unsigned long)r.audio_flush_queue,
                    (unsigned long)r.audio_ok,(unsigned long)r.audio_commands,(unsigned long)r.audio_ring,(unsigned long)r.audio_write_index,(unsigned long)r.audio_read_index,(unsigned long)r.audio_mode_value,(unsigned long)r.audio_init_flag,
                    (unsigned long)r.scene_init_ok,(unsigned long)r.scene_reset_ok,(unsigned long)r.overlay_data_accesses,(unsigned long)r.scene_state_address,(unsigned long)r.scene_video_context,
                    (unsigned long)r.scene_ok,(unsigned long)r.scene_decoded,(unsigned long)r.scene_source_bytes,(unsigned long)r.scene_bytes,(unsigned long)r.scene_address,(unsigned long)r.scene_segment,(unsigned long)r.scene_crc,
                    (unsigned long)r.fonts_ok,(unsigned long)r.font_sets,(unsigned long)r.texture_ok,preview_ready?1u:0u,(unsigned long)r.graphics_pool_free,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_AUDIO_QUEUE_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                preview_address=0;preview_frames=2;
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_audio_queue_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                bool preview_ready=false;
                if(ok){preview_address=r.texture_address;preview_ready=ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);}
                printf("Colas audio: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Comandos: %lu / 12; datos: %s\n",(unsigned long)r.audio_commands,r.audio_state_ok?"OK":"pendiente");
                printf("Colas: %lu / 3; lote: %s\n",(unsigned long)r.audio_queue_count,r.audio_batch_sent?"OK":"pendiente");
                printf("Cola llena: %s; pendientes: %lu\n",r.audio_full_rejected?"OK":"pendiente",(unsigned long)r.audio_queue_pending);
                printf("Pasos: %lu / 4; slots: %lu / 2\n",(unsigned long)r.audio_update_steps,(unsigned long)r.audio_slots_processed);
                printf("Recurso: %lu bytes; segmento: %lu\n",(unsigned long)r.scene_bytes,(unsigned long)r.scene_segment);
                printf("Estado: %s; enlace video: %s\n",r.scene_reset_ok?"OK":"pendiente",r.scene_init_ok?"OK":"pendiente");
                printf("Datos y enlace: %s; fuentes: %s\n",r.scene_ok?"OK":"pendiente",r.fonts_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Hilos: %lu / 5; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nEscena pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/audio-queue-diagnostic.log","w");
                if(log){fprintf(log,"AudioQueue=%s\nscope=isolated original audio queue initializer and batch flush; full-queue rejection checked; one pending batch; stop before video request; full audio engine and consumer absent; logo top diagnostics bottom; no sound output or game renderer\nstage=%s\ndetail=%08lX\naudio_queue_ok=%lu\naudio_queue_count=%lu\naudio_batch_sent=%lu\naudio_batch_message=%08lX\naudio_queue_pending=%lu\naudio_full_rejected=%lu\naudio_submitted_index=%lu\naudio_consumed_index=%lu\naudio_state_ok=%lu\naudio_update_steps=%lu\naudio_slots_processed=%lu\naudio_flush_queue=%08lX\naudio_ok=%lu\naudio_commands=%lu\naudio_ring=%08lX\naudio_write_index=%lu\naudio_read_index=%lu\naudio_mode_value=%lu\naudio_init_flag=%lu\nscene_init_ok=%lu\nscene_reset_ok=%lu\noverlay_data_accesses=%lu\nscene_state_address=%08lX\nscene_video_context=%08lX\nscene_ok=%lu\nscene_decoded=%lu\nscene_source_bytes=%lu\nscene_bytes=%lu\nscene_address=%08lX\nscene_segment=%lu\nscene_crc=%08lX\nfonts_ok=%lu\nfont_sets=%lu\ntexture_ok=%lu\npreview_ready=%u\ngraphics_pool_free=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.audio_queue_ok,(unsigned long)r.audio_queue_count,(unsigned long)r.audio_batch_sent,(unsigned long)r.audio_batch_message,(unsigned long)r.audio_queue_pending,(unsigned long)r.audio_full_rejected,(unsigned long)r.audio_submitted_index,(unsigned long)r.audio_consumed_index,
                    (unsigned long)r.audio_state_ok,(unsigned long)r.audio_update_steps,(unsigned long)r.audio_slots_processed,(unsigned long)r.audio_flush_queue,
                    (unsigned long)r.audio_ok,(unsigned long)r.audio_commands,(unsigned long)r.audio_ring,(unsigned long)r.audio_write_index,(unsigned long)r.audio_read_index,(unsigned long)r.audio_mode_value,(unsigned long)r.audio_init_flag,
                    (unsigned long)r.scene_init_ok,(unsigned long)r.scene_reset_ok,(unsigned long)r.overlay_data_accesses,(unsigned long)r.scene_state_address,(unsigned long)r.scene_video_context,
                    (unsigned long)r.scene_ok,(unsigned long)r.scene_decoded,(unsigned long)r.scene_source_bytes,(unsigned long)r.scene_bytes,(unsigned long)r.scene_address,(unsigned long)r.scene_segment,(unsigned long)r.scene_crc,
                    (unsigned long)r.fonts_ok,(unsigned long)r.font_sets,(unsigned long)r.texture_ok,preview_ready?1u:0u,(unsigned long)r.graphics_pool_free,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_AUDIO_STATE_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                preview_address=0;preview_frames=2;
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_audio_state_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                bool preview_ready=false;
                if(ok){preview_address=r.texture_address;preview_ready=ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);}
                printf("Estado audio: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Comandos: %lu / 12; datos: %s\n",(unsigned long)r.audio_commands,r.audio_state_ok?"OK":"pendiente");
                printf("Pasos: %lu / 4; slots: %lu / 2\n",(unsigned long)r.audio_update_steps,(unsigned long)r.audio_slots_processed);
                printf("Recurso: %lu bytes; segmento: %lu\n",(unsigned long)r.scene_bytes,(unsigned long)r.scene_segment);
                printf("Estado: %s; enlace video: %s\n",r.scene_reset_ok?"OK":"pendiente",r.scene_init_ok?"OK":"pendiente");
                printf("Datos y enlace: %s; fuentes: %s\n",r.scene_ok?"OK":"pendiente",r.fonts_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Hilos: %lu / 5; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nEscena pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/audio-state-diagnostic.log","w");
                if(log){fprintf(log,"AudioState=%s\nscope=four original audio maintenance routines and two slots processed; twelve pending commands verified; stop before audio flush; no audio worker or sound output; logo top diagnostics bottom; no game renderer\nstage=%s\ndetail=%08lX\naudio_state_ok=%lu\naudio_update_steps=%lu\naudio_slots_processed=%lu\naudio_flush_queue=%08lX\naudio_ok=%lu\naudio_commands=%lu\naudio_ring=%08lX\naudio_write_index=%lu\naudio_read_index=%lu\naudio_mode_value=%lu\naudio_init_flag=%lu\nscene_init_ok=%lu\nscene_reset_ok=%lu\noverlay_data_accesses=%lu\nscene_state_address=%08lX\nscene_video_context=%08lX\nscene_ok=%lu\nscene_decoded=%lu\nscene_source_bytes=%lu\nscene_bytes=%lu\nscene_address=%08lX\nscene_segment=%lu\nscene_crc=%08lX\nfonts_ok=%lu\nfont_sets=%lu\ntexture_ok=%lu\npreview_ready=%u\ngraphics_pool_free=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.audio_state_ok,(unsigned long)r.audio_update_steps,(unsigned long)r.audio_slots_processed,(unsigned long)r.audio_flush_queue,
                    (unsigned long)r.audio_ok,(unsigned long)r.audio_commands,(unsigned long)r.audio_ring,(unsigned long)r.audio_write_index,(unsigned long)r.audio_read_index,(unsigned long)r.audio_mode_value,(unsigned long)r.audio_init_flag,
                    (unsigned long)r.scene_init_ok,(unsigned long)r.scene_reset_ok,(unsigned long)r.overlay_data_accesses,(unsigned long)r.scene_state_address,(unsigned long)r.scene_video_context,
                    (unsigned long)r.scene_ok,(unsigned long)r.scene_decoded,(unsigned long)r.scene_source_bytes,(unsigned long)r.scene_bytes,(unsigned long)r.scene_address,(unsigned long)r.scene_segment,(unsigned long)r.scene_crc,
                    (unsigned long)r.fonts_ok,(unsigned long)r.font_sets,(unsigned long)r.texture_ok,preview_ready?1u:0u,(unsigned long)r.graphics_pool_free,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_AUDIO_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                preview_address=0;preview_frames=2;
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_audio_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                bool preview_ready=false;
                if(ok){preview_address=r.texture_address;preview_ready=ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);}
                printf("Comandos audio: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Comandos: %lu / 5; datos: %s\n",(unsigned long)r.audio_commands,r.audio_ok?"OK":"pendiente");
                printf("Recurso: %lu bytes; segmento: %lu\n",(unsigned long)r.scene_bytes,(unsigned long)r.scene_segment);
                printf("Estado: %s; enlace video: %s\n",r.scene_reset_ok?"OK":"pendiente",r.scene_init_ok?"OK":"pendiente");
                printf("Datos y enlace: %s; fuentes: %s\n",r.scene_ok?"OK":"pendiente",r.fonts_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Hilos: %lu / 5; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nEscena pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/audio-diagnostic.log","w");
                if(log){fprintf(log,"Audio=%s\nscope=original audio state preparation and command ring writes; stop before audio sequence update; no command processing or sound output; logo top diagnostics bottom; no game renderer\nstage=%s\ndetail=%08lX\naudio_ok=%lu\naudio_commands=%lu\naudio_ring=%08lX\naudio_write_index=%lu\naudio_read_index=%lu\naudio_mode_value=%lu\naudio_init_flag=%lu\nscene_init_ok=%lu\nscene_reset_ok=%lu\noverlay_data_accesses=%lu\nscene_state_address=%08lX\nscene_video_context=%08lX\nscene_ok=%lu\nscene_decoded=%lu\nscene_source_bytes=%lu\nscene_bytes=%lu\nscene_address=%08lX\nscene_segment=%lu\nscene_crc=%08lX\nfonts_ok=%lu\nfont_sets=%lu\ntexture_ok=%lu\npreview_ready=%u\ngraphics_pool_free=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.audio_ok,(unsigned long)r.audio_commands,(unsigned long)r.audio_ring,(unsigned long)r.audio_write_index,(unsigned long)r.audio_read_index,(unsigned long)r.audio_mode_value,(unsigned long)r.audio_init_flag,
                    (unsigned long)r.scene_init_ok,(unsigned long)r.scene_reset_ok,(unsigned long)r.overlay_data_accesses,(unsigned long)r.scene_state_address,(unsigned long)r.scene_video_context,
                    (unsigned long)r.scene_ok,(unsigned long)r.scene_decoded,(unsigned long)r.scene_source_bytes,(unsigned long)r.scene_bytes,(unsigned long)r.scene_address,(unsigned long)r.scene_segment,(unsigned long)r.scene_crc,
                    (unsigned long)r.fonts_ok,(unsigned long)r.font_sets,(unsigned long)r.texture_ok,preview_ready?1u:0u,(unsigned long)r.graphics_pool_free,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_SCENE_INIT_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                preview_address=0;preview_frames=2;
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_scene_init_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                bool preview_ready=false;
                if(ok){preview_address=r.texture_address;preview_ready=ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);}
                printf("Inicio escena: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Recurso: %lu bytes; segmento: %lu\n",(unsigned long)r.scene_bytes,(unsigned long)r.scene_segment);
                printf("Estado: %s; enlace video: %s\n",r.scene_reset_ok?"OK":"pendiente",r.scene_init_ok?"OK":"pendiente");
                printf("Datos y enlace: %s; fuentes: %s\n",r.scene_ok?"OK":"pendiente",r.fonts_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Hilos: %lu / 5; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nEscena pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/scene-init-diagnostic.log","w");
                if(log){fprintf(log,"SceneInit=%s\nscope=original scene state reset and video descriptor publication; bounded relocated data mapping; stop before original audio state preparation; logo top diagnostics bottom; no game renderer or audio\nstage=%s\ndetail=%08lX\nscene_init_ok=%lu\nscene_reset_ok=%lu\noverlay_data_accesses=%lu\nscene_state_address=%08lX\nscene_video_context=%08lX\nscene_ok=%lu\nscene_decoded=%lu\nscene_source_bytes=%lu\nscene_bytes=%lu\nscene_address=%08lX\nscene_segment=%lu\nscene_crc=%08lX\nfonts_ok=%lu\nfont_sets=%lu\ntexture_ok=%lu\npreview_ready=%u\ngraphics_pool_free=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.scene_init_ok,(unsigned long)r.scene_reset_ok,(unsigned long)r.overlay_data_accesses,(unsigned long)r.scene_state_address,(unsigned long)r.scene_video_context,
                    (unsigned long)r.scene_ok,(unsigned long)r.scene_decoded,(unsigned long)r.scene_source_bytes,(unsigned long)r.scene_bytes,(unsigned long)r.scene_address,(unsigned long)r.scene_segment,(unsigned long)r.scene_crc,
                    (unsigned long)r.fonts_ok,(unsigned long)r.font_sets,(unsigned long)r.texture_ok,preview_ready?1u:0u,(unsigned long)r.graphics_pool_free,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_SCENE_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                preview_address=0;preview_frames=2;
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_scene_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                bool preview_ready=false;
                if(ok){preview_address=r.texture_address;preview_ready=ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);}
                printf("Escena: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Recurso: %lu bytes; segmento: %lu\n",(unsigned long)r.scene_bytes,(unsigned long)r.scene_segment);
                printf("Datos y enlace: %s; fuentes: %s\n",r.scene_ok?"OK":"pendiente",r.fonts_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Hilos: %lu / 5; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nEscena pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/scene-diagnostic.log","w");
                if(log){fprintf(log,"Scene=%s\nscope=original scene resource loader; verified segment 1; logo top and diagnostics bottom; stop before scene logic; no game renderer or audio\nstage=%s\ndetail=%08lX\nscene_ok=%lu\nscene_decoded=%lu\nscene_source_bytes=%lu\nscene_bytes=%lu\nscene_address=%08lX\nscene_segment=%lu\nscene_crc=%08lX\nfonts_ok=%lu\nfont_sets=%lu\ntexture_ok=%lu\npreview_ready=%u\ngraphics_pool_free=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.scene_ok,(unsigned long)r.scene_decoded,(unsigned long)r.scene_source_bytes,(unsigned long)r.scene_bytes,(unsigned long)r.scene_address,(unsigned long)r.scene_segment,(unsigned long)r.scene_crc,
                    (unsigned long)r.fonts_ok,(unsigned long)r.font_sets,(unsigned long)r.texture_ok,preview_ready?1u:0u,(unsigned long)r.graphics_pool_free,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_FONTS_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                preview_address=0;preview_frames=2;
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_fonts_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                bool preview_ready=false;
                if(ok){preview_address=r.texture_address;preview_ready=ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);}
                printf("Fuentes: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Conjuntos: %lu / 2; 24x24 y 24x20\n",(unsigned long)r.font_sets);
                printf("Datos: %lu bytes; enlaces: %s\n",(unsigned long)r.font_bytes,r.fonts_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Hilos: %lu / 5; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nEscena pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/fonts-diagnostic.log","w");
                if(log){fprintf(log,"Fonts=%s\nscope=original print initialization and two Yay0 font sets; native logo preview on top screen; diagnostics on bottom; stop before next scene archive; no game text renderer or audio\nstage=%s\ndetail=%08lX\nfonts_ok=%lu\nfont_sets=%lu\nfont_decoded=%lu\nfont_bytes=%lu\nfont_source_bytes=%lu\nfont_context=%08lX\nfont_catalog=%08lX\nfont24=%08lX\nfont20=%08lX\ntexture_ok=%lu\npreview_ready=%u\ngraphics_pool_free=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.fonts_ok,(unsigned long)r.font_sets,(unsigned long)r.font_decoded,(unsigned long)r.font_bytes,(unsigned long)r.font_source_bytes,(unsigned long)r.font_context,(unsigned long)r.font_catalog,(unsigned long)r.font24,(unsigned long)r.font20,
                    (unsigned long)r.texture_ok,preview_ready?1u:0u,(unsigned long)r.graphics_pool_free,(unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,
                    (unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,(unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,
                    (unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_TEXTURE_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                preview_address=0;preview_frames=2;
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_texture_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                bool preview_ready=false;
                if(ok){preview_address=r.texture_address;preview_ready=ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);}
                printf("Textura: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Recurso: %lu / 237; %lu x %lu\n",(unsigned long)r.texture_id,(unsigned long)r.texture_width,(unsigned long)r.texture_height);
                printf("Datos: %lu bytes; vista previa: %s\n",(unsigned long)r.texture_bytes,preview_ready?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Hilos: %lu / 5; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nJuego pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/texture-diagnostic.log","w");
                if(log){fprintf(log,"Texture=%s\nscope=original Yay0 resource 237 decode and cache; native static preview on top screen; diagnostics on bottom; no game renderer or audio\nstage=%s\ndetail=%08lX\ntexture_ok=%lu\ntexture_decoded=%lu\ntexture_id=%lu\ntexture_source_bytes=%lu\ntexture_bytes=%lu\ntexture_address=%08lX\ntexture_width=%lu\ntexture_height=%lu\ntexture_crc=%08lX\npreview_ready=%u\ngraphics_pool_free=%lu\ngraphics_catalogs_ok=%lu\nvideo_buffers_ok=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.texture_ok,(unsigned long)r.texture_decoded,(unsigned long)r.texture_id,(unsigned long)r.texture_source_bytes,(unsigned long)r.texture_bytes,(unsigned long)r.texture_address,(unsigned long)r.texture_width,(unsigned long)r.texture_height,
                    (unsigned long)r.texture_crc,preview_ready?1u:0u,(unsigned long)r.graphics_pool_free,(unsigned long)r.graphics_catalogs_ok,(unsigned long)r.video_buffers_ok,(unsigned long)r.workers_started,
                    (unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,(unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,
                    (unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_CATALOGS_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_catalogs_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                printf("Catalogos: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Catalogos: %lu / 2; registros: %lu / 787\n",(unsigned long)r.graphics_catalogs,(unsigned long)r.graphics_records);
                printf("Datos: %lu bytes; enlaces: %s\n",(unsigned long)r.graphics_catalog_bytes,r.graphics_catalogs_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Hilos: %lu / 5; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nImagen pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/catalogs-diagnostic.log","w");
                if(log){fprintf(log,"Catalogs=%s\nscope=original graphics/text archive catalogs; stop before texture request 237; no drawing or audio\nstage=%s\ndetail=%08lX\ngraphics_catalogs_ok=%lu\ngraphics_catalogs=%lu\ngraphics_records=%lu\ngraphics_catalog_bytes=%lu\ngraphics_context=%08lX\ngraphics_pool_free=%lu\nworkspace_ok=%lu\nvideo_buffers_ok=%lu\ncolor_buffers=%lu\nwidth=%lu\nheight=%lu\noverlay_entered=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nasset_records=%lu\ncharset_ok=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.graphics_catalogs_ok,(unsigned long)r.graphics_catalogs,(unsigned long)r.graphics_records,(unsigned long)r.graphics_catalog_bytes,(unsigned long)r.graphics_context,(unsigned long)r.graphics_pool_free,
                    (unsigned long)r.workspace_ok,(unsigned long)r.video_buffers_ok,(unsigned long)r.color_buffers,(unsigned long)r.width,(unsigned long)r.height,(unsigned long)r.overlay_entered,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.asset_records,(unsigned long)r.charset_ok,(unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,
                    (unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_BUFFERS_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_buffers_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                printf("Buffers: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Trabajo: %lu / 2; memoria: %s\n",(unsigned long)r.workspace_count,r.workspace_ok?"OK":"pendiente");
                printf("Color: %lu / 2; %lu x %lu; %s\n",(unsigned long)r.color_buffers,(unsigned long)r.width,(unsigned long)r.height,r.video_buffers_ok?"OK":"pendiente");
                printf("RAM juego libre: %lu bytes\n",(unsigned long)r.graphics_pool_free);
                printf("Hilos: %lu / 5; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nImagen pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/buffers-diagnostic.log","w");
                if(log){fprintf(log,"Buffers=%s\nscope=original workspaces and 640x480 color buffer initialization; no drawing, GPU submission or audio\nstage=%s\ndetail=%08lX\nworkspace_ok=%lu\nworkspace_count=%lu\nworkspace_bytes=%lu\nvideo_buffers_ok=%lu\ncolor_buffers=%lu\nwidth=%lu\nheight=%lu\npixel_bytes=%lu\nvideo_descriptor=%08lX\ngraphics_pool_free=%lu\nrelocation_ok=%lu\noverlay_entered=%lu\nfragment_destination=%08lX\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nasset_records=%lu\ncharset_ok=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.workspace_ok,(unsigned long)r.workspace_count,(unsigned long)r.workspace_bytes,(unsigned long)r.video_buffers_ok,(unsigned long)r.color_buffers,(unsigned long)r.width,(unsigned long)r.height,
                    (unsigned long)r.pixel_bytes,(unsigned long)r.video_descriptor,(unsigned long)r.graphics_pool_free,(unsigned long)r.relocation_ok,(unsigned long)r.overlay_entered,(unsigned long)r.fragment_destination,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.asset_records,(unsigned long)r.charset_ok,(unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,
                    (unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_OVERLAY_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_overlay_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                printf("Entrada modulo: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Reubicacion: %s; registros: %lu / 60\n",r.relocation_ok?"OK":"pendiente",(unsigned long)r.relocation_records);
                printf("Entrada: %s; bloque memoria: %s\n",r.overlay_entered?"OK":"pendiente",r.overlay_pool_ok?"OK":"pendiente");
                printf("Hilos: %lu / 5; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nImagen pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/overlay-diagnostic.log","w");
                if(log){fprintf(log,"Overlay=%s\nscope=original fragment15 relocation and recompiled trampoline/entry; LGVW pool opened; stop before graphics workspace; no graphics or audio\nstage=%s\ndetail=%08lX\nrelocation_ok=%lu\nrelocation_records=%lu\noverlay_mapping_ok=%lu\noverlay_entered=%lu\noverlay_pool_ok=%lu\noverlay_request=%lu\nfragment_loaded=%lu\nfragment_id=%lu\nfragment_bytes=%lu\nfragment_destination=%08lX\ninitial_state=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nasset_records=%lu\ncharset_ok=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.relocation_ok,(unsigned long)r.relocation_records,(unsigned long)r.overlay_mapping_ok,(unsigned long)r.overlay_entered,(unsigned long)r.overlay_pool_ok,(unsigned long)r.overlay_request,
                    (unsigned long)r.fragment_loaded,(unsigned long)r.fragment_id,(unsigned long)r.fragment_bytes,(unsigned long)r.fragment_destination,(unsigned long)r.initial_state,
                    (unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,(unsigned long)r.game_boundary,
                    (unsigned long)r.game_reads,(unsigned long)r.game_bytes,(unsigned long)r.asset_records,(unsigned long)r.charset_ok,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_FRAGMENT_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_fragment_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                printf("Modulo: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Carga: %s; ID: %lu / 47\n",r.fragment_loaded?"OK":"pendiente",(unsigned long)r.fragment_id);
                printf("Bytes: %lu / 1280; selector: %s\n",(unsigned long)r.fragment_bytes,r.selector_unchanged?"OK":"pendiente");
                printf("Hilos: %lu / 5; pilas: %s\n",(unsigned long)r.workers_started,r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nImagen pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/fragment-diagnostic.log","w");
                if(log){fprintf(log,"Fragment=%s\nscope=original selector and first module load; stop before relocation and execution; no graphics or audio\nstage=%s\ndetail=%08lX\nselector_unchanged=%lu\nfragment_loaded=%lu\nfragment_id=%lu\nfragment_bytes=%lu\nfragment_destination=%08lX\nloop_reached=%lu\ninitial_state=%lu\nworkers_started=%lu\nextra_waiting=%lu\nblocked_send_checked=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nasset_banks=%lu\nasset_records=%lu\ncharset_ok=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.selector_unchanged,(unsigned long)r.fragment_loaded,(unsigned long)r.fragment_id,(unsigned long)r.fragment_bytes,(unsigned long)r.fragment_destination,
                    (unsigned long)r.loop_reached,(unsigned long)r.initial_state,(unsigned long)r.workers_started,(unsigned long)r.extra_waiting,(unsigned long)r.blocked_send_checked,
                    (unsigned long)r.game_boundary,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,(unsigned long)r.asset_banks,(unsigned long)r.asset_records,(unsigned long)r.charset_ok,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,
                    (unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_LOOP_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_loop_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                printf("Bucle: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Estado inicial: %lu / 17\n",(unsigned long)r.initial_state);
                printf("Hilos: %lu / 5; quinto: %s\n",(unsigned long)r.workers_started,r.extra_waiting?"esperando":"pendiente");
                printf("Envio bloqueante: %s; pilas: %s\n",r.blocked_send_checked?"OK":"pendiente",r.stack_guards_ok?"OK":"pendiente");
                printf("Etapa: %s\nDetalle: %08lX\nImagen pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/loop-diagnostic.log","w");
                if(log){fprintf(log,"Loop=%s\nscope=original Game loop first scene boundary; fifth worker ignores a test message and resumes blocking send; virtual PI status and real ROM check word\nstage=%s\ndetail=%08lX\nloop_reached=%lu\ninitial_state=%lu\nworkers_started=%lu\nextra_created=%lu\nextra_waiting=%lu\nextra_replies=%lu\nblocked_send_checked=%lu\npi_status_accesses=%lu\ncart_word_accesses=%lu\nint_mask_calls=%lu\ngame_boundary=%08lX\ngame_reads=%lu\ngame_bytes=%lu\nasset_banks=%lu\nasset_records=%lu\ncharset_ok=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.loop_reached,(unsigned long)r.initial_state,(unsigned long)r.workers_started,(unsigned long)r.extra_created,
                    (unsigned long)r.extra_waiting,(unsigned long)r.extra_replies,(unsigned long)r.blocked_send_checked,(unsigned long)r.pi_status_accesses,
                    (unsigned long)r.cart_word_accesses,(unsigned long)r.int_mask_calls,(unsigned long)r.game_boundary,(unsigned long)r.game_reads,
                    (unsigned long)r.game_bytes,(unsigned long)r.asset_banks,(unsigned long)r.asset_records,(unsigned long)r.charset_ok,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,
                    (unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_RESOURCES_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_resources_probe(&rom,ram,PS2_RAM_SIZE,&r);u64 elapsed=osGetTime()-start;
                printf("Recursos: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Bancos: %lu / 2; registros: %lu / 270\n",(unsigned long)r.asset_banks,(unsigned long)r.asset_records);
                printf("Caracteres: %s; pilas: %s\n",r.charset_ok?"OK":"pendiente",r.stack_guards_ok?"OK":"pendiente");
                printf("Lecturas Game: %lu; bytes: %lu\n",(unsigned long)r.game_reads,(unsigned long)r.game_bytes);
                printf("Etapa: %s\nDetalle: %08lX\nImagen pendiente.\n\n",r.stage,(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/resources-diagnostic.log","w");
                if(log){fprintf(log,"Resources=%s\nscope=two original bank/character initializers; virtual controller; other workers deferred\nstage=%s\ndetail=%08lX\nasset_banks=%lu\nasset_records=%lu\ncharset_ok=%lu\nworkers_started=%lu\ngame_reads=%lu\ngame_bytes=%lu\ngame_table_ok=%lu\ngame_boundary=%08lX\ndma_transfers=%lu\ndma_verified=%lu\ndma_bytes=%lu\npi_events=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.asset_banks,(unsigned long)r.asset_records,(unsigned long)r.charset_ok,(unsigned long)r.workers_started,
                    (unsigned long)r.game_reads,(unsigned long)r.game_bytes,(unsigned long)r.game_table_ok,(unsigned long)r.game_boundary,
                    (unsigned long)r.dma_transfers,(unsigned long)r.dma_verified,(unsigned long)r.dma_bytes,(unsigned long)r.pi_events,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,
                    (unsigned long)r.host_stack_bytes,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_GAME_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_game_probe(&rom,ram,PS2_RAM_SIZE,&r);
                u64 elapsed=osGetTime()-start;
                printf("Game: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Etapa: %s\n",r.stage);
                printf("Hilos ejecutados: %lu / 4\n",(unsigned long)r.workers_started);
                printf("Lecturas del juego: %lu / 2\n",(unsigned long)r.game_reads);
                printf("Datos del juego: %lu / 104 bytes\n",(unsigned long)r.game_bytes);
                printf("Tabla ROM: %s; pilas: %s\n",r.game_table_ok?"OK":"pendiente",r.stack_guards_ok?"OK":"pendiente");
                printf("Detalle: %08lX\nImagen del juego pendiente.\n\n",(unsigned long)r.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/game-diagnostic.log","w");
                if(log){fprintf(log,"Game=%s\nscope=Game initializer through first ROM table; virtual controller; three other children deferred\nstage=%s\ndetail=%08lX\ngame_started=%lu\nworkers_started=%lu\ngame_reads=%lu\ngame_bytes=%lu\ngame_table_ok=%lu\ngame_boundary=%08lX\ndma_transfers=%lu\ndma_verified=%lu\ndma_bytes=%lu\npi_events=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.game_started,(unsigned long)r.workers_started,(unsigned long)r.game_reads,(unsigned long)r.game_bytes,
                    (unsigned long)r.game_table_ok,(unsigned long)r.game_boundary,(unsigned long)r.dma_transfers,(unsigned long)r.dma_verified,
                    (unsigned long)r.dma_bytes,(unsigned long)r.pi_events,(unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,
                    (unsigned long)r.thread_resumes,(unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,
                    (unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_DMA_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_dma_probe(&rom,ram,PS2_RAM_SIZE,&r);
                u64 elapsed=osGetTime()-start;
                printf("ROM/PI: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Etapa: %s\n",r.stage);
                printf("Hilos ejecutados: %lu / 3\n",(unsigned long)r.workers_started);
                printf("Lecturas verificadas: %lu / 6\n",(unsigned long)r.dma_verified);
                printf("Datos leidos: %lu / 5136 bytes\n",(unsigned long)r.dma_bytes);
                printf("Respuestas PI: %lu / 6\n",(unsigned long)r.pi_events);
                printf("Pilas: %s; detalle: %08lX\n",r.stack_guards_ok?"OK":"pendiente",(unsigned long)r.detail);
                printf("Juego y otros hilos pendientes.\n\n");
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/dma-diagnostic.log","w");
                if(log){fprintf(log,"DMA=%s\nscope=three cooperative workers; six real ROM reads; host PI completion events; four other children deferred\nstage=%s\ndetail=%08lX\nworkers_started=%lu\ndma_jobs=%lu\ndma_verified=%lu\ndma_transfers=%lu\ndma_bytes=%lu\npi_events=%lu\ncache_ranges=%lu\nretrace_processed=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\ndispatches=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\nqueues=%lu\nsend=%lu\nrecv=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.workers_started,(unsigned long)r.dma_jobs,(unsigned long)r.dma_verified,(unsigned long)r.dma_transfers,
                    (unsigned long)r.dma_bytes,(unsigned long)r.pi_events,(unsigned long)r.dma_cache_ranges,(unsigned long)r.retrace_processed,
                    (unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.thread_dispatches,
                    (unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.queue_count,
                    (unsigned long)r.send_count,(unsigned long)r.recv_count,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_THREADS_DIAGNOSTIC)
        if(keys&KEY_X){
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                Ps2BootResult r={0};u64 start=osGetTime();bool ok=ps2_threads_probe(&rom,ram,PS2_RAM_SIZE,&r);
                u64 elapsed=osGetTime()-start;
                printf("Hilos: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Etapa: %s\n",r.stage);
                printf("Hilos ejecutados: %lu / 2\n",(unsigned long)r.workers_started);
                printf("Retraces procesados: %lu / 10\n",(unsigned long)r.retrace_processed);
                printf("Esperas: %lu; despertares: %lu\n",(unsigned long)r.thread_blocks,(unsigned long)r.thread_wakes);
                printf("Pilas: %s; detalle: %08lX\n",r.stack_guards_ok?"OK":"pendiente",(unsigned long)r.detail);
                printf("Juego y otros hilos pendientes.\n\n");
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/threads-diagnostic.log","w");
                if(log){fprintf(log,"Threads=%s\nscope=two cooperative workers; ten synthetic retraces; five other children deferred\nstage=%s\ndetail=%08lX\nworkers_started=%lu\nretrace_processed=%lu\nblocks=%lu\nwakes=%lu\nresumes=%lu\ndispatches=%lu\nstack_guards_ok=%lu\nhost_stack_bytes=%lu\nqueues=%lu\nsend=%lu\nrecv=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",r.stage,(unsigned long)r.detail,
                    (unsigned long)r.workers_started,(unsigned long)r.retrace_processed,(unsigned long)r.thread_blocks,
                    (unsigned long)r.thread_wakes,(unsigned long)r.thread_resumes,(unsigned long)r.thread_dispatches,
                    (unsigned long)r.stack_guards_ok,(unsigned long)r.host_stack_bytes,(unsigned long)r.queue_count,
                    (unsigned long)r.send_count,(unsigned long)r.recv_count,(unsigned long)r.checkpoints,(unsigned long long)elapsed);fclose(log);}
            }
        }
#elif defined(PS2_IDLE_DIAGNOSTIC)
        if(keys&KEY_X) {
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                Ps2BootResult result={0};u64 start=osGetTime();
                bool ok=ps2_idle_probe(&rom,ram,PS2_RAM_SIZE,&result);
                u64 elapsed=osGetTime()-start;
                printf("Idle: %s (%llu ms)\n",ok?"OK":"DETENIDO",(unsigned long long)elapsed);
                printf("Etapa: %s\n",result.stage);
                printf("Hilos adicionales: %lu / 7\n",(unsigned long)result.child_threads);
                printf("Eventos de prueba: %lu / 3\n",(unsigned long)result.event_checks);
                printf("Lectura ROM: %lu bytes\n",(unsigned long)result.rom_bytes);
                printf("Detalle: %08lX\n",(unsigned long)result.detail);
                printf("Hilos en espera; juego pendiente.\n\n");
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/idle-diagnostic.log","w");
                if(log){
                    fprintf(log,"Idle=%s\nscope=isolated initialization; children deferred; synthetic events\nstage=%s\ndetail=%08lX\nchild_threads=%lu\nrom_bytes=%lu\ncache_ranges=%lu\nevent_checks=%lu\nvi_mode=%08lX\nvi_control=%08lX\npool_free=%lu\nqueues=%lu\nsend=%lu\nrecv=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",ok?"OK":"STOP",result.stage,(unsigned long)result.detail,
                        (unsigned long)result.child_threads,(unsigned long)result.rom_bytes,(unsigned long)result.cache_ranges,
                        (unsigned long)result.event_checks,(unsigned long)result.vi_mode,(unsigned long)result.vi_control,
                        (unsigned long)result.pool_free,(unsigned long)result.queue_count,(unsigned long)result.send_count,
                        (unsigned long)result.recv_count,(unsigned long)result.checkpoints,(unsigned long long)elapsed);
                    fclose(log);
                }
            }
        }
#elif defined(PS2_MAIN_DIAGNOSTIC)
        if(keys&KEY_X) {
            if(!ram)printf("Primero cargar ROM con A.\n");
            else {
                Ps2BootResult result={0};u64 start=osGetTime();
                bool ok=ps2_boot_probe(&rom,ram,PS2_RAM_SIZE,&result);
                u64 elapsed=osGetTime()-start;
                printf("Main: %s (%llu ms)\n",ok?"OK":"DETENIDO",
                    (unsigned long long)elapsed);
                printf("Etapa: %s\n",result.stage);
                if(ok) {
                    printf("Hilo: %08lX; prioridad: %lu\n",(unsigned long)result.thread,
                        (unsigned long)result.priority);
                    printf("Entrada: %08lX; SP: %08lX\n",(unsigned long)result.entry,
                        (unsigned long)result.stack);
                    printf("Pool libre: %lu bytes\n",(unsigned long)result.pool_free);
                    printf("Pausa antes de ejecutar el hilo.\n\n");
                } else printf("Detalle: %08lX\n\n",(unsigned long)result.detail);
                FILE *log=fopen("sdmc:/3ds/PokemonStadium2/main-diagnostic.log","w");
                if(log) {
                    fprintf(log,"Main=%s\nstage=%s\ndetail=%08lX\nthread=%08lX\nentry=%08lX\nstack=%08lX\npriority=%lu\npool_free=%lu\narena=%08lX\nqueues=%lu\nsend=%lu\nrecv=%lu\ncheckpoints=%lu\ntime_ms=%llu\n",
                        ok?"OK":"STOP",result.stage,(unsigned long)result.detail,
                        (unsigned long)result.thread,(unsigned long)result.entry,(unsigned long)result.stack,
                        (unsigned long)result.priority,(unsigned long)result.pool_free,(unsigned long)result.arena,
                        (unsigned long)result.queue_count,(unsigned long)result.send_count,
                        (unsigned long)result.recv_count,(unsigned long)result.checkpoints,
                        (unsigned long long)elapsed);
                    fclose(log);
                }
            }
        }
#endif
#ifdef PS2_TEXTURE_DIAGNOSTIC
        if(preview_frames){ps2_preview_draw_top(ram,PS2_RAM_SIZE,preview_address,gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),400*240*3);--preview_frames;}
#endif
        gfxFlushBuffers();gfxSwapBuffers();gspWaitForVBlank();
    }
    ps2_rom_close(&rom);free(ram);gfxExit();return 0;
}