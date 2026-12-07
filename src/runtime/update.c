/* The updater (update.h). */
#include "update.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../settings.h"

#ifndef TM2PC_VERSION
#define TM2PC_VERSION "v0.0.0"
#endif

static SDL_AtomicInt state;
static SDL_AtomicInt progress;
static SDL_AtomicInt got_bytes, total_bytes, cancel; /* (the download: bytes so far, of; the player closed its window) */
static char base_dir[1024];
static char latest[64], zip_url[1024], error_text[160];

UpdateState update_state(void) { return (UpdateState)SDL_GetAtomicInt(&state); }
const char *update_version(void) { return latest; }
const char *update_current(void) { return TM2PC_VERSION; }
int update_progress(void) { return SDL_GetAtomicInt(&progress); }
void update_bytes(int *got, int *total) { *got = SDL_GetAtomicInt(&got_bytes); *total = SDL_GetAtomicInt(&total_bytes); }
void update_cancel(void) { SDL_SetAtomicInt(&cancel, 1); }
const char *update_error(void) { return error_text; }

/* "v1.2.10" against "v1.2.9": numbers part by part (a leading v and anything after the numbers ignored) */
static int version_newer(const char *a, const char *b)
{
    while (*a && (*a < '0' || *a > '9')) a++;
    while (*b && (*b < '0' || *b > '9')) b++;
    for (int i = 0; i < 4; i++) {
        long x = strtol(a, (char **)&a, 10), y = strtol(b, (char **)&b, 10);
        if (x != y) return x > y;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    return 0;
}

/* the modding guides in mods/ (README.txt, each kind's _TEMPLATE folder): the port's own, so an update refreshes them
 * (folders starting with "_" are never loaded; a player's mods are left alone) */
static int mod_guide_path(const char *rel)
{
    if (!SDL_strcasecmp(rel, "mods/README.txt")) return 1;
    if (SDL_strncasecmp(rel, "mods/", 5)) return 0;
    const char *slash = strchr(rel + 5, '/');
    return slash && !SDL_strncasecmp(slash, "/_TEMPLATE/", 11) && !strchr(slash + 11, '/');
}

/* the player's own files and folders: never written by an update */
static int protected_path(const char *rel)
{
    if (mod_guide_path(rel)) return strstr(rel, "..") != NULL || strchr(rel, ':') != NULL;
    static const char *const keep[] = {"OpenTM2.ini", "OpenTM2.log", "OpenTM2-prev.log", "OpenTM2-setup.log", "tm2pc.ini",
                                       "tm2pc.log", "tm2pc-prev.log", "profiles/", "music/", "mods/", "screenshots/", "replays/", "update/"};
    for (size_t i = 0; i < sizeof keep / sizeof keep[0]; i++) {
        size_t n = strlen(keep[i]);
        if (keep[i][n - 1] == '/' ? !SDL_strncasecmp(rel, keep[i], n) : !SDL_strcasecmp(rel, keep[i])) return 1;
    }
    return strstr(rel, "..") != NULL || rel[0] == '/' || rel[0] == '\\' || strchr(rel, ':') != NULL; /* (inside the folder only) */
}

/* a JSON string's value after "key": (GitHub's answer; enough for its plain strings) */
static int json_string(const char *json, const char *key, const char *from, char *out, size_t cap, const char **end)
{
    char k[64];
    snprintf(k, sizeof k, "\"%s\"", key);
    const char *p = strstr(from ? from : json, k);
    if (!p) return 0;
    p = strchr(p + strlen(k), ':');
    if (!p) return 0;
    while (*++p == ' ') {}
    if (*p != '"') return 0;
    size_t n = 0;
    for (p++; *p && *p != '"' && n + 1 < cap; p++) out[n++] = *p == '\\' && p[1] ? *++p : *p;
    out[n] = 0;
    if (end) *end = p;
    return 1;
}

/* where to ask (NULL: never). Started by RecompLauncher: it installs the updates itself, so the game never asks */
static const char *check_url(void)
{
    return getenv("TM2PC_UPDATE_URL") ? getenv("TM2PC_UPDATE_URL")
         : settings_update_check && !getenv("RECOMPLAUNCHER") ? settings_update_url : NULL;
}

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include "miniz.h"

/* GET url into memory (max bytes), or to a file: 1 when the answer was 200 */
static int http_get(const char *url, char **mem, size_t *len, size_t max, FILE *file)
{
    wchar_t wurl[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 1024)) return 0;
    URL_COMPONENTS u;
    wchar_t host[256], path[1024];
    memset(&u, 0, sizeof u);
    u.dwStructSize = sizeof u;
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = path;
    u.dwUrlPathLength = 1024;
    if (!WinHttpCrackUrl(wurl, 0, 0, &u)) return 0;
    wchar_t agent[64];
    MultiByteToWideChar(CP_UTF8, 0, "TM2PC-Updater/" TM2PC_VERSION, -1, agent, 64);
    HINTERNET s = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return 0;
    int ok = 0;
    HINTERNET c = WinHttpConnect(s, host, u.nPort, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : NULL;
    if (r && WinHttpSendRequest(r, L"Accept: application/vnd.github+json, */*\r\n", (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(r, NULL)) {
        DWORD code = 0, sz = sizeof code;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz,
                            WINHTTP_NO_HEADER_INDEX);
        DWORD total = 0;
        sz = sizeof total;
        if (!WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &total,
                                 &sz, WINHTTP_NO_HEADER_INDEX))
            total = 0;
        if (code == 200) {
            size_t got = 0;
            if (!mem) { SDL_SetAtomicInt(&total_bytes, (int)total); SDL_SetAtomicInt(&got_bytes, 0); }
            char *buf = mem ? malloc(max + 1) : NULL;
            ok = !mem || buf;
            for (DWORD avail = 0; ok && WinHttpQueryDataAvailable(r, &avail) && avail;) {
                char chunk[16384];
                DWORD want = avail < sizeof chunk ? avail : sizeof chunk, read = 0;
                if (!WinHttpReadData(r, chunk, want, &read) || !read) break;
                if (mem) {
                    if (got + read > max) { ok = 0; break; }
                    memcpy(buf + got, chunk, read);
                } else if (fwrite(chunk, 1, read, file) != read) { ok = 0; break; }
                got += read;
                if (!mem) SDL_SetAtomicInt(&got_bytes, (int)got);
                if (SDL_GetAtomicInt(&cancel)) { ok = 0; break; } /* (the player stopped it) */
                if (total) SDL_SetAtomicInt(&progress, (int)(got * 100 / total));
            }
            if (mem) {
                if (ok) { buf[got] = 0; *mem = buf; *len = got; }
                else free(buf);
            }
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}

int update_self(void) { return 1; }
static char exe_path[1100]; /* (this executable, as it started) */
static int SDLCALL check_thread(void *url)
{
    char *json = NULL;
    size_t len = 0;
    int found = 0;
    if (http_get((const char *)url, &json, &len, 1 << 20, NULL) && json_string(json, "tag_name", NULL, latest, sizeof latest, NULL)) {
        const char *at = json, *end;
        char u[1024];
        while (json_string(json, "browser_download_url", at, u, sizeof u, &end)) { /* the first .zip */
            size_t n = strlen(u);
            if (n > 4 && !SDL_strcasecmp(u + n - 4, ".zip")) { snprintf(zip_url, sizeof zip_url, "%s", u); break; }
            at = end;
        }
        found = zip_url[0] && version_newer(latest, TM2PC_VERSION);
        fprintf(stderr, "update: the newest is %s (this is %s)%s\n", latest, TM2PC_VERSION,
                found ? ": an update" : zip_url[0] ? "" : ", no .zip with it");
    } else {
        fprintf(stderr, "update: no answer from %s\n", (const char *)url);
    }
    free(json);
    free(url);
    SDL_SetAtomicInt(&state, found ? UPDATE_AVAILABLE : UPDATE_NONE);
    if (found && getenv("TM2PC_UPDATE_AUTO")) { /* tests: the download and the swap at once */
        int SDLCALL install_thread(void *unused);
        SDL_SetAtomicInt(&state, UPDATE_DOWNLOADING);
        install_thread(NULL);
    }
    return 0;
}

static void fail(const char *what)
{
    snprintf(error_text, sizeof error_text, "%s", what);
    fprintf(stderr, "update: %s\n", what);
    SDL_SetAtomicInt(&state, UPDATE_FAILED);
}

/* the zip's files over the old ones: each old one set aside as NAME.old (a running executable can be renamed), the
 * new one in its place; anything failing puts the old ones back */
int SDLCALL install_thread(void *unused)
{
    (void)unused;
    char dir[1100], zpath[1200];
    snprintf(dir, sizeof dir, "%supdate", base_dir);
    CreateDirectoryA(dir, NULL);
    snprintf(zpath, sizeof zpath, "%s\\%s.zip", dir, latest);
    FILE *f = fopen(zpath, "wb");
    if (!f) { fail("cannot write the download"); return 0; }
    int got = http_get(zip_url, NULL, NULL, 0, f);
    if (fclose(f) != 0) got = 0;
    if (!got) { remove(zpath); fail(SDL_GetAtomicInt(&cancel) ? "the update was stopped" : "the download failed"); return 0; }
    mz_zip_archive z;
    memset(&z, 0, sizeof z);
    if (!mz_zip_reader_init_file(&z, zpath, 0)) { fail("the download is not a zip"); return 0; }
    int n = (int)mz_zip_reader_get_num_files(&z), done = 0, ok = 1;
    char (*moved)[1100] = calloc((size_t)n + 1, sizeof *moved); /* (the files set aside: put back on a failure) */
    for (int i = 0; ok && i < n; i++) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&z, (mz_uint)i, &st)) { ok = 0; break; }
        char rel[512];
        snprintf(rel, sizeof rel, "%s", st.m_filename);
        for (char *q = rel; *q; q++) if (*q == '\\') *q = '/';
        char *top = strchr(rel, '/'); /* (a zip of one folder, "TM2PC-v1.2.0/...": its contents) */
        const char *r = rel;
        if (top) { /* (also one file in one folder: it went into a subfolder, the old exe stayed and updated again) */
            int all = 1;
            for (int k = 0; k < n && all; k++) {
                char nm[512];
                mz_zip_reader_get_filename(&z, (mz_uint)k, nm, sizeof nm);
                all = !strncmp(nm, rel, (size_t)(top - rel + 1));
            }
            if (all) r = top + 1;
        }
        if (!*r || protected_path(r)) continue;
        char target[1100], fresh[1200], old[1200];
        snprintf(target, sizeof target, "%s%s", base_dir, r);
        for (char *q = target; *q; q++) if (*q == '/') *q = '\\';
        if (mz_zip_reader_is_file_a_directory(&z, (mz_uint)i)) { CreateDirectoryA(target, NULL); continue; }
        for (char *q = target + strlen(base_dir); *q; q++) /* (its folders) */
            if (*q == '\\') { *q = 0; CreateDirectoryA(target, NULL); *q = '\\'; }
        snprintf(fresh, sizeof fresh, "%s.new", target);
        snprintf(old, sizeof old, "%s.old", target);
        if (!mz_zip_reader_extract_to_file(&z, (mz_uint)i, fresh, 0)) { ok = 0; break; }
        if (GetFileAttributesA(target) != INVALID_FILE_ATTRIBUTES) {
            if (!MoveFileExA(target, old, MOVEFILE_REPLACE_EXISTING)) { DeleteFileA(fresh); ok = 0; break; }
            snprintf(moved[done++], sizeof moved[0], "%s", target);
        }
        if (!MoveFileExA(fresh, target, MOVEFILE_REPLACE_EXISTING)) { DeleteFileA(fresh); ok = 0; break; }
    }
    mz_zip_reader_end(&z);
    if (!ok) { /* the old files back */
        for (int i = done - 1; i >= 0; i--) {
            char old[1200];
            snprintf(old, sizeof old, "%s.old", moved[i]);
            MoveFileExA(old, moved[i], MOVEFILE_REPLACE_EXISTING);
        }
        free(moved);
        fail("the new files could not be put in place");
        return 0;
    }
    char list[1200]; /* (the files set aside: removed at the next start) */
    snprintf(list, sizeof list, "%s\\old.txt", dir);
    FILE *l = fopen(list, "a");
    for (int i = 0; l && i < done; i++) fprintf(l, "%s.old\n", moved[i]);
    if (l) fclose(l);
    free(moved);
    remove(zpath);
    fprintf(stderr, "update: %s in place (%d files)\n", latest, n);
    SDL_SetAtomicInt(&state, UPDATE_READY);
    return 0;
}

static int remove_old(void) /* the files left over after it (still in use) */
{
    char list[1200];
    snprintf(list, sizeof list, "%supdate\\old.txt", base_dir);
    FILE *l = fopen(list, "r");
    if (!l) return 0;
    char line[1200];
    int left = 0;
    while (fgets(line, sizeof line, l)) {
        line[strcspn(line, "\r\n")] = 0;
        size_t n = strlen(line);
        if (n > 4 && !strcmp(line + n - 4, ".old") && !strncmp(line, base_dir, strlen(base_dir)) && !DeleteFileA(line) &&
            GetFileAttributesA(line) != INVALID_FILE_ATTRIBUTES)
            left++;
    }
    fclose(l);
    if (!left) remove(list);
    return left;
}

/* Right after an update's restart the old executable is still closing, so its .old can't go yet: tried again every 2 s
 * for half a minute in the background, rather than only at the next start (the user's, 2026-11-21) */
static int SDLCALL remove_old_later(void *u)
{
    (void)u;
    for (int i = 0; i < 15; i++) {
        SDL_Delay(2000);
        if (!remove_old()) return 0;
    }
    return 0;
}

void update_start(const char *base)
{
    snprintf(base_dir, sizeof base_dir, "%s", base);
    if (!GetModuleFileNameA(NULL, exe_path, sizeof exe_path)) snprintf(exe_path, sizeof exe_path, "%stm2pc.exe", base_dir);
    if (remove_old()) {
        SDL_Thread *t = SDL_CreateThread(remove_old_later, "update cleanup", NULL);
        if (t) SDL_DetachThread(t);
    }
    /* (started by RecompLauncher: it installs the updates itself, so the game never asks; its rule, recomplauncher.json) */
    const char *url = check_url();
    if (!url || !*url) return;
    SDL_SetAtomicInt(&state, UPDATE_CHECKING);
    SDL_Thread *t = SDL_CreateThread(check_thread, "update check", SDL_strdup(url));
    if (!t) SDL_SetAtomicInt(&state, UPDATE_NONE);
    else if (getenv("TM2PC_UPDATE_WAIT")) SDL_WaitThread(t, NULL); /* tests: the answer before the game goes on */
    else SDL_DetachThread(t);
}

void update_install(void)
{
    if (update_state() != UPDATE_AVAILABLE && update_state() != UPDATE_FAILED) return;
    SDL_SetAtomicInt(&progress, 0);
    SDL_SetAtomicInt(&state, UPDATE_DOWNLOADING);
    SDL_Thread *t = SDL_CreateThread(install_thread, "update install", NULL);
    if (t) SDL_DetachThread(t);
    else fail("cannot start the download");
}

static BOOL CALLBACK restart_window_find(HWND w, LPARAM lp) /* (update_restart: a shown window of the process) */
{
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid != ((DWORD *)lp)[0] || !IsWindowVisible(w)) return TRUE;
    ((DWORD *)lp)[1] = 1;
    return FALSE;
}
static int restart_window_up(DWORD pid)
{
    DWORD q[2] = {pid, 0};
    EnumWindows(restart_window_find, (LPARAM)q);
    return q[1] != 0;
}

void update_restart(void)
{
    if (update_state() != UPDATE_READY) return;
    SDL_setenv_unsafe("TM2PC_UPDATED_TO", latest, 1); /* (a dedicated server: never the same one twice, update_ui.c) */
    const char *exe = exe_path; /* (this one's name, as it started: the new one there now) */
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    char cmd[4096];
    snprintf(cmd, sizeof cmd, "%s", GetCommandLineA()); /* (as it was started: its disc, its options) */
    if (getenv("TM2PC_UPDATE_NO_RESTART")) { fprintf(stderr, "update: would restart as %s\n", latest); exit(0); } /* tests */
    if (!CreateProcessA(exe, cmd, NULL, NULL, FALSE, 0, NULL, base_dir, &si, &pi)) { fail("cannot start the new version"); return; }
    /* The new version in front (SG's: it opened minimized, only in the taskbar): Windows lets a program take the
     * front only while the one in front lets it. This one is in front: it lets the new one and stays until the new
     * one's window is up (15 s at most), its own window answering meanwhile. */
    AllowSetForegroundWindow(pi.dwProcessId);
    fprintf(stderr, "update: restarting as %s\n", latest);
    extern int main_dedicated; /* main.c: a dedicated server has no window (and its port is the new one's at once) */
    for (int t = 0; t < 150 && !main_dedicated && !restart_window_up(pi.dwProcessId); t++) {
        if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) break; /* (it ended: nothing to wait for) */
        SDL_PumpEvents();
        SDL_Delay(100);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    exit(0);
}

#else /* macOS, Linux: the AppImage or the app replaced whole; any other copy (built from source, or a folder that can't be
       * written): the download page opened instead */

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#endif

#define DOWNLOAD_PAGE "https://github.com/Tokatta007/OpenTM2/releases/latest"
#ifdef __APPLE__
#define DOWNLOAD_ENDS ".dmg"
#else
#define DOWNLOAD_ENDS ".AppImage"
#endif

static char target[1024];   /* what an update replaces: the .AppImage, or the .app ("" none: the download page) */
static char parent_dir[1024]; /* its folder, no slash at the end */
static int asset_size;      /* the download's size as the release says (0: not said) */

int update_self(void) { return target[0] != 0; }

static void fail(const char *what)
{
    snprintf(error_text, sizeof error_text, "%s", what);
    fprintf(stderr, "update: %s\n", what);
    SDL_SetAtomicInt(&state, UPDATE_FAILED);
}

static void find_target(void)
{
    target[0] = 0;
#ifdef __APPLE__
    const char *base = SDL_GetBasePath(); /* (an app's: X.app/Contents/Resources/) */
    static const char in[] = "/Contents/Resources/";
    size_t n = base ? strlen(base) : 0, k = sizeof in - 1;
    if (n < k + 5 || n - k >= sizeof target || strcmp(base + n - k, in) || SDL_strncasecmp(base + n - k - 4, ".app", 4)) return;
    if (strstr(base, "/AppTranslocation/")) return; /* (run from where it was downloaded: macOS's own read-only copy) */
    snprintf(target, sizeof target, "%.*s", (int)(n - k), base);
#else
    /* (the AppImage this runs from, not one it was started by: a terminal's, say. This executable is in its mount) */
    const char *image = getenv("APPIMAGE"), *mount = getenv("APPDIR");
    char exe[1024];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (!image || image[0] != '/' || strlen(image) >= sizeof target - 8 || n <= 0) return;
    exe[n] = 0;
    size_t m = mount ? strlen(mount) : 0;
    /* (or unpacked by itself, no FUSE: a server's, APPIMAGE_EXTRACT_AND_RUN) */
    if ((!m || strncmp(exe, mount, m) || (exe[m] != '/' && mount[m - 1] != '/')) && !strstr(exe, "/appimage_extracted_")) return;
    snprintf(target, sizeof target, "%s", image);
#endif
    snprintf(parent_dir, sizeof parent_dir, "%s", target);
    char *slash = strrchr(parent_dir, '/');
    if (slash) *slash = 0;
    struct stat st;
    if (!slash || stat(target, &st) || access(slash == parent_dir ? "/" : parent_dir, W_OK) || access(target, W_OK)) target[0] = 0;
}

/* a program of the system's, no shell: 1 when it ended well */
static int run(const char *const *args)
{
    int code = -1;
    SDL_Process *p = SDL_CreateProcess(args, false);
    if (!p) return 0;
    SDL_WaitProcess(p, true, &code);
    SDL_DestroyProcess(p);
    return code == 0;
}

/* the download to a file by the system's curl, its progress the file's size */
static int download(const char *to)
{
    if (strncmp(zip_url, "https://", 8) && !getenv("TM2PC_UPDATE_URL")) return 0;
    const char *args[] = {"curl", "-fsSL", "--connect-timeout", "20", "--speed-limit", "1", "--speed-time", "60", "-A",
                          "TM2PC-Updater/" TM2PC_VERSION, "-o", to, zip_url, NULL};
    SDL_SetAtomicInt(&total_bytes, asset_size);
    SDL_SetAtomicInt(&got_bytes, 0);
    SDL_Process *p = SDL_CreateProcess(args, false);
    if (!p) return 0;
    int code = -1;
    struct stat st;
    while (!SDL_WaitProcess(p, false, &code)) {
        if (SDL_GetAtomicInt(&cancel)) { SDL_KillProcess(p, true); SDL_WaitProcess(p, true, &code); code = -1; break; }
        if (!stat(to, &st)) {
            SDL_SetAtomicInt(&got_bytes, (int)st.st_size);
            if (asset_size) SDL_SetAtomicInt(&progress, (int)((long long)st.st_size * 100 / asset_size));
        }
        SDL_Delay(50);
    }
    SDL_DestroyProcess(p);
    if (code || stat(to, &st) || (asset_size && st.st_size != asset_size)) return 0;
    SDL_SetAtomicInt(&got_bytes, (int)st.st_size);
    SDL_SetAtomicInt(&progress, 100);
    return 1;
}

#ifdef __APPLE__
static char old_app[1100]; /* (the app set aside, beside it: removed at the next start) */
static void remove_app(const char *app)
{
    size_t n = strlen(app);
    struct stat st;
    if (n < 12 || strcmp(app + n - 4, ".app") || !strstr(app, "/.OpenTM2-") || lstat(app, &st)) return;
    const char *args[] = {"/bin/rm", "-rf", app, NULL};
    run(args);
}
/* the disk image's app copied beside this one, checked, then the two changed places */
static const char *put_in_place(const char *file)
{
    char mnt[1200], from[1300], fresh[1100];
    snprintf(mnt, sizeof mnt, "%supdate/image", base_dir);
    snprintf(from, sizeof from, "%s/OpenTM2.app", mnt);
    snprintf(fresh, sizeof fresh, "%s/.OpenTM2-new.app", parent_dir);
    SDL_CreateDirectory(mnt);
    const char *attach[] = {"/usr/bin/hdiutil", "attach", "-quiet", "-nobrowse", "-readonly", "-noautoopen", "-mountpoint", mnt, file, NULL};
    const char *detach[] = {"/usr/bin/hdiutil", "detach", "-quiet", "-force", mnt, NULL};
    const char *copy[] = {"/usr/bin/ditto", from, fresh, NULL};
    const char *check[] = {"/usr/bin/codesign", "--verify", "--strict", fresh, NULL};
    if (!run(attach)) return "the download could not be opened";
    remove_app(fresh);
    int ok = run(copy);
    run(detach);
    SDL_RemovePath(mnt);
    if (!ok || !run(check)) { remove_app(fresh); return "the new version could not be copied"; }
    remove_app(old_app);
    if (rename(target, old_app)) { remove_app(fresh); return "the new version could not be put in place"; }
    if (rename(fresh, target)) {
        rename(old_app, target);
        remove_app(fresh);
        return "the new version could not be put in place";
    }
    return NULL;
}
#else
/* the new AppImage over this one, the same name (its shortcuts still start it; the old one runs on from its open file) */
static const char *put_in_place(const char *file)
{
    unsigned char head[11] = {0};
    FILE *f = fopen(file, "rb");
    size_t n = f ? fread(head, 1, sizeof head, f) : 0;
    if (f) fclose(f);
    if (n != sizeof head || memcmp(head, "\177ELF", 4) || memcmp(head + 8, "AI\002", 3)) return "the download is not an AppImage";
    struct stat st;
    mode_t mode = stat(target, &st) ? 0755 : (st.st_mode & 0777) | 0500;
    if (chmod(file, mode) || rename(file, target)) return "the new version could not be put in place";
    return NULL;
}
#endif

static int SDLCALL install_thread(void *unused)
{
    (void)unused;
    char file[1300];
#ifdef __APPLE__
    snprintf(file, sizeof file, "%supdate", base_dir);
    SDL_CreateDirectory(file);
    snprintf(file, sizeof file, "%supdate/OpenTM2.dmg", base_dir);
#else
    snprintf(file, sizeof file, "%s.new", target); /* (beside it: a rename puts it in place whole) */
#endif
    remove(file);
    if (!download(file)) {
        remove(file);
        fail(SDL_GetAtomicInt(&cancel) ? "the update was stopped" : "the download failed");
        SDL_SetAtomicInt(&cancel, 0);
        return 0;
    }
    const char *wrong = put_in_place(file);
    remove(file);
    if (wrong) { /* (the old version is as it was; tried again, the download page) */
        target[0] = 0;
        fail(wrong);
        return 0;
    }
    fprintf(stderr, "update: %s in place (%s)\n", latest, target);
    SDL_SetAtomicInt(&state, UPDATE_READY);
    return 0;
}

static int SDLCALL check_thread(void *url)
{
    /* the system's curl, as a program of its own (no shell): no HTTPS library in the game */
    const char *args[] = {"curl", "-fsSL", "--max-time", "10", "-A", "TM2PC-Updater/" TM2PC_VERSION, (const char *)url, NULL};
    size_t len = 0;
    int code = -1, found = 0;
    SDL_Process *p = SDL_CreateProcess(args, true);
    char *json = p ? SDL_ReadProcess(p, &len, &code) : NULL;
    if (json && !code && json_string(json, "tag_name", NULL, latest, sizeof latest, NULL)) {
        const char *at = json, *end;
        char u[1024];
        while (json_string(json, "browser_download_url", at, u, sizeof u, &end)) { /* (one for this system) */
            size_t n = strlen(u), e = strlen(DOWNLOAD_ENDS);
            if (n > e && !SDL_strcasecmp(u + n - e, DOWNLOAD_ENDS) && !strncmp(u, "http", 4)) {
                snprintf(zip_url, sizeof zip_url, "%s", u);
                for (const char *s = at; (s = strstr(s, "\"size\":")) && s < end; s += 7) asset_size = atoi(s + 7); /* (its own: the last before its address) */
                break;
            }
            at = end;
        }
        found = zip_url[0] && version_newer(latest, TM2PC_VERSION);
        fprintf(stderr, "update: the newest is %s (this is %s)%s\n", latest, TM2PC_VERSION,
                found ? target[0] ? ": an update" : ": an update, by its download page" : zip_url[0] ? "" : ", none for this system");
    } else {
        fprintf(stderr, "update: no answer from %s\n", (const char *)url);
    }
    SDL_free(json);
    if (p) SDL_DestroyProcess(p);
    SDL_free(url);
    SDL_SetAtomicInt(&state, found ? UPDATE_AVAILABLE : UPDATE_NONE);
    return 0;
}

#ifndef __APPLE__
static char **restart_args;
static void restart_now(void) /* (at exit, the last: the profiles written and the servers told first) */
{
    if (!restart_args) return;
    fflush(NULL);
    for (int fd = 3; fd < 4096; fd++) { /* (this one's files end with it: not before, it runs from one of them) */
        int fl = fcntl(fd, F_GETFD);
        if (fl >= 0) fcntl(fd, F_SETFD, fl | FD_CLOEXEC);
    }
    execv(target, restart_args);
    fprintf(stderr, "update: cannot start the new version (%s)\n", strerror(errno));
}
#endif

void update_start(const char *base)
{
    snprintf(base_dir, sizeof base_dir, "%s", base);
    find_target();
#ifdef __APPLE__
    if (target[0]) {
        snprintf(old_app, sizeof old_app, "%s/.OpenTM2-old.app", parent_dir);
        remove_app(old_app);
    }
#else
    atexit(restart_now);
#endif
    const char *url = check_url();
    if (!url || SDL_strncmp(url, "http", 4)) return;
    SDL_SetAtomicInt(&state, UPDATE_CHECKING);
    SDL_Thread *t = SDL_CreateThread(check_thread, "update check", SDL_strdup(url));
    if (!t) SDL_SetAtomicInt(&state, UPDATE_NONE);
    else SDL_DetachThread(t);
}

void update_install(void)
{
    if (update_state() != UPDATE_AVAILABLE && update_state() != UPDATE_FAILED) return;
    if (!update_self()) {
        if (!SDL_OpenURL(DOWNLOAD_PAGE)) fprintf(stderr, "update: cannot open %s\n", DOWNLOAD_PAGE);
        return;
    }
    SDL_SetAtomicInt(&progress, 0);
    SDL_SetAtomicInt(&cancel, 0);
    SDL_SetAtomicInt(&state, UPDATE_DOWNLOADING);
    SDL_Thread *t = SDL_CreateThread(install_thread, "update install", NULL);
    if (t) SDL_DetachThread(t);
    else fail("cannot start the download");
}

void update_restart(void)
{
    if (update_state() != UPDATE_READY) return;
    SDL_setenv_unsafe("TM2PC_UPDATED_TO", latest, 1); /* (a dedicated server: never the same one twice, update_ui.c) */
    fprintf(stderr, "update: restarting as %s\n", latest);
    if (getenv("TM2PC_UPDATE_NO_RESTART")) exit(0); /* tests */
#ifdef __APPLE__
    /* (by the system, as from the Finder: a new app, not this one's process) */
    const char *args[40] = {"/usr/bin/open", "-n", target};
    int n = 3, argc = *_NSGetArgc();
    char **argv = *_NSGetArgv();
    if (argc > 1) args[n++] = "--args";
    for (int i = 1; i < argc && n < 39; i++) args[n++] = argv[i];
    if (!run(args)) { fail("cannot start the new version"); return; }
#else
    /* (as it was started: its disc, its options; the same process, so Steam still has its game) */
    static char line[8192], *args[64];
    FILE *f = fopen("/proc/self/cmdline", "rb");
    size_t len = f ? fread(line, 1, sizeof line - 1, f) : 0;
    if (f) fclose(f);
    int n = 0;
    for (size_t i = 0; i < len && n < 63; i += strlen(line + i) + 1) args[n++] = line + i;
    if (!n) args[n++] = target;
    args[0] = target;
    restart_args = args;
#endif
    exit(0);
}

#endif

void update_check_again(void)
{
    UpdateState st = update_state();
    const char *url = check_url();
    if ((st != UPDATE_NONE && st != UPDATE_FAILED) || !url || SDL_strncmp(url, "http", 4)) return;
    SDL_SetAtomicInt(&state, UPDATE_CHECKING);
    SDL_Thread *t = SDL_CreateThread(check_thread, "update check", SDL_strdup(url));
    if (!t) SDL_SetAtomicInt(&state, UPDATE_NONE);
    else SDL_DetachThread(t);
}
