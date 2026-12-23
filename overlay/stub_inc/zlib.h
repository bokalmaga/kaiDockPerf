#pragma once
#include <stddef.h>
#include <stdint.h>
typedef unsigned char Bytef;
typedef unsigned int uInt;
typedef unsigned long uLong;
typedef void* voidpf;
typedef struct z_stream_s {
    const Bytef* next_in;
    uInt avail_in;
    uLong total_in;
    Bytef* next_out;
    uInt avail_out;
    uLong total_out;
    char* msg;
    void* state;
    void* zalloc;
    void* zfree;
    voidpf opaque;
    int data_type;
    uLong adler;
    uLong reserved;
} z_stream;
#define Z_OK 0
#define Z_STREAM_END 1
#define Z_NO_FLUSH 0
#define Z_FINISH 4
#define Z_DEFAULT_COMPRESSION (-1)
#define Z_DEFLATED 8
#define Z_DEFAULT_STRATEGY 0
#define MAX_WBITS 15
#define MAX_MEM_LEVEL 9
#ifdef __cplusplus
extern "C" {
#endif
static inline int inflateInit2_(z_stream* s, int w, const char* v, int sz) { (void)s;(void)w;(void)v;(void)sz; return -1; }
static inline int inflate(z_stream* s, int f) { (void)s;(void)f; return -1; }
static inline int inflateEnd(z_stream* s) { (void)s; return 0; }
static inline uLong crc32(uLong crc, const Bytef* buf, uInt len) { (void)buf;(void)len; return crc; }
#ifdef __cplusplus
}
#endif
#define inflateInit2(strm, windowBits) inflateInit2_((strm), (windowBits), "1.3.1", (int)sizeof(z_stream))
