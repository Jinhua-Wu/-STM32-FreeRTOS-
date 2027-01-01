#include "sd_decode.h"
#include "sd_video.h"
#include "audio_decode.h"
#include "fatfs.h"
#include "FreeRTOS.h"
#include "task.h"
#include "tjpgd.h"
#include <string.h>
#include <stdio.h>
#define MINIZ_NO_MALLOC
#define MINIZ_NO_STDIO
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_ZLIB_APIS
#define MINIZ_NO_COMPRESSION
#ifndef NDEBUG
#define NDEBUG
#endif
/* miniz的tinfl接口不分配整图：只用32KB滑动字典逐块输出。 */
#include "miniz.c"

#define PNG_ROW_MAX MEDIA_PNG_ROW_BYTES
typedef struct {
    tinfl_decompressor inflater;
    uint8_t dictionary[32768];
    uint8_t input[512];
} PngWork;
typedef struct {
    uint16_t prefix[4096];
    uint8_t suffix[4096],stack[4096],block[256];
    uint8_t previous[8192];
} GifWork;
/* 各格式互斥复用工作区，无malloc，不再按原图面积分配内存。 */
static union {
    PngWork png;
    GifWork gif;
    uint64_t align;
    uint8_t jpeg[8192];
} work;
/* 行缓冲位于CPU专用CCM，只由CPU反滤波，不交给SDIO DMA。 */
#define png_rows (Media_PngRows())
static FIL file;
static JDEC jpeg;
static char active_path[512];
static int opened,kind,failed,cancelled;
static const char *error_text;
enum { DW=128, DH=64 };
static unsigned sw,sh;
static uint8_t screen_gray[8192],palette[256][4];
static unsigned long progress;
static TickType_t last_poll;
static uint32_t jpeg_end;
static uint16_t sample_x[DW], sample_y[DH];
static bool (*image_should_stop)(void);

const char *SD_DecodeError(void){return error_text?error_text:"decode failed";}
static int error(const char *s){error_text=s;failed=1;return -1;}
static int poll_back(unsigned units){
    /* 解码大图时也扫描返回键，并让出CPU。 */
    progress+=units;
    if(progress>=4096){progress=0;
        TickType_t now=xTaskGetTickCount();
        if (now-last_poll < pdMS_TO_TICKS(8)) return cancelled;
        last_poll=now;
        if(image_should_stop && image_should_stop())cancelled=1;}
    return cancelled;
}
static int read_exact(void *p,unsigned n){UINT got=0;if(f_read(&file,p,n,&got)!=FR_OK||got!=n){error("SD read/truncated file");return 0;}return 1;}
static unsigned get8(void){uint8_t b=0;read_exact(&b,1);return b;}
static unsigned get16(void){unsigned v=get8();return v|(get8()<<8);}
static uint32_t be32(void){uint8_t b[4];if(!read_exact(b,4))return 0;return ((uint32_t)b[0]<<24)|((uint32_t)b[1]<<16)|((uint32_t)b[2]<<8)|b[3];}
static int seek_to(FSIZE_t pos){if(pos>f_size(&file)||f_lseek(&file,pos)!=FR_OK){error("SD seek failed");return 0;}return 1;}
static int skip(unsigned n){FSIZE_t pos=f_tell(&file);if(n>f_size(&file)-pos){error("truncated chunk");return 0;}return seek_to(pos+n);}
/* Sample the largest centered 2:1 source window at OLED pixel centers. */
static void setup_scale(unsigned w,unsigned h)
{
    sw=w; sh=h;
    unsigned span=w<2*h ? w : 2*h;
    for(unsigned x=0;x<DW;++x)
        sample_x[x]=((w-span)*128U+(2*x+1)*span)/256U;
    for(unsigned y=0;y<DH;++y)
        sample_y[y]=((2*h-span)*64U+(2*y+1)*span)/256U;
    memset(screen_gray,0,sizeof(screen_gray));
}

static unsigned first_sample(const uint16_t *samples,unsigned count,unsigned source)
{
    unsigned lo=0, hi=count;
    while(lo<hi){
        unsigned mid=(lo+hi)/2;
        if(samples[mid]<source) lo=mid+1;
        else hi=mid;
    }
    return lo;
}

static void rectangle(unsigned x,unsigned y,unsigned w,unsigned h,unsigned gray)
{
    unsigned left=first_sample(sample_x,DW,x), right=first_sample(sample_x,DW,x+w);
    unsigned top=first_sample(sample_y,DH,y), bottom=first_sample(sample_y,DH,y+h);
    for(unsigned row=top;row<bottom;++row)
        memset(screen_gray+row*DW+left,gray,right-left);
}

/* Separate silhouettes using a 9x9 local mean and the scene brightness.
 * Rolling sums keep the work proportional to the number of OLED pixels. */
static void pack_video(uint8_t *out)
{
    int columns[DW]={0};
    unsigned total=0;
    for(unsigned i=0;i<sizeof(screen_gray);++i) total+=screen_gray[i];
    int level=(total/sizeof(screen_gray)+128)/2;
    for(int y=0;y<4;++y)
        for(int x=0;x<DW;++x) columns[x]+=screen_gray[y*DW+x];
    memset(out,0,1024);
    for(int y=0;y<DH;++y){
        for(int x=0;x<DW;++x){
            if(y+4<DH) columns[x]+=screen_gray[(y+4)*DW+x];
            if(y>=5) columns[x]-=screen_gray[(y-5)*DW+x];
        }
        int rows=1+(y<4?y:4)+(DH-1-y<4?DH-1-y:4);
        int sum=columns[0]+columns[1]+columns[2]+columns[3];
        for(int x=0;x<DW;++x){
            if(x+4<DW) sum+=columns[x+4];
            if(x>=5) sum-=columns[x-5];
            int n=rows*(1+(x<4?x:4)+(DW-1-x<4?DW-1-x:4));
            const uint8_t *p=screen_gray+y*DW+x;
            int lum=(4*p[0]+p[x>0?-1:0]+p[x+1<DW?1:0]+
                     p[y>0?-DW:0]+p[y+1<DH?DW:0]+4)/8;
            if((7*lum-level)*n>6*sum) out[y/8*DW+x]|=1U<<(y%8);
        }
    }
}

static void pack_screen(uint8_t *out){
    static const uint8_t bayer[16]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};unsigned x,y;
    memset(out,0,1024);
    for(y=0;y<64;y++)for(x=0;x<128;x++)if(screen_gray[y*128+x]>bayer[(y%4)*4+x%4]*16+7)out[y/8*128+x]|=(uint8_t)(1U<<(y%8));
}

/* JPEG按MCU块解码：大图只保留OLED所需的8192个灰度值。 */
static size_t jpeg_input(JDEC *j, uint8_t *buf, size_t n)
{
    (void)j;
    uint32_t pos=f_tell(&file);
    if (pos>=jpeg_end) return 0;
    if (n>jpeg_end-pos) n=jpeg_end-pos;
    if (!buf) return skip((unsigned)n)?n:0;
    UINT got=0;
    if (f_read(&file,buf,(UINT)n,&got)!=FR_OK) failed=1;
    return got;
}
static int jpeg_output(JDEC *j, void *bitmap, JRECT *r)
{
    (void)j;
    unsigned x0=first_sample(sample_x,DW,r->left), x1=first_sample(sample_x,DW,r->right+1U);
    unsigned y0=first_sample(sample_y,DH,r->top), y1=first_sample(sample_y,DH,r->bottom+1U);
    unsigned stride=r->right-r->left+1;
    for(unsigned y=y0;y<y1;++y){
        uint8_t *row=(uint8_t *)bitmap+(sample_y[y]-r->top)*stride;
        for(unsigned x=x0;x<x1;++x) screen_gray[y*DW+x]=row[sample_x[x]-r->left];
    }
    return !poll_back(256);
}
static int decode_jpeg(void)
{
    JRESULT result=jd_prepare(&jpeg,jpeg_input,work.jpeg,sizeof(work.jpeg),NULL);
    if (result!=JDR_OK) return error("Need baseline JPEG");
    if (!jpeg.width || !jpeg.height) return error("JPEG zero dimensions");
    setup_scale(jpeg.width,jpeg.height);
    unsigned scale=0;
    if (kind==5) {
        while (scale<3 && (sw>>(scale+1))>=DW && (sh>>(scale+1))>=DH) ++scale;
        if(scale){
            unsigned w=sw>>scale,h=sh>>scale;
            for(unsigned x=0;x<DW;++x){
                unsigned sx=sample_x[x]>>scale;
                sample_x[x]=sx<w?sx:w-1;
            }
            for(unsigned y=0;y<DH;++y){
                unsigned sy=sample_y[y]>>scale;
                sample_y[y]=sy<h?sy:h-1;
            }
        }
    }
    
    result=jd_decomp(&jpeg,jpeg_output,scale);
    if (cancelled) return -2;
    if (result!=JDR_OK || failed) return error("JPEG decode failed");
    return kind==5 ? 1 : 2;
}

/* PNG：IHDR/PLTE/tRNS解析 + zlib流式解压 + 行反滤波。
 * 包括灰度、RGB、RGBA、索引色、1/2/4/8/16位、Adam7隔行。
 * 内存随行宽受限，不随总高度/原图面积增加。 */
static unsigned png_depth,png_color,png_channels,png_pass,png_interlace;
static unsigned pass_width,pass_height,row_bytes,row_pos,row_number,row_filter,row_current;
static unsigned start_x,start_y,step_x,step_y,trans[3],has_trans;
static uint32_t chunk_left;
static unsigned pal_count;
static int next_pass(void){
    static const unsigned xs[7]={0,4,0,2,0,1,0},ys[7]={0,0,4,0,2,0,1};
    static const unsigned xd[7]={8,8,4,4,2,2,1},yd[7]={8,8,8,4,4,2,2};
    while(png_pass<(png_interlace?7U:1U)){
        start_x=png_interlace?xs[png_pass]:0;start_y=png_interlace?ys[png_pass]:0;
        step_x=png_interlace?xd[png_pass]:1;step_y=png_interlace?yd[png_pass]:1;
        pass_width=sw>start_x?(sw-start_x+step_x-1)/step_x:0;
        pass_height=sh>start_y?(sh-start_y+step_y-1)/step_y:0;
        row_bytes=(unsigned)(((uint64_t)pass_width*png_channels*png_depth+7)/8);
        row_number=row_pos=row_current=0;
        if(row_bytes>PNG_ROW_MAX)return error("PNG scanline exceeds 16384 bytes");
        memset(png_rows,0,2U * sizeof(png_rows[0]));
        if(pass_width&&pass_height)return 1;png_pass++;
    }return 0;
}
static unsigned sample(const uint8_t *row,unsigned component){
    if(png_depth==8)return row[component];
    if(png_depth==16)return (row[component*2]<<8)|row[component*2+1];
    {unsigned bit=component*png_depth;return (row[bit/8]>>(8-png_depth-bit%8))&((1U<<png_depth)-1);}
}
static unsigned paeth(unsigned a,unsigned b,unsigned c){int p=(int)a+(int)b-(int)c;int da=p-(int)a,db=p-(int)b,dc=p-(int)c;if(da<0)da=-da;if(db<0)db=-db;if(dc<0)dc=-dc;return da<=db&&da<=dc?a:db<=dc?b:c;}
static int row_complete(void){
    uint8_t *cur=png_rows[row_current],*prev=png_rows[row_current^1];
    unsigned bpp=(png_channels*png_depth+7)/8,x,y,source_y=start_y+row_number*step_y;
    if(!bpp)bpp=1;
    for(x=0;x<row_bytes;x++){
        unsigned a=x>=bpp?cur[x-bpp]:0,b=prev[x],c=x>=bpp?prev[x-bpp]:0,v=0;
        switch(row_filter){case 0:break;case 1:v=a;break;case 2:v=b;break;case 3:v=(a+b)/2;break;case 4:v=paeth(a,b,c);break;default:return error("PNG invalid row filter");}
        cur[x]=(uint8_t)(cur[x]+v);
    }
    /* 最多遍历128x64目标点，不遍历大图中不需要显示的列。 */
    for(y=0;y<DH;y++)if(sample_y[y]==source_y){
        for(x=0;x<DW;x++){
            unsigned sx=sample_x[x],i,r,g,b,a,max=(1U<<png_depth)-1;
            if(sx<start_x||(sx-start_x)%step_x)continue;i=(sx-start_x)/step_x*png_channels;
            a=max;r=g=b=0;
            if(png_color==3){unsigned idx=sample(cur,i);if(idx>=pal_count)return error("PNG palette index invalid");r=palette[idx][0];g=palette[idx][1];b=palette[idx][2];a=palette[idx][3];max=255;}
            else if(png_color==0||png_color==4){r=g=b=sample(cur,i);if(png_color==4)a=sample(cur,i+1);else if(has_trans&&r==trans[0])a=0;}
            else{r=sample(cur,i);g=sample(cur,i+1);b=sample(cur,i+2);if(png_color==6)a=sample(cur,i+3);else if(has_trans&&r==trans[0]&&g==trans[1]&&b==trans[2])a=0;}
            r=r*255/max;g=g*255/max;b=b*255/max;a=a*255/max;
            screen_gray[y*DW+x]=(uint8_t)(((77*r+150*g+29*b)>>8)*a/255);
        }
    }
    row_current^=1;row_pos=0;
    if(++row_number==pass_height){png_pass++;return next_pass()<0?-1:1;}return 1;
}
static int png_output(const uint8_t *data,size_t n){size_t i;for(i=0;i<n;i++){
    if(png_pass>=(png_interlace?7U:1U))return error("PNG excess raster data");
    if(row_pos==0){row_filter=data[i];row_pos=1;}
    else{png_rows[row_current][row_pos-1]=data[i];if(++row_pos==row_bytes+1&&row_complete()<0)return -1;}
}return 1;}
static int png_input(void){
    while(!chunk_left&&!failed){uint32_t n,type;if(!skip(4))return 0;n=be32();type=be32();if(type==0x49444154U)chunk_left=n;else if(type==0x49454E44U)return 0;else {error("PNG nonconsecutive IDAT");return 0;}}
    if(failed)return 0;
    {unsigned n=chunk_left>512?512:(unsigned)chunk_left;if(!read_exact(work.png.input,n))return 0;chunk_left-=n;return (int)n;}
}
static int decode_png(void){
    uint32_t n,type;unsigned interlace=0;int got_header=0;size_t input_pos=0,input_size=0,dict_pos=0;tinfl_status status;
    has_trans=0;pal_count=0;memset(palette,255,sizeof(palette));
    if(!seek_to(8))return -1;
    for(;;){n=be32();type=be32();if(failed)return -1;
        if(type==0x49484452U){unsigned w,h,compression,filter;if(n!=13||got_header)return error("PNG invalid IHDR");w=be32();h=be32();png_depth=get8();png_color=get8();compression=get8();filter=get8();interlace=get8();
            if(!w||!h||w>65535||h>65535||compression||filter||interlace>1)return error("PNG dimensions/header unsupported");
            if(png_color==0)png_channels=1;else if(png_color==2)png_channels=3;else if(png_color==3)png_channels=1;else if(png_color==4)png_channels=2;else if(png_color==6)png_channels=4;else return error("PNG invalid color type");
            if(png_depth!=1&&png_depth!=2&&png_depth!=4&&png_depth!=8&&png_depth!=16)return error("PNG bit depth invalid");
            if((png_color!=0&&png_color!=3&&png_depth<8)||(png_color==3&&png_depth==16))return error("PNG depth/color invalid");
            setup_scale(w,h);got_header=1;
        }else if(type==0x504C5445U){unsigned i;if(!got_header||n%3||n>768)return error("PNG palette invalid");pal_count=n/3;for(i=0;i<pal_count;i++){palette[i][0]=(uint8_t)get8();palette[i][1]=(uint8_t)get8();palette[i][2]=(uint8_t)get8();palette[i][3]=255;}}
        else if(type==0x74524E53U){unsigned i;if(png_color==3){if(n>pal_count)return error("PNG tRNS invalid");for(i=0;i<n;i++)palette[i][3]=(uint8_t)get8();}else {if((png_color==0&&n!=2)||(png_color==2&&n!=6)||(png_color!=0&&png_color!=2))return error("PNG tRNS invalid");for(i=0;i<n/2;i++){unsigned hi=get8();trans[i]=(hi<<8)|get8();}has_trans=1;}}
        else if(type==0x49444154U){if(!got_header||(png_color==3&&!pal_count))return error("PNG missing header/palette");chunk_left=n;break;}
        else{if(type==0x49454E44U)return error("PNG missing IDAT");if(!skip(n))return -1;}
        if(!skip(4))return -1;
    }
    png_pass=0;png_interlace=interlace;if(next_pass()<0)return -1;tinfl_init(&work.png.inflater);status=TINFL_STATUS_NEEDS_MORE_INPUT;
    do{
        size_t in,out=32768-dict_pos;
        if(input_pos==input_size&&status!=TINFL_STATUS_HAS_MORE_OUTPUT){int amount=png_input();if(amount<=0)return error("PNG zlib data truncated");input_size=(size_t)amount;input_pos=0;}
        in=input_size-input_pos;
        status=tinfl_decompress(&work.png.inflater,work.png.input+input_pos,&in,work.png.dictionary,work.png.dictionary+dict_pos,&out,TINFL_FLAG_PARSE_ZLIB_HEADER|TINFL_FLAG_HAS_MORE_INPUT);
        input_pos+=in;if(png_output(work.png.dictionary+dict_pos,out)<0)return -1;dict_pos=(dict_pos+out)&32767;
        if(poll_back(4096))return -2;if(status<0)return error("PNG zlib corrupt data");
    }while(status!=TINFL_STATUS_DONE);
    if(png_pass!=(png_interlace?7U:1U)||row_pos)return error("PNG raster incomplete");return 2;
}

/* GIF：字典解码仍遍历源像素，但只合成OLED大小的目标画布。
 * 原图几百/几千像素宽均不再触发旧版16384像素画布限制。 */
static unsigned gif_background,gif_disposal,gif_left,gif_top,gif_width,gif_height,gif_delay;
static unsigned gbpos,gblen,bitcount,gif_seen;static uint32_t bits;static int gif_transparent,gif_started;
static uint8_t gif_global_gray[256], gif_local_gray[256];
static const uint8_t *gif_gray;
static void gif_palette(uint8_t *table, unsigned n)
{
    uint8_t rgb[48];
    memset(table,0,256);
    for (unsigned i=0;i<n;) {
        unsigned count=n-i < 16 ? n-i : 16;
        if (!read_exact(rgb,3*count)) return;
        for (unsigned k=0;k<count;++k,++i) {
            uint8_t *p=rgb+3*k;
            table[i]=(77U*p[0]+150U*p[1]+29U*p[2])>>8;
        }
    }
}
static int gif_skip_blocks(void){unsigned n;while(!failed&&(n=get8())!=0)if(!skip(n))return 0;return !failed;}
static int gif_data_byte(void){if(gbpos==gblen){gblen=get8();gbpos=0;if(!gblen||failed)return -1;if(!read_exact(work.gif.block,gblen))return -1;}return work.gif.block[gbpos++];}
static int gif_code(unsigned width){while(bitcount<width){int v=gif_data_byte();if(v<0)return -1;bits|=(uint32_t)v<<bitcount;bitcount+=8;}{int c=(int)(bits&((1U<<width)-1));bits>>=width;bitcount-=width;return c;}}
static int gif_raster(unsigned left,unsigned top,unsigned w,unsigned h,int interlace){
    unsigned minimum=get8(),clear,end,next,width,first=0,x=0,y=0,pass=0;uint32_t produced=0;int old=-1,code;
    unsigned first_x=first_sample(sample_x,DW,left), dx=first_x;
    unsigned y0=first_sample(sample_y,DH,top), y1=first_sample(sample_y,DH,top+1);
    static const unsigned starts[4]={0,4,2,1},steps[4]={8,8,4,2};
    if(minimum<2||minimum>8)return error("GIF LZW code size invalid");clear=1U<<minimum;end=clear+1;next=end+1;width=minimum+1;gbpos=gblen=bitcount=0;bits=0;
    while(!failed){unsigned length=0,cur;code=gif_code(width);if(code<0)return error("GIF LZW truncated");if((unsigned)code==clear){next=end+1;width=minimum+1;old=-1;continue;}if((unsigned)code==end)break;cur=(unsigned)code;
        if(cur>=next){if(cur!=next||old<0)return error("GIF LZW code invalid");work.gif.stack[length++]=(uint8_t)first;cur=(unsigned)old;}
        while(cur>=clear){if(cur>=next||length>=4095)return error("GIF LZW chain invalid");work.gif.stack[length++]=work.gif.suffix[cur];cur=work.gif.prefix[cur];}
        first=cur;work.gif.stack[length++]=(uint8_t)cur;
        while (length) {
            unsigned index=work.gif.stack[--length];
            if (y>=h) return error("GIF excess pixels");
            while (dx<DW && sample_x[dx]==left+x) {
                if ((int)index!=gif_transparent) {
                    for (unsigned row=y0;row<y1;++row)
                        screen_gray[row*DW+dx]=gif_gray[index];
                }
                ++dx;
            }
            ++produced;
            if (++x==w) {
                x=0; dx=first_x;
                if (!interlace) ++y;
                else {
                    y+=steps[pass];
                    while (y>=h && pass<3) y=starts[++pass];
                }
                y0=first_sample(sample_y,DH,top+y);
                y1=first_sample(sample_y,DH,top+y+1);
                if (poll_back(w)) return -2;
            }
        }
        if(old>=0&&next<4096){work.gif.prefix[next]=(uint16_t)old;work.gif.suffix[next++]=(uint8_t)first;if(next==(1U<<width)&&width<12)width++;}old=code;
    }
    gbpos=gblen;if(!gif_skip_blocks()||produced!=(uint64_t)w*h)return error("GIF raster incomplete");return 1;
}
static int next_gif(uint32_t *delay){
    if(!gif_started){unsigned w,h,flags,bg;if(!seek_to(6))return -1;w=get16();h=get16();flags=get8();bg=get8();(void)get8();if(!w||!h)return error("GIF zero dimensions");setup_scale(w,h);memset(gif_global_gray,0,sizeof(gif_global_gray));if(flags&128)gif_palette(gif_global_gray,2U<<(flags&7));gif_background=gif_global_gray[bg];rectangle(0,0,sw,sh,gif_background);gif_disposal=0;gif_started=1;}
    else if(gif_disposal==2)rectangle(gif_left,gif_top,gif_width,gif_height,gif_background);
    else if(gif_disposal==3)memcpy(screen_gray,work.gif.previous,8192);
    gif_disposal=0;gif_transparent=-1;gif_delay=100;
    while(!failed){unsigned marker=get8();if(marker==0x3B)return gif_seen?0:error("GIF contains no frames");
        if(marker==0x21){unsigned label=get8();if(label==0xF9){unsigned flags;if(get8()!=4)return error("GIF GCE size invalid");flags=get8();gif_delay=get16()*10;gif_transparent=(int)get8();if(!(flags&1))gif_transparent=-1;gif_disposal=(flags>>2)&7;if(get8()!=0)return error("GIF GCE terminator invalid");}else if(!gif_skip_blocks())return -1;}
        else if(marker==0x2C){unsigned flags;int result;gif_left=get16();gif_top=get16();gif_width=get16();gif_height=get16();flags=get8();if(!gif_width||!gif_height||gif_left>sw||gif_top>sh||gif_width>sw-gif_left||gif_height>sh-gif_top)return error("GIF frame outside canvas");gif_gray=gif_global_gray;if(flags&128){gif_palette(gif_local_gray,2U<<(flags&7));gif_gray=gif_local_gray;}if(gif_disposal==3)memcpy(work.gif.previous,screen_gray,sizeof(screen_gray));result=gif_raster(gif_left,gif_top,gif_width,gif_height,(flags&64)!=0);if(result<0)return result;gif_seen++;*delay=gif_delay?gif_delay:20;return 1;}
        else return error("GIF marker invalid");if(poll_back(4096))return -2;
    }return -1;
}

/* BMP按目标像素随机读取，保留常用未压缩24/32位格式。 */
static int decode_bmp(void){uint8_t head[54];unsigned width,height,bpp;uint32_t offset,compression,stride;int32_t signed_height;unsigned x,y;
    if(!seek_to(0)||!read_exact(head,54))return -1;
#define LE32(p) ((uint32_t)(p)[0]|((uint32_t)(p)[1]<<8)|((uint32_t)(p)[2]<<16)|((uint32_t)(p)[3]<<24))
    offset=LE32(head+10);width=LE32(head+18);signed_height=(int32_t)LE32(head+22);bpp=head[28]|(head[29]<<8);compression=LE32(head+30);
    if(LE32(head+14)<40||!width||width>65535||!signed_height||signed_height==(-2147483647-1)||compression||(bpp!=24&&bpp!=32))return error("BMP requires uncompressed RGB24/32");
    height=(unsigned)(signed_height<0?-signed_height:signed_height);if(height>65535)return error("BMP dimensions unsupported");setup_scale(width,height);stride=(width*bpp+31)/32*4;
    for(y=0;y<DH;y++)for(x=0;x<DW;x++){unsigned sx=sample_x[x],sy=sample_y[y];uint8_t p[4];uint64_t pos=(uint64_t)offset+(uint64_t)(signed_height>0?height-1-sy:sy)*stride+sx*(bpp/8);if(pos>f_size(&file)||!seek_to((FSIZE_t)pos)||!read_exact(p,bpp/8))return -1;screen_gray[y*DW+x]=(uint8_t)((77U*p[2]+150U*p[1]+29U*p[0])>>8);if(poll_back(64))return -2;}return 2;
}

int SD_DecodeNext(const char *path, uint8_t output[1024], uint32_t *delay_ms,
                  bool (*stop_requested)(void)){
    image_should_stop = stop_requested;
    if (path && image_should_stop && image_should_stop()) return -2;
    int result;uint8_t header[8];
    if(!path){if(opened)(void)f_close(&file);opened=0;active_path[0]=0;return 0;}
    if(!output||!delay_ms)return error("null output buffer");
    if(!opened||strcmp(path,active_path)){
        if(opened)(void)f_close(&file);opened=0;failed=cancelled=0;progress=0;last_poll=xTaskGetTickCount();error_text=NULL;gif_started=gif_seen=0;
        if(strlen(path)>=sizeof(active_path))return error("image path too long");
        if(f_open(&file,path,FA_READ)!=FR_OK)return error("image open failed");opened=1;strcpy(active_path,path);
        if(!read_exact(header,8)||!seek_to(0))return -1;
        if(!memcmp(header,"\x89PNG\r\n\x1a\n",8))kind=1;
        else if(header[0]==0xFF&&header[1]==0xD8)kind=2;
        else if(!memcmp(header,"GIF87a",6)||!memcmp(header,"GIF89a",6))kind=3;
        else if(header[0]=='B'&&header[1]=='M')kind=4;
        else if(!memcmp(header,"RIFF",4) || !memcmp(header+4,"ftyp",4)) {
            kind=5;
            const char *message=SD_VideoOpen(&file,!memcmp(header,"RIFF",4),stop_requested);
            if(message) return !strcmp(message,"cancelled") ? -2 : error(message);
        } else return error("unsupported media");
    }
    *delay_ms=0;
    if(kind==1)result=decode_png();else if(kind==2){jpeg_end=f_size(&file);result=decode_jpeg();}
    else if(kind==5){
        uint32_t pos,size;
        result=SD_VideoNext(&pos,&size,delay_ms);
        if(result==0)return 3;
        if(result==-2)return -2;
        if(result<0 || size<2 || !seek_to(pos))return error("Invalid video frame");
        uint8_t soi[2];
        if(!read_exact(soi,2) || soi[0]!=0xff || soi[1]!=0xd8)return error("Need baseline MJPEG");
        if(!seek_to(pos))return -1;
        jpeg_end=pos+size;
        result=decode_jpeg();
    }else if(kind==3)result=next_gif(delay_ms);else result=decode_bmp();
    if(result>0){
        if(kind==5) pack_video(output);
        else pack_screen(output);
    }
    return cancelled?-2:result;
}
