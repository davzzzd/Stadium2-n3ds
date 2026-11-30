#ifndef PS2_NATIVE_CONTROL_H
#define PS2_NATIVE_CONTROL_H
#include "../native/native_controller.h"
#include "../native/native_joint.h"
enum {PS2_CONTROL_BODY_NEXT,PS2_CONTROL_BODY_STOP,PS2_CONTROL_BODY_SELECT,PS2_CONTROL_BODY_RATE,
 PS2_CONTROL_BODY_SEEK,PS2_CONTROL_BODY_CROSSES,PS2_CONTROL_BODY_END_CROSSES,PS2_CONTROL_BODY_DONE,
 PS2_CONTROL_BODY_PREDICT,PS2_CONTROL_AUX_NEXT,PS2_CONTROL_AUX_STOP,PS2_CONTROL_AUX_SELECT,
 PS2_CONTROL_AUX_SEEK,PS2_CONTROL_AUX_PAUSE,PS2_CONTROL_AUX_RESUME,PS2_CONTROL_AUX_REACHES,
 PS2_CONTROL_AUX_PENULTIMATE,PS2_CONTROL_AUX_LAST,PS2_CONTROL_COUNT};
typedef struct {uint32_t value;bool returns_value;} Ps2NativeControlResult;
enum {PS2_SAMPLE_BODY_RESET,PS2_SAMPLE_BODY_PUSH,PS2_SAMPLE_BODY_POP,
 PS2_SAMPLE_AUX_RESET,PS2_SAMPLE_AUX_PUSH,PS2_SAMPLE_AUX_POP,PS2_SAMPLE_AUX_READ,PS2_SAMPLE_COUNT};
/* Bounded compatibility boundary. Rejects without changing RAM or output;
 * segmented and overlay address resolution retain the original entry point. */
bool ps2_native_control(uint8_t *ram,unsigned operation,uint32_t actor,uint32_t a1,uint32_t a2,uint32_t a3,Ps2NativeControlResult *out);
/* Prepare native sampling descriptors and mirror the fields still consumed by
 * original handlers. Each failure leaves RAM and result untouched. Reads use
 * the live compatibility context, so callbacks and nesting remain visible. */
bool ps2_native_sampling(uint8_t *ram,unsigned operation,uint32_t a0,uint32_t a1,uint32_t a2,Ps2NativeControlResult *out);
/* General live body sampler, independent of model identity or asset loading.
 * decode returns a typed value; read also implements original no-op cases. */
bool ps2_native_body_decode(const uint8_t *ram,int channel,NativeJointTrs *out);
/* Overlay the live sample on a node's default TRS. Original inactive/absent
 * channel cases preserve those defaults; unsupported active data rejects. */
bool ps2_native_body_merge(const uint8_t *ram,int channel,NativeJointTrs *inout);
bool ps2_native_body_read(uint8_t *ram,uint32_t translation,uint32_t rotation,uint32_t scale,int channel);
/* Resolve an expression texture into a host-local reference. Inactive and
 * absent channels preserve *texture; failure preserves it as well. */
bool ps2_native_aux_texture(const uint8_t *ram,uint32_t table,int channel,uint32_t *texture);
#endif
