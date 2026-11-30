#include "native_effect_model.h"
#include <math.h>
#include <string.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("rounding-math", "fp-contract=off")
#endif
#define PS2_EFFECT_FLAME_CORE
#include "native_effect_flame_profile.h"
bool native_effect_model_vertex(const NativeEffectModelVertex *in,NativeEffectVertex *out){
    if(!in||!out)return false;
    NativeEffectVertex result={0};int16_t position[3];
    for(unsigned i=0;i<3;i++){
        volatile float value=in->position[i]*10.f;
        if(!isfinite(value)||value<-2147483648.f||value>=2147483648.f||
           !isfinite(in->color[i])||in->color[i]<-2147483648.f||in->color[i]>=2147483648.f)return false;
        position[i]=(int16_t)(int32_t)value;result.rgba[i]=(uint8_t)(int32_t)in->color[i];
    }
    result.x=position[0];result.y=position[1];result.z=position[2];
    result.s=in->uv[0];result.t=in->uv[1];result.rgba[3]=in->alpha;*out=result;return true;
}
bool native_effect_model_geometry(uint32_t vertices,uint32_t geometry,NativeRenderPlan *out){
    if(!out)return false;
    NativeRenderPlan result={0};result.count=4;
    result.command[0]=(NativeRenderCommand){0xdb060038,vertices};
    result.command[1]=(NativeRenderCommand){0xda380000,0x80129038};
    result.command[2]=(NativeRenderCommand){0xde000000,geometry};
    result.command[3]=(NativeRenderCommand){0xd8380002,64};*out=result;return true;
}
static bool flame_finite(const float *v,unsigned n){
    for(unsigned i=0;i<n;i++)if(!isfinite(v[i])||fabsf(v[i])>1000000.f)return false;
    return true;
}
bool native_effect_motion(unsigned kind,const NativeEffectMotionPoint *in,float amount,
    float epsilon,float damping,NativeEffectMotionPoint *out){
    if(!in||!out||kind>3)return false;
    NativeEffectMotionPoint result=*in;
    if(in->category&&in->mapped){
        if(kind==3&&in->category>1){
            if(!isfinite(amount)||!flame_finite(in->position,3))return false;
            volatile float y=in->position[1]+amount;result.position[1]=y;
            if(!flame_finite(result.position,3))return false;
        }else if(kind<2&&(in->gravity==1||in->gravity==2)){
            if(!isfinite(amount))return false;
            volatile float quarter=.25f*amount;
            volatile float increment=in->gravity==1?amount:quarter;
            float *v=result.position;
            if(!flame_finite(v,3))return false;
            if(kind){
                /* The vector variant includes both +0 and *1 operations. */
                volatile float step=increment*1.f,x=v[0]+0.f,y=v[1]+step,z=v[2]+0.f;
                v[0]=x;v[1]=y;v[2]=z;
            }else{volatile float y=v[1]+increment;v[1]=y;}
            if(!flame_finite(v,3))return false;
        }else if(kind==2){
            if(!flame_finite(in->position,3)||!flame_finite(in->velocity,3)||
                !isfinite(epsilon)||!isfinite(damping))return false;
            for(unsigned j=0;j<3;j++){
                float v=fabsf(in->velocity[j])<epsilon?0.f:in->velocity[j];
                volatile float delta=in->counter?v/(float)in->counter:v;
                volatile float position=in->position[j]+delta,drag=damping*v,velocity=v-drag;
                result.position[j]=position;result.velocity[j]=velocity;
            }
            if(!flame_finite(result.position,3)||!flame_finite(result.velocity,3))return false;
        }
    }
    if(kind==2)result.counter=0;
    *out=result;return true;
}
static void flame_transform(const float m[16],const float in[3],float out[3]){
    for(unsigned i=0;i<3;i++){
        volatile float x=m[i]*in[0],y=m[4+i]*in[1],z=m[8+i]*in[2],xy=x+y,xyz=xy+z,value=xyz+m[12+i];out[i]=value;
    }
}
bool native_effect_constraint(const NativeEffectConstraintInput *in,NativeEffectConstraintOutput *out){
    if(!in||!out||in->count>64||in->edges>63||!isfinite(in->strength)||
       !flame_finite(in->distance_epsilon,3)||!isfinite(in->length_epsilon)||
       (in->velocity&&!flame_finite(in->position_epsilon,3)))return false;
    NativeEffectConstraintOutput result;memcpy(result.point,in->point,sizeof(result.point));
    for(unsigned i=0;i<in->edges;i++){
        const NativeEffectFlameEdge *e=&in->edge[i];
        if(e->first<0||(unsigned)e->first>=in->count||e->second<0||(unsigned)e->second>=in->count||!isfinite(e->length))return false;
        NativeEffectConstraintPoint *a=&result.point[e->first],*b=&result.point[e->second];
        if((a->flags||!e->weight[0])&&(b->flags||!e->weight[1]))continue;
        if(!flame_finite(a->position,3)||!flame_finite(b->position,3))return false;
        float d[3];for(unsigned j=0;j<3;j++){
            volatile float value=a->position[j]-b->position[j];d[j]=fabsf(value)<in->distance_epsilon[j]?0.f:value;
        }
        volatile float x=d[0]*d[0],y=d[1]*d[1],z=d[2]*d[2],xy=x+y,total=xy+z;
        float current=sqrtf(total);if(current<in->length_epsilon)continue;
        if(in->velocity){
            if(!flame_finite(b->velocity,3))return false;
            for(unsigned j=0;j<3;j++)if(fabsf(b->position[j])<in->position_epsilon[j])b->position[j]=0.f;
        }
        float delta[3];for(unsigned j=0;j<3;j++){volatile float value=b->position[j]-a->position[j];delta[j]=value;}
        volatile float difference=e->length-current,ratio=difference/current,factor=in->strength*ratio;
        if(current<e->length){volatile float half=factor*.5f;factor=half;}
        for(unsigned j=0;j<3;j++){
            volatile float correction=delta[j]*factor,position=b->position[j]+correction;b->position[j]=position;
            if(in->velocity){volatile float velocity=b->velocity[j]+correction;b->velocity[j]=velocity;}
        }
        if(!flame_finite(b->position,3)||(in->velocity&&!flame_finite(b->velocity,3)))return false;
    }
    *out=result;return true;
}
static float flame_distance(const NativeEffectFlameInput *in,const float a[3],const float b[3]){
    float d[3];for(unsigned i=0;i<3;i++){volatile float value=a[i]-b[i];d[i]=fabsf(value)<in->distance_epsilon[i]?0.f:value;}
    volatile float x=d[0]*d[0],y=d[1]*d[1],z=d[2]*d[2],xy=x+y,total=xy+z;return sqrtf(total);
}
bool native_effect_initial_transform(const float initial[3],const float matrix[16],float out[3]){
    if(!initial||!matrix||!out||!flame_finite(initial,3)||!flame_finite(matrix,16))return false;
    float result[3];
    for(unsigned i=0;i<3;i++){
        volatile float x=matrix[i]*initial[0],y=matrix[4+i]*initial[1],z=matrix[8+i]*initial[2],xy=x+y,xyz=xy+z,value=matrix[12+i]+xyz;
        result[i]=value;
    }
    if(!flame_finite(result,3))return false;
    memcpy(out,result,sizeof(result));return true;
}
bool native_effect_connections(const NativeEffectConnectionsInput *in,NativeEffectConnectionsOutput *out){
    if(!in||!out||in->count>64||in->adjacency_count>1024||!flame_finite(in->distance_epsilon,3))return false;
    NativeEffectConnectionsOutput result={0};
    for(unsigned i=0;i<in->count;i++){
        int a=in->order[i],at=in->start[i];
        if(a<0||(unsigned)a>=in->count||at<0)return false;
        bool ended=false;
        for(unsigned j=(unsigned)at;j<in->adjacency_count;j++){
            int leaf=in->adjacency[j];if(leaf==-1){ended=true;break;}
            if(leaf<0||(unsigned)leaf>=in->count)return false;
            int b=in->mapping[leaf];if(b<0||(unsigned)b>=in->count)return false;
            if(in->group[a]>=in->group[b]||in->weight[a]!=in->weight[b]||in->weight[a]<=0)continue;
            if(result.count==63||!flame_finite(in->position[a],3)||!flame_finite(in->position[b],3))return false;
            float d[3];for(unsigned k=0;k<3;k++){
                volatile float value=in->position[a][k]-in->position[b][k];d[k]=fabsf(value)<in->distance_epsilon[k]?0.f:value;
            }
            volatile float x=d[0]*d[0],y=d[1]*d[1],z=d[2]*d[2],xy=x+y,total=xy+z;
            NativeEffectFlameEdge *e=&result.edge[result.count++];e->first=(int16_t)a;e->second=(int16_t)b;
            e->weight[0]=in->category[a];e->weight[1]=in->category[b];e->length=sqrtf(total);
            if(!isfinite(e->length))return false;
        }
        if(!ended)return false;
    }
    result.edge[result.count].first=result.edge[result.count].second=-1;result.edge[result.count].length=-1.f;
    *out=result;return true;
}
bool native_effect_prepare_point(const NativeEffectSeedPoint *in,const float pre[16],
    const float world[16],NativeEffectFlamePoint *out){
    if(!in||!world||!out)return false;
    NativeEffectFlamePoint result={0};float source[3];
    for(unsigned j=0;j<3;j++){source[j]=(float)in->position[j];result.color[j]=(float)in->color[j];}
    if(pre){if(!native_effect_initial_transform(source,pre,result.initial))return false;}
    else memcpy(result.initial,source,sizeof(source));
    if(!native_effect_initial_transform(result.initial,world,result.position))return false;
    result.uv[0]=in->uv[0];result.uv[1]=in->uv[1];result.alpha=in->alpha;*out=result;return true;
}
bool native_effect_prepare_order(NativeEffectFlamePoint *point,const uint16_t *groups,unsigned count){
    if(!point||!groups||count>64)return false;
    for(unsigned i=0;i<count;i++)if(groups[i]>=16||point[i].start<0)return false;
    int16_t order[64];unsigned n=0;
    for(unsigned group=0;group<16;group++)for(unsigned i=0;i<count;i++)if(groups[i]==group)order[n++]=(int16_t)i;
    for(unsigned i=0;i<count;i++){point[i].order=order[i];point[i].ordered_start=point[order[i]].start;}
    return true;
}
bool native_effect_transform_point(const NativeEffectTransformPoint *in,const float matrix[16],
    bool interpolate,float coefficient,NativeEffectTransformPoint *out){
    if(!in||!matrix||!out)return false;
    NativeEffectTransformPoint result=*in;float target[3];
    if(!native_effect_initial_transform(in->initial,matrix,target))return false;
    if(interpolate){
        if(!isfinite(coefficient)||!flame_finite(in->position,3)||!flame_finite(in->velocity,3))return false;
        for(unsigned j=0;j<3;j++){
            volatile float difference=target[j]-in->position[j],correction=difference*coefficient;
            volatile float position=in->position[j]+correction,half=correction*.5f,velocity=in->velocity[j]+half;
            result.position[j]=position;result.velocity[j]=velocity;
        }
    }else memcpy(result.position,target,sizeof(target));
    if(!flame_finite(result.position,3)||(interpolate&&!flame_finite(result.velocity,3)))return false;
    *out=result;return true;
}
bool native_effect_normals(const NativeEffectNormalsInput *in,NativeEffectNormalsOutput *out){
    if(!in||!out||in->count>64||in->triangles>1024)return false;
    NativeEffectNormalsOutput result={0};
    for(unsigned t=0;t<in->triangles;t++){
        unsigned vertex[3];
        for(unsigned k=0;k<3;k++){
            int leaf=in->triangle[t][k];if(leaf<0||(unsigned)leaf>=in->count)return false;
            int at=in->mapping[leaf];if(at<0||(unsigned)at>=in->count||!flame_finite(in->position[at],3))return false;
            vertex[k]=(unsigned)at;
        }
        float ab[3],bc[3],n[3];
        for(unsigned j=0;j<3;j++){
            volatile float a=in->position[vertex[1]][j]-in->position[vertex[0]][j],b=in->position[vertex[2]][j]-in->position[vertex[1]][j];ab[j]=a;bc[j]=b;
        }
        for(unsigned j=0;j<3;j++){
            unsigned a=(j+1)%3,b=(j+2)%3;volatile float x=ab[a]*bc[b],y=ab[b]*bc[a],v=x-y;n[j]=v;
        }
        volatile float x=n[0]*n[0],y=n[1]*n[1],z=n[2]*n[2],xy=x+y,total=xy+z;
        float length=sqrtf(total);
        if(length>0.f){volatile float scale=120.f/length;for(unsigned j=0;j<3;j++){volatile float v=n[j]*scale;n[j]=v;}}
        if(!flame_finite(n,3))return false;
        for(unsigned k=0;k<3;k++){
            unsigned i=vertex[k];for(unsigned j=0;j<3;j++){volatile float v=result.sum[i][j]+n[j];result.sum[i][j]=v;}++result.count[i];
        }
    }
    for(unsigned i=0;i<in->count;i++)if(result.count[i]){
        volatile float inverse=1.f/(float)result.count[i];
        for(unsigned j=0;j<3;j++){volatile float v=result.sum[i][j]*inverse;result.normal[i][j]=v;}
        if(!flame_finite(result.normal[i],3))return false;
    }
    *out=result;return true;
}
bool native_effect_transform_velocity(const NativeEffectTransformPoint *in,const float matrix[16],
    float coefficient,NativeEffectTransformPoint *out){
    if(!in||!matrix||!out||!isfinite(coefficient)||!flame_finite(in->position,3)||!flame_finite(in->velocity,3))return false;
    NativeEffectTransformPoint result=*in;float target[3];
    if(!native_effect_initial_transform(in->initial,matrix,target))return false;
    for(unsigned j=0;j<3;j++){
        volatile float difference=target[j]-in->position[j],correction=difference*coefficient,scaled=correction*1.f,velocity=in->velocity[j]+scaled;
        result.velocity[j]=velocity;
    }
    if(!flame_finite(result.velocity,3))return false;
    *out=result;return true;
}
bool native_effect_frame(const NativeEffectFrameInput *in,NativeEffectFrameOutput *out){
    if(!in||!out||in->count>64||in->edges>63||in->normals.count!=in->count||
       !in->type||in->type>14||(in->type>=7&&in->type<=9))return false;
    NativeEffectFrameOutput result={0};memcpy(result.point,in->point,sizeof(result.point));
    for(unsigned i=0;i<17;i++)result.control_source[i]=-1;
    for(unsigned i=0;i<in->count;i++){
        int mapped=in->normals.mapping[i],category=in->category[i];
        if(mapped<0||(unsigned)mapped>=in->count)return false;
        if(mapped!=(int)i||category>=(in->type==14?6:5))continue;
        if(category<0)return false;
        NativeEffectFlamePoint *p=&result.point[i];NativeEffectTransformPoint value,transformed;
        memcpy(value.initial,p->initial,12);memcpy(value.position,p->position,12);memcpy(value.velocity,p->velocity,12);
        bool valid=category==5?native_effect_transform_velocity(&value,in->matrix[i],in->coefficient[i],&transformed):
            native_effect_transform_point(&value,in->matrix[i],category==1,in->coefficient[i],&transformed);
        if(!valid)return false;
        memcpy(p->position,transformed.position,12);memcpy(p->velocity,transformed.velocity,12);
        if(category==2||category==3){
            int at=in->control[i];if(at<0||at>16)return false;
            result.control_source[at]=(int16_t)i;memcpy(result.control_position[at],p->position,12);
        }
    }
    if(in->type==2||in->type==3||in->type==4||in->type==12){
        for(unsigned i=0;i<in->count;i++){
            NativeEffectFlamePoint *p=&result.point[i];NativeEffectMotionPoint v={0},next;
            memcpy(v.position,p->position,12);v.category=in->category[i];v.mapped=in->normals.mapping[i]==(int)i;
            if(!native_effect_motion(3,&v,-10.f,0.f,0.f,&next))return false;
            memcpy(p->position,next.position,12);
        }
    }
    if(in->type!=10&&in->type!=11){
        NativeEffectNormalsInput normals=in->normals;
        for(unsigned i=0;i<in->count;i++)memcpy(normals.position[i],result.point[i].position,12);
        if(!native_effect_normals(&normals,&result.normals))return false;
        for(unsigned i=0;i<in->count;i++)if(result.normals.count[i])memcpy(result.point[i].color,result.normals.normal[i],12);
    }
    if(in->type!=13)for(unsigned pass=0;pass<(in->type==10||in->type==11?2u:1u);pass++){
        unsigned kind=(in->type==10||in->type==11)&&!pass?in->type-10:2;
        for(unsigned i=0;i<in->count;i++){
            NativeEffectFlamePoint *p=&result.point[i];NativeEffectMotionPoint v={0},next;
            memcpy(v.position,p->position,12);memcpy(v.velocity,p->velocity,12);v.counter=p->counter;
            v.category=in->category[i];v.gravity=in->gravity[i];v.mapped=in->normals.mapping[i]==(int)i;
            if(!native_effect_motion(kind,&v,160.f,in->velocity_epsilon,in->damping,&next))return false;
            memcpy(p->position,next.position,12);memcpy(p->velocity,next.velocity,12);p->counter=next.counter;
        }
    }
    if(in->type==3||in->type==10||in->type==11||in->type==12||in->type==14){
        NativeEffectConstraintInput constraint={0};constraint.count=in->count;constraint.edges=in->edges;
        constraint.velocity=in->type==10||in->type==11;constraint.strength=constraint.velocity?1.f:.7f;
        constraint.length_epsilon=in->length_epsilon;memcpy(constraint.distance_epsilon,in->distance_epsilon,12);
        memcpy(constraint.position_epsilon,in->position_epsilon,12);memcpy(constraint.edge,in->edge,sizeof(constraint.edge));
        for(unsigned i=0;i<in->count;i++){
            memcpy(constraint.point[i].position,result.point[i].position,12);memcpy(constraint.point[i].velocity,result.point[i].velocity,12);
            constraint.point[i].flags=result.point[i].flags;
        }
        NativeEffectConstraintOutput constrained;if(!native_effect_constraint(&constraint,&constrained))return false;
        for(unsigned i=0;i<in->count;i++){
            memcpy(result.point[i].position,constrained.point[i].position,12);memcpy(result.point[i].velocity,constrained.point[i].velocity,12);
        }
    }
    /* Original order is observable for chains/cycles: read the updated point. */
    for(unsigned i=0;i<in->count;i++)if(in->normals.mapping[i]!=(int)i){
        const NativeEffectFlamePoint *source=&result.point[in->normals.mapping[i]];
        memcpy(result.point[i].position,source->position,12);memcpy(result.point[i].color,source->color,12);result.point[i].alpha=source->alpha;
    }
    *out=result;return true;
}
bool native_effect_flame(const NativeEffectFlameInput *in,NativeEffectFlameOutput *out){
    if(!in||!out||!flame_finite(in->world,16)||!flame_finite(in->distance_epsilon,3)||
       !flame_finite(in->position_epsilon,3)||!flame_finite(&in->length_epsilon,1)||
       !flame_finite(&in->velocity_epsilon,1)||!flame_finite(&in->damping,1))return false;
    NativeEffectFlameOutput result;memcpy(result.point,in->point,sizeof(result.point));memcpy(result.edge,in->edge,sizeof(result.edge));
    if(in->initialize){
        float identity[16]={0};for(unsigned i=0;i<4;i++)identity[5*i]=1;
        for(unsigned i=0;i<10;i++){
            NativeEffectFlamePoint *p=&result.point[i];float value[3];
            for(unsigned j=0;j<3;j++){value[j]=(float)flame_initial[i][j];p->color[j]=(float)flame_initial[i][5+j];p->velocity[j]=0;}
            /* Keep both transformations, including the identity's zero
             * products: downward rounding can preserve their signed zeros. */
            flame_transform(identity,value,p->initial);flame_transform(in->world,p->initial,p->position);
            p->uv[0]=flame_initial[i][3];p->uv[1]=flame_initial[i][4];p->alpha=(uint8_t)flame_initial[i][8];
            p->flags=p->counter=0;p->order=flame_order[i];p->start=flame_starts[i];p->ordered_start=flame_starts[flame_order[i]];
        }
        for(unsigned i=0;i<8;i++){
            NativeEffectFlameEdge *e=&result.edge[i];e->first=flame_edges[i][0];e->second=flame_edges[i][1];
            e->weight[0]=flame_edges[i][2];e->weight[1]=flame_edges[i][3];
            e->length=flame_distance(in,result.point[e->first].position,result.point[e->second].position);
        }
        result.edge[8].first=result.edge[8].second=-1;result.edge[8].length=-1;
    }else{
        for(unsigned i=0;i<10;i++){
            NativeEffectFlamePoint *p=&result.point[i];
            if(!flame_finite(p->initial,3)||!flame_finite(p->position,3)||!flame_finite(p->velocity,3))return false;
            if(i>=8)flame_transform(in->world,p->initial,p->position);
            else{
                volatile float gravity=i<4?.25f*160.f:160.f*1.f;
                volatile float x=p->position[0]+0.f,y=p->position[1]+gravity,z=p->position[2]+0.f;
                p->position[0]=x;p->position[1]=y;p->position[2]=z;
                for(unsigned j=0;j<3;j++)if(fabsf(p->velocity[j])<in->velocity_epsilon)p->velocity[j]=0;
                for(unsigned j=0;j<3;j++){
                    volatile float velocity=p->velocity[j],contribution=velocity;
                    if(p->counter){volatile float divisor=(float)p->counter;contribution=velocity/divisor;}
                    volatile float position=p->position[j]+contribution,damped=in->damping*velocity,next=velocity-damped;
                    p->position[j]=position;p->velocity[j]=next;
                }
            }
            p->counter=0;
        }
        bool ended=false;
        for(unsigned i=0;i<9;i++){
            const NativeEffectFlameEdge *e=&result.edge[i];
            if(e->first==-1){ended=true;break;}
            if(e->first<0||e->first>=10||e->second<0||e->second>=10||!flame_finite(&e->length,1))return false;
            NativeEffectFlamePoint *a=&result.point[e->first],*b=&result.point[e->second];
            if((a->flags||!e->weight[0])&&(b->flags||!e->weight[1]))continue;
            float current=flame_distance(in,a->position,b->position);
            if(current<in->length_epsilon)continue;
            for(unsigned j=0;j<3;j++)if(fabsf(b->position[j])<in->position_epsilon[j])b->position[j]=0;
            float delta[3];for(unsigned j=0;j<3;j++){volatile float value=b->position[j]-a->position[j];delta[j]=value;}
            volatile float difference=e->length-current,ratio=difference/current,factor=1.f*ratio;
            if(current<e->length){volatile float half=factor*.5f;factor=half;}
            for(unsigned j=0;j<3;j++){
                volatile float correction=delta[j]*factor,position=b->position[j]+correction,velocity=b->velocity[j]+correction;
                b->position[j]=position;b->velocity[j]=velocity;
            }
        }
        if(!ended)return false;
    }
    for(unsigned i=0;i<10;i++)if(!flame_finite(result.point[i].position,3)||!flame_finite(result.point[i].velocity,3))return false;
    *out=result;return true;
}
bool native_effect_model_fixed(float scale,uint32_t out[16]){
    if(!out||!isfinite(scale)||scale<-32768.f||scale>=32768.f)return false;
    int32_t values[16]={0};volatile float value=scale*65536.f;
    values[0]=values[5]=values[10]=(int32_t)value;values[15]=65536;
    for(unsigned i=0;i<8;i++){
        uint32_t a=(uint32_t)values[2*i],b=(uint32_t)values[2*i+1];
        out[i]=(a&0xffff0000u)|(b>>16);out[i+8]=(a<<16)|(b&65535u);
    }
    return true;
}
