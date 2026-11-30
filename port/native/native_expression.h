/* Native expression data. Clocks and program selection belong to the caller;
 * no guessed clip associations or automatic blinking policy. */
#ifndef NATIVE_EXPRESSION_H
#define NATIVE_EXPRESSION_H
#include "native_mesh.h"
enum { NATIVE_EXPRESSION_MAGIC=0x31505845u,NATIVE_EXPRESSION_NONE=UINT32_MAX };
typedef struct {uint32_t magic,version,bytes,batches,programs,tracks,samples,mappings;
    uint32_t batch_offset,program_offset,track_offset,sample_offset,mapping_offset,textures,reserved[2];} NativeExpressionHeader;
typedef struct {int32_t channel;uint32_t first,count;} NativeExpressionBatch;
typedef struct {uint32_t first,channels,frames,start,loop,flags;} NativeExpressionProgram;
typedef struct {uint32_t first,count;} NativeExpressionTrack;
typedef struct {uint32_t source,texture;} NativeExpressionMapping;
typedef struct {uint32_t program,frame;} NativeExpressionState;
typedef struct {const NativeExpressionHeader *header;const NativeExpressionBatch *batches;
    const NativeExpressionProgram *programs;const NativeExpressionTrack *tracks;const uint32_t *samples;
    const NativeExpressionMapping *mappings;} NativeExpressions;
/* Immutable borrowed views; failures leave destinations untouched. */
bool native_expression_view(const void *data,size_t bytes,const NativeMesh *mesh,NativeExpressions *out);
bool native_expression_texture(const NativeExpressions *expression,const NativeMesh *mesh,unsigned batch,
                               const NativeExpressionState *state,unsigned *out);
#endif
