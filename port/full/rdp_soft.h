#ifndef RDP_SOFT_H
#define RDP_SOFT_H
#include <stdint.h>
typedef struct { uint32_t tasks, commands, fills, tex_rects, loads, geometry, overruns; } RdpStats;
void rdp_soft_task(uint8_t *ram, uint32_t display_list);
uint32_t rdp_soft_width(uint32_t framebuffer);
const RdpStats *rdp_soft_stats(void);
#endif
