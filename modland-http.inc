/* Use a single bounded plain-HTTP GET. No redirect, auth or proxy: these
 * links always stay under the selected archive root. Spool to an exclusive
 * 8.3 temp file rather than allocate a whole response on an 8088. */
static unsigned long mod_seconds(void)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    return (unsigned long)now.tv_sec;
}

static int mod_ready(int fd, int writing, unsigned long until)
{
    struct timeval tv;
    fd_set set;
    int n;
    while ((long)(until - mod_seconds()) > 0) {
        FD_ZERO(&set);
        FD_SET(fd, &set);
        tv.tv_sec = 1;
        tv.tv_usec = 0;
        n = select(fd+1, writing ? NULL : &set, writing ? &set : NULL, NULL, &tv);
        if (n > 0) return 1;
        if (n < 0 && errno != EINTR) return 0;
    }
    return 0;
}

static int mod_read(int fd, void *p, unsigned n, unsigned long until)
{
    int r;
    while (mod_ready(fd, 0, until)) {
        r = read(fd,p,n);
        if (r >= 0 || (errno != EAGAIN && errno != EINTR)) return r;
    }
    return -1;
}

static int mod_request(int socket, const char *request, unsigned long until)
{
    unsigned n = strlen(request);
    int r;
    while (n && mod_ready(socket,1,until)) {
        r = write(socket,request,n);
        if (r < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (r <= 0) return 0;
        request += r;
        n -= (unsigned)r;
    }
    return !n;
}

static int mod_address(void)
{
    int fd;
    struct sockaddr_in addr;
    unsigned long ip = in_gethostbyname(SD_MOD_HOST);
    if (!ip) return -1;
    fd = socket(AF_INET,SOCK_STREAM,0);
    if (fd < 0) return -1;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    if (fd >= FD_SETSIZE || bind(fd,(struct sockaddr *)&addr,sizeof(addr)) < 0)
        goto fail;
    addr.sin_port = htons(SD_MOD_PORT);
    addr.sin_addr.s_addr = ip;
    if (in_connect(fd,(struct sockaddr *)&addr,sizeof(addr),8) < 0 ||
        fcntl(fd,F_SETFL,O_NONBLOCK) < 0)
        goto fail;
    return fd;
fail:
    close(fd);
    return -1;
}

/* Split only strictly framed ASCII header lines; reject ambiguous lengths
 * without following any Location or reading a coded payload as music. */
static int mod_header(char *s, unsigned long *len, unsigned long limit, int first)
{
    char *p, *end;
    unsigned long n;
    if (first)
        return (!strncmp(s,"HTTP/1.0 200",12) || !strncmp(s,"HTTP/1.1 200",12))
              && (!s[12] || s[12]==' ');
    if (!*s) return 1;
    p = strchr(s,':');
    if (!p || p==s || *s==' ' || *s=='\t') return 0;
    if (!strncasecmp(s,"Transfer-Encoding:",18) ||
        !strncasecmp(s,"Content-Encoding:",17)) return 0;
    if (strncasecmp(s,"Content-Length:",15)) return 1;
    ++p;
    while (*p==' ' || *p=='\t') ++p;
    if (*len!=MOD_NO_LENGTH || *p<'0' || *p>'9') return 0;
    errno=0;
    n=strtoul(p,&end,10);
    while (*end==' ' || *end=='\t') ++end;
    if (errno || *end || !n || n>limit) return 0;
    *len=n;
    return 1;
}

static int mod_http(const char *url, char name[13], unsigned long limit)
{
    char line[512];
    char request[MOD_URL+sizeof(SD_MOD_HOST)+90];
    unsigned long len=MOD_NO_LENGTH, total=0, cutoff, budget=MOD_HEADER_MAX;
    int n, fd, dst=-1, result=-1, first=1, headers=1;
    unsigned i, used=0;
    unsigned char c;
    void (*old)(int);
    printf("Connecting to Modland...\n");
    fflush(stdout);
    fd=mod_address();
    if (fd<0) {
        puts("Could not reach Modland. Check ELKS networking and DNS.");
        return -1;
    }
    sprintf(request,"GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: SignalDeck\r\nConnection: close\r\n\r\n",url,SD_MOD_HOST);
    old=signal(SIGPIPE,SIG_IGN);
    cutoff=mod_seconds()+75;
    if (!mod_request(fd,request,cutoff)) goto out;
    for (;;) {
        n=mod_read(fd,mod_copy_buf,sizeof(mod_copy_buf),cutoff);
        if (n<0) goto out;
        if (!n) break;
        for(i=0; headers && i<(unsigned)n; ++i) {
            c=(unsigned char)mod_copy_buf[i];
            if (!budget--) goto out;
            if (c=='\n' && used && line[used-1]=='\r') {
                line[--used]=0;
                if (!mod_header(line,&len,limit,first)) goto out;
                first=0;
                if (!used) {
                    dst=mod_temp(name);
                    if (dst<0) goto out;
                    headers=0;
                }
                used=0;
            } else {
                if (used>=sizeof(line)-1 || (used && line[used-1]=='\r') ||
                    (c<' ' && c!='\r' && c!='\t') || c>=127) goto out;
                line[used++]=(char)c;
            }
        }
        if (headers) continue;
        n-=(int)i;
        if (!n) continue;
        if ((unsigned)n>limit-total ||
            (len!=MOD_NO_LENGTH && (unsigned)n>len-total) ||
            write(dst,mod_copy_buf+i,n)!=n) goto out;
        total+=(unsigned)n;
        if(total==len) break;
    }
    if (!headers && total && (len==MOD_NO_LENGTH || len==total))
        result=0;
out:
    if(old!=SIG_ERR) signal(SIGPIPE,old);
    close(fd);
    if (dst>=0) {
        if (close(dst)) result=-1;
        if (result) unlink(name);
    }
    if (result) puts("Incomplete, unsupported, or oversized Modland reply; nothing saved.");
    return result;
}
