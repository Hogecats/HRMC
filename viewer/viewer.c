/* HRMC - MSX-DOS 1/2 SCREEN 5/7 raster-palette viewer. SDCC 4.5, __sdcccall(1). */
#include <stdint.h>
#include <string.h>
#include "lzsc_decode_ram.h"

#define U8ADDR(a) (*(volatile uint8_t *)(a))
#define CLIKSW U8ADDR(0xF3DB)
#define RG0SAV U8ADDR(0xF3DF)
#define RG1SAV U8ADDR(0xF3E0)
#define RG7SAV U8ADDR(0xF3E6)
#define RG8SAV U8ADDR(0xFFE7)
#define RG9SAV U8ADDR(0xFFE8)
#define RG23SAV U8ADDR(0xFFF6)
#define ACPAGE U8ADDR(0xFAF6)
#define DPPAGE U8ADDR(0xFAF5)
#define MODE   U8ADDR(0xFAFC)
#define SCRMOD U8ADDR(0xFCAF)

#define BLOCK_BYTES 8192u
#define TABLE_SIZE 665u
#define HEADER_BYTES 17u
#define MAX_PATTERNS 64u
#define MAX_FILES 256u

#define ERR_OPEN  1
#define ERR_SIZE  2
#define ERR_READ  3
#define ERR_TABLE 4
#define LOAD_CANCELLED 5

#define KEY_NONE 0
#define KEY_PREV 1
#define KEY_NEXT 2
#define KEY_QUIT 3

extern uint8_t bdos(uint16_t function, const void *arg) __sdcccall(1);
extern uint16_t bdos_read_block(uint16_t bytes, const void *arg) __sdcccall(1);
extern uint8_t bios_read(uint16_t address) __sdcccall(1);
extern void bios_mode(uint8_t mode) __sdcccall(1);
extern void bios_reg(uint16_t reg_value) __sdcccall(1);
extern void bios_vram_copy(const uint8_t *src, uint16_t address, uint16_t bytes) __sdcccall(1);
extern void bios_clear_keys(void) __sdcccall(1);
extern void bios_wait_irq(void) __sdcccall(1);
extern uint8_t raster_show(void) __sdcccall(1);
extern uint8_t poll_keys(void) __sdcccall(1);
extern void reset_palette(void) __sdcccall(1);
extern void loading_palette(const uint8_t *pal) __sdcccall(1);

/* The assembly routine consumes the two tables directly. */
uint8_t palette_tables[2][TABLE_SIZE];
uint8_t palette_first[2],palette_count;
static uint8_t fcb[37];
static uint8_t patterns[MAX_PATTERNS][12];
static uint8_t files[MAX_FILES][12];
/* Shared with raster.s. A held navigation key cannot repeat across reloads. */
uint8_t nav_enabled,nav_lock;
uint8_t hud_scroll,hud_lock,hud_forced,hud_y;
uint8_t interlaced;
static uint8_t screen_mode,fields,video_standard;
static uint16_t page_stride;
static uint8_t have_image;
static uint16_t font_base;
static uint8_t load_action;
static uint8_t decodebuf[LZSC_RAM_BUFSIZE];
static uint8_t linebuf[256];
uint8_t diskbuf[BLOCK_BYTES];
static uint16_t image_colors;
static uint16_t stride,stored[2],field_lines[2],field_top[2],xbyte;

static void reg(uint8_t index,uint8_t value)
{
    bios_reg(((uint16_t)value<<8)|index);
}

static void msg(const char *s)
{
    bdos(9,s);
}

static uint8_t upper(uint8_t c)
{
    if(c>='a' && c<='z')c-=32;
    return c;
}

static uint8_t sep(uint8_t c)
{
    return c==' ' || c=='\t' || c=='\r';
}

/* Parse and preserve the entire DOS command tail before any BDOS calls.
 * Each entry is a drive byte followed by the padded 8.3 name.
 * Expand * to question marks; no directory path or quoting. */
static uint8_t filenames(const uint8_t *p,uint8_t n)
{
    uint8_t count=0,i,c,k,ext;
    uint8_t *name;

    if(n>127)return 0;
    while(n){
        while(n && sep(*p)){p++;n--;}
        if(!n)break;
        if(count>=MAX_PATTERNS)return 0;
        name=patterns[count];
        name[0]=0;
        for(i=1;i<12;i++)name[i]=' ';
        k=ext=0;
        if(n>=2 && p[1]==':'){
            c=upper(*p);
            if(c<'A' || c>'Z')return 0;
            name[0]=c-'A'+1;
            p+=2;n-=2;
        }
        while(n && !sep(*p)){
            c=upper(*p++);n--;
            if(c=='.'){
                if(ext || !k)return 0;
                ext=1;k=0;
                continue;
            }
            if(c<33 || c>126 || c==':' || c=='/' || c=='\\' ||
               c=='"' || c=='<' || c=='>' ||
               c=='|' || c=='+' || c=='=' || c==';' || c==',' ||
               c=='[' || c==']')return 0;
            if(c=='*'){
                /* In DOS 8.3 syntax * consumes the rest of this component. */
                while(k<(ext?3:8))name[(ext?9:1)+k++]='?';
                while(n && !sep(*p) && *p!='.'){p++;n--;}
                continue;
            }
            if(k>=(ext?3:8))return 0;
            name[(ext?9:1)+k++]=c;
        }
        if(name[1]==' ')return 0;
        count++;
    }
    return count;
}

/* Sort each wildcard expansion, keeping command-line argument order.
 * A padded 8.3 comparison gives normal ASCII filename ordering. */
static uint8_t name_gt(const uint8_t *a,const uint8_t *b)
{
    uint8_t i;
    for(i=1;i<12;i++){
        if(a[i]!=b[i])return a[i]>b[i];
    }
    return a[0]>b[0];
}

static void sort_files(uint16_t first,uint16_t end)
{
    uint16_t i,j;
    uint8_t k,t[12];
    for(i=first+1;i<end;i++){
        for(k=0;k<12;k++)t[k]=files[i][k];
        for(j=i;j>first && name_gt(files[j-1],t);j--)
            for(k=0;k<12;k++)files[j][k]=files[j-1][k];
        for(k=0;k<12;k++)files[j][k]=t[k];
    }
}

/* Return 0 on success; 1 unmatched wildcard; 2 list full.
 * Do all searches before opening files or switching the video mode. */
static uint8_t expand_filenames(uint8_t num,uint16_t *total)
{
    uint8_t i,k,wild,status;
    uint16_t n=0,first;
    for(i=0;i<num;i++){
        wild=0;
        for(k=1;k<12;k++)if(patterns[i][k]=='?')wild=1;
        if(!wild){
            if(n>=MAX_FILES)return 2;
            for(k=0;k<12;k++)files[n][k]=patterns[i][k];
            n++;
            continue;
        }
        first=n;
        for(k=0;k<37;k++)fcb[k]=0;
        for(k=0;k<12;k++)fcb[k]=patterns[i][k];
        bdos(0x1A,diskbuf);
        status=bdos(0x11,fcb);
        while(status==0){
            if(n>=MAX_FILES){
                bdos(0x1A,(void *)0x0080);
                return 2;
            }
            /* DOS1/2 FCB search result begins with the drive and 8.3 name. */
            files[n][0]=diskbuf[0];
            for(k=1;k<12;k++)files[n][k]=diskbuf[k]&0x7f;
            n++;
            status=bdos(0x12,0);
        }
        bdos(0x1A,(void *)0x0080);
        if(n==first)return 1;
        sort_files(first,n);
    }
    *total=n;
    return 0;
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)p[0]|((uint16_t)p[1]<<8);
}

static uint32_t file_length(void)
{
    return (uint32_t)get16(fcb+16)|((uint32_t)get16(fcb+18)<<16);
}

static void rewind_file(void)
{
    /* Random block access: one-byte records, 32bit byte offset. */
    fcb[12]=fcb[13]=fcb[32]=0;
    fcb[14]=1;fcb[15]=0;
    fcb[33]=fcb[34]=fcb[35]=fcb[36]=0;
}

static uint8_t open_picture(uint16_t index)
{
    uint8_t i,f,start,format,il,nfields,new_mode,err=ERR_SIZE;
    uint16_t w,h,y,local,raw,pitch,maxh;
    uint32_t length;
    for(i=0;i<37;i++)fcb[i]=0;
    for(i=0;i<12;i++)fcb[i]=files[index][i];
    if(bdos(0x0F,fcb))return ERR_OPEN;
    length=file_length();
    rewind_file();
    if(length<HEADER_BYTES)goto fail;
    bdos(0x1A,diskbuf);
    if(bdos_read_block(HEADER_BYTES,fcb)!=HEADER_BYTES){err=ERR_READ;goto fail;}
    if(diskbuf[0]!='H' || diskbuf[1]!='M' || diskbuf[2]!='C' || diskbuf[3]!='1')goto fail;
    format=diskbuf[14];
    if(format!=0x50 && format!=0x51 && format!=0x70 && format!=0x71)goto fail;
    il=format&1;
    nfields=il?2:1;
    new_mode=format>>4;
    pitch=new_mode==5?128:256;
    maxh=il?424:212;
    w=get16(diskbuf+4);h=get16(diskbuf+6);
    image_colors=get16(diskbuf+12);
    start=diskbuf[15];palette_count=diskbuf[16];
    if(start>=212 || palette_count>211)goto fail;
    if(!w || w>pitch*2 || !h || h>maxh || !image_colors || image_colors>512)goto fail;
    stride=(w+1)/2;
    xbyte=(pitch-stride)/2;
    y=(maxh-h)/2;
    stored[1]=0;
    if(!il && get16(diskbuf+10))goto fail;
    for(f=0;f<nfields;f++){
        local=il?(f^(y&1)):0;
        field_lines[f]=il?(h+1-local)/2:h;
        field_top[f]=il?(y+local)/2:y;
        if(palette_count && ((uint16_t)start+palette_count>=field_lines[f] || !(field_top[f]+start)))goto fail;
        palette_first[f]=(uint8_t)(field_top[f]+start);
        raw=stride*field_lines[f];
        stored[f]=get16(diskbuf+8+2*f);
        if(stored[f]>raw || (!stored[f] && raw))goto fail;
    }
    if(length>(uint32_t)(HEADER_BYTES+(uint16_t)nfields*(32u+3u*palette_count))+stored[0]+stored[1])goto fail;
    screen_mode=new_mode;
    interlaced=il;
    fields=nfields;
    page_stride=pitch;
    hud_y=screen_mode==5?240:248;
    if(hud_scroll)hud_scroll=hud_y;
    bdos(0x1A,(void *)0x0080);
    return 0;
fail:
    bdos(0x10,fcb);
    bdos(0x1A,(void *)0x0080);
    return err;
}

/* Output cursor for one physical field. */
static uint16_t vram_off,row_pos;

static void clear_lines(uint16_t first,uint16_t count)
{
    uint16_t n;
    while(count){
        n=count>16?16:count;
        bios_vram_copy(decodebuf,first*page_stride,n*page_stride);
        first+=n;count-=n;
    }
}

static void begin_field(uint8_t f)
{
    ACPAGE=f;
    vram_off=field_top[f]*page_stride;
    row_pos=0;
    if(stride!=page_stride)memset(linebuf,0,sizeof linebuf);
}

/* Decode chunks do not necessarily end on row boundaries.
 * Full-width data uses the direct BIOS block transfer fast path. */
static void emit_pixels(const uint8_t *p,uint16_t n)
{
    uint16_t take;
    if(stride==page_stride){
        bios_vram_copy(p,vram_off,n);
        have_image=1;
        vram_off+=n;
        return;
    }
    while(n){
        take=stride-row_pos;
        if(take>n)take=n;
        memcpy(linebuf+xbyte+row_pos,p,take);
        row_pos+=take;p+=take;n-=take;
        if(row_pos==stride){
            bios_vram_copy(linebuf,vram_off,page_stride);
            have_image=1;
            vram_off+=page_stride;row_pos=0;
        }
    }
}

/* The same NEWKEY edge/lock logic is used during loading and raster display.
 * Check just before/after each blocking disk read, never inside BDOS. */
static uint8_t load_cancelled(void)
{
    load_action=poll_keys();
    return load_action!=KEY_NONE;
}

static uint8_t read_bytes(uint8_t *p,uint16_t n)
{
    if(load_cancelled())return 0;
    bdos(0x1A,p);
    if(bdos_read_block(n,fcb)!=n)return 0;
    return !load_cancelled();
}

static uint8_t load_field(uint8_t f)
{
    uint16_t raw=stride*field_lines[f],left=stored[f];
    uint16_t n,avail,used,fill,produced=0;
    const uint8_t *p,*end;
    begin_field(f);
    if(!raw)return 1;
    if(left==raw){
        while(left){
            n=left>BLOCK_BYTES?BLOCK_BYTES:left;
            if(!read_bytes(diskbuf,n))return 0;
            emit_pixels(diskbuf,n);left-=n;
        }
        return row_pos==0;
    }

    /* DOS reads a sliding RAM input buffer. Decoder state (including flags)
     * is retained while unread bytes are moved and more data is appended. */
    lzsc_ram_set_buf(decodebuf);
    lzsc_ram_start_decode(diskbuf,raw);
    avail=0;p=diskbuf;
    while(produced<raw){
        if(avail<LZSC_RAM_INPUT_MAX && left){
            if(avail && p!=diskbuf)memmove(diskbuf,p,avail);
            p=diskbuf;
            fill=BLOCK_BYTES-avail;
            if(fill>left)fill=left;
            if(!read_bytes(diskbuf+avail,fill))return 0;
            avail+=fill;left-=fill;
            lzsc_ram_set_src(p);
        }
        /* Valid streams do not need padding. For broken/truncated streams,
         * contain any speculative read within safely allocated RAM. */
        if(!left && avail<LZSC_RAM_INPUT_MAX){
            if(p!=diskbuf)memmove(diskbuf,p,avail);
            p=diskbuf;
            memset(diskbuf+avail,0,LZSC_RAM_INPUT_MAX-avail);
            lzsc_ram_set_src(p);
        }
        n=lzsc_ram_decode();
        end=lzsc_ram_get_src();
        if(end<p || end>p+avail || !n || n>raw-produced)return 0;
        used=(uint16_t)(end-p);
        avail-=used;p=end;
        emit_pixels(decodebuf,n);
        produced+=n;
    }
    return !left && !avail && !row_pos;
}

static uint8_t tables_valid(void)
{
    uint8_t f;
    uint16_t i;
    for(f=0;f<fields;f++){
        if(palette_count && palette_tables[f][32]!=15)return 0; /* first-line spare is always 15 */
        for(i=0;i<32;i+=2)
            if((palette_tables[f][i]&0x88) ||
               (palette_tables[f][i+1]&0xF8))return 0;
        for(i=32;i<32u+3u*palette_count;i+=3)
            if(palette_tables[f][i]>=16 ||
               (palette_tables[f][i+1]&0x88) ||
               (palette_tables[f][i+2]&0xF8))return 0;
    }
    return 1;
}

/* Display partial VRAM contents while DOS reads the two field streams.
 * Both pages start black, so no remnants of the preceding picture are shown.
 * Palette RAM is shared by the two fields; use a fixed four-level grayscale.
 * EO=1 and R#2=odd select the VDP's automatic interlace page flipping. */
static const uint8_t gray_palette[32]={
    /* 4-bit gray levels 0,3,6,9 -> V9938 3-bit levels 0,1,3,4. */
    0x00,0,0x00,0,0x00,0,0x00,0,
    0x11,1,0x11,1,0x11,1,0x11,1,
    0x33,3,0x33,3,0x33,3,0x33,3,
    0x44,4,0x44,4,0x44,4,0x44,4
};
/* Compose a short 8.3 filename plus state and compact help. At most 62 chars,
 * leaving a blank character cell at each edge. BIOS CGTABL is the 8x8 ROM font. */
static void draw_hud(uint16_t index,uint8_t err,uint8_t loading)
{
    char text[63],*out=text;
    const uint8_t *name=files[index];
    const char *state,*help=screen_mode==5?"</BS:PREV >/SP:NEXT RET Q:QUIT":"  </BS:PREV >/SP:NEXT RET:INFO Q:QUIT";
    uint8_t i,n,f,row,bits,bit,cap=screen_mode==5?30:62;
    uint8_t hud_lines=256-hud_y;
    uint16_t g,j,x;
    if(name[0]){*out++='A'+name[0]-1;*out++=':';}
    for(i=1;i<9 && name[i]!=' ';i++)*out++=name[i];
    if(name[9]!=' '){
        *out++='.';
        for(i=9;i<12 && name[i]!=' ';i++)*out++=name[i];
    }
    *out++=' ';
    switch(err){
    case ERR_OPEN: state="OPEN ERROR";break;
    case ERR_SIZE: state="BAD HEADER";break;
    case ERR_READ: state="READ ERROR";break;
    case ERR_TABLE: state="BAD PALETTE";break;
    default: state=loading?"LOADING":"";break;
    }
    while(*state && out<text+cap)*out++=*state++;
    if(!err && !loading){
        /* Header count (1..512), no VRAM scan or printf. */
        uint16_t value=image_colors;
        if(value>=100)*out++='0'+value/100;
        if(value>=10)*out++='0'+(value/10)%10;
        *out++='0'+value%10;
        state=" COLORS";
        while(*state && out<text+cap)*out++=*state++;
    }
    if(screen_mode==5){
        while(out<text+cap)*out++=' ';
        while(*help && out<text+2*cap)*out++=*help++;
    }else while(*help && out<text+cap)*out++=*help++;
    n=(uint8_t)(out-text);
    memset(decodebuf,0,(uint16_t)hud_lines*page_stride);
    for(i=0;i<n;i++){
        g=font_base+((uint16_t)(uint8_t)text[i]<<3);
        x=4+(uint16_t)(i%cap)*4;
        for(row=0;row<8;row++){
            bits=bios_read(g+row);
            j=((uint16_t)(i/cap)*8+row)*page_stride+x;
            for(bit=0;bit<4;bit++){
                uint8_t v=0;
                if(bits&0x80)v=0xf0;
                if(bits&0x40)v|=0x0f;
                decodebuf[j+bit]=v;
                bits<<=2;
            }
        }
    }
    for(f=0;f<fields;f++){
        ACPAGE=f;
        bios_vram_copy(decodebuf,(uint16_t)hud_y*page_stride,(uint16_t)hud_lines*page_stride);
    }
}

static void set_pages(void)
{
    reg(2,interlaced?0x3f:0x1f);
    reg(9,video_standard|0x80|(interlaced?0x0c:0));
}

static void begin_loading_preview(uint16_t index)
{
    uint8_t f;
    if(SCRMOD!=screen_mode)bios_mode(screen_mode);
    reg(1,(RG1SAV&0xbf)|0x20);
    reg(0,RG0SAV&0xcf);
    reg(7,0);
    reg(8,(RG8SAV&8)|0x22);
    reg(13,0);
    reg(23,0);
    DPPAGE=0;
    ACPAGE=0;
    memset(decodebuf,0,4096);
    for(f=0;f<fields;f++){
        ACPAGE=f;
        clear_lines(0,212);
    }
    draw_hud(index,0,1);
    loading_palette(gray_palette);
    set_pages();
    reg(23,hud_y);             /* always show the HUD while loading */
    reg(1,RG1SAV|0x40);
}

static void stop_preview(void)
{
    reg(1,RG1SAV&0xbf);
    reg(9,RG9SAV&0xfb);
}

/* Keep automatic page alternation; switch from the loading palette to raster
 * palettes at a fresh VBlank. */
static void prepare_raster(void)
{
    reg(0,RG0SAV&0xcf);
    set_pages();
    reg(23,hud_forced?hud_y:hud_scroll);
    reg(19,0);
    reg(15,0);
    DPPAGE=0;
    ACPAGE=0;
}

/* No usable pixels/palette: keep automatic interlace + fixed gray palette.
 * The HUD is always visible here so the user can read the error and navigate. */
static uint8_t wait_error_key(void)
{
    uint8_t key;
    do{
        key=poll_keys();
        if(!key)bios_wait_irq();
    }while(!key);
    return key;
}

/* 0 = success; separate canceled loads from real I/O/format failures. */
static uint8_t load_picture(void)
{
    uint8_t f;
    load_action=KEY_NONE;
    for(f=0;f<fields;f++)
        if(!read_bytes(palette_tables[f],32u+3u*palette_count))
            return load_action?LOAD_CANCELLED:ERR_READ;
    if(!tables_valid())return ERR_TABLE;
    for(f=0;f<fields;f++){
        if(load_cancelled())return LOAD_CANCELLED;
        if(!load_field(f))return load_action?LOAD_CANCELLED:ERR_READ;
    }
    /* Catch a key pressed during the last decode/VRAM copy as well. */
    return load_cancelled()?LOAD_CANCELLED:0;
}


void main(void)
{
    uint8_t old_mode,old_r7,old_r8,old_r9,old_r23,old_dppage,old_acpage;
    uint8_t num,key,err,old_click;
    uint16_t count,index=0;

    num=filenames((const uint8_t *)0x0081,U8ADDR(0x0080));
    if(!num){
        msg("HRMC Viewer Ver.0.2 - High Resolution & Multi-Color\r\nUsage: HRMC [d:]file.hmc [file2.hmc ...]\r\n$");
        return;
    }
    if(!bios_read(0x002D) || !(MODE&4)){
        msg("MSX2 or later with 128KB VRAM required.\r\n$");
        return;
    }
    old_mode=SCRMOD;
    if(old_mode>1){
        msg("Run from a DOS text screen.\r\n$");
        return;
    }
    err=expand_filenames(num,&count);
    if(err){
        if(err==1)msg("Wildcard matched no files.\r\n$");
        else msg("Too many files (maximum 256).\r\n$");
        return;
    }
    nav_enabled=count>1;
    nav_lock=1;                  /* suppress a key already held at launch */
    screen_mode=7;
    interlaced=1;
    fields=2;
    page_stride=256;
    hud_y=248;
    hud_scroll=hud_y;
    hud_lock=1;
    hud_forced=0;
    (void)poll_keys();           /* arm immediately if all nav keys are up */
    font_base=bios_read(0x0004);
    font_base|=(uint16_t)bios_read(0x0005)<<8;

    old_click=CLIKSW;
    CLIKSW=0;                 /* disable BIOS key-click timing loop */
    old_r7=RG7SAV;
    old_r8=RG8SAV;
    old_r9=RG9SAV;
    old_r23=RG23SAV;
    old_dppage=DPPAGE;
    old_acpage=ACPAGE;
    msg("HRMC: Loading image. LEFT/BS: prev, RIGHT/SPACE: next, RET: info, Q: exit.\r\n$");

    video_standard=old_r9&2;

    for(;;){
        hud_forced=0;
        have_image=0;
        load_action=KEY_NONE;
        err=open_picture(index);
        begin_loading_preview(index);
        if(!err){
            err=load_picture();
            bdos(0x10,fcb);
            bdos(0x1A,(void *)0x0080);
        }

        if(err==LOAD_CANCELLED){
            key=load_action;
        }else{
            /* The file is closed. Preserve all VRAM bytes already transferred.
             * The status text uses the decoder buffer only after loading stops. */
            draw_hud(index,err,0);
            if(err && !have_image){
                key=wait_error_key();
            }else{
                /* Read error after a usable block: same raster as a full image.
                 * Show the error initially, even if the normal HUD was off. */
                hud_forced=err!=0;
                prepare_raster();
                key=raster_show();
            }
        }
        stop_preview();
        if(key==KEY_QUIT)break;
        if(key==KEY_PREV)index=index==0?count-1:index-1;
        else if(key==KEY_NEXT)index=index+1==count?0:index+1;
        else break;
    }

    /* Screen contents were overwritten. Rebuild the DOS text screen.
     * CHGMOD does not restore palette; use a standard MSX2 palette.
     */
    DPPAGE=0;
    ACPAGE=0;
    reg(9,old_r9);
    bios_mode(old_mode);
    reg(7,old_r7);
    reg(8,old_r8);
    reg(9,old_r9);
    reg(23,old_r23);
    DPPAGE=old_dppage;
    ACPAGE=old_acpage;
    reset_palette();
    reg(1,RG1SAV|0x40);
    bios_clear_keys();
    CLIKSW=old_click;
}
