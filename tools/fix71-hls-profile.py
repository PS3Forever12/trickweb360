import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')
pc = NATIVE / 'video_hls.c'
bak = pc.with_suffix(pc.suffix + '.bak-hls-profile-' + ts)
shutil.copy(pc, bak)
print('backup:', bak.name)
c = pc.read_text(encoding='utf-8')

def sub(label, old, new):
    global c
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: найдено {n}')
        sys.exit(1)
    c = c.replace(old, new, 1)
    print('ok:', label)

# Test71: раз H.264 теперь идёт через FFmpeg, ворота Baseline можно снять:
# в плейлисте допускаем avc1.42 (baseline), avc1.4d/4f (main) и avc1.64/6f (high).
sub('playlist codecs',
    '''                const char *h264 = strstr(codecs + 8, "avc1.42");
                if (!codec_end || !h264 || h264 >= codec_end)
                    rate = 0;''',
    '''                /* Test71: декодер — FFmpeg, поэтому Baseline/Main/High все годятся.
                 * Профиль — два hex-символа после "avc1.": 42, 4d/4f, 64/6f. */
                const char *h264 = strstr(codecs + 8, "avc1.");
                bool allowed_profile = false;
                if (h264 && h264 < codec_end && h264 + 7 <= codec_end) {
                    const char *p = h264 + 5;               /* два symbolа профиля */
                    char low = (char)(p[1] | 0x20);
                    allowed_profile = (p[0] == '4' && (low == '2' || low == 'd' || low == 'f')) ||
                                      (p[0] == '6' && (low == '4' || low == '6' || low == '8' || low == '9'));
                }
                if (!codec_end || !h264 || h264 >= codec_end || !allowed_profile)
                    rate = 0;''')

sub('probe gate',
    '''    bool baseline = vp && (vp->profile == AV_PROFILE_H264_BASELINE ||
                           vp->profile == AV_PROFILE_H264_CONSTRAINED_BASELINE ||
                           (vp->extradata_size >= 4 && vp->extradata[0] == 1 && vp->extradata[1] == 66));
    if (!vp || vp->codec_id != AV_CODEC_ID_H264 || !baseline ||
        vp->width < 1 || vp->height < 1 || vp->width > 1280 || vp->height > 720) {
        snprintf(error, error_size, "HLS requires H.264 Baseline up to 720p.");''',
    '''    /* Test71: ffmpeg-декдер принимает High profile, так что Baseline больше не
     * единственно возможный; границы размера оставлены как у h264bsd-пути. */
    bool profile_ok = vp && (vp->profile == AV_PROFILE_UNKNOWN ||
                             vp->profile == AV_PROFILE_H264_BASELINE ||
                             vp->profile == AV_PROFILE_H264_CONSTRAINED_BASELINE ||
                             vp->profile == AV_PROFILE_H264_MAIN ||
                             vp->profile == AV_PROFILE_H264_HIGH ||
                             vp->profile == AV_PROFILE_H264_HIGH_10 ||
                             (vp->extradata_size >= 4 && vp->extradata[1] >= 0x42 &&
                              vp->extradata[1] <= 0x6f));
    if (!vp || vp->codec_id != AV_CODEC_ID_H264 || !profile_ok ||
        vp->width < 1 || vp->height < 1 || vp->width > 1280 || vp->height > 720) {
        snprintf(error, error_size, "HLS needs H.264 Baseline/Main/High up to 1280 x 720.");''')

pc.write_text(c, encoding='utf-8')
print('DONE')
