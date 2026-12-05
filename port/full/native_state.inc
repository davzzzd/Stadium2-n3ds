/* State lives through an entire native traversal, not one bone. Slots are
 * keyed by RAM + CPU owner so nested calls and cooperative thread switches
 * do not inherit another producer's state. No large per-node stack frames. */
static bool native_state_enabled=true;
struct NativeStateOwner {
    NativeTransformState value;
    uint8_t *ram;recomp_context *cpu;unsigned refs,foreign;
};
static NativeStateOwner native_state_owners[32];
static uint64_t native_state_entries,native_state_imports,native_state_boundaries,native_state_changes;
static uint64_t native_state_pushes,native_state_parents,native_state_captures,native_state_pool_misses;
void ps2_native_transform_state_reset(void) {
    for(auto &s:native_state_owners){s.refs=s.foreign=0;s.ram=nullptr;s.cpu=nullptr;}
}
static NativeStateOwner *native_state_owner(uint8_t *r,recomp_context *c) {
    for(auto &s:native_state_owners)if(s.refs&&s.ram==r&&s.cpu==c)return &s;
    return nullptr;
}
/* Verification helper (tests): whether the live state differs from RDRAM. */
static bool native_state_differs(NativeStateOwner *s) {
    const auto &v=s->value;uint8_t *r=s->ram;
    uint32_t depth=native_word(r,0x80127708),sd=native_word(r,0x80127890);
    unsigned levels=(depth<31?depth:31)+1,scales=(sd<31?sd:31)+1;
    if(v.depth!=depth||v.scale_depth!=sd||std::memcmp(v.world,r+0x124f68,64*levels)||std::memcmp(v.unscaled,r+0x125768,64*levels)||
       std::memcmp(v.scale,r+0x126010,12*scales))return true;
    for(unsigned i=0;i<levels;i++)if(v.separate[i]!=r[(0x125fe8+i)^3]||v.fixed[i]!=native_word(r,0x80125f68+4*i))return true;
    for(unsigned i=0;i<128;i++)if(v.bones[i]!=native_word(r,0x80126468+4*i))return true;
    uint32_t camera=native_word(r,0x800961E8);bool valid=(camera&0xff800003u)==0x80000000u&&(camera&0x7fffffu)<=0x800000u-0xa4u;
    if(v.model!=native_word(r,0x80096200)||v.model_scale!=native_word(r,0x8009627c)||v.actor!=native_word(r,0x800961fc)||
       v.camera!=camera||v.camera_valid!=valid)return true;
    return valid&&(std::memcmp(v.camera_view.matrix,r+((camera+0x64)&0x7fffff),64)||std::memcmp(v.camera_view.rotation_origin,r+0x948d0,12));
}
/* Refresh the native copy after original code may have changed the mirrored
 * RDRAM stacks. Only live levels are copied: native code reads levels up to
 * depth (scale_depth) and always writes a level before pushing onto it. */
static bool native_state_import(NativeStateOwner *s) {
    NATIVE_PROFILE_SCOPE("state_import");
    auto &v=s->value;uint8_t *r=s->ram;
    uint32_t depth=native_word(r,0x80127708),sd=native_word(r,0x80127890);
    unsigned levels=(depth<31?depth:31)+1,scales=(sd<31?sd:31)+1;
    std::memcpy(v.world,r+0x124f68,64*levels);std::memcpy(v.unscaled,r+0x125768,64*levels);
    std::memcpy(v.scale,r+0x126010,12*scales);
    for(unsigned i=0;i<levels;i++){v.separate[i]=r[(0x125fe8+i)^3];v.fixed[i]=native_word(r,0x80125f68+4*i);}
    for(unsigned i=0;i<128;i++)v.bones[i]=native_word(r,0x80126468+4*i);
    uint32_t model=native_word(r,0x80096200),scale=native_word(r,0x8009627c);
    v.depth=depth;v.scale_depth=sd;v.model=model;v.model_scale=scale;++native_state_imports;
    uint32_t actor=native_word(r,0x800961fc),camera=native_word(r,0x800961E8);
    bool valid=(camera&0xff800003u)==0x80000000u&&(camera&0x7fffffu)<=0x800000u-0xa4u;
    v.actor=actor;v.camera=camera;v.camera_valid=valid;
    if(valid){
        std::memcpy(v.camera_view.matrix,r+((camera+0x64)&0x7fffff),64);
        std::memcpy(v.camera_view.rotation_origin,r+0x948d0,12);
    }
    return true;
}
class NativeStateScope {
    NativeStateOwner *owner=nullptr;unsigned suspended=0;
public:
    NativeStateScope(uint8_t *r,recomp_context *c) {
        if(!native_state_enabled||native_actor)return;
        owner=native_state_owner(r,c);
        if(owner){
            // An original handler may reenter native code before returning.
            if(owner->foreign){native_state_import(owner);suspended=owner->foreign;owner->foreign=0;}
            ++owner->refs;return;
        }
        for(auto &s:native_state_owners)if(!s.refs){
            owner=&s;s.ram=r;s.cpu=c;s.refs=1;s.foreign=0;native_state_import(&s);++native_state_entries;return;
        }
        ++native_state_pool_misses; // admission can retain the previous adapter
    }
    ~NativeStateScope(){if(owner){owner->foreign=suspended;if(!--owner->refs){owner->ram=nullptr;owner->cpu=nullptr;}}}
    NativeStateScope(const NativeStateScope&)=delete;
    NativeStateScope& operator=(const NativeStateScope&)=delete;
};
class NativeStateForeign {
    NativeStateOwner *owner=nullptr;
public:
    NativeStateForeign(uint8_t *r,recomp_context *c,bool enabled=true) {
        if(enabled){owner=native_state_owner(r,c);if(owner){++owner->foreign;++native_state_boundaries;}}
    }
    ~NativeStateForeign(){if(owner){--owner->foreign;if(native_state_import(owner))++native_state_changes;}}
};
static NativeTransformState *native_state_current(uint8_t *r,recomp_context *c) {
    auto *s=native_state_owner(r,c);return s&&!s->foreign&&!native_actor?&s->value:nullptr;
}
static bool native_state_known(recomp_func_t *fn) {
    return fn==func_810033DC||fn==func_8003D9F0||fn==func_810020E0||fn==func_8003F44C||fn==func_80071FD0||fn==func_80072060||fn==func_81003F44||fn==func_81003DAC||fn==func_81003680||fn==func_81005F80||fn==func_810039CC||fn==func_81003A74||fn==func_81003B78||fn==func_81003C30||fn==func_81003CC0||fn==func_81005DB4||fn==func_81005F38||fn==func_8003A340||fn==func_8003A6CC||fn==func_8003C270||fn==func_8003B434||fn==func_8003B4AC||fn==func_8003BDF0||fn==func_8003BE9C||fn==func_8003C1D8||fn==func_8003C244||fn==func_8003AB84||fn==func_8003AF3C||
        fn==func_8003A1C8||fn==func_8003A270||fn==func_8003B250||fn==func_8003B500||
        fn==func_8003B590||fn==func_8003B5D8||fn==func_8003B8F0||fn==func_800391B8||
        fn==func_8003BBB4||fn==func_8003BB48||fn==func_8003BF80||fn==func_8003B38C||
        fn==func_8003C00C||fn==func_8003C290||fn==func_8003C8B8||fn==func_8003A6F4||fn==func_80038F70||fn==func_800392C0||fn==func_8003A860||fn==func_8003A8CC||fn==func_8003A958||fn==func_8003ACA4||fn==func_8003AF44||fn==func_8003B118||fn==func_8003AB8C||fn==func_8003D788||fn==func_8003DA38||fn==func_8003DC2C||fn==func_8003CC84||fn==func_8003A04C||fn==func_80006FB0||fn==func_8003936C||fn==func_80007364||fn==func_8000758C||fn==func_8003AA68||fn==func_8003AAFC||fn==func_80039600||fn==func_800397F8||fn==func_80039C20||fn==func_8003A3CC||fn==func_80006D0C||fn==func_80036E0C_original;
}
static void native_state_original(uint8_t *r,recomp_context *c,recomp_func_t *fn) {
    NativeStateForeign boundary(r,c);
    NATIVE_PROFILE_SCOPE("original_call");fn(r,c);
}
static void native_state_pop(uint8_t *r,recomp_context *c,bool separate) {
    if(auto *s=native_state_current(r,c)){
        native_transform_pop(s,separate);native_write(r,0x80127708,s->depth);
        if(separate)native_write(r,0x80127890,s->scale_depth);
    }else{
        native_write(r,0x80127708,native_word(r,0x80127708)-1);
        if(separate)native_write(r,0x80127890,native_word(r,0x80127890)-1);
    }
}
static bool native_state_camera(uint8_t *r,recomp_context *c,NativeJointCamera *out){
    if(auto *s=native_state_current(r,c)){if(!s->camera_valid)return false;*out=s->camera_view;return true;}
    uint32_t cam=native_word(r,0x800961E8);
    if((cam&0xff800003u)!=0x80000000u||(cam&0x7fffff)>0x800000u-0xa4u)return false;
    std::memcpy(out->matrix,r+((cam+0x64)&0x7fffff),64);std::memcpy(out->rotation_origin,r+0x948d0,12);return true;
}
static bool native_state_capture(uint8_t *r,recomp_context *c,uint32_t node,Ps2NativeActorCapture *capture) {
    auto *s=native_state_current(r,c);
    if(s&&s->depth>0&&s->depth<32){
        bool ok=ps2_native_actor_capture_matrix(s->world[s->depth],node,capture);
        native_state_captures+=ok;return ok;
    }
    return ps2_native_actor_capture_joint(r,node,capture);
}
