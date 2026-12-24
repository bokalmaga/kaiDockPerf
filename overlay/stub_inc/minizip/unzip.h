#pragma once
#include <zlib.h>
#include <stdint.h>
typedef uint64_t ZPOS64_T;
typedef void* unzFile;
typedef struct unz_file_info64_s {
    uLong version;
    uLong version_needed;
    uLong flag;
    uLong compression_method;
    uLong dosDate;
    uLong crc;
    uint64_t compressed_size;
    uint64_t uncompressed_size;
    uLong size_filename;
    uLong size_file_extra;
    uLong size_file_comment;
    uLong disk_num_start;
    uLong internal_fa;
    uLong external_fa;
} unz_file_info64;
#define UNZ_OK 0
#define UNZ_END_OF_LIST_OF_FILE (-100)
#ifdef __cplusplus
extern "C" {
#endif
static inline unzFile unzOpen64(const void* path) { (void)path; return nullptr; }
static inline int unzClose(unzFile f) { (void)f; return 0; }
static inline int unzGoToFirstFile(unzFile f) { (void)f; return -1; }
static inline int unzGoToNextFile(unzFile f) { (void)f; return -1; }
static inline int unzGetCurrentFileInfo64(unzFile f, unz_file_info64* p, char* sz, uLong szL, void* ex, uLong exL, char* cm, uLong cmL) {
    (void)f;(void)p;(void)sz;(void)szL;(void)ex;(void)exL;(void)cm;(void)cmL; return -1;
}
static inline int unzOpenCurrentFile(unzFile f) { (void)f; return -1; }
static inline int unzCloseCurrentFile(unzFile f) { (void)f; return 0; }
static inline int unzReadCurrentFile(unzFile f, void* buf, unsigned len) { (void)f;(void)buf;(void)len; return -1; }
#ifdef __cplusplus
}
#endif
