/* The browser never chooses a sound port on its own. Each playback helper
 * validates the entire score before enabling that explicitly selected chip. */
static int mod_vgm(const char *file)
{
    unsigned char h[12];
    FILE *in=fopen(file,"rb");
    long size;
    unsigned long declared;
    int ok=0;
    if(!in) return 0;
    if(fread((char *)h,1,sizeof(h),in)==sizeof(h) && !memcmp(h,"Vgm ",4) &&
        !fseek(in,0L,SEEK_END) && (size=ftell(in))>=65L) {
        declared=(unsigned long)h[4] | ((unsigned long)h[5]<<8) |
                 ((unsigned long)h[6]<<16) | ((unsigned long)h[7]<<24);
        ok=declared==(unsigned long)size-4;
    }
    fclose(in);
    return ok;
}

struct mod_player {
    const char *key, *label, *helper, *mode;
};

static const struct mod_player mod_players[] = {
    {"f","F OPL2/FM",SD_BIN SD_OPL_CMD,"--adlib-388"},
    {"t","T Tandy PSG",SD_BIN SD_TANDY_CMD,"--tandy-ex"},
    {"p","P PC-98 26K",SD_BIN SD_PC98_CMD,"--pc98-26k"},
    {"s","S PC speaker (one voice)",SD_BIN SD_SPEAKER_CMD,"--speaker"}
};
#define MOD_PLAYERS (sizeof(mod_players)/sizeof(mod_players[0]))

/* --check validates the score without touching sound hardware.
 * Keep playback explicit: a compatible score does not prove a chip is wired. */
static int mod_run_player(const struct mod_player *player, const char *file, int checking)
{
    int pid, result, status, fd;
    pid=(int)fork();
    if(!pid) {
        if(checking) {
            fd=open("/dev/null",O_WRONLY);
            if(fd<0 || dup2(fd,STDOUT_FILENO)<0 || dup2(fd,STDERR_FILENO)<0)
                _exit(127);
            if(fd>STDERR_FILENO) close(fd);
        }
        execl(player->helper,player->helper,checking?"--check":player->mode,file,(char *)0);
        _exit(127);
    }
    if(pid<0) return -1;
    do { result=(int)waitpid(pid,&status,0); } while(result<0 && errno==EINTR);
    if(result<0 || !WIFEXITED(status)) return -2;
    return WEXITSTATUS(status);
}

static void mod_play(const char *file)
{
    char answer[12];
    unsigned int i;
    int status, usable=0;
    unsigned char available[MOD_PLAYERS];
    for(i=0;i<MOD_PLAYERS;++i) {
        available[i]=(access(mod_players[i].helper,X_OK)==0 &&
                      mod_run_player(&mod_players[i],file,1)==0);
        if(available[i]) ++usable;
    }
    if(!usable) {
        puts("No installed player supports this track. Saved file kept.");
        return;
    }
    puts("Installed players that accept this track:");
    for(i=0;i<MOD_PLAYERS;++i) if(available[i]) puts(mod_players[i].label);
    printf(pick_mode ? "Choice (Enter keeps file without queueing): " :
                       "Choice (Enter keeps the file without playing): ");
    if(!sd_read_line(answer,sizeof(answer)) || !*answer) return;
    for(i=0;i<MOD_PLAYERS;++i) {
        if(available[i] && !strcasecmp(answer,mod_players[i].key)) break;
    }
    if(i==MOD_PLAYERS) {
        puts("That playback option is not available for this track.");
        return;
    }
    if (pick_mode) { pick_track(mod_players[i].key[0],file); return; }
    status=mod_run_player(&mod_players[i],file,0);
    if(status==-1) puts("Not enough memory to start playback.");
    else if(status==-2) puts("Playback ended early; saved track kept.");
    else if(status==0) puts("Playback finished.");
    else puts("The selected hardware could not play this track; saved file kept.");
}

static const struct mod_player module_player={
    "s","S Sound Blaster (real-time MOD)",SD_BIN SD_MODULE_CMD,"--sb"
};

static int is_module(const char *file)
{
    unsigned n=strlen(file);
    return n>=4 && !strcasecmp(file+n-4,".mod");
}

static void mod_play_module(const char *file)
{
    char answer[12];
    int s;
    if(access(module_player.helper,X_OK)!=0) {
        puts("MOD playback is not installed; saved file kept.");
        return;
    }
    if(mod_run_player(&module_player,file,1)!=0) {
        puts("Not a supported four-channel ProTracker MOD; saved file kept.");
        return;
    }
    if(access("/dev/dsp",W_OK)!=0) {
        puts("Sound Blaster output is not configured; saved file kept.");
        return;
    }
    puts(module_player.label);
    printf(pick_mode ? "Choice (Enter keeps file without queueing): " :
                       "Choice (Enter saves without playing): ");
    if(!sd_read_line(answer,sizeof(answer)) || strcasecmp(answer,"s")) return;
    if (pick_mode) { pick_track('m',file); return; }
    s=mod_run_player(&module_player,file,0);
    if(!s) puts("Playback finished.");
    else puts("Sound Blaster playback failed; saved file kept.");
}

static const struct mod_player midi_player={
    "t","T Tandy PSG (MIDI, Default bank)",SD_BIN SD_MIDI_CMD,"--tandy-ex"
};
static const struct mod_player midi_chamber={
    "c","C Tandy PSG (MIDI, Chamber bank)",SD_BIN SD_MIDI_CMD,"--tandy-ex"
};

static const struct mod_player midi_opl={
    "f","F Sound Blaster / AdLib FM (MIDI)",SD_BIN SD_MIDI_CMD,"--adlib-388"
};

static int is_midi(const char *file)
{
    unsigned n=strlen(file);
    return n>=4 && !strcasecmp(file+n-4,".mid");
}

static void mod_play_midi(const char *file)
{
    char answer[12];
    int pid,status,got;
    if(access(midi_player.helper,X_OK)!=0) {
        puts("MIDI playback is not installed; saved file kept.");
        return;
    }
    if(mod_run_player(&midi_player,file,1)!=0) {
        puts("Unsupported or damaged MIDI file; saved file kept.");
        return;
    }
    puts(midi_player.label);
    puts(midi_chamber.label);
    puts(midi_opl.label);
    printf(pick_mode ? "Choice (Enter cancels): " : "Choice (Enter keeps the file): ");
    if(!sd_read_line(answer,sizeof(answer))) return;
    if(strcasecmp(answer,"t") && strcasecmp(answer,"c") && strcasecmp(answer,"f")) return;
    if(pick_mode){pick_track(!strcasecmp(answer,"f")?'o':!strcasecmp(answer,"c")?'c':'i',file);return;}
    pid=(int)fork();
    if(!pid){
        if(!strcasecmp(answer,"c"))
            execl(midi_player.helper,midi_player.helper,"--tandy-ex","--chamber",file,(char *)0);
        else if(!strcasecmp(answer,"f"))
            execl(midi_opl.helper,midi_opl.helper,midi_opl.mode,file,(char *)0);
        else execl(midi_player.helper,midi_player.helper,"--tandy-ex",file,(char *)0);
        _exit(127);
    }
    if(pid<0){puts("Cannot start MIDI player.");return;}
    do{got=(int)waitpid(pid,&status,0);}while(got<0&&errno==EINTR);
    if(got<0||!WIFEXITED(status)||WEXITSTATUS(status))
        puts("MIDI playback stopped or unavailable.");
}

static void mod_download(const char *url, enum mod_kind kind)
{
    char tmp[13], plain[13], dest[13], answer[12];
    const char *save=tmp;
    int unpacked=0;
    printf("Download this track? (y/N) ");
    if(!sd_read_line(answer,sizeof(answer)) || strcasecmp(answer,"y")) return;
    if(kind==MOD_VGZ && access(SD_BIN SD_VGZ_CMD,X_OK)!=0) {
        puts("VGZ unpacker is not installed (" SD_BIN SD_VGZ_CMD "); download skipped.");
        return;
    }
    if(mod_http(url,tmp,kind==MOD_MODULE ? SD_MOD_MAX : MAX_FILE)) return;
    if(kind==MOD_VGZ) {
        save=plain;
        unpacked=mod_unpack(tmp,plain);
        if(!unpacked) {
            puts("Could not unpack this VGZ (damaged, too large, or insufficient memory).");
            goto out;
        }
    }
    if(kind==MOD_MODULE) {
        if(mod_publish(save,"mod",dest)) {
            printf("Saved %s. Replay: " SD_MENU_CMD " play %s\n",dest,dest);
            mod_play_module(dest);
        } else puts("Could not save a new TRACKnnn.MOD file.");
    } else if(!mod_vgm(save)) puts("Not a complete VGM score; nothing saved.");
    else if(mod_publish(save,"vgm",dest)) {
        printf("Saved %s. Replay: " SD_MENU_CMD " play %s\n",dest,dest);
        mod_play(dest);
    } else puts("Could not save a new TRACKnnn.VGM file.");
out:
    if(unpacked) unlink(plain);
    unlink(tmp);
}
