// SPDX-License-Identifier: GPL-2.0-only
#include "internal.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include <time.h>

static struct {
    unsigned width, height;
    unsigned mode;                 /* 0 — без GPU-пасса (ближайший/билинейный blit CPU) */
    struct gfx_texture texture;
    struct gfx_pass pass;
    uint64_t next_sample, next_present_sample;
} device;

static uint64_t now_us(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        return 0;
    return (uint64_t)time.tv_sec * 1000000 + time.tv_nsec / 1000;
}

bool gfx_init(unsigned width, unsigned height, uint32_t flags)
{
    if (!width || !height) {
        if (device.mode && !NT_SUCCESS(xsdk_gpu_wait(xsdk_gpu_fence(), 1000)))
            return false;
        gfx_texture_release(&device.texture);
        gfx_pass_release(&device.pass);
        device.width = device.height = 0;
        device.mode = 0;
        return true;
    }
    device.width = width;
    device.height = height;
    /* Выбор апскейлера: CAS / NIS-подобный / EASU-подобный. Всё — один и тот же
     * пасс, разница только в пиксельном шейдере. */
    const XsdkBuiltShader *shader = NULL;
    const char *name = "bilinear";
    device.mode = 0;
    if (flags & GFX_SHARPEN_CAS) { shader = &cas_ps_hlsl;  name = "cas";  device.mode = 1; }
    else if (flags & GFX_UPSCALE_NIS) { shader = &nis_ps_hlsl;  name = "nis";  device.mode = 2; }
    else if (flags & GFX_UPSCALE_EASU) { shader = &easu_ps_hlsl; name = "easu"; device.mode = 3; }
    if (device.mode && !gfx_pass_init(&device.pass, shader))
        device.mode = 0;
    xsdk_log_write("gfx: init width=%u height=%u mode=%s", width, height, device.mode ? name : "bilinear");
    return !(flags & (GFX_SHARPEN_CAS | GFX_UPSCALE_NIS | GFX_UPSCALE_EASU)) || device.mode;
}

bool gfx_page_dirty(const struct browser_image *image, struct media_rect rect)
{
    if (!device.mode || !rect.width || !rect.height || image->duration_ms ||
        !gfx_texture_update(&device.texture, image))
        return false;

    xsdk_gpu_set_target_samples(device.width, device.height, 1);

    /* With two scanout buffers, present_begin waits for the previous flip
     * before input is sampled. The previous frame no longer reads this VB or texture. */
    const uint64_t observed = now_us();
    bool sample = observed >= device.next_sample;
    if (sample) {
        device.next_sample = observed + 1000000;
        sample = NT_SUCCESS(xsdk_gpu_wait(xsdk_gpu_fence(), 1000));
    }
    const uint64_t start = sample ? now_us() : 0;
    gfx_pass_draw(&device.pass, &device.texture.gpu, rect, device.width, device.height);
    if (sample) {
        xsdk_gpu_set_wait_spin(3000);
        const NTSTATUS status = xsdk_gpu_wait(xsdk_gpu_fence(), 1000);
        xsdk_gpu_set_wait_spin(0);
        if (NT_SUCCESS(status)) {
            const uint64_t elapsed = now_us() - start;
            xsdk_log_write("gfx: post mode=%s %llu.%03llums scale=%.3f", device.mode == 1 ? "cas" : device.mode == 2 ? "nis" : "easu",
                           (unsigned long long)(elapsed / 1000),
                           (unsigned long long)(elapsed % 1000),
                           (double)rect.width / image->width);
        } else {
            xsdk_log_write("gfx: post fence status=0x%08X", (unsigned)status);
        }
    }
    return true;
}

void gfx_present(uint32_t address)
{
    const uint64_t start = now_us();
    const bool sample = start >= device.next_present_sample;
    xsdk_gpu_resolve(address, device.width, device.height, 0xFF101722);
    if (sample) {
        device.next_present_sample = start + 1000000;
        if (NT_SUCCESS(xsdk_gpu_wait(xsdk_gpu_fence(), 1000))) {
            const uint64_t elapsed = now_us() - start;
            xsdk_log_write("gfx: present mode=m1 passes=1 resolve=1 ms=%llu.%03llu",
                           (unsigned long long)(elapsed / 1000),
                           (unsigned long long)(elapsed % 1000));
        } else {
            xsdk_log_write("gfx: present fence timeout");
        }
    }
    xsdk_present_end();
}
