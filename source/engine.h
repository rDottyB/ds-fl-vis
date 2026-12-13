#ifndef DSFL_ENGINE_H
#define DSFL_ENGINE_H

#include <stdint.h>

#define DSFL_CHANNELS 16
#define DSFL_DEFAULT_CHANNELS 5
#define DSFL_PATTERNS 16
#define DSFL_MAX_STEPS 64
#define DSFL_TICKS_PER_STEP 24
#define DSFL_TICKS_PER_BAR (DSFL_TICKS_PER_STEP * 16)
#define DSFL_MAX_NOTES 2048
#define DSFL_PL_TRACKS 8
#define DSFL_PL_BARS 128
#define DSFL_MAX_CLIPS 128
#define DSFL_MIX_INSERTS 8
#define DSFL_BPM_MIN 60
#define DSFL_BPM_MAX 200
#define DSFL_MAX_ROLL 4
#define DSFL_PATH_MAX 128
#define DSFL_NAME_MAX 8
#define DSFL_ROOT_KEY 60
#define DSFL_SYR_BYTES 2176
#define DSFL_SWING_MAX 75
#define DSFL_AUTO_LANES 8
#define DSFL_AUTO_POINTS 96

#define CH_FLAG_MONO 1
#define CH_FLAG_BOUNCE 2
#define CH_FLAG_NOSWING 4

#define NOTE_SLIDE 1

enum { CH_SAMPLER = 0, CH_SYNTH, CH_ROMPLER, CH_SLICER = 4, CH_DRAW, CH_SYRUM, CH_TYPES };
#define DRAW_N 64
#define DSFL_SLICES 16
enum { KIT_808 = 0, KIT_KICK, KIT_CLAP, KIT_HAT, KIT_SNARE, KIT_PERC, KIT_COUNT, KIT_NONE = 255 };

enum { SP_OSC1 = 0, SP_OSC2, SP_OCT2, SP_DETUNE, SP_MIX, SP_CUT, SP_RES, SP_ENV, SP_ATK, SP_DEC, SP_SUS, SP_REL, SP_COUNT };

#define CLIP_AUDIO 1

typedef struct {
    uint8_t on;
    uint8_t vel;
    int8_t pitch;
} Step;

typedef struct {
    uint16_t start;
    uint16_t len;
    uint8_t key;
    uint8_t vel;
    uint8_t ch;
    uint8_t pat;
    uint8_t flags;
    uint8_t pad[3];
} Note;

typedef struct {
    char name[12];
    uint8_t lenSteps;
    uint8_t color;
    Step steps[DSFL_CHANNELS][DSFL_MAX_STEPS];
} Pattern;

typedef struct {
    uint8_t used;
    uint8_t track;
    uint8_t pat;
    uint8_t flags;
    uint16_t bar;
    uint8_t len;
    uint8_t off;
} Clip;

typedef struct {
    char name[DSFL_NAME_MAX];
    uint8_t vol;
    int8_t pan;
    uint8_t mute, solo;
    uint8_t send;
    int8_t eq[3];
    uint8_t rev;
    uint8_t duckSrc;
    uint8_t duckAmt;
    uint8_t duckRel;
} MixTrack;

#define DELAY_TIMES 5

typedef struct {
    uint16_t t;
    int16_t v;
} AutoPt;

typedef struct {
    uint8_t used;
    uint8_t param;
    uint8_t idx;
    uint8_t n;
    AutoPt pt[DSFL_AUTO_POINTS];
} AutoLane;

typedef struct {
    char name[DSFL_NAME_MAX];
    char samplePath[DSFL_PATH_MAX];
    uint8_t vol;
    int8_t pan;
    int8_t pitch;
    uint8_t mute, solo;
    uint8_t mixTrack;
    uint8_t flags;
    uint8_t used;
    uint8_t type;
    uint8_t kit;
    uint8_t preset;
    uint8_t prm[SP_COUNT];
    uint16_t srcBpm;
    uint8_t arpMode;
    uint8_t arpRate;
    uint8_t arpOct;
    uint8_t arpGate;
    uint8_t nSlices;
    uint32_t slice[DSFL_SLICES];
    uint8_t drive;
    int8_t fine;
} Channel;

enum { ARP_OFF = 0, ARP_UP, ARP_DOWN, ARP_UPDOWN, ARP_RANDOM, ARP_MODES };
#define ARP_RATES 5
int engine_arp_ticks(int rateIdx);
const char *engine_arp_rate_name(int rateIdx);
const char *engine_arp_mode_name(int mode);

typedef struct {
    uint16_t bpm;
    uint8_t swing;
    uint8_t clipThresh;
    uint8_t clipPost;
    uint8_t numChannels;
    uint8_t curPat;
    uint8_t songMode;
    uint8_t delayTime;
    uint8_t delayFb;
    uint8_t revSize;
    uint8_t revDamp;
    uint8_t plMute;
    uint8_t metro;
    char name[16];
    uint16_t loopStart, loopEnd;
    uint16_t playFrom;
    Channel ch[DSFL_CHANNELS];
    Pattern pat[DSFL_PATTERNS];
    uint16_t noteCount;
    Note notes[DSFL_MAX_NOTES];
    Clip clips[DSFL_MAX_CLIPS];
    MixTrack mix[DSFL_MIX_INSERTS + 1];
    uint16_t notesIn[DSFL_PATTERNS][DSFL_CHANNELS];
    uint8_t syrum[DSFL_SYR_BYTES];
    AutoLane lane[DSFL_AUTO_LANES];
} Project;

typedef struct {
    int playing;
    int step;
    int bar;
    uint32_t tick;
    uint32_t abs;
    uint32_t countIn;
    uint32_t pos;
    uint8_t seqOk, seqSong, seqPat, nSrc, nEv, seqFull;
    uint16_t songBars;
    int16_t srcClip[DSFL_PL_TRACKS];
    struct {
        uint8_t src, at, key, vel, ch, flags;
        uint16_t len;
    } ev[128];
} Transport;

typedef struct {
    void (*hit)(void *user, int ch, int vel, int semis);
    void (*noteOn)(void *user, int ch, int vel, int semis, uint32_t offAbs);
    void (*slide)(void *user, int ch, int semis, uint32_t ticks, uint32_t offAbs);
    void *user;
    void (*audio)(void *user, int ch, uint32_t offsetTicks, uint32_t offAbs);
    void (*beat)(void *user, int accent);
} SeqOut;

void engine_default_project(Project *p);
void engine_init_pattern(Pattern *pt, int index);
void engine_init_channel(Channel *c, int index);
void engine_set_kit_defaults(Channel *c, int kit);
void engine_rebuild_cache(Project *p);
int engine_pattern_duplicate(Project *p, int src);
void engine_clear_channel(Project *p, int pat, int ch);
int engine_pattern_empty(const Project *p, int pat);
void engine_pattern_clear(Project *p, int pat);

int engine_channel_audible(const Project *p, int ch);
int engine_mix_audible(const Project *p, int track);
int engine_clamp_bpm(int bpm);
int engine_clamp_pitch(int semis);

int engine_note_add(Project *p, const Note *n);
void engine_note_remove(Project *p, int idx);
int engine_note_at(const Project *p, int pat, int ch, int tick, int key);

int engine_clip_at(const Project *p, int track, int bar);
int engine_clip_add(Project *p, int track, int bar, int pat);
int engine_clip_add_audio(Project *p, int track, int bar, int ch, int bars);
int engine_clip_bars(const Project *p, const Clip *c);
int engine_clip_resize(Project *p, int idx, int bars);
int engine_clip_place(Project *p, const Clip *proto, int track, int bar, int except);
int engine_clip_split(Project *p, int idx, int atBar);
int engine_channel_delete(Project *p, int ch);
int engine_channel_dup(Project *p, int ch);
void engine_clip_remove(Project *p, int idx);
int engine_song_bars(const Project *p);
int engine_pattern_bars(const Project *p, int pat);

void transport_start(Transport *t);
void transport_stop(Transport *t);

void transport_tick(Transport *t, const Project *p, const SeqOut *out);

int engine_guess_bpm(const char *name, uint32_t ms, int projectBpm);

uint32_t engine_pitch_ratio_q16(int semis);
int engine_delay_ticks(int idx);
const char *engine_delay_name(int idx);

#endif
