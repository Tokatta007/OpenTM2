/* Voice packs (mods/voices/<id>/, kind = voice; the level editor's request, 2026-12-23, docs/MODDING.md 13): lines of
 * speech, each named in the pack's voice.ini:
 *     [voice]
 *     line1 = minion_boss-intro.wav, boss intro, minion
 * the file (WAV, OGG, MP3, or FLAC, in the pack's folder), what it's for, and what it's about: an id, a car's (the game's:
 * voice_car_id; a mod's: its id), and later an arena's or a skin's. What it's for: a kind this game plays (boss intro, for
 * now); others are skipped, so a newer pack's lines never stop an older game. Sound on this PC only: a pack is never sent
 * online and never needed there (its switch is the player's own, online too). */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "mods.h"
#include "mod_files.h"
#include "voice.h"
#include "profile/profile.h"

static const char *const kinds[] = {"boss intro"};
enum { KINDS = (int)(sizeof kinds / sizeof kinds[0]) };
static int kind_of(const char *s)
{
    for (int k = 0; k < KINDS; k++)
        if (!SDL_strcasecmp(s, kinds[k])) return k;
    return -1;
}
static void trim(char *s)
{
    size_t n = strlen(s), k = 0;
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    while (s[k] && isspace((unsigned char)s[k])) k++;
    if (k) memmove(s, s + k, n - k + 1);
}
static int id_ok(const char *s)
{
    if (!s[0]) return 0;
    for (; *s; s++)
        if (!(islower((unsigned char)*s) || isdigit((unsigned char)*s) || *s == '-')) return 0;
    return 1;
}
static void say(void (*bad)(void *, int, const char *), void *ctx, int problem, const char *fmt, const char *a, const char *b)
{
    char t[200];
    snprintf(t, sizeof t, fmt, a, b);
    if (bad) bad(ctx, problem, t);
}
int voice_read(const char *dir, VoiceLine *lines, int max, void (*bad)(void *, int, const char *), void *ctx)
{
    char path[700], line[512], section[32] = "";
    snprintf(path, sizeof path, "%svoice.ini", dir);
    FILE *f = fopen(path, "r");
    if (!f) { say(bad, ctx, 1, "missing voice.ini", "", ""); return -1; }
    int n = 0, any = 0;
    while (fgets(line, sizeof line, f)) {
        char *c = strchr(line, ';');
        if (c) *c = 0;
        trim(line);
        if (!line[0]) continue;
        if (line[0] == '[') {
            char *e = strchr(line, ']');
            if (e) *e = 0;
            snprintf(section, sizeof section, "%s", line + 1);
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq || SDL_strcasecmp(section, "voice")) continue;
        *eq = 0;
        char *key = line, *val = eq + 1;
        trim(key), trim(val);
        if (SDL_strncasecmp(key, "line", 4) || atoi(key + 4) < 1 || strspn(key + 4, "0123456789") != strlen(key + 4)) continue;
        any = 1;
        char field[3][64] = {{0}};
        int nf = 0;
        for (char *p = val; nf < 3; nf++) {
            char *comma = nf < 2 ? strchr(p, ',') : NULL;
            if (comma) *comma = 0;
            snprintf(field[nf], sizeof field[nf], "%s", p);
            trim(field[nf]);
            if (!comma) { nf++; break; }
            p = comma + 1;
        }
        if (nf < 3 || !field[0][0] || !field[1][0] || !field[2][0]) {
            say(bad, ctx, 1, "%s: give the file, what it's for, and what it's about (line1 = a_boss-intro.wav, boss intro, minion)", key, "");
            continue;
        }
        const char *dot = strrchr(field[0], '.');
        if (!mod_file_allowed(MOD_VOICE, field[0]) || !dot || !strcmp(dot, ".ini")) {
            say(bad, ctx, 1, "%s: %s is not a sound's name (lowercase letters, digits, '_' and '-'; .wav, .ogg, .mp3, or .flac)", key, field[0]);
            continue;
        }
        char fp[760];
        snprintf(fp, sizeof fp, "%s%s", dir, field[0]);
        FILE *t = fopen(fp, "rb");
        if (!t) { say(bad, ctx, 1, "%s: no file %s in the pack", key, field[0]); continue; }
        fclose(t);
        if (!id_ok(field[2]) || strlen(field[2]) >= sizeof lines[0].about) {
            say(bad, ctx, 1, "%s: what it's about, \"%s\", is an id (lowercase letters, digits, and '-', as mr-grimm)", key, field[2]);
            continue;
        }
        char k[24];
        snprintf(k, sizeof k, "%s", field[1]);
        for (char *p = k; *p; p++) *p = (char)tolower((unsigned char)*p);
        if (kind_of(k) < 0) { say(bad, ctx, 0, "%s: \"%s\" lines aren't played by this game version (skipped)", key, k); continue; }
        if (n >= max) continue;
        VoiceLine *L = &lines[n++];
        L->n = atoi(key + 4);
        snprintf(L->file, sizeof L->file, "%s", field[0]);
        snprintf(L->kind, sizeof L->kind, "%s", k);
        snprintf(L->about, sizeof L->about, "%s", field[2]);
    }
    fclose(f);
    if (!any) { say(bad, ctx, 1, "voice.ini has no lines ([voice] line1 = file, what it's for, what it's about)", "", ""); return -1; }
    return n;
}

/* ---- the lines of the packs that are on ---- */
enum { LINES_MAX = 256 };
static struct { int mod; VoiceLine l; int kind; char key[48], label[64]; } all[LINES_MAX];
static int all_n, built_gen = -1, built_count = -1;
static const char *about_name(const char *about) /* the car's own name (a mod's: its name), else the id */
{
    for (int c = 0; c < 15; c++)
        if (!strcmp(about, voice_car_id(c))) return profile_character_name(c);
    for (int i = 0; i < mods_count(); i++)
        if (mods_get(i)->kind == MOD_CHARACTER && (!strcmp(mods_get(i)->id, about) || !strcmp(mods_get(i)->driver, about)))
            return mods_get(i)->name; /* (its id, or its driver: darkside) */
    return about;
}
static void build(void)
{
    if (built_gen == mods_generation() && built_count == mods_count()) return;
    built_gen = mods_generation(), built_count = mods_count(), all_n = 0;
    VoiceLine lines[64];
    for (int i = 0; i < mods_count(); i++) {
        const Mod *m = mods_get(i);
        if (m->kind != MOD_VOICE || !mod_on_here(m)) continue;
        int n = voice_read(m->dir, lines, 64, NULL, NULL);
        for (int j = 0; j < n && all_n < LINES_MAX; j++) {
            all[all_n].mod = i, all[all_n].l = lines[j], all[all_n].kind = kind_of(lines[j].kind);
            snprintf(all[all_n].key, sizeof all[all_n].key, "%s:%d", m->uid, lines[j].n);
            snprintf(all[all_n].label, sizeof all[all_n].label, "%.24s, %.30s", about_name(lines[j].about), m->name);
            for (char *p = all[all_n].label; *p; p++) *p = (char)toupper((unsigned char)*p);
            all_n++;
        }
    }
}
static int nth(int kind, int i) /* the i-th line of a kind: its place in all, -1 */
{
    build();
    for (int j = 0; j < all_n; j++)
        if (all[j].kind == kind && i-- == 0) return j;
    return -1;
}
int voice_count(int kind)
{
    build();
    int n = 0;
    for (int j = 0; j < all_n; j++) n += all[j].kind == kind;
    return n;
}
const char *voice_key(int kind, int i) { int j = nth(kind, i); return j < 0 ? "" : all[j].key; }
const char *voice_label(int kind, int i) { int j = nth(kind, i); return j < 0 ? "" : all[j].label; }
const char *voice_about(int kind, int i) { int j = nth(kind, i); return j < 0 ? "" : all[j].l.about; }
int voice_path(int kind, int i, char *path, int size)
{
    int j = nth(kind, i);
    if (j < 0) return 0;
    snprintf(path, (size_t)size, "%s%s", mods_get(all[j].mod)->dir, all[j].l.file);
    return 1;
}
int voice_find(int kind, const char *key)
{
    for (int i = 0, n = voice_count(kind); key && key[0] && i < n; i++)
        if (!strcmp(voice_key(kind, i), key)) return i;
    return -1;
}
int voice_pick(int kind, const char *about, char *path, int size)
{
    int n = voice_count(kind), hits = 0, pick = -1;
    for (int i = 0; about && i < n; i++)
        if (!strcmp(voice_about(kind, i), about) && SDL_rand(++hits) == 0) pick = i; /* (one at random: each kept 1 in k) */
    return pick >= 0 && voice_path(kind, pick, path, size);
}
const char *voice_car_id(int car)
{
    static const char *const ids[15] = {"hammerhead", "outlaw-2", "warthog", "mr-grimm", "grasshopper", "thumper", "spectre",
                                        "roadkill", "twister", "axel", "mr-slam", "shadow", "sweet-tooth", "minion", "dark-tooth"};
    return car >= 0 && car < 15 ? ids[car] : "";
}
