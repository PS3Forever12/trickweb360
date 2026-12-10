/* Test71: прослойка H.264 поверх FFmpeg с API h264bsd.

   video_mp4.c вызывает только девять функций h264bsd и ждёт ровно той же
   раскладки кадров: Y-плоскость со stride = PicWidth*16 (кратность 16), затем
   U, затем V, каждая четность — y_size/4.  Здесь этот же интерфейс собран на
   libavcodec, поэтому в поток приходят High profile, CABAC, B-кадры и 8x8
   transform — то, что h264bsd не умеет в принципе.  Сам video_mp4.c не
   меняется: переключение делает CMake (XB360_H264_FFMPEG=ON), и заголовок
   подставляется из этого каталога вместо deps/h264bsd/src. */

#ifndef H264SWDEC_DECODER_H
#define H264SWDEC_DECODER_H

typedef unsigned char u8;
typedef unsigned int u32;

/* h264bsd держит всё состояние в struct Storage; здесь — одна ссылка на
   внутренний контекст FFmpeg.  struct browser_video выделяется calloc'ом,
   поэтому «пустой» декодер = обнулённый storage_t. */
typedef struct storage {
    void *impl;
} storage_t;

/* коды возвращаются в том же порядке, что у h264bsd: >= H264BSD_ERROR означает
   ошибку для вызывающего кода */
enum {
    H264BSD_RDY,
    H264BSD_PIC_RDY,
    H264BSD_HDRS_RDY,
    H264BSD_ERROR,
    H264BSD_PARAM_SET_ERROR,
    H264BSD_MEMALLOC_ERROR
};

u32 h264bsdInit(storage_t *pStorage, u32 noOutputReordering);
u32 h264bsdDecode(storage_t *pStorage, u8 *byteStrm, u32 len, u32 picId, u32 *readBytes);
void h264bsdShutdown(storage_t *pStorage);

u8 *h264bsdNextOutputPicture(storage_t *pStorage, u32 *picId, u32 *isIdrPic, u32 *numErrMbs);
/* ширина/высота в макроблоках — как в h264bsd (вызывающий код умножает на 16) */
u32 h264bsdPicWidth(storage_t *pStorage);
u32 h264bsdPicHeight(storage_t *pStorage);
u32 h264bsdVideoRange(storage_t *pStorage);          /* 1 = full range */
u32 h264bsdMatrixCoefficients(storage_t *pStorage);  /* 1 = BT.709, 2 = unspecified */
void h264bsdCroppingParams(storage_t *pStorage, u32 *croppingFlag,
                            u32 *left, u32 *width, u32 *top, u32 *height);

#endif
