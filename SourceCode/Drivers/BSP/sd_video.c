#include "sd_video.h"
#include <string.h>

typedef struct { uint32_t pos, end, next; char id[4]; } Box;
typedef struct {
    uint32_t pos, count, first;
    unsigned width, cached;
    uint8_t bytes[192];
} Table;
static struct {
    FIL *file;
    bool avi, cancelled;
    bool (*stop)(void);
    unsigned scans;
    uint32_t scale, remainder, delta;
    Table offsets, sizes, timing, mapping;
    uint32_t fixed_size, sample, chunk, within, per_chunk, data_pos;
    uint32_t run, run_left, map, next_map;
    uint32_t stream_id, cursor, movi_end, rec_end, rec_next, riff_next;
} video;

static uint32_t be(const uint8_t *p)
{
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
static uint32_t le(const uint8_t *p)
{
    return (uint32_t)p[3]<<24 | (uint32_t)p[2]<<16 | (uint32_t)p[1]<<8 | p[0];
}
static bool read_at(uint32_t pos, void *buf, unsigned n)
{
    FIL *f = video.file;
    UINT got;
    if ((++video.scans & 31U) == 0 && video.stop && video.stop()) video.cancelled = true;
    if (video.cancelled || pos > f_size(f) || n > f_size(f)-pos) return false;
    if (f_tell(f) != pos && f_lseek(f,pos) != FR_OK) return false;
    return f_read(f,buf,n,&got) == FR_OK && got == n;
}
/* pos/end delimit payload, next also consumes RIFF's optional pad byte. */
static bool box(uint32_t at, uint32_t limit, Box *b)
{
    uint8_t h[8];
    if (at > limit || limit-at < 8 || !read_at(at,h,8)) return false;
    uint32_t size = video.avi ? le(h+4) : be(h);
    memcpy(b->id, video.avi ? h : h+4, 4);
    b->pos = at+8;
    if (!video.avi) {
        if (size == 1) {
            if (limit-b->pos < 8 || !read_at(b->pos,h,8) || be(h)) return false;
            b->pos += 8;
            size = be(h+4);
        } else if (!size) size = limit-at;
        if (size < b->pos-at) return false;
        size -= b->pos-at;
    }
    if (size > limit-b->pos) return false;
    b->next = b->end = b->pos+size;
    if (video.avi && (size&1)) {
        if (b->next == limit) return false;
        ++b->next;
    }
    return true;
}
static bool contents(Box b, unsigned offset, void *out, unsigned n)
{
    return offset <= b.end-b.pos && n <= b.end-b.pos-offset && read_at(b.pos+offset,out,n);
}
static bool child(Box parent, const char *id, Box *out)
{
    for (uint32_t p=parent.pos; p<parent.end; p=out->next) {
        if (!box(p,parent.end,out)) return false;
        if (!memcmp(out->id,id,4)) return true;
    }
    return false;
}
static bool table(Box parent, const char *id, unsigned width, Table *t)
{
    Box b;
    uint8_t h[12];
    bool sizes = !memcmp(id,"stsz",4);
    unsigned header = sizes ? 12 : 8;
    if (!child(parent,id,&b) || !contents(b,0,h,header)) return false;
    t->pos=b.pos+header;
    t->count=be(h+header-4);
    t->width=width;
    t->cached=0;
    if (sizes && (video.fixed_size=be(h+4)) != 0) return t->count != 0;
    return t->count && t->count <= (b.end-t->pos)/width;
}
static const uint8_t *entry(Table *t, uint32_t index)
{
    if (index >= t->count) return NULL;
    if (index < t->first || index-t->first >= t->cached) {
        unsigned n=sizeof(t->bytes)/t->width;
        if (n>t->count-index) n=t->count-index;
        if (!read_at(t->pos+index*t->width,t->bytes,n*t->width)) return NULL;
        t->first=index;
        t->cached=n;
    }
    return t->bytes+(index-t->first)*t->width;
}
static bool mp4_track(Box trak)
{
    Box mdia, hdlr, mdhd, minf, stbl, stsd;
    uint8_t h[16];
    if (!child(trak,"mdia",&mdia) || !child(mdia,"hdlr",&hdlr) ||
        !contents(hdlr,8,h,4) || memcmp(h,"vide",4)) return false;
    if (!child(mdia,"mdhd",&mdhd) || !contents(mdhd,0,h,1) || h[0]>1 ||
        !contents(mdhd,h[0]?20:12,h,4) || !(video.scale=be(h))) return false;
    if (!child(mdia,"minf",&minf) || !child(minf,"stbl",&stbl) ||
        !child(stbl,"stsd",&stsd) || !contents(stsd,0,h,16) || be(h+4)!=1 ||
        (memcmp(h+12,"jpeg",4) && memcmp(h+12,"mjpa",4) && memcmp(h+12,"mp4v",4))) return false;
    /* FFmpeg also packages MJPEG as mp4v. Verify SOI at each sample. */
    return table(stbl,"stsz",4,&video.sizes) && table(stbl,"stsc",12,&video.mapping) &&
           table(stbl,"stts",8,&video.timing) &&
           (table(stbl,"stco",4,&video.offsets) || table(stbl,"co64",8,&video.offsets));
}
static bool avi_header(Box hdrl)
{
    unsigned stream=0;
    Box list, sh, fmt;
    uint8_t h[28], type[4];
    for (uint32_t p=hdrl.pos; p<hdrl.end; p=list.next) {
        if (!box(p,hdrl.end,&list)) return false;
        if (memcmp(list.id,"LIST",4) || !contents(list,0,type,4) || memcmp(type,"strl",4)) continue;
        list.pos+=4;
        if (stream<100 && child(list,"strh",&sh) && contents(sh,0,h,sizeof(h)) &&
            !memcmp(h,"vids",4) && child(list,"strf",&fmt) && contents(fmt,16,type,4) &&
            (!memcmp(type,"MJPG",4) || !memcmp(type,"JPEG",4) || !memcmp(type,"mjpg",4))) {
            video.delta=le(h+20);
            video.scale=le(h+24);
            video.stream_id=stream;
            return video.delta && video.scale;
        }
        ++stream;
    }
    return false;
}
static bool movi(Box riff, bool first)
{
    Box list;
    char type[4];
    if (!contents(riff,0,type,4) || memcmp(type,first?"AVI ":"AVIX",4)) return false;
    bool ready=!first;
    for (uint32_t p=riff.pos+4; p<riff.end; p=list.next) {
        if (!box(p,riff.end,&list)) return false;
        if (memcmp(list.id,"LIST",4) || !contents(list,0,type,4)) continue;
        list.pos+=4;
        if (!memcmp(type,"hdrl",4)) ready=avi_header(list);
        if (!memcmp(type,"movi",4) && ready) {
            video.cursor=list.pos; video.movi_end=list.end; video.riff_next=riff.next;
            return true;
        }
    }
    return false;
}
const char *SD_VideoOpen(FIL *file, bool avi, bool (*stop)(void))
{
    memset(&video,0,sizeof(video));
    video.file=file; video.avi=avi; video.stop=stop;
    Box root={.end=f_size(file)}, b, trak;
    if (avi) {
        if (box(0,root.end,&b) && !memcmp(b.id,"RIFF",4) && movi(b,true)) return NULL;
    } else if (child(root,"moov",&b)) {
        for (uint32_t p=b.pos; p<b.end; p=trak.next) {
            if (!box(p,b.end,&trak)) break;
            if (!memcmp(trak.id,"trak",4) && mp4_track(trak)) {
                video.next_map=1;
                return NULL;
            }
        }
    }
    return video.cancelled ? "cancelled" : "Need baseline MJPEG";
}
static int avi_sample(uint32_t *pos, uint32_t *size)
{
    Box b;
    for (;;) {
        if (video.rec_end && video.cursor==video.rec_end) {
            video.cursor=video.rec_next; video.rec_end=0;
        }
        if (video.cursor==video.movi_end) {
            if (video.riff_next==f_size(video.file)) return 0;
            if (!box(video.riff_next,f_size(video.file),&b) || memcmp(b.id,"RIFF",4) || !movi(b,false)) return -1;
            continue;
        }
        if (!box(video.cursor,video.rec_end?video.rec_end:video.movi_end,&b)) return -1;
        video.cursor=b.next;
        if (!memcmp(b.id,"LIST",4)) {
            char type[4];
            if (!contents(b,0,type,4)) return -1;
            if (!memcmp(type,"rec ",4)) {
                if (video.rec_end) return -1;
                video.cursor=b.pos+4; video.rec_end=b.end; video.rec_next=b.next;
            }
        } else if (b.id[0]=='0'+(int)(video.stream_id/10) && b.id[1]=='0'+(int)(video.stream_id%10) &&
                   b.id[2]=='d' && (b.id[3]=='c' || b.id[3]=='b') && b.end>b.pos) {
            *pos=b.pos; *size=b.end-b.pos;
            return 1;
        }
    }
}
static int mp4_sample(uint32_t *pos, uint32_t *size)
{
    const uint8_t *p;
    if (video.sample==video.sizes.count) return 0;
    if (!video.within) {
        if (video.chunk>=video.offsets.count) return -1;
        ++video.chunk;
        if (video.chunk==video.next_map) {
            p=entry(&video.mapping,video.map++);
            if (!p || be(p)!=video.chunk || !(video.per_chunk=be(p+4)) || be(p+8)!=1) return -1;
            video.next_map=0;
            if (video.map<video.mapping.count) {
                p=entry(&video.mapping,video.map);
                if (!p || (video.next_map=be(p))<=video.chunk) return -1;
            }
        }
        p=entry(&video.offsets,video.chunk-1);
        if (!p || (video.offsets.width==8 && be(p))) return -1;
        video.data_pos=be(p+video.offsets.width-4);
        video.within=video.per_chunk;
    }
    *size=video.fixed_size;
    if (!*size) {
        p=entry(&video.sizes,video.sample);
        if (!p) return -1;
        *size=be(p);
    }
    *pos=video.data_pos;
    if (!*size || *pos>f_size(video.file) || *size>f_size(video.file)-*pos) return -1;
    if (!video.run_left) {
        p=entry(&video.timing,video.run++);
        if (!p || !(video.run_left=be(p)) || !(video.delta=be(p+4))) return -1;
    }
    --video.run_left; --video.within; ++video.sample;
    video.data_pos+=*size;
    return 1;
}
int SD_VideoNext(uint32_t *pos, uint32_t *size, uint32_t *delay_ms)
{
    int status=video.avi ? avi_sample(pos,size) : mp4_sample(pos,size);
    if (video.cancelled) return -2;
    if (status!=1) return status;
    uint64_t time=(uint64_t)video.delta*1000+video.remainder;
    uint64_t ms=time/video.scale;
    if (ms>INT32_MAX) return -1;
    *delay_ms=(uint32_t)ms;
    video.remainder=(uint32_t)(time%video.scale);
    return 1;
}
