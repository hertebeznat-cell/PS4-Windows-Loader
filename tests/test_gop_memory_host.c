/*
 * Run the GOP BLT byte-layout regression against the production graphics
 * translation unit with an ordinary RAM framebuffer and a fixture binding.
 * Do not link the resident image, boot loader, or any device backend.
 */
#include "pwl_resident.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(__x86_64__) || !(defined(__GNUC__) || defined(__clang__))
#error "This host test requires the x86-64 Microsoft ABI attribute."
#endif

#define EFI __attribute__((ms_abi))
typedef uint64_t (EFI *blt_t)(void *,void *,unsigned,size_t,size_t,size_t,size_t,size_t,size_t,size_t);
extern uint64_t EFI pwl_resident_gop_blt(void *,void *,unsigned,
    size_t,size_t,size_t,size_t,size_t,size_t,size_t);

static pwl_resident_data_t fixture;
static uint32_t framebuffer[648*400];
const uint64_t pwl_resident_binding=(uintptr_t)&fixture;

/* Required to link the graphics TU. A BLT must never request firmware memory. */
uint64_t pwl_fw_allocate_pool(pwl_fw_memory_t *memory,unsigned memory_type,
                              size_t bytes,uint64_t *address)
{
    (void)memory;(void)memory_type;(void)bytes;(void)address;
    abort();
}

/* Same byte-layout cases as test_resident_graphics.c, without its RX fixture. */
static void test_blt_byte_layout(blt_t blt,void *gop,uint32_t *frame,unsigned format)
{
    enum { PITCH=648, DELTA=13, X=1, Y=1, W=2, H=2 };
    _Alignas(uint32_t) unsigned char storage[1+DELTA*3],expected[sizeof(storage)];
    unsigned char *pixels=storage+1;
    const unsigned char colors[H][W][4]={
        {{0x12,0x24,0x36,0xfe},{0x48,0x5a,0x6c,0xfe}},
        {{0x71,0x82,0x93,0xfe},{0xa4,0xb5,0xc6,0xfe}}
    };
    memset(storage,0x5a,sizeof(storage));
    for (size_t y=0;y<H;y++) for (size_t x=0;x<W;x++)
        memcpy(pixels+(Y+y)*DELTA+(X+x)*4,colors[y][x],4);
    memcpy(expected,storage,sizeof(storage));
    assert(blt(gop,pixels,2,X,Y,11,12,W,H,DELTA)==0);
    assert(memcmp(storage,expected,sizeof(storage))==0);
    for (size_t y=0;y<H;y++) for (size_t x=0;x<W;x++) {
        const unsigned char *c=colors[y][x];
        uint32_t v=(uint32_t)c[format ? 0 : 2]|((uint32_t)c[1]<<8)|
            ((uint32_t)c[format ? 2 : 0]<<16);
        assert(frame[(12+y)*PITCH+11+x]==v);
    }

    memset(storage,0xa5,sizeof(storage));
    memset(expected,0xa5,sizeof(expected));
    for (size_t y=0;y<H;y++) for (size_t x=0;x<W;x++) {
        unsigned char *p=expected+1+(Y+y)*DELTA+(X+x)*4;
        memcpy(p,colors[y][x],3);p[3]=0;
    }
    assert(blt(gop,pixels,1,11,12,X,Y,W,H,DELTA)==0);
    assert(memcmp(storage,expected,sizeof(storage))==0);

    /* A whole-buffer transfer may omit Delta, a subrectangle may not. */
    assert(blt(gop,pixels,1,11,12,0,1,W,H,0)==PWL_EFI_INVALID_PARAMETER);
    assert(blt(gop,pixels,1,11,12,1,0,W,H,0)==PWL_EFI_INVALID_PARAMETER);
    assert(memcmp(storage,expected,sizeof(storage))==0);
    uint32_t before=frame[10*PITCH+9];
    assert(blt(gop,pixels,2,0,1,9,10,W,H,0)==PWL_EFI_INVALID_PARAMETER);
    assert(blt(gop,pixels,2,1,0,9,10,W,H,0)==PWL_EFI_INVALID_PARAMETER);
    assert(frame[10*PITCH+9]==before);
    assert(blt(gop,pixels,1,11,12,0,0,W,H,0)==0);
    assert(memcmp(pixels,colors[0][0],3)==0 && pixels[3]==0);
    assert(memcmp(pixels+12,colors[1][1],3)==0 && pixels[15]==0);

    /* VideoFill reads one unaligned pixel and ignores Delta. */
    assert(blt(gop,pixels,0,0,0,32,14,1,1,99)==0);
    assert(frame[14*PITCH+32]==frame[12*PITCH+11]);
}

int main(void)
{
    fixture.graphics.enabled=1;
    fixture.graphics.info.width=640;
    fixture.graphics.info.height=400;
    fixture.graphics.info.pitch=648;
    fixture.graphics.mode.framebuffer=(uintptr_t)framebuffer;
    fixture.graphics.mode.framebuffer_bytes=sizeof(framebuffer);
    for (unsigned format=0;format<2;format++) {
        memset(framebuffer,0,sizeof(framebuffer));
        fixture.graphics.info.pixel_format=format;
        test_blt_byte_layout(pwl_resident_gop_blt,fixture.graphics.gop,framebuffer,format);
    }
    puts("GOP memory-only BLT cases passed in both display channel orders");
    return 0;
}
