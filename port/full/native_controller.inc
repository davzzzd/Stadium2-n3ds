/* Native timing, transitions and sampling scopes. Original consumers still
 * see compatibility context fields; native readers import their live values. */
#ifdef PS2_NATIVE_BATTLE
static bool native_controller_enabled=true;
static unsigned native_controller_calls,native_controller_fallbacks;
static unsigned native_sampling_calls,native_sampling_fallbacks;
static unsigned native_body_sample_calls,native_body_sample_fallbacks;
static bool native_sampling_call(uint8_t *r,recomp_context *c,unsigned op) {
    Ps2NativeControlResult result;
    if(native_controller_enabled&&ps2_native_sampling(r,op,(uint32_t)c->r4,(uint32_t)c->r5,(uint32_t)c->r6,&result)) {
        if(result.returns_value)c->r2=(gpr)native_clock_signed(result.value);
        native_sampling_calls++;return true;
    }
    native_sampling_fallbacks++;return false;
}
static bool native_control_call(uint8_t *r,recomp_context *c,unsigned op) {
    Ps2NativeControlResult result;
    if(native_controller_enabled&&ps2_native_control(r,op,(uint32_t)c->r4,(uint32_t)c->r5,(uint32_t)c->r6,(uint32_t)c->r7,&result)) {
        if(result.returns_value)c->r2=(gpr)native_clock_signed(result.value);
        native_controller_calls++;return true;
    }
    native_controller_fallbacks++;return false;
}
#define CONTROL_WRAP(name,op) \
void name##_original(uint8_t*,recomp_context*); \
void name(uint8_t *r,recomp_context *c){if(!native_control_call(r,c,op))name##_original(r,c);}
#define SAMPLE_WRAP(name,op) \
void name##_original(uint8_t*,recomp_context*); \
void name(uint8_t *r,recomp_context *c){if(!native_sampling_call(r,c,op))name##_original(r,c);}
#else
#define CONTROL_WRAP(name,op) \
void name##_original(uint8_t*,recomp_context*); \
void name(uint8_t *r,recomp_context *c){name##_original(r,c);}
#define SAMPLE_WRAP(name,op) CONTROL_WRAP(name,op)
#endif
CONTROL_WRAP(func_8003E5DC,PS2_CONTROL_BODY_NEXT)
CONTROL_WRAP(func_8003E9EC,PS2_CONTROL_BODY_STOP)
CONTROL_WRAP(func_8003E9FC,PS2_CONTROL_BODY_SELECT)
CONTROL_WRAP(func_8003EA74,PS2_CONTROL_BODY_RATE)
CONTROL_WRAP(func_8003EA84,PS2_CONTROL_BODY_SEEK)
CONTROL_WRAP(func_8003EAA4,PS2_CONTROL_BODY_CROSSES)
CONTROL_WRAP(func_8003EB04,PS2_CONTROL_BODY_END_CROSSES)
CONTROL_WRAP(func_8003EB34,PS2_CONTROL_BODY_DONE)
CONTROL_WRAP(func_8003EB54,PS2_CONTROL_BODY_PREDICT)
CONTROL_WRAP(func_8003EBA8,PS2_CONTROL_AUX_NEXT)
CONTROL_WRAP(func_8003EDCC,PS2_CONTROL_AUX_STOP)
CONTROL_WRAP(func_8003EDDC,PS2_CONTROL_AUX_SELECT)
CONTROL_WRAP(func_8003EE48,PS2_CONTROL_AUX_SEEK)
CONTROL_WRAP(func_8003EE60,PS2_CONTROL_AUX_PAUSE)
CONTROL_WRAP(func_8003EE70,PS2_CONTROL_AUX_RESUME)
CONTROL_WRAP(func_8003EE80,PS2_CONTROL_AUX_REACHES)
CONTROL_WRAP(func_8003EEA0,PS2_CONTROL_AUX_PENULTIMATE)
CONTROL_WRAP(func_8003EEBC,PS2_CONTROL_AUX_LAST)
SAMPLE_WRAP(func_8003E6A0,PS2_SAMPLE_BODY_RESET)
SAMPLE_WRAP(func_8003E6B0,PS2_SAMPLE_BODY_PUSH)
SAMPLE_WRAP(func_8003E7A8,PS2_SAMPLE_BODY_POP)
SAMPLE_WRAP(func_8003EC08,PS2_SAMPLE_AUX_RESET)
SAMPLE_WRAP(func_8003EC18,PS2_SAMPLE_AUX_PUSH)
SAMPLE_WRAP(func_8003ED00,PS2_SAMPLE_AUX_POP)
SAMPLE_WRAP(func_8003ED20,PS2_SAMPLE_AUX_READ)
#undef SAMPLE_WRAP
#undef CONTROL_WRAP
