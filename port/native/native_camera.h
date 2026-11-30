#ifndef PS2_NATIVE_CAMERA_H
#define PS2_NATIVE_CAMERA_H
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    int16_t viewport[4]; /* x, y, width, height */
    float ortho[7]; /* left, right, bottom, top, near, far, scale */
    float perspective[5]; /* fov degrees, aspect, near, far, scale */
    float eye[3],target[3],up[3];
} NativeCameraInput;
typedef struct {
    float ortho[16],perspective[16],view[16];
    uint32_t ortho_fixed[16],perspective_fixed[16],view_fixed[16];
    uint16_t normalization,viewport[8];
    uint32_t scissor[2];
    int8_t reflection[2][3];
} NativeCameraOutput;
/* Prepared atomically, with original arithmetic ordering and quantization.
 * The caller owns allocations/publication and preserves unused padding. */
bool native_camera_prepare(const NativeCameraInput *,NativeCameraOutput *);
#endif
