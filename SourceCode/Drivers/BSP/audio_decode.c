/* 本模块从 SD 卡读取 WAV、MP3 或 FLAC，统一输出 16 位交错双声道 PCM，排列为左0、右0、左1、右1。 */
#include "audio_decode.h"
#include <stdbool.h>
#include <string.h>

/* 让 minimp3 使用本模块提供的临时内存；下面的宏选择 MP3 解码、关闭 SIMD，并在本文件编译库实现。 */
static void *mp3_scratch(void);
#define MINIMP3_SCRATCH mp3_scratch()
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#define MINIMP3_IMPLEMENTATION
#include "audio_vendor/minimp3.h"

/* dr_flac 使用自定义文件读写位置回调，关闭标准文件接口、Ogg 容器和 SIMD 支持。 */
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_SIMD
#define DR_FLAC_BUFFER_SIZE 2048
#if defined(__ARMCC_VERSION)
/* Keil MicroLIB does not provide __aeabi_assert. */
#define DRFLAC_ASSERT(expression) ((void)0)
#endif
#define DR_FLAC_IMPLEMENTATION
#include "audio_vendor/dr_flac.h"

/* 文件读取缓冲区为 8 KiB，FLAC 独占工作区的容量上限为 56 KiB。 */
#define IO_BYTES 8192U
#define FLAC_WORK_BYTES (56U * 1024U)
/* 跨缓冲区寻找 MP3 帧时保留的尾部字节数；下一项限制一次找帧时可跳过的字节数。 */
#define MP3_SYNC_TAIL 4620U
#define MP3_SYNC_LIMIT (256U * 1024U)

typedef struct {
    mp3dec_t decoder;
    mp3dec_scratch_t scratch;
    int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    /* pending 是待输出的 PCM 帧数，cursor 是下一帧在 pcm 中的下标；两者都以每声道采样数计。 */
    size_t pending;
    size_t cursor;
    /* filled 和 consumed 按压缩字节计数，有效输入位于 [consumed, filled)。 */
    size_t filled;
    size_t consumed;
    /* 音频输入的结束偏移（不包含该位置），可排除文件末尾的标签。 */
    FSIZE_t end;
} Mp3State;

/* DMA cannot access CCM. Only CPU-owned decoder/image state is placed here. */
/* MP3、FLAC 和 PNG 分时复用同一段内存，同时使用会覆盖彼此的数据。ARM 编译器下将其定位到 CCM。 */
static union {
    uint64_t alignment;
    Mp3State mp3;
    uint8_t flac[FLAC_WORK_BYTES];
    uint8_t png_rows[2][MEDIA_PNG_ROW_BYTES];
} workspace
#if defined(__ARMCC_VERSION)
    __attribute__((section(".bss.ARM.__at_0x10000000")))
#endif
;

/* 以 32 位数组提供对齐的读盘缓冲区，通过 IO_BUFFER 按字节访问。 */
static uint32_t io_words[IO_BYTES / sizeof(uint32_t)];
#define IO_BUFFER ((uint8_t *)io_words)

/* 当前打开文件的状态。三种格式共用文件句柄、采样率、声道数和错误信息。 */
static struct {
    FIL file;
    AudioFormat format;
    const char *error;
    uint32_t rate;
    unsigned channels;
    bool opened;
    struct {
        FSIZE_t bytes_left;
        unsigned sample_bytes;
    } wav;
    drflac *flac;
    uint64_t flac_frames;
    bool flac_allocated;
    bool flac_too_large;
} stream;

/* 返回指向一行像素数据的指针，调用方可用返回值按行访问共享的两行 PNG 缓冲。 */
uint8_t (*Media_PngRows(void))[MEDIA_PNG_ROW_BYTES]
{
    return workspace.png_rows;
}

static void *mp3_scratch(void)
{
    /* 将 MP3 专用临时区的地址交给解码库。 */
    return &workspace.mp3.scratch;
}

/* 逐字符比较扩展名，把输入中的 ASCII 大写字母转为小写；两串同时结束才算匹配。 */
static bool suffix_is(const char *suffix, const char *expected)
{
    while (*suffix != '\0' && *expected != '\0') {
        char c = *suffix++;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 'a' - 'A');
        if (c != *expected++) return false;
    }
    return *suffix == '\0' && *expected == '\0';
}

/* 从路径的最后一个点开始判断扩展名，不能识别时返回 AUDIO_FORMAT_NONE。 */
AudioFormat AudioDecode_Format(const char *path)
{
    const char *suffix = strrchr(path, '.');
    if (suffix == NULL) return AUDIO_FORMAT_NONE;
    if (suffix_is(suffix, ".wav")) return AUDIO_FORMAT_WAV;
    if (suffix_is(suffix, ".mp3")) return AUDIO_FORMAT_MP3;
    if (suffix_is(suffix, ".flac")) return AUDIO_FORMAT_FLAC;
    return AUDIO_FORMAT_NONE;
}

/* 返回实际读到的字节数。FatFs 报错时保存错误原因，正常到达文件末尾也可能返回零。 */
static size_t read_file(void *buffer, size_t size)
{
    UINT got = 0;
    if (f_read(&stream.file, buffer, (UINT)size, &got) != FR_OK) {
        stream.error = "SD read error";
        return 0;
    }
    return got;
}

/* 用于必须读满的字段或数据块。若发生短读且底层没有报错，则记录文件截断。 */
static bool read_exact(void *buffer, size_t size)
{
    if (read_file(buffer, size) == size) return true;
    if (stream.error == NULL) stream.error = "Truncated file";
    return false;
}

/* 按绝对字节偏移移动文件指针，允许定位到文件末尾。 */
static bool seek_file(FSIZE_t position)
{
    if (position <= f_size(&stream.file) &&
        f_lseek(&stream.file, position) == FR_OK) return true;
    stream.error = "SD seek error";
    return false;
}

/* 小端整数的低位字节排在前面。逐字节拼接可直接解析文件头。 */
static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/* 将四个小端字节还原成 32 位无符号整数。 */
static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* 检查 RIFF/WAVE 标识，遍历子块，找到格式信息和音频数据。成功时文件指针停在首帧。 */
static const char *open_wav(void)
{
    static const uint8_t pcm_guid[16] = {
        1, 0, 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71
    };
    uint8_t header[40];
    bool have_format = false;
    unsigned block_align = 0;

    if (!read_exact(header, 12)) return stream.error;
    if (memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0)
        return "Invalid WAV";
    uint64_t riff_end = (uint64_t)le32(header + 4) + 8U;
    if (riff_end > f_size(&stream.file) || riff_end < 12U) return "Truncated WAV";

    while (riff_end - f_tell(&stream.file) >= 8U) {
        if (!read_exact(header, 8)) return stream.error;
        uint32_t chunk_size = le32(header + 4);
        uint64_t chunk_end = (uint64_t)f_tell(&stream.file) + chunk_size;
        if (chunk_end > riff_end) return "Truncated WAV";

        if (memcmp(header, "fmt ", 4) == 0 && !have_format) {
            if (chunk_size < 16U) return "Invalid WAV fmt";
            size_t n = chunk_size < sizeof(header) ? chunk_size : sizeof(header);
            if (!read_exact(header, n)) return stream.error;
            uint16_t encoding = le16(header);
            unsigned bits = le16(header + 14);
            /* 扩展 WAV 还要检查扩展字段长度、有效位数和子格式 GUID，以确认数据采用整数 PCM。 */
            if (encoding == 0xFFFEU) {
                if (n < 40U || le16(header + 16) < 22U ||
                    le16(header + 18) == 0U || le16(header + 18) > bits ||
                    memcmp(header + 24, pcm_guid, sizeof(pcm_guid)) != 0)
                    return "WAV needs PCM";
            } else if (encoding != 1U) {
                return "WAV needs PCM";
            }

            stream.channels = le16(header + 2);
            stream.rate = le32(header + 4);
            block_align = le16(header + 12);
            if (stream.channels < 1U || stream.channels > 2U) return "WAV channels";
            if (bits != 8U && bits != 16U && bits != 24U && bits != 32U)
                return "WAV bit depth";
            stream.wav.sample_bytes = bits / 8U;
            /* 一帧含每个声道各一个采样值，帧字节数应等于声道数乘以每个采样值的字节数。 */
            if (block_align != stream.channels * stream.wav.sample_bytes)
                return "WAV block align";
            have_format = true;
        } else if (memcmp(header, "data", 4) == 0 && have_format) {
            if (chunk_size == 0U || chunk_size % block_align != 0U) return "WAV data size";
            stream.wav.bytes_left = chunk_size;
            return NULL;
        }

        /* RIFF 子块按偶数字节边界排列，奇数长度子块后需跳过一个填充字节。 */
        uint64_t next = chunk_end + (chunk_size & 1U);
        if (next > riff_end) return "Truncated WAV";
        if (!seek_file((FSIZE_t)next)) return stream.error;
    }
    return "WAV missing data";
}

/* 8 位 PCM 先减 128 将静音移到零，再放大到 16 位范围。16、24、32 位输入均取最高两个字节。 */
static int16_t wav_sample(const uint8_t *p)
{
    unsigned bytes = stream.wav.sample_bytes;
    if (bytes == 1U) return (int16_t)(((int)p[0] - 128) * 256);
    return (int16_t)le16(p + bytes - 2U);
}

/**
  * @brief  从WAV文件中分批读取音频数据，并统一转换为16位双声道PCM数据。
  *         如果原始音频为单声道，则将同一个采样值复制到左右两个声道。
  *         如果原始音频为双声道，则分别读取左右声道的采样值。
  *         最终按照左右声道交替排列的方式写入输出缓冲区。
  *
  * @param  stereo [out] 用于存放解码后PCM数据的缓冲区首地址。
  *                      每帧包含左右两个int16_t类型的采样值。
  *                      缓冲区容量至少为 frames * 2 * sizeof(int16_t) 字节。
  *
  * @param  frames [in]  本次期望读取的音频帧数。
  *                      例如传入2048，表示期望读取2048帧音频数据。
  *
  * @retval 实际成功读取并转换的音频帧数。
  *         等于frames：本次读取完成。
  *         小于frames：文件剩余完整帧不足，或读取过程中发生错误。
  *         等于0：本次没有成功读取任何音频帧。
  */
static size_t read_wav(int16_t *stereo, size_t frames)
{
    // 获取原始WAV文件中每个采样值占用的字节数。
    // 8位采样占1字节，16位采样占2字节，24位采样占3字节。
    unsigned bytes = stream.wav.sample_bytes;

    // 计算原始WAV文件中一帧音频数据占用的字节数。
    // 每帧字节数 = 每个采样值的字节数 × 声道数。
    // 例如16位双声道音频，每帧占用2 × 2 = 4字节。
    unsigned frame_bytes = bytes * stream.channels;

    // 记录本次已经成功读取并转换的音频帧数。
    size_t done = 0;

    // 尚未达到期望读取的帧数，并且WAV文件中仍有音频数据时，
    // 继续分批读取并转换音频数据。
    while (done < frames && stream.wav.bytes_left != 0U) {

        // 计算本次还需要读取多少帧音频数据。
        size_t n = frames - done;

        // 限制单次读取的帧数，防止IO_BUFFER缓冲区溢出。
        // IO_BYTES / frame_bytes 表示缓冲区最多容纳的完整帧数。
        if (n > IO_BYTES / frame_bytes)
            n = IO_BYTES / frame_bytes;

        // 限制单次读取的帧数，防止超过WAV音频数据区的剩余长度。
        if (n > stream.wav.bytes_left / frame_bytes)
            n = stream.wav.bytes_left / frame_bytes;

        // 将本批次读取的帧数转换为实际需要读取的字节数。
        size_t count = n * frame_bytes;

        // 从WAV文件中读取count字节的原始音频数据到IO_BUFFER。
        // 此时缓冲区中保存的是文件原始字节，尚未进行格式转换。
        // 如果读取失败，则退出循环。
        if (!read_exact(IO_BUFFER, count))
            break;

        // ================= PCM格式转换核心 =================

        // 遍历当前批次读取的每一帧音频数据。
        for (size_t i = 0; i < n; ++i) {

            // 计算第i帧原始音频数据的起始地址。
            // IO_BUFFER为字节缓冲区，每次偏移一帧的字节数。
            // 例如16位双声道，第0、1、2帧的偏移量分别为0、4、8。
            const uint8_t *p = IO_BUFFER + i * frame_bytes;

            // 调用wav_sample()读取当前帧的第一个声道。
            // 根据原始采样位深，将原始字节转换为16位有符号PCM采样值。
            // 双声道时为左声道，单声道时为唯一的声道。
            int16_t left = wav_sample(p);

            // 将左声道PCM采样值写入输出缓冲区。
            // 写入完成后，指针向后移动一个int16_t，即2字节。
            *stereo++ = left;

            // 判断原始WAV文件的声道数量。
            //
            // 如果是双声道：
            // p指向左声道的起始地址。
            // p + bytes跳过左声道数据，指向右声道的起始地址。
            // 调用wav_sample()将右声道转换为16位PCM采样值。
            //
            // 如果是单声道：
            // 直接复制左声道采样值作为右声道采样值。
            //
            // 最终保证每帧始终输出左右两个16位PCM采样值。
            *stereo++ = stream.channels == 2U
                      ? wav_sample(p + bytes)
                      : left;
        }

        // ===================================================

        // 减去本批次已经读取的原始音频字节数。
        stream.wav.bytes_left -= count;

        // 累加已经成功读取并转换的音频帧数。
        done += n;
    }

    // 返回实际成功读取并转换的音频帧数。
    return done;
}

/* 把未消费的压缩字节移到缓冲区开头，再从 SD 卡补满后面的空间。 */
static bool mp3_fill(void)
{
    Mp3State *mp3 = &workspace.mp3;
    size_t available = mp3->filled - mp3->consumed;
    if (mp3->consumed != 0U) {
        memmove(IO_BUFFER, IO_BUFFER + mp3->consumed, available);
        mp3->consumed = 0;
    }
    size_t n = IO_BYTES - available;
    FSIZE_t bytes_left = mp3->end - f_tell(&stream.file);
    if (n > bytes_left) n = bytes_left;
    mp3->filled = available;
    if (n != 0U && !read_exact(IO_BUFFER + available, n)) return false;
    mp3->filled += n;
    return true;
}

/* 寻找并解码下一个有 PCM 输出的 MP3 帧。返回 false 时，可通过 stream.error 区分读完和出错。 */
static bool mp3_next(void)
{
    Mp3State *mp3 = &workspace.mp3;
    size_t skipped = 0;
    while (stream.error == NULL) {
        size_t available = mp3->filled - mp3->consumed;
        if (available <= MP3_SYNC_TAIL && f_tell(&stream.file) < mp3->end) {
            if (!mp3_fill()) return false;
            available = mp3->filled;
        }
        if (available == 0U) return false;
        mp3dec_frame_info_t info = {0};
        int samples = mp3dec_decode_frame(&mp3->decoder, IO_BUFFER + mp3->consumed,
                                          (int)available, mp3->pcm, &info);
        size_t consumed = (size_t)info.frame_bytes;
        if (samples == 0 && consumed == available && info.hz == 0 &&
            f_tell(&stream.file) < mp3->end) {
            /* A sync candidate may straddle this input window. */
            /* 候选帧可能横跨两次读取，只跳过前面的字节，尾部留到补充输入后重试。 */
            consumed = available - MP3_SYNC_TAIL;
        }
        if (consumed == 0U || consumed > available) {
            stream.error = "Invalid MP3 frame";
            return false;
        }
        mp3->consumed += consumed;
        if (samples > 0) {
            /* 播放端按打开文件时的采样率配置时钟，遇到中途改变采样率的 MP3 就报错。 */
            if (stream.rate != 0U && stream.rate != (uint32_t)info.hz) {
                stream.error = "MP3 rate change";
                return false;
            }
            stream.rate = (uint32_t)info.hz;
            stream.channels = (unsigned)info.channels;
            mp3->cursor = 0;
            mp3->pending = (size_t)samples;
            return true;
        }
        skipped += consumed;
        if (skipped > MP3_SYNC_LIMIT) {
            stream.error = "MP3 sync lost";
            return false;
        }
    }
    return false;
}

/* 确定 MP3 音频的起止位置，然后预解码首帧，取得采样率并缓存首批 PCM。 */
static const char *open_mp3(void)
{
    Mp3State *mp3 = &workspace.mp3;
    uint8_t header[10];
    FSIZE_t start = 0;
    memset(mp3, 0, sizeof(*mp3));
    mp3dec_init(&mp3->decoder);
    mp3->end = f_size(&stream.file);
    if (mp3->end < sizeof(header)) return "Invalid MP3";
    if (!read_exact(header, sizeof(header))) return stream.error;
    if (memcmp(header, "ID3", 3) == 0) {
        if ((header[6] | header[7] | header[8] | header[9]) & 0x80U)
            return "Invalid MP3 ID3";
        /* ID3 标签长度由四个字节的低 7 位组成，拼接时每级移动 7 位。 */
        start = ((uint32_t)header[6] << 21) | ((uint32_t)header[7] << 14) |
                ((uint32_t)header[8] << 7) | (uint32_t)header[9];
        start += sizeof(header) + ((header[5] & 0x10U) ? sizeof(header) : 0U);
        if (start >= mp3->end) return "Truncated MP3";
    }
    /* 检查末尾 128 字节是否以 TAG 开头；若匹配，就从音频范围中排除该标签。 */
    if (mp3->end - start >= 128U) {
        if (!seek_file(mp3->end - 128U) || !read_exact(header, 3U)) return stream.error;
        if (memcmp(header, "TAG", 3U) == 0) mp3->end -= 128U;
    }
    if (!seek_file(start)) return stream.error;
    if (!mp3_next()) return stream.error != NULL ? stream.error : "Invalid MP3";
    return NULL;
}

/* 双声道可整块复制；单声道的每个值写两次，分别作为左、右声道。 */
static void copy_stereo(int16_t *dest, const int16_t *src, size_t frames, unsigned channels)
{
    if (channels == 2U) {
        memcpy(dest, src, frames * 2U * sizeof(*src));
    } else {
        for (size_t i = 0; i < frames; ++i) {
            dest[2U * i] = src[i];
            dest[2U * i + 1U] = src[i];
        }
    }
}

/* 先输出缓存中剩余的 PCM，耗尽后才解下一帧。一次读取可跨越多个 MP3 压缩帧。 */
static size_t read_mp3(int16_t *stereo, size_t frames)
{
    Mp3State *mp3 = &workspace.mp3;
    size_t done = 0;
    while (done < frames) {
        if (mp3->pending == 0U && !mp3_next()) break;
        size_t n = frames - done;
        if (n > mp3->pending) n = mp3->pending;
        copy_stereo(stereo + 2U * done, mp3->pcm + mp3->cursor * stream.channels,
                    n, stream.channels);
        mp3->cursor += n;
        mp3->pending -= n;
        done += n;
    }
    return done;
}

/* dr_flac 的读取回调：先读到普通 SRAM，再由 CPU 复制到解码器指定的目标地址。 */
static size_t flac_read(void *user, void *dest, size_t size)
{
    (void)user;
    /* dr_flac reads into CCM or its temporary buffers. Bounce through SRAM. */
    uint8_t *out = dest;
    size_t done = 0;
    while (done < size) {
        size_t chunk = size - done;
        if (chunk > IO_BYTES) chunk = IO_BYTES;
        size_t n = read_file(IO_BUFFER, chunk);
        memcpy(out + done, IO_BUFFER, n);
        done += n;
        if (n < chunk) break;
    }
    return done;
}

/* 将相对文件头、当前位置或文件尾的偏移换算成绝对位置，检查边界后定位。 */
static drflac_bool32 flac_seek(void *user, int offset, drflac_seek_origin origin)
{
    (void)user;
    int64_t position = offset;
    if (origin == DRFLAC_SEEK_CUR) position += f_tell(&stream.file);
    if (origin == DRFLAC_SEEK_END) position += f_size(&stream.file);
    if (position < 0 || (uint64_t)position > f_size(&stream.file)) return DRFLAC_FALSE;
    return seek_file((FSIZE_t)position) ? DRFLAC_TRUE : DRFLAC_FALSE;
}

/* 通过输出指针把当前文件位置交给 dr_flac。 */
static drflac_bool32 flac_tell(void *user, drflac_int64 *position)
{
    (void)user;
    *position = f_tell(&stream.file);
    return DRFLAC_TRUE;
}

/* 固定工作区一次只能借出一块；容量不足或重复申请都会返回 NULL。 */
static void *flac_alloc(size_t size, void *user)
{
    (void)user;
    if (stream.flac_allocated || size > sizeof(workspace.flac)) {
        stream.flac_too_large = true;
        return NULL;
    }
    stream.flac_allocated = true;
    return workspace.flac;
}

/* 归还静态工作区时清除占用标志，内存仍留给后续媒体任务复用。 */
static void flac_free(void *ptr, void *user)
{
    (void)user;
    if (ptr == workspace.flac) stream.flac_allocated = false;
}

/* 把读盘、定位、查询位置和内存管理函数作为回调传给 dr_flac，再检查声道数与位深。 */
static const char *open_flac(void)
{
    const drflac_allocation_callbacks allocator = {
        .pUserData = NULL, .onMalloc = flac_alloc, .onRealloc = NULL, .onFree = flac_free
    };
    stream.flac = drflac_open(flac_read, flac_seek, flac_tell, NULL, &allocator);
    if (stream.error != NULL) return stream.error;
    if (stream.flac_too_large) return "FLAC block limit";
    if (stream.flac == NULL) return "Invalid FLAC";
    stream.channels = stream.flac->channels;
    stream.rate = stream.flac->sampleRate;
    if (stream.channels < 1U || stream.channels > 2U) return "FLAC channels";
    if (stream.flac->bitsPerSample > 24U) return "FLAC bit depth";
    return NULL;
}

/* 读取 16 位 PCM。若元数据给出了总帧数，先把请求数量限制在剩余帧数以内。 */
static size_t read_flac(int16_t *stereo, size_t frames)
{
    uint64_t total = stream.flac->totalPCMFrameCount;
    if (total != 0U && frames > total - stream.flac_frames)
        frames = (size_t)(total - stream.flac_frames);
    size_t n = (size_t)drflac_read_pcm_frames_s16(stream.flac, frames, stereo);
    if (stream.channels == 1U) {
        /* Expand mono in-place, starting at the end of the output. */
        /* 从尾部向前把单声道样本扩成左右两份，避免写入时覆盖尚未读取的样本。 */
        for (size_t i = n; i > 0U; --i) {
            int16_t sample = stereo[i - 1U];
            stereo[2U * i - 2U] = sample;
            stereo[2U * i - 1U] = sample;
        }
    }
    stream.flac_frames += n;
    if (n < frames && total != 0U && stream.error == NULL) stream.error = "Truncated FLAC";
    return n;
}

/**
  * @brief  打开音频文件，根据音频格式初始化对应的解码器，并获取音频采样率。
  *
  * @param  path        [in]  音频文件路径，例如 "0:/music/test.mp3"。
  * @param  format      [in]  音频文件格式，用于选择对应的解码器。
  *                           AUDIO_FORMAT_WAV  ：WAV格式。
  *                           AUDIO_FORMAT_MP3  ：MP3格式。
  *                           AUDIO_FORMAT_FLAC ：FLAC格式。
  * @param  sample_rate [out] 用于接收音频采样率的变量地址，单位为Hz。
  *                           例如44100、48000，调用时需传入有效指针。
  *
  * @retval NULL                文件打开成功，解码器初始化成功。
  * @retval "Audio busy"        当前已有音频文件处于打开状态。
  * @retval "Audio open error"  音频文件打开失败。
  * @retval "Audio type"        不支持的音频格式。
  * @retval 其他错误字符串       对应音频解码器初始化失败。
  */
const char *AudioDecode_Open(const char *path, AudioFormat format, uint32_t *sample_rate)
{
	// 检查是否已经打开了音频文件，防止重复打开。
    if (stream.opened) return "Audio busy";
	// 将整个音频流结构体清零，清除上一次播放残留的状态信息。
    memset(&stream, 0, sizeof(stream));
	 /*
     * 调用FatFs文件系统的f_open函数打开音频文件。
     * &stream.file：文件对象的地址，用于保存文件操作信息。
     * path：需要打开的文件路径。
     * FA_READ：以只读模式打开文件。
     * FR_OK：表示文件打开成功。
     */
    if (f_open(&stream.file, path, FA_READ) != FR_OK) return "Audio open error";
	// 标记文件已经成功打开。
    stream.opened = true;
    stream.format = format;
	// 用于保存解码器初始化过程中产生的错误信息。
    const char *error;
    switch (format) {
		 // 解析WAV文件头，获取音频参数【采样率、位深、声道数、数据位置】
		//(初始化解码器，将WAV解码成PCM数据)
    case AUDIO_FORMAT_WAV: error = open_wav(); break;
    case AUDIO_FORMAT_MP3: error = open_mp3(); break;
    case AUDIO_FORMAT_FLAC: error = open_flac(); break;
    default: error = "Audio type"; break;
    }
    if (error != NULL) AudioDecode_Close();
	// 初始化成功，通过指针将采样率写入调用者的变量。
    // 后续用于配置I2S时钟和WM8978音频芯片。
    else *sample_rate = stream.rate;
    return error;
}

/**
  * @brief  根据当前音频文件格式，调用对应的读取或解码函数，
  *         将音频数据统一转换为16位双声道PCM数据，
  *         并按照左右声道交替排列的方式写入输出缓冲区。
  *
  * @param  stereo [out] 存放解码后PCM数据的缓冲区首地址。
  *                      每帧包含左右两个int16_t类型的采样值。
  *                      缓冲区至少能够容纳2 × frames个int16_t元素。
  *                      例如读取2048帧，需要8192字节的缓冲区。
  *
  * @param  frames [in]  本次期望读取并解码的音频帧数。
  *                      例如传入2048，表示最多读取2048帧音频数据。
  *
  * @retval >0  实际成功读取并解码的音频帧数。
  * @retval  0  本次未读取到有效音频帧，通常表示文件已读完。
  * @retval -1  文件未打开、音频格式不支持或读取解码过程中发生错误。
  */
int AudioDecode_Read(int16_t *stereo, size_t frames)
{
	 // 检查音频文件是否已打开，以及当前音频流是否存在错误。
    if (!stream.opened || stream.error != NULL) return -1;
	// 保存本次实际成功读取并转换的音频帧数。
    size_t n;
    switch (stream.format) {
    case AUDIO_FORMAT_WAV: n = read_wav(stereo, frames); break;
    case AUDIO_FORMAT_MP3: n = read_mp3(stereo, frames); break;
    case AUDIO_FORMAT_FLAC: n = read_flac(stereo, frames); break;
    default: return -1;
    }
    return stream.error == NULL ? (int)n : -1;
}

/* 供播放端在读取失败后获取原因；如果没有具体记录，返回通用错误文本。 */
const char *AudioDecode_Error(void)
{
    return stream.error != NULL ? stream.error : "Audio decode";
}

/* 先释放 FLAC 解码器，再关闭 FatFs 文件并清除打开标志。 */
void AudioDecode_Close(void)
{
    if (stream.flac != NULL) {
        drflac_close(stream.flac);
        stream.flac = NULL;
    }
    if (stream.opened) {
        f_close(&stream.file);
        stream.opened = false;
    }
}
