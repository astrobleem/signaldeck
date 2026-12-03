/* Bounded, streaming gzip/DEFLATE for VGM downloads.
 * RFC 1951 (DEFLATE) and RFC 1952 (gzip). */
#include "vgz.h"
#include <stdlib.h>
#include <string.h>
#ifdef __WATCOMC__
#include <malloc.h>
#define FAR __far
#define ALLOC _fmalloc
#define FREE _ffree
#else
#define FAR
#define ALLOC malloc
#define FREE free
#endif

#define MAXBITS 15
#define WINDOW 32768U
#define MASK (WINDOW - 1U)
#define HEAD_LIMIT 8192U
#define BODY_LIMIT (512UL * 1024UL)

#ifdef __ELKS__
/* Give the standalone ELKS helper its own 32K history. Two objects stay
 * below ia16 GCC's signed per-object size limit. */
static unsigned char window_lo[WINDOW/2], window_hi[WINDOW/2];
#define SLOT(s,i) (*(i < WINDOW/2 ? &window_lo[i] : &window_hi[i-WINDOW/2]))
#else
#define SLOT(s,i) ((s)->window[i])
#endif

struct code {
    unsigned short counts[MAXBITS + 1];
    unsigned short symbol[288];
};

struct stream {
    FILE *in, *out;
    unsigned char FAR *window;
    unsigned long total, limit, crc, read;
    unsigned bits, count, used;
    int bad;
    unsigned char pending[256];
};

static unsigned long crc_byte(unsigned long crc, unsigned c)
{
    static const unsigned long t[16] = {
        0UL, 0x1db71064UL, 0x3b6e20c8UL, 0x26d930acUL,
        0x76dc4190UL, 0x6b6b51f4UL, 0x4db26158UL, 0x5005713cUL,
        0xedb88320UL, 0xf00f9344UL, 0xd6d6a3e8UL, 0xcb61b38cUL,
        0x9b64c2b0UL, 0x86d3d2d4UL, 0xa00ae278UL, 0xbdbdf21cUL
    };
    crc ^= c;
    crc = (crc >> 4) ^ t[crc & 15];
    return (crc >> 4) ^ t[crc & 15];
}

static int byte_in(struct stream *s)
{
    if (s->read == BODY_LIMIT)
        return EOF;
    ++s->read;
    return fgetc(s->in);
}

static unsigned take(struct stream *s, unsigned n)
{
    unsigned got=0, result=0;
    /* Retain only the unused bits of the current byte. No shift by
     * a 16-bit word: deflate requests at most thirteen bits here. */
    while (got<n) {
        unsigned k;
        if (!s->count) {
            int c=byte_in(s);
            if (c==EOF) { s->bad=1; return 0; }
            s->bits=(unsigned)c;
            s->count=8;
        }
        k=n-got<s->count?n-got:s->count;
        result|=(s->bits&((1U<<k)-1U))<<got;
        s->bits>>=k;
        s->count-=k;
        got+=k;
    }
    return result;
}

static int head_byte(struct stream *s, unsigned long *crc)
{
    int c;
    if (s->read >= HEAD_LIMIT)
        return EOF;
    c = byte_in(s);
    if (c != EOF)
        *crc = crc_byte(*crc, (unsigned)c);
    return c;
}

static int header(struct stream *s)
{
    unsigned long crc = 0xffffffffUL;
    int i, n, lo, hi, flags, c;
    if (head_byte(s,&crc)!=0x1f || head_byte(s,&crc)!=0x8b ||
        head_byte(s,&crc)!=8)
        return -1;
    flags=head_byte(s,&crc);
    if (flags==EOF || (flags&0xe0))
        return -1;
    for (i=0;i<6;++i)
        if (head_byte(s,&crc)==EOF)
            return -1;
    if (flags&4) {
        lo=head_byte(s,&crc); hi=head_byte(s,&crc);
        if (lo==EOF || hi==EOF || hi>=32)
            return -1;
        n=lo+(hi<<8);
        while (n--)
            if (head_byte(s,&crc)==EOF)
                return -1;
    }
    for (i=8;i<=16;i<<=1)
        if (flags&i) {
            do c=head_byte(s,&crc); while(c>0);
            if (c==EOF) return -1;
        }
    if (flags&2) {
        lo=byte_in(s); hi=byte_in(s);
        if (lo==EOF || hi==EOF ||
            ((crc ^ 0xffffffffUL) & 0xffffUL)!=(unsigned)lo+((unsigned)hi<<8))
            return -1;
    }
    return 0;
}

static int put_byte(struct stream *s, unsigned char c)
{
    if (s->total >= s->limit)
        return -1;
    SLOT(s,((unsigned)s->total & MASK))=c;
    s->pending[s->used++]=c;
    s->crc=crc_byte(s->crc,c);
    ++s->total;
    if (s->used==sizeof s->pending) {
        if (fwrite((const char *)s->pending,1,s->used,s->out)!=(int)s->used)
            return -1;
        s->used=0;
    }
    return 0;
}

/* A complete tree has no unused codes. The lit/dist trees may instead
 * be a single one-bit symbol. A wholly absent dist tree is allowed until
 * the first backward copy tries to use it. */
static int build(struct code *c, const unsigned char *len, unsigned n,
                 int kind)
{
    unsigned short pos[MAXBITS+1];
    unsigned i, b, live;
    long space=1;
    memset(c->counts,0,sizeof c->counts);
    for (i=0;i<n;++i) {
        if (len[i]>MAXBITS) return -1;
        ++c->counts[len[i]];
    }
    live=n-c->counts[0];
    if (!live)
        return kind==2 ? 0 : -1;
    for (b=1;b<=MAXBITS;++b) {
        space=space*2-c->counts[b];
        if (space<0) return -1;
    }
    if (space && (!kind || live!=1 || c->counts[1]!=1))
        return -1;
    pos[1]=0;
    for (b=1;b<MAXBITS;++b)
        pos[b+1]=pos[b]+c->counts[b];
    for (i=0;i<n;++i)
        if (len[i]) c->symbol[pos[len[i]]++]=(unsigned short)i;
    return 0;
}

static int decode(struct stream *s, const struct code *c)
{
    unsigned len, first=0, index=0, value=0, n;
    for (len=1;len<=MAXBITS;++len) {
        value=(value<<1)|take(s,1);
        if (s->bad) return -1;
        n=c->counts[len];
        if (value>=first && value-first<n)
            return c->symbol[index+value-first];
        index+=n;
        first=(first+n)<<1;
    }
    return -1;
}

static int trees(struct stream *s, struct code *literal, struct code *dist,
                 int fixed)
{
    struct code sizes;
    unsigned char len[320], spec[19];
    static const unsigned char order[19] = {
        16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
    };
    unsigned i,nlit,ndist,ncodes,n,v;
    int sym;
    if (fixed) {
        for (i=0;i<288;++i)
            len[i]=(unsigned char)(i<144?8:i<256?9:i<280?7:8);
        memset(len+288,5,32);
        return build(literal,len,288,1) || build(dist,len+288,32,2) ? -1 : 0;
    }
    nlit=257+take(s,5); ndist=1+take(s,5); ncodes=4+take(s,4);
    if (s->bad || nlit>286 || ndist>32) return -1;
    memset(spec,0,sizeof spec);
    for (i=0;i<ncodes;++i)
        spec[order[i]]=(unsigned char)take(s,3);
    if (s->bad || build(&sizes,spec,19,0)) return -1;
    for (i=0;i<nlit+ndist;) {
        sym=decode(s,&sizes);
        if (sym<0) return -1;
        if (sym<16) {
            len[i++]=(unsigned char)sym;
            continue;
        }
        v=0;
        if (sym==16) {
            if (!i) return -1;
            v=len[i-1]; n=3+take(s,2);
        } else if (sym==17) n=3+take(s,3);
        else n=11+take(s,7);
        if (s->bad || n>nlit+ndist-i) return -1;
        while(n--) len[i++]=(unsigned char)v;
    }
    if (!len[256]) return -1;
    return build(literal,len,nlit,1) || build(dist,len+nlit,ndist,2) ? -1 : 0;
}

static int deflate(struct stream *s)
{
    static const unsigned short lengths[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,
        131,163,195,227,258
    };
    static const unsigned short distances[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
        1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    struct code literal, distance;
    unsigned final,type,n,d,i,j;
    int c, token;
    do {
        final=take(s,1); type=take(s,2);
        if (s->bad || type==3) return -1;
        if (!type) {
            int lo,hi,inv_lo,inv_hi;
            s->count=0;
            lo=byte_in(s); hi=byte_in(s); inv_lo=byte_in(s); inv_hi=byte_in(s);
            if (lo==EOF || hi==EOF || inv_lo!=(lo^255) || inv_hi!=(hi^255))
                return -1;
            n=(unsigned)lo|((unsigned)hi<<8);
            if (n>s->limit-s->total) return -1;
            while(n--) {
                c=byte_in(s);
                if (c==EOF || put_byte(s,(unsigned char)c)) return -1;
            }
            continue;
        }
        if (trees(s,&literal,&distance,type==1)) return -1;
        for (;;) {
            token=decode(s,&literal);
            if (token<0 || token>285) return -1;
            if (token<256) {
                if (put_byte(s,(unsigned char)token)) return -1;
                continue;
            }
            if (token==256) break;
            i=(unsigned)(token-257);
            n=lengths[i]+take(s,i<8||i==28?0:(i-4)/4);
            token=decode(s,&distance);
            if (token<0 || token>=30 || s->bad) return -1;
            j=(unsigned)token;
            d=distances[j]+take(s,j<4?0:(j-2)/2);
            if (s->bad || d>s->total || n>s->limit-s->total) return -1;
            while(n--) {
                c=SLOT(s,((unsigned)(s->total-d)&MASK));
                if (put_byte(s,(unsigned char)c)) return -1;
            }
        }
    } while (!final);
    return 0;
}

int vgz_unpack(FILE *in, FILE *out, unsigned long limit)
{
    struct stream s;
    unsigned i;
    unsigned long crc=0,size=0;
    int c, ok=-1;
    if (!in || !out || !limit || limit>BODY_LIMIT)
        return -1;
    memset(&s,0,sizeof s);
    s.in=in; s.out=out; s.limit=limit; s.crc=0xffffffffUL;
    if (header(&s)) return -1;
#ifndef __ELKS__
    s.window=ALLOC(WINDOW);
    if (!s.window) return -1;
#endif
    if (deflate(&s)) goto done;
    for (i=0;i<8;++i) {
        c=byte_in(&s);
        if (c==EOF) goto done;
        if (i<4) crc|=(unsigned long)c<<(i*8);
        else size|=(unsigned long)c<<((i-4)*8);
    }
    /* Do not accept concatenated members or unverified trailing data. */
    if (crc!=(s.crc^0xffffffffUL) || size!=s.total ||
        fgetc(in)!=EOF || ferror(in))
        goto done;
    if (s.used && fwrite((const char *)s.pending,1,s.used,out)!=(int)s.used)
        goto done;
    if (!fflush(out)) ok=0;
done:
#ifndef __ELKS__
    FREE(s.window);
#endif
    return ok;
}
