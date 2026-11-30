#ifndef PS2_BOOT_H
#define PS2_BOOT_H
#include "ps2_rom.h"
/* Bounded diagnostics: entry/Main, isolated Idle, or two cooperative workers. */
typedef struct {
    bool ready;
    const char *stage;
    uint32_t detail,thread,entry,stack,priority,pool_start,pool_end,pool_free,arena;
    uint32_t queue_count,send_count,recv_count,checkpoints;
    uint32_t watch_lo,watch_hi;
    uint32_t workers_started,thread_blocks,thread_wakes,thread_resumes,thread_dispatches,retrace_processed,host_stack_bytes,stack_guards_ok;
    uint32_t loop_reached,initial_state,extra_created,extra_waiting,extra_replies,blocked_send_checked,pi_status_accesses,cart_word_accesses,int_mask_calls;
    uint32_t scene_draw_ok,scene_draw_started,scene_draw_dl_end,scene_draw_commands,scene_draw_crc,scene_draw_color_buffer,scene_draw_texture_rects,scene_draw_texture_bytes,scene_draw_calls;
    uint32_t frame_setup_ok,frame_workspace_index,frame_dl_start,frame_dl_end,frame_dl_commands,frame_segment_commands,frame_state_commands,frame_null_segments,frame_dl_crc;
    uint32_t video_cycle_ok,video_retrace_events,video_handler_completed,video_response_sent,video_response_consumed,video_response_pending,video_vi_swap_ok,video_vi_framebuffer,video_clear_color,video_clear_pixels,video_frame_retraces,video_cycle_clock_hi,video_cycle_clock_lo,video_cycle_initial_clock_hi,video_cycle_initial_clock_lo,video_vi_state;
    uint32_t video_setup_ok,video_request_consumed,video_profile_updates,video_profile_address,video_selected_state,video_profile_clock_hi,video_profile_clock_lo;
    uint32_t video_ok,video_request_sent,video_request_pending,video_wait_started,video_game_waiting,video_worker_started,video_worker_registered,video_presets_ok,video_task_ok,video_task_address,video_thread,video_entry;
    uint32_t audio_queue_ok,audio_queue_count,audio_batch_sent,audio_batch_message,audio_queue_pending,audio_full_rejected,audio_submitted_index,audio_consumed_index;
    uint32_t audio_state_ok,audio_update_steps,audio_slots_processed,audio_flush_queue;
    uint32_t audio_ok,audio_commands,audio_ring,audio_write_index,audio_read_index,audio_mode_value,audio_init_flag;
    uint32_t scene_init_ok,scene_reset_ok,overlay_data_accesses,scene_state_address,scene_video_context;
    uint32_t scene_ok,scene_decoded,scene_source_bytes,scene_bytes,scene_address,scene_segment,scene_crc;
    uint32_t fonts_ok,font_sets,font_decoded,font_bytes,font_source_bytes,font_context,font_catalog,font24,font20;
    uint32_t texture_ok,texture_decoded,texture_id,texture_source_bytes,texture_bytes,texture_address,texture_width,texture_height,texture_crc;
    uint32_t graphics_catalogs_ok,graphics_catalogs,graphics_records,graphics_catalog_bytes,graphics_context;
    uint32_t workspace_ok,workspace_count,workspace_bytes,video_buffers_ok,color_buffers,width,height,pixel_bytes,video_descriptor,graphics_pool_free;
    uint32_t relocation_ok,relocation_records,overlay_mapping_ok,overlay_entered,overlay_pool_ok,overlay_request;
    uint32_t selector_unchanged,fragment_loaded,fragment_id,fragment_bytes,fragment_destination;
    uint32_t asset_banks,asset_records,charset_ok;
    uint32_t game_started,game_reads,game_bytes,game_table_ok,game_boundary;
    uint32_t dma_transfers,dma_bytes,dma_verified,dma_jobs,pi_events,dma_cache_ranges;
    uint32_t child_threads,rom_bytes,cache_ranges,event_checks,vi_mode,vi_control;
} Ps2BootResult;
bool ps2_boot_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_idle_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_threads_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_dma_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_game_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_resources_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_loop_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_fragment_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_overlay_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_buffers_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_catalogs_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_texture_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_fonts_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_scene_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_scene_init_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_audio_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_audio_state_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_audio_queue_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_video_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_video_setup_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_video_cycle_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_frame_setup_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
bool ps2_scene_draw_probe(Ps2Rom *,uint8_t *,size_t,Ps2BootResult *);
void ps2_boot_yield(void);
#endif