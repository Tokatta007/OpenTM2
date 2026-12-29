/* OpenTM2 TV: a replay drawn into a video file (docs/TV.md). */
#ifndef TM2PC_TV_H
#define TM2PC_TV_H
#include <stdint.h>
int tv_wanted(void);               /* --tv given */
void tv_want(const char *out);     /* main.c: --tv <replay> <video> */
int tv_random(int n);             /* 0 .. n - 1: the same ones in every video of a replay (the camera's shots) */
int tv_director(int cur, const int *alive, uint64_t now, int left, int *hold); /* tv/director.c: the car to watch */
void tv_director_reset(void);
void tv_open(void);                /* ui/options.c: a replay chosen: the video begins (the card, the globe, the line-up) */
void tv_cut(void);                 /* nothing written from here to the cinematic camera's first pictures (the load) */
void tv_start(void);               /* vplus/replay.c: the battle's first frame in place */
void tv_ending(void);              /* ui/options.c tv_closing: the battle over, the scores and the break screen to come */
void tv_volume(int v);             /* the sound's, 0..256 (its fade at the video's end) */
void tv_stop(const char *why);     /* the battle over: the video finished, the game closed */
int tv_on(void);                   /* being written now */
uint64_t rt_now_ns(void);          /* the time the pictures are made for: the real one, or the video's own clock */
int tv_wait(uint64_t vblank_ns);   /* main.c's pacing wait while a video is written: the clock to the next picture's time
                                    * (1), or to the VBlank's, no picture before it (0) */
void tv_none(uint64_t vblank_ns);  /* no in-between picture came of it: on to the VBlank, its own is shown there */
void tv_vblank(void);              /* every VBlank */
#endif
