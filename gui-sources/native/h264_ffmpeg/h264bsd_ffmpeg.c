/* Test71: H.264 через FFmpeg с интерфейсом h264bsd (см. h264bsd_decoder.h).

   video_mp4.c передаёт в h264bsdDecode поток в формате Annex-B (каждый NAL с
   четырёхбайтным start code — так делает и load_parameters, и
   decode_sample_data) и ждёт кадр в раскладке «Y, затем U, затем V, stride =
   PicWidth*16».  Здесь ровно это и собирается поверх libavcodec, поэтому в
   воспроизведении начинают работать High profile, CABAC, B-кадры, 8x8 DCT и
   restream-разрешения, которые h264bsd не декодирует в принципе. */

#include "h264bsd_decoder.h"

#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixfmt.h>

#include <stdlib.h>
#include <string.h>

enum {
    H264_MAX_WIDTH = 1280,       /* те же границы, что проверяет copy_picture() */
    H264_MAX_HEIGHT = 720
};

struct h264_impl {
    AVCodecContext *context;
    AVFrame *frame;
    AVPacket *packet;
    unsigned char *planes;       /* Y | U | V, stride = mb_width*16 */
    size_t planes_size;
    u32 mb_width, mb_height;     /* как h264bsd: в макроблоках */
    u32 stride, rows;            /* в пикселях, кратно 16 */
    u32 crop_left, crop_top, crop_width, crop_height, cropped;
    u32 range, matrix, idr, picture_id;
    bool picture_ready;
};

static void h264_release(storage_t *pStorage)
{
    struct h264_impl *impl = pStorage ? (struct h264_impl *)pStorage->impl : NULL;
    if (!impl)
        return;
    if (impl->frame)
        av_frame_free(&impl->frame);
    if (impl->packet)
        av_packet_free(&impl->packet);
    if (impl->context)
        avcodec_free_context(&impl->context);
    free(impl->planes);
    free(impl);
    pStorage->impl = NULL;
}

u32 h264bsdInit(storage_t *pStorage, u32 noOutputReordering)
{
    const AVCodec *codec;
    struct h264_impl *impl;

    (void)noOutputReordering;
    if (!pStorage)
        return H264BSD_ERROR;
    if (pStorage->impl)
        h264_release(pStorage);
    codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    impl = calloc(1, sizeof(*impl));
    if (!codec || !impl) {
        free(impl);
        return H264BSD_MEMALLOC_ERROR;
    }
    impl->context = avcodec_alloc_context3(codec);
    impl->frame = av_frame_alloc();
    impl->packet = av_packet_alloc();
    if (!impl->context || !impl->frame || !impl->packet) {
        h264_release(pStorage);
        return H264BSD_MEMALLOC_ERROR;
    }
    /* Xenon один, и поток декодирования у нас свой: потоки FFmpeg только
     * отняли бы память у навигатора. */
    impl->context->thread_count = 1;
    impl->context->err_recognition = 0;
    /* h264bsd вызывали с noOutputReordering = 1: кадр отдаётся сразу после
     * декодирования.  Без LOW_DELAY FFmpeg придерживает первые кадры на
     * переупорядочивание B-рамков, и начало ролика выглядит завиской. */
    if (noOutputReordering)
        impl->context->flags |= AV_CODEC_FLAG_LOW_DELAY;
    if (avcodec_open2(impl->context, codec, NULL) < 0) {
        h264_release(pStorage);
        return H264BSD_ERROR;
    }
    pStorage->impl = impl;
    return H264BSD_RDY;
}

void h264bsdShutdown(storage_t *pStorage)
{
    h264_release(pStorage);
}

/* Кадры FFmpeg лежат в памяти со своим linesize и, возможно, с padding'ом —
 * вызывающий код ждёт плотную раскладку h264bsd, поэтому пакующем вручную. */
static void h264_copy_row(unsigned char *dst, const unsigned char *src,
                          u32 usable, u32 line)
{
    memcpy(dst, src, usable);
    if (line > usable)
        memset(dst + usable, src[usable ? usable - 1 : 0], line - usable);
}

static bool h264_store_frame(struct h264_impl *impl, AVFrame *frame, u32 picture_id)
{
    u32 stride, rows, chroma_width, chroma_height;
    u32 coded_width, coded_height;
    size_t y_size, need;
    unsigned y;

    if (frame->format != AV_PIX_FMT_YUV420P && frame->format != AV_PIX_FMT_YUVJ420P)
        return false;
    /* h264bsd оперирует «размер картинки» КОДИРОВАННЫМ размером, выровненным по
     * макроблокам, а окно показа отдаёт через cropping params.  У FFmpeg то же
     * разделение: coded_width/coded_height против width/height и crop_*. */
    coded_width = impl->context->coded_width > 0 ? (u32)impl->context->coded_width
                 : (u32)frame->width;
    coded_height = impl->context->coded_height > 0 ? (u32)impl->context->coded_height
                  : (u32)frame->height;
    if (coded_width < (u32)frame->width)
        coded_width = (u32)frame->width;
    if (coded_height < (u32)frame->height)
        coded_height = (u32)frame->height;
    stride = (coded_width + 15u) & ~15u;
    rows = (coded_height + 15u) & ~15u;
    if (!stride || !rows || stride > H264_MAX_WIDTH || rows > H264_MAX_HEIGHT)
        return false;
    chroma_width = stride / 2;
    chroma_height = rows / 2;
    if (frame->linesize[0] < (int)coded_width || frame->linesize[1] < (int)((coded_width + 1) / 2) ||
        frame->linesize[2] < (int)((coded_width + 1) / 2))
        return false;
    y_size = (size_t)stride * rows;
    need = y_size + 2u * (size_t)chroma_width * chroma_height;
    if (need > impl->planes_size) {
        unsigned char *grown = realloc(impl->planes, need);
        if (!grown)
            return false;
        impl->planes = grown;
        impl->planes_size = need;
    }
    for (y = 0; y < rows; ++y)
        h264_copy_row(impl->planes + (size_t)y * stride,
                      frame->data[0] + (size_t)y * frame->linesize[0],
                      coded_width < stride ? coded_width : stride, stride);
    for (y = 0; y < chroma_height; ++y) {
        u32 usable = (coded_width + 1) / 2;
        if (usable > chroma_width)
            usable = chroma_width;
        h264_copy_row(impl->planes + y_size + (size_t)y * chroma_width,
                      frame->data[1] + (size_t)y * frame->linesize[1], usable, chroma_width);
        h264_copy_row(impl->planes + y_size + (size_t)chroma_width * chroma_height + (size_t)y * chroma_width,
                      frame->data[2] + (size_t)y * frame->linesize[2], usable, chroma_width);
    }
    impl->stride = stride;
    impl->rows = rows;
    impl->mb_width = stride / 16u;
    impl->mb_height = rows / 16u;
    impl->picture_id = picture_id;
    impl->idr = frame->pict_type == AV_PICTURE_TYPE_I;
    impl->range = frame->color_range == AVCOL_RANGE_JPEG ? 1u : 0u;
    impl->matrix = frame->colorspace > 0 ? (u32)frame->colorspace : 2u;
    /* окно показа: сначала явный crop из SPS, иначе — расхождение
     * coded и display размеров */
    if (frame->crop_left || frame->crop_right || frame->crop_top || frame->crop_bottom) {
        impl->cropped = 1;
        impl->crop_left = (u32)frame->crop_left;
        impl->crop_top = (u32)frame->crop_top;
        impl->crop_width = stride - (u32)frame->crop_left - (u32)frame->crop_right;
        impl->crop_height = rows - (u32)frame->crop_top - (u32)frame->crop_bottom;
    } else if ((u32)frame->width != stride || (u32)frame->height != rows) {
        impl->cropped = 1;
        impl->crop_left = 0;
        impl->crop_top = 0;
        impl->crop_width = (u32)frame->width;
        impl->crop_height = (u32)frame->height;
    } else {
        impl->cropped = 0;
        impl->crop_left = impl->crop_top = 0;
        impl->crop_width = stride;
        impl->crop_height = rows;
    }
    if (impl->crop_width > stride - impl->crop_left)
        impl->crop_width = stride - impl->crop_left;
    if (impl->crop_height > rows - impl->crop_top)
        impl->crop_height = rows - impl->crop_top;
    if (!impl->crop_width || !impl->crop_height)
        return false;
    impl->picture_ready = true;
    return true;
}

u32 h264bsdDecode(storage_t *pStorage, u8 *byteStrm, u32 len, u32 picId, u32 *readBytes)
{
    struct h264_impl *impl;
    int status;
    bool got = false;

    if (!pStorage || !pStorage->impl || !readBytes)
        return H264BSD_ERROR;
    impl = (struct h264_impl *)pStorage->impl;
    *readBytes = 0;
    if (!len) {
        *readBytes = 0;
        return impl->picture_ready ? H264BSD_PIC_RDY : H264BSD_RDY;
    }

    impl->packet->data = byteStrm;
    impl->packet->size = (int)len;
    impl->packet->pts = (int64_t)picId;
    status = avcodec_send_packet(impl->context, impl->packet);
    impl->packet->data = NULL;               /* не владеем чужим буфером */
    impl->packet->size = 0;
    if (status < 0 && status != AVERROR(EAGAIN) && status != AVERROR_EOF)
        return H264BSD_ERROR;

    /* Весь блок съедается за один вызов: h264bsd тоже возвращает consumed == len
     * для законченного access unit, а loop в feed() просто завершится. */
    *readBytes = len;

    for (;;) {
        status = avcodec_receive_frame(impl->context, impl->frame);
        if (status == AVERROR(EAGAIN) || status == AVERROR_EOF)
            break;
        if (status < 0)
            return got ? H264BSD_PIC_RDY : H264BSD_ERROR;
        /* при B-кадрах за один AU приходит несколько кадров: показываем
         * последний, он и есть самый свежий по порядку декодирования */
        if (h264_store_frame(impl, impl->frame, picId))
            got = true;
        av_frame_unref(impl->frame);
    }
    return got ? H264BSD_PIC_RDY : H264BSD_RDY;
}

u8 *h264bsdNextOutputPicture(storage_t *pStorage, u32 *picId, u32 *isIdrPic, u32 *numErrMbs)
{
    struct h264_impl *impl = pStorage ? (struct h264_impl *)pStorage->impl : NULL;
    if (!impl || !impl->picture_ready)
        return NULL;
    if (picId)
        *picId = impl->picture_id;
    if (isIdrPic)
        *isIdrPic = impl->idr;
    if (numErrMbs)
        *numErrMbs = 0;
    impl->picture_ready = false;
    return impl->planes;
}

u32 h264bsdPicWidth(storage_t *pStorage)
{
    struct h264_impl *impl = pStorage ? (struct h264_impl *)pStorage->impl : NULL;
    return impl ? impl->mb_width : 0u;
}

u32 h264bsdPicHeight(storage_t *pStorage)
{
    struct h264_impl *impl = pStorage ? (struct h264_impl *)pStorage->impl : NULL;
    return impl ? impl->mb_height : 0u;
}

u32 h264bsdVideoRange(storage_t *pStorage)
{
    struct h264_impl *impl = pStorage ? (struct h264_impl *)pStorage->impl : NULL;
    return impl ? impl->range : 0u;
}

u32 h264bsdMatrixCoefficients(storage_t *pStorage)
{
    struct h264_impl *impl = pStorage ? (struct h264_impl *)pStorage->impl : NULL;
    return impl ? impl->matrix : 2u;
}

void h264bsdCroppingParams(storage_t *pStorage, u32 *croppingFlag,
                            u32 *left, u32 *width, u32 *top, u32 *height)
{
    struct h264_impl *impl = pStorage ? (struct h264_impl *)pStorage->impl : NULL;
    if (!impl) {
        if (croppingFlag)
            *croppingFlag = 0;
        return;
    }
    if (croppingFlag)
        *croppingFlag = impl->cropped;
    if (left)
        *left = impl->crop_left;
    if (width)
        *width = impl->crop_width;
    if (top)
        *top = impl->crop_top;
    if (height)
        *height = impl->crop_height;
}
