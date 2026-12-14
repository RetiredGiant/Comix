// Comix - Nintendo Switch icin modern CBR/CBZ okuyucu
// SDL2 + SDL2_image + SDL2_ttf + libarchive + libnx

#include <switch.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>
#include <archive.h>
#include <archive_entry.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

// ---------------------------------------------------------------- sabitler
static const int W = 1280, H = 720;
static const char* CACHE_DIR = "/switch/comix/cache";
static const char* PROG_FILE = "/switch/comix/progress.txt";

static const int LIST_Y = 124, LIST_H = 530, ITEM_H = 76, PITCH = 86;
static const float MAX_PIXELS = 8.0e6f;  // tek sayfa icin ust sinir (bellek korumasi)

struct Col { Uint8 r, g, b, a; };
static const Col C_BG    {8, 9, 12, 255};
static const Col C_SURF  {24, 27, 34, 255};
static const Col C_SURF2 {36, 40, 52, 255};
static const Col C_ACC   {108, 140, 255, 255};
static const Col C_TEXT  {232, 234, 240, 255};
static const Col C_SUB   {138, 144, 162, 255};
static const Col C_FOLD  {255, 184, 77, 255};
static const Col C_BLACK {0, 0, 0, 255};

// ---------------------------------------------------------------- globaller
static SDL_Window*   g_win = nullptr;
static SDL_Renderer* R     = nullptr;
static PadState      g_pad;
static PlFontData    g_font;
static bool          g_quit = false;
static int           g_maxTex = 8192;

static int           VW = 1280, VH = 720;   // okuyucu görünüm alanı (dikeyde 720x1280)
static int           g_rot = 0;             // 0 yatay, 1 dikey (sağa), 2 dikey (sola)
static SDL_Texture*  g_rt = nullptr;        // dikey mod için hedef doku
static int           g_redraw = 3;          // boşta çizimi atlamak için sayaç

enum Mode { M_BROWSE, M_READ };
static Mode g_mode = M_BROWSE;

// ---------------------------------------------------------------- yardimcilar
static std::string extOf(const std::string& n) {
    size_t slash = n.find_last_of('/');
    size_t p = n.find_last_of('.');
    if (p == std::string::npos || (slash != std::string::npos && p < slash)) return "";
    std::string e = n.substr(p + 1);
    for (auto& c : e) c = (char)tolower((unsigned char)c);
    return e;
}

static int natCmp(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        unsigned char ca = a[i], cb = b[j];
        if (isdigit(ca) && isdigit(cb)) {
            size_t i2 = i, j2 = j;
            while (i2 < a.size() && isdigit((unsigned char)a[i2])) i2++;
            while (j2 < b.size() && isdigit((unsigned char)b[j2])) j2++;
            size_t ia = i, jb = j;
            while (ia + 1 < i2 && a[ia] == '0') ia++;
            while (jb + 1 < j2 && b[jb] == '0') jb++;
            size_t la = i2 - ia, lb = j2 - jb;
            if (la != lb) return la < lb ? -1 : 1;
            int c = a.compare(ia, la, b, jb, lb);
            if (c) return c < 0 ? -1 : 1;
            i = i2; j = j2;
        } else {
            int la = tolower(ca), lb = tolower(cb);
            if (la != lb) return la < lb ? -1 : 1;
            i++; j++;
        }
    }
    if (i < a.size()) return 1;
    if (j < b.size()) return -1;
    return 0;
}

static std::string fmtSize(long long b) {
    char buf[32];
    if (b >= (1LL << 30)) snprintf(buf, sizeof buf, "%.1f GB", b / 1073741824.0);
    else if (b >= (1LL << 20)) snprintf(buf, sizeof buf, "%.1f MB", b / 1048576.0);
    else if (b >= 1024) snprintf(buf, sizeof buf, "%.0f KB", b / 1024.0);
    else snprintf(buf, sizeof buf, "%lld B", b);
    return buf;
}

static std::string hashHex(const std::string& s) {
    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    char buf[20];
    snprintf(buf, sizeof buf, "%016llx", h);
    return buf;
}

static void mkdirs(const std::string& p) {
    std::string cur;
    for (size_t i = 0; i < p.size(); i++) {
        cur += p[i];
        if (p[i] == '/' && i > 0) mkdir(cur.c_str(), 0777);
    }
    mkdir(p.c_str(), 0777);
}

static int rmTree(const std::string& p, long long* freed = nullptr) {
    int n = 0;
    DIR* d = opendir(p.c_str());
    if (!d) { remove(p.c_str()); return 0; }
    while (dirent* e = readdir(d)) {
        std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        std::string c = p + "/" + name;
        struct stat st;
        if (stat(c.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            n += rmTree(c, freed);
        } else {
            if (freed && stat(c.c_str(), &st) == 0) *freed += st.st_size;
            remove(c.c_str());
            n++;
        }
    }
    closedir(d);
    rmdir(p.c_str());
    return n;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ---------------------------------------------------------------- cizim
static void setCol(Col c, float al = 1.f) {
    SDL_SetRenderDrawColor(R, c.r, c.g, c.b, (Uint8)(c.a * clampf(al, 0, 1)));
}

static void fillRect(float x, float y, float w, float h, Col c, float al = 1.f) {
    setCol(c, al);
    SDL_Rect r{(int)x, (int)y, (int)w, (int)h};
    SDL_RenderFillRect(R, &r);
}

static void fillRound(float fx, float fy, float fw, float fh, int r, Col c, float al = 1.f) {
    int x = (int)fx, y = (int)fy, w = (int)fw, h = (int)fh;
    if (w <= 0 || h <= 0) return;
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    setCol(c, al);
    for (int i = 0; i < h; i++) {
        int inset = 0;
        if (i < r) {
            float dy = r - i - 0.5f;
            inset = (int)ceilf(r - sqrtf((float)r * r - dy * dy));
        } else if (i >= h - r) {
            float dy = i - (h - r) + 0.5f;
            inset = (int)ceilf(r - sqrtf((float)r * r - dy * dy));
        }
        SDL_Rect rc{x + inset, y + i, w - 2 * inset, 1};
        if (rc.w > 0) SDL_RenderFillRect(R, &rc);
    }
}

// --- yazi
struct Tx { SDL_Texture* t; int w, h; };
static std::map<int, TTF_Font*> g_fonts;
static std::unordered_map<std::string, Tx> g_tc;

static TTF_Font* fontSz(int sz) {
    auto it = g_fonts.find(sz);
    if (it != g_fonts.end()) return it->second;
    SDL_RWops* rw = SDL_RWFromMem(g_font.address, (int)g_font.size);
    TTF_Font* f = TTF_OpenFontRW(rw, 1, sz);
    g_fonts[sz] = f;
    return f;
}

static Tx getTx(const std::string& s, int sz) {
    std::string key = std::to_string(sz) + "|" + s;
    auto it = g_tc.find(key);
    if (it != g_tc.end()) return it->second;
    if (g_tc.size() > 500) {
        for (auto& kv : g_tc) if (kv.second.t) SDL_DestroyTexture(kv.second.t);
        g_tc.clear();
    }
    Tx tx{nullptr, 0, 0};
    TTF_Font* f = fontSz(sz);
    if (f && !s.empty()) {
        SDL_Color white{255, 255, 255, 255};
        SDL_Surface* surf = TTF_RenderUTF8_Blended(f, s.c_str(), white);
        if (surf) {
            tx.t = SDL_CreateTextureFromSurface(R, surf);
            tx.w = surf->w; tx.h = surf->h;
            SDL_FreeSurface(surf);
            if (tx.t) SDL_SetTextureBlendMode(tx.t, SDL_BLENDMODE_BLEND);
        }
    }
    g_tc[key] = tx;
    return tx;
}

// anchor: 0 sol, 1 orta, 2 sag. vc: y dikey ortayi belirtir.
static int drawText(const std::string& s, int sz, Col c, int x, int y,
                    int anchor = 0, float al = 1.f, bool vc = false) {
    Tx t = getTx(s, sz);
    if (!t.t) return 0;
    int dx = x;
    if (anchor == 1) dx = x - t.w / 2;
    else if (anchor == 2) dx = x - t.w;
    int dy = vc ? y - t.h / 2 : y;
    SDL_SetTextureColorMod(t.t, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(t.t, (Uint8)(255 * clampf(al, 0, 1)));
    SDL_Rect dst{dx, dy, t.w, t.h};
    SDL_RenderCopy(R, t.t, nullptr, &dst);
    return t.w;
}

static std::string ellipsize(const std::string& s, int sz, int maxW) {
    TTF_Font* f = fontSz(sz);
    int w = 0, h = 0;
    if (!f) return s;
    TTF_SizeUTF8(f, s.c_str(), &w, &h);
    if (w <= maxW) return s;
    std::string t = s;
    while (!t.empty()) {
        size_t n = t.size() - 1;
        while (n > 0 && (((unsigned char)t[n]) & 0xC0) == 0x80) n--;
        t.resize(n);
        std::string cand = t + "...";
        TTF_SizeUTF8(f, cand.c_str(), &w, &h);
        if (w <= maxW) return cand;
    }
    return "...";
}

// --- toast
static std::string g_toast;
static float g_toastT = 0;
static void toast(const std::string& s, float t = 2.6f) { g_toast = s; g_toastT = t; }

static void drawToast(int vw, int vh) {
    if (g_toastT <= 0) return;
    float al = std::min(1.f, g_toastT / 0.3f);
    Tx t = getTx(g_toast, 22);
    int w = t.w + 56;
    fillRound(vw / 2 - w / 2, vh - 138, w, 54, 27, C_SURF2, 0.96f * al);
    drawText(g_toast, 22, C_TEXT, vw / 2, vh - 138 + 27, 1, al, true);
}

// ---------------------------------------------------------------- kayit / ayarlar
struct Prog { int page; int total; };
static std::map<std::string, Prog> g_prog;
static std::string g_lastDir = "/";
static int  g_cfgFit = 0;
static bool g_cfgRtl = false;
static int  g_cfgRot = 0;

static void loadCfg() {
    FILE* f = fopen(PROG_FILE, "r");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (line[0] == 'P') {
            int pg = 0, tot = 0, off = 0;
            if (sscanf(line, "P\t%d\t%d\t%n", &pg, &tot, &off) >= 2 && off > 0)
                g_prog[std::string(line + off)] = Prog{pg, tot};
        } else if (line[0] == 'D' && n > 2) {
            g_lastDir = line + 2;
        } else if (line[0] == 'S') {
            int fit = 0, rtl = 0, rot = 0;
            int nr = sscanf(line, "S\t%d\t%d\t%d", &fit, &rtl, &rot);
            if (nr >= 2) { g_cfgFit = fit; g_cfgRtl = rtl != 0; if (nr >= 3) g_cfgRot = rot; }
        }
    }
    fclose(f);
}

static void saveCfg() {
    FILE* f = fopen(PROG_FILE, "w");
    if (!f) return;
    fprintf(f, "D\t%s\n", g_lastDir.c_str());
    fprintf(f, "S\t%d\t%d\t%d\n", g_cfgFit, g_cfgRtl ? 1 : 0, g_cfgRot);
    for (auto& kv : g_prog) fprintf(f, "P\t%d\t%d\t%s\n", kv.second.page, kv.second.total, kv.first.c_str());
    fclose(f);
}

// ---------------------------------------------------------------- yukleme ekrani
static void loadingFrame(const std::string& shownTitle, const std::string& sub, float prog) {
    setCol(C_BG);
    SDL_RenderClear(R);
    fillRound(W / 2 - 340, H / 2 - 120, 680, 240, 28, C_SURF);
    drawText("Açılıyor", 22, C_SUB, W / 2, H / 2 - 92, 1);
    drawText(shownTitle, 32, C_TEXT, W / 2, H / 2 - 56, 1);
    fillRound(W / 2 - 290, H / 2 + 14, 580, 10, 5, C_SURF2);
    if (prog >= 0) {
        fillRound(W / 2 - 290, H / 2 + 14, std::max(10.f, 580.f * clampf(prog, 0, 1)), 10, 5, C_ACC);
    } else {
        float ph = fmodf(SDL_GetTicks() / 900.f, 1.f);
        fillRound(W / 2 - 290 + ph * 480, H / 2 + 14, 100, 10, 5, C_ACC);
    }
    drawText(sub, 20, C_SUB, W / 2, H / 2 + 42, 1);
    drawText("B  İptal", 18, C_SUB, W / 2, H / 2 + 84, 1);
    SDL_RenderPresent(R);
}

// ---------------------------------------------------------------- arsiv acma
struct Comic {
    std::string path, title, dir, warn;
    std::vector<std::string> files;
};

static bool isImageName(const std::string& n) {
    std::string e = extOf(n);
    return e == "jpg" || e == "jpeg" || e == "png" || e == "gif" || e == "bmp";
}

static bool openComic(const std::string& path, const std::string& title, Comic& c, std::string& err) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) { err = "Dosya bulunamadı"; return false; }
    c.path = path; c.title = title; c.files.clear(); c.warn.clear();
    c.dir = std::string(CACHE_DIR) + "/" + hashHex(path + "|" + std::to_string((long long)st.st_size));

    std::string shown = ellipsize(title, 32, 620);

    // Onbellekte hazirsa dogrudan kullan
    {
        std::string idx = c.dir + "/index.txt";
        FILE* f = fopen(idx.c_str(), "r");
        if (f) {
            char line[512];
            while (fgets(line, sizeof line, f)) {
                size_t n = strlen(line);
                while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
                if (n) c.files.push_back(c.dir + "/" + line);
            }
            fclose(f);
            if (!c.files.empty()) return true;
        }
    }

    rmTree(c.dir);
    mkdirs(c.dir);
    loadingFrame(shown, "Arşiv açılıyor...", -1);

    struct archive* a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);
    if (archive_read_open_filename(a, path.c_str(), 65536) != ARCHIVE_OK) {
        const char* es = archive_error_string(a);
        err = es ? es : "Arşiv açılamadı";
        archive_read_free(a);
        rmTree(c.dir);
        return false;
    }

    std::vector<std::pair<std::string, std::string>> items;  // orijinal ad, onbellek dosya adi
    struct archive_entry* e = nullptr;
    int count = 0;
    bool cancelled = false, fatal = false;
    Uint32 lastDraw = 0;

    while (true) {
        int r = archive_read_next_header(a, &e);
        if (r == ARCHIVE_EOF) break;
        if (r == ARCHIVE_FATAL) {
            const char* es = archive_error_string(a);
            err = es ? es : "Arşiv okunamadı";
            fatal = true;
            break;
        }
        if (archive_entry_filetype(e) != AE_IFREG) continue;
        const char* pn = archive_entry_pathname(e);
        if (!pn) continue;
        std::string name = pn;
        if (!isImageName(name)) continue;
        if (name.find("__MACOSX") != std::string::npos) continue;
        size_t sl = name.find_last_of('/');
        std::string base = sl == std::string::npos ? name : name.substr(sl + 1);
        if (base.size() > 1 && base[0] == '.') continue;

        char fn[40];
        snprintf(fn, sizeof fn, "%05d.%s", count, extOf(name).c_str());
        std::string out = c.dir + "/" + fn;
        FILE* f = fopen(out.c_str(), "wb");
        if (!f) { err = "Önbelleğe yazılamadı (SD kart dolu olabilir)"; fatal = true; break; }

        const void* buf = nullptr;
        size_t sz = 0;
        la_int64_t off = 0;
        int rr;
        bool writeFail = false;
        while ((rr = archive_read_data_block(a, &buf, &sz, &off)) == ARCHIVE_OK) {
            if (fwrite(buf, 1, sz, f) != sz) { writeFail = true; break; }
        }
        fclose(f);
        if (writeFail) { err = "Yazma hatası (SD kart dolu olabilir)"; fatal = true; break; }
        if (rr == ARCHIVE_FATAL) {
            const char* es = archive_error_string(a);
            err = es ? es : "Arşiv bozuk";
            fatal = true;
            break;
        }
        items.push_back({name, fn});
        count++;

        Uint32 now = SDL_GetTicks();
        if (now - lastDraw > 50) {
            lastDraw = now;
            float pr = st.st_size > 0 ? (float)archive_filter_bytes(a, -1) / (float)st.st_size : -1.f;
            if (pr > 1.f) pr = 1.f;
            loadingFrame(shown, std::to_string(count) + " sayfa çıkarıldı", pr);
            SDL_Event ev;
            while (SDL_PollEvent(&ev)) {}
            padUpdate(&g_pad);
            if (padGetButtonsDown(&g_pad) & HidNpadButton_B) { cancelled = true; break; }
        }
    }
    archive_read_close(a);
    archive_read_free(a);

    if (cancelled) { rmTree(c.dir); err = "İptal edildi"; return false; }
    if (items.empty()) {
        rmTree(c.dir);
        if (err.empty()) err = "Arşivde görsel bulunamadı";
        return false;
    }

    std::sort(items.begin(), items.end(),
              [](const std::pair<std::string, std::string>& x, const std::pair<std::string, std::string>& y) {
                  return natCmp(x.first, y.first) < 0;
              });
    for (auto& it : items) c.files.push_back(c.dir + "/" + it.second);

    if (fatal) {
        c.warn = "Arşiv eksik/bozuk: ilk " + std::to_string(items.size()) + " sayfa açıldı";
        return true;  // index yazma: bir dahaki acilista tekrar denensin
    }
    std::string idx = c.dir + "/index.txt";
    FILE* f = fopen(idx.c_str(), "w");
    if (f) {
        for (auto& it : items) fprintf(f, "%s\n", it.second.c_str());
        fclose(f);
    }
    return true;
}

// ---------------------------------------------------------------- okuyucu
struct PTex { SDL_Texture* t = nullptr; int w = 0, h = 0; bool failed = false; };
static std::map<int, PTex> g_ptex;

struct ReaderS {
    Comic c;
    std::string shown, title;
    int   shownW = 0;
    int   page = 0;
    float zoom = 1.f, offX = 0, offY = 0;
    int   fit = 0;        // 0 sayfaya sigdir, 1 genislige sigdir
    bool  rtl = false;
    float hud = 0;
    bool  help = false;
    bool  snapTop = true;
    bool  anim = false;
    float tgtY = 0;
};
static ReaderS g_rd;

static PTex* getPage(int i, bool load) {
    if (i < 0 || i >= (int)g_rd.c.files.size()) return nullptr;
    auto it = g_ptex.find(i);
    if (it != g_ptex.end()) return &it->second;
    if (!load) return nullptr;
    PTex p;
    SDL_Surface* s = IMG_Load(g_rd.c.files[i].c_str());
    if (s) {
        float f = 1.f;
        float px = (float)s->w * (float)s->h;
        if (px > MAX_PIXELS) f = sqrtf(MAX_PIXELS / px);
        f = std::min(f, (float)g_maxTex / (float)s->w);
        f = std::min(f, (float)g_maxTex / (float)s->h);
        if (f < 0.999f) {
            int nw = std::max(1, (int)(s->w * f)), nh = std::max(1, (int)(s->h * f));
            SDL_Surface* d = SDL_CreateRGBSurfaceWithFormat(0, nw, nh, 32, SDL_PIXELFORMAT_RGBA32);
            if (d) {
                SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_NONE);
                SDL_BlitScaled(s, nullptr, d, nullptr);
                SDL_FreeSurface(s);
                s = d;
            }
        }
        p.t = SDL_CreateTextureFromSurface(R, s);
        p.w = s->w; p.h = s->h;
        SDL_FreeSurface(s);
    }
    if (!p.t) p.failed = true;
    g_ptex[i] = p;
    return &g_ptex[i];
}

static void evictPages() {
    for (auto it = g_ptex.begin(); it != g_ptex.end();) {
        if (std::abs(it->first - g_rd.page) > 1) {
            if (it->second.t) SDL_DestroyTexture(it->second.t);
            it = g_ptex.erase(it);
        } else ++it;
    }
}

static void freeAllPages() {
    for (auto& kv : g_ptex) if (kv.second.t) SDL_DestroyTexture(kv.second.t);
    g_ptex.clear();
}

struct Geo { float dw, dh, maxX, maxY; };

static Geo geoOf(const PTex& p) {
    float base = g_rd.fit == 0 ? std::min((float)VW / p.w, (float)VH / p.h) : (float)VW / p.w;
    float s = base * g_rd.zoom;
    Geo g;
    g.dw = p.w * s; g.dh = p.h * s;
    g.maxX = std::max(0.f, (g.dw - VW) / 2);
    g.maxY = std::max(0.f, (g.dh - VH) / 2);
    return g;
}

static void clampPan(const Geo& g) {
    g_rd.offX = clampf(g_rd.offX, -g.maxX, g.maxX);
    g_rd.offY = clampf(g_rd.offY, -g.maxY, g.maxY);
}

static void saveReadProgress() {
    g_prog[g_rd.c.path] = Prog{g_rd.page, (int)g_rd.c.files.size()};
    saveCfg();
}

static void gotoPage(int n) {
    int total = (int)g_rd.c.files.size();
    n = std::max(0, std::min(total - 1, n));
    if (n == g_rd.page) {
        toast(n == 0 ? "İlk sayfa" : "Son sayfa", 1.2f);
        return;
    }
    g_rd.page = n;
    g_rd.snapTop = true;
    g_rd.anim = false;
    g_rd.zoom = 1.f;
    g_rd.hud = 2.2f;
    evictPages();
    saveReadProgress();
}

static void zoomAt(float ratio, float cx, float cy) {
    PTex* p = getPage(g_rd.page, false);
    float nz = clampf(g_rd.zoom * ratio, 1.f, 6.f);
    float r = nz / g_rd.zoom;
    float cxr = cx - VW / 2.f, cyr = cy - VH / 2.f;
    g_rd.offX = cxr + (g_rd.offX - cxr) * r;
    g_rd.offY = cyr + (g_rd.offY - cyr) * r;
    g_rd.zoom = nz;
    g_rd.anim = false;
    if (p && p->t) clampPan(geoOf(*p));
}

static void advance() {
    PTex* p = getPage(g_rd.page, false);
    if (p && p->t) {
        Geo g = geoOf(*p);
        if (g.maxY > 1.f && g_rd.offY > -g.maxY + 2.f) {
            g_rd.tgtY = std::max(-g.maxY, g_rd.offY - VH * 0.85f);
            g_rd.anim = true;
            return;
        }
    }
    gotoPage(g_rd.page + 1);
}

static void leaveReader();

// ---- dikey / yatay görünüm yardımcıları
// Ekran koordinatını okuyucu görünüm alanına çevirir (dikey modda 90 derece döner).
static void scrToView(float x, float y, float& vx, float& vy) {
    if (g_mode != M_READ || g_rot == 0) { vx = x; vy = y; return; }
    float rx = x - W / 2.f, ry = y - H / 2.f;
    if (g_rot == 1) { vx = VW / 2.f + ry; vy = VH / 2.f - rx; }
    else            { vx = VW / 2.f - ry; vy = VH / 2.f + rx; }
}

static void dScrToView(float dx, float dy, float& vx, float& vy) {
    if (g_mode != M_READ || g_rot == 0) { vx = dx; vy = dy; return; }
    if (g_rot == 1) { vx = dy; vy = -dx; }
    else            { vx = -dy; vy = dx; }
}

static bool applyRot(int r) {
    if (r != 0 && !g_rt) {
        g_rt = SDL_CreateTexture(R, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, 720, 1280);
        if (g_rt) SDL_SetTextureBlendMode(g_rt, SDL_BLENDMODE_NONE);
        else r = 0;
    }
    g_rot = r;
    VW = r ? 720 : 1280;
    VH = r ? 1280 : 720;
    g_rd.zoom = 1.f;
    g_rd.snapTop = true;
    g_rd.anim = false;
    return true;
}

static void drawLogo(int x, int y, int s) {
    fillRound(x, y, s, s, s * 22 / 100, C_ACC);
    int pw = s * 56 / 100, ph = s * 68 / 100;
    int px = x + (s - pw) / 2, py = y + (s - ph) / 2;
    fillRound(px, py, pw, ph, s * 8 / 100, C_TEXT);
    Col ink{20, 26, 60, 255};
    int g = std::max(2, s / 16);
    int ix = px + g, iy = py + g, iw = pw - 2 * g, ih = ph - 2 * g;
    int topH = ih * 45 / 100;
    int rr = std::max(1, g / 2);
    fillRound(ix, iy, iw, topH, rr, ink);
    int botH = ih - topH - g;
    int halfW = (iw - g) / 2;
    fillRound(ix, iy + topH + g, halfW, botH, rr, ink);
    fillRound(ix + halfW + g, iy + topH + g, halfW, botH, rr, ink);
}

static void drawReader(float dt) {
    bool useRt = g_rot != 0 && g_rt;
    if (useRt) SDL_SetRenderTarget(R, g_rt);
    setCol(C_BLACK);
    SDL_RenderClear(R);

    PTex* p = getPage(g_rd.page, true);
    if (!p || !p->t) {
        drawText("Sayfa açılamadı", 30, C_SUB, VW / 2, VH / 2, 1, 1.f, true);
    } else {
        Geo g = geoOf(*p);
        if (g_rd.snapTop) {
            g_rd.offX = 0;
            g_rd.offY = g.maxY;
            g_rd.snapTop = false;
        }
        if (g_rd.anim) {
            g_rd.offY += (g_rd.tgtY - g_rd.offY) * std::min(1.f, dt * 14.f);
            if (fabsf(g_rd.tgtY - g_rd.offY) < 0.5f) { g_rd.offY = g_rd.tgtY; g_rd.anim = false; }
        }
        clampPan(g);
        SDL_Rect dst;
        dst.w = (int)g.dw; dst.h = (int)g.dh;
        dst.x = (int)(VW / 2.f + g_rd.offX - g.dw / 2);
        dst.y = (int)(VH / 2.f + g_rd.offY - g.dh / 2);
        SDL_RenderCopy(R, p->t, nullptr, &dst);
    }

    int total = (int)g_rd.c.files.size();
    float pr = total > 0 ? (float)(g_rd.page + 1) / total : 0;

    if (g_rd.hud > 0) {
        float al = std::min(1.f, g_rd.hud / 0.35f);
        int mw = VW - 80 - 250;
        if (g_rd.shownW != mw) { g_rd.shown = ellipsize(g_rd.title, 26, mw); g_rd.shownW = mw; }
        fillRect(0, 0, VW, 76, C_BLACK, 0.68f * al);
        drawText(g_rd.shown, 26, C_TEXT, 40, 38, 0, al, true);
        std::string info = std::string(g_rd.fit ? "Genişlik" : "Sayfa") + (g_rd.rtl ? "  |  Sağdan sola" : "");
        drawText(info, 18, C_SUB, VW - 40, 38, 2, al, true);
        char pb[32];
        snprintf(pb, sizeof pb, "%d / %d", g_rd.page + 1, total);
        Tx t = getTx(pb, 24);
        int pw = t.w + 56;
        fillRound(VW / 2 - pw / 2, VH - 76, pw, 48, 24, C_BLACK, 0.72f * al);
        drawText(pb, 24, C_TEXT, VW / 2, VH - 76 + 24, 1, al, true);
        fillRect(0, VH - 5, VW, 5, C_SURF2, 0.8f * al);
        fillRect(0, VH - 5, VW * pr, 5, C_ACC, al);
    } else {
        fillRect(0, VH - 3, VW * pr, 3, C_ACC, 0.55f);
    }

    if (g_rd.help) {
        const char* rows[][2] = {
            {"L / R", "Önceki / sonraki sayfa"},
            {"A", "Akıllı ilerle (önce kaydır, sonra çevir)"},
            {"Çubuklar", "Sayfayı kaydır"},
            {"ZL / ZR", "Uzaklaştır / yakınlaştır"},
            {"Y", "Sığdırma: sayfa / genişlik"},
            {"X", "Döndür: yatay / dikey sağ / dikey sol"},
            {"-", "Okuma yönü: soldan sağa / sağdan sola"},
            {"Dokunma", "Kenarlar sayfa çevirir, orta menüyü açar"},
            {"Sürükle / 2 parmak", "Kaydır / yakınlaştır"},
            {"B", "Kütüphaneye dön"},
        };
        bool port = VW < VH;
        int cw = port ? VW - 40 : 820, chh = port ? 1040 : 640;
        int cx = (VW - cw) / 2, cy = (VH - chh) / 2;
        fillRect(0, 0, VW, VH, C_BLACK, 0.72f);
        fillRound(cx, cy, cw, chh, 28, C_SURF, 0.98f);
        drawText("Kontroller", 32, C_TEXT, VW / 2, cy + 22, 1);
        int y = cy + 86;
        for (auto& r : rows) {
            if (port) {
                drawText(r[0], 22, C_ACC, cx + 28, y);
                drawText(r[1], 20, C_TEXT, cx + 28, y + 30);
                y += 84;
            } else {
                drawText(r[0], 22, C_ACC, cx + 32, y);
                drawText(r[1], 22, C_TEXT, cx + 250, y);
                y += 46;
            }
        }
        drawText("+  Kapat", 20, C_SUB, VW / 2, cy + chh - 44, 1);
    }

    drawToast(VW, VH);

    if (useRt) {
        SDL_SetRenderTarget(R, nullptr);
        setCol(C_BLACK);
        SDL_RenderClear(R);
        SDL_Rect dst{(W - VW) / 2, (H - VH) / 2, VW, VH};
        SDL_RenderCopyEx(R, g_rt, nullptr, &dst, g_rot == 1 ? 90.0 : 270.0, nullptr, SDL_FLIP_NONE);
    }
}

// ---------------------------------------------------------------- kutuphane
struct Entry {
    std::string name, path, shown;
    bool dir = false;
    long long size = 0;
};

static std::string g_path = "/", g_pathShown;
static std::vector<Entry> g_list;
static int   g_sel = 0;
static float g_scroll = 0, g_scrollT = 0, g_selY = 0;
static std::map<std::string, int> g_selMem;

static float maxScroll() {
    return std::max(0.f, (float)g_list.size() * PITCH - 10 - LIST_H);
}

static void ensureVisible() {
    float top = (float)g_sel * PITCH, bot = top + ITEM_H;
    if (top < g_scrollT) g_scrollT = top;
    if (bot > g_scrollT + LIST_H) g_scrollT = bot - LIST_H;
    g_scrollT = clampf(g_scrollT, 0, maxScroll());
}

static std::string parentOf(const std::string& p) {
    if (p == "/") return "/";
    std::string s = p;
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    size_t k = s.find_last_of('/');
    if (k == std::string::npos || k == 0) return "/";
    return s.substr(0, k);
}

static void refreshList(const std::string& path, const std::string& selectName) {
    DIR* d = opendir(path.c_str());
    if (!d) { toast("Klasör açılamadı"); return; }
    g_selMem[g_path] = g_sel;
    g_path = path;
    g_list.clear();
    while (dirent* de = readdir(d)) {
        std::string n = de->d_name;
        if (n == "." || n == ".." || n[0] == '.') continue;
        std::string full = (path == "/") ? "/" + n : path + "/" + n;
        struct stat st;
        if (stat(full.c_str(), &st) != 0) continue;
        Entry e;
        e.name = n; e.path = full; e.dir = S_ISDIR(st.st_mode); e.size = st.st_size;
        if (!e.dir) {
            std::string x = extOf(n);
            if (x != "cbr" && x != "cbz" && x != "rar" && x != "zip") continue;
        }
        g_list.push_back(e);
    }
    closedir(d);
    std::sort(g_list.begin(), g_list.end(), [](const Entry& a, const Entry& b) {
        if (a.dir != b.dir) return a.dir;
        return natCmp(a.name, b.name) < 0;
    });
    int s = 0;
    bool found = false;
    if (!selectName.empty()) {
        for (size_t i = 0; i < g_list.size(); i++)
            if (g_list[i].name == selectName) { s = (int)i; found = true; break; }
    }
    if (!found) {
        auto it = g_selMem.find(path);
        if (it != g_selMem.end()) s = it->second;
    }
    if (s >= (int)g_list.size()) s = std::max(0, (int)g_list.size() - 1);
    g_sel = s;
    g_scrollT = clampf((float)g_sel * PITCH - LIST_H / 2.f + ITEM_H / 2.f, 0, maxScroll());
    g_scroll = g_scrollT;
    g_selY = (float)g_sel * PITCH;
    g_lastDir = path;
    g_pathShown = ellipsize(path, 20, 1100);
    saveCfg();
}

static void startReading(const Entry& e) {
    std::string title = e.name;
    size_t p = title.find_last_of('.');
    if (p != std::string::npos) title = title.substr(0, p);

    Comic c;
    std::string err;
    if (!openComic(e.path, title, c, err)) {
        toast(err.empty() ? "Açılamadı" : err, 3.5f);
        return;
    }
    g_rd = ReaderS();
    g_rd.c = c;
    g_rd.title = title;
    g_rd.fit = g_cfgFit;
    g_rd.rtl = g_cfgRtl;
    applyRot(g_cfgRot);
    g_rd.hud = 3.5f;
    auto it = g_prog.find(c.path);
    int start = 0;
    if (it != g_prog.end()) start = std::max(0, std::min((int)c.files.size() - 1, it->second.page));
    g_rd.page = start;
    freeAllPages();
    g_mode = M_READ;
    saveReadProgress();
    if (!c.warn.empty()) toast(c.warn, 4.f);
    else if (start > 0) toast("Kaldığın yerden devam: sayfa " + std::to_string(start + 1), 2.5f);
}

static void leaveReader() {
    saveReadProgress();
    freeAllPages();
    g_mode = M_BROWSE;
}

static void activate(int idx) {
    if (idx < 0 || idx >= (int)g_list.size()) return;
    Entry e = g_list[idx];
    if (e.dir) refreshList(e.path, "");
    else startReading(e);
}

static int hint(int x, const char* key, const char* label) {
    Tx k = getTx(key, 18);
    int bw = std::max(32, k.w + 20);
    fillRound(x, 676, bw, 32, 16, C_SURF2);
    drawText(key, 18, C_TEXT, x + bw / 2, 676 + 16, 1, 1.f, true);
    int lw = drawText(label, 20, C_SUB, x + bw + 10, 676 + 16, 0, 1.f, true);
    return x + bw + 10 + lw + 34;
}

static void drawBrowser(float dt) {
    setCol(C_BG);
    SDL_RenderClear(R);

    // ust bilgi
    drawLogo(60, 22, 56);
    drawText("Comix", 44, C_TEXT, 132, 24);
    drawText(g_pathShown, 20, C_SUB, 134, 82);

    // animasyonlar
    g_scroll += (g_scrollT - g_scroll) * std::min(1.f, dt * 12.f);
    float targetSelY = (float)g_sel * PITCH;
    g_selY += (targetSelY - g_selY) * std::min(1.f, dt * 16.f);
    if (fabsf(g_scrollT - g_scroll) < 0.3f) g_scroll = g_scrollT;
    if (fabsf(targetSelY - g_selY) < 0.3f) g_selY = targetSelY;

    SDL_Rect clip{0, LIST_Y - 6, W, LIST_H + 12};
    SDL_RenderSetClipRect(R, &clip);

    int n = (int)g_list.size();
    if (n == 0) {
        drawText("Bu klasörde çizgi roman yok", 26, C_SUB, W / 2, LIST_Y + 200, 1);
        drawText("CBR, CBZ, RAR ve ZIP dosyaları burada listelenir", 20, C_SUB, W / 2, LIST_Y + 242, 1);
    } else {
        int first = std::max(0, (int)floorf(g_scroll / PITCH) - 1);
        int last = std::min(n - 1, (int)ceilf((g_scroll + LIST_H) / PITCH) + 1);
        const int RX = 60, RW = 1160;

        for (int i = first; i <= last; i++) {
            float y = LIST_Y + i * PITCH - g_scroll;
            fillRound(RX, y, RW, ITEM_H, 18, C_SURF);
        }
        // hareketli secim vurgusu
        {
            float y = LIST_Y + g_selY - g_scroll;
            fillRound(RX - 3, y - 3, RW + 6, ITEM_H + 6, 21, C_ACC);
            fillRound(RX, y, RW, ITEM_H, 18, C_SURF2);
        }
        for (int i = first; i <= last; i++) {
            Entry& e = g_list[i];
            float y = LIST_Y + i * PITCH - g_scroll;
            // ikon
            if (e.dir) {
                fillRound(RX + 24, y + 22, 24, 12, 4, C_FOLD);
                fillRound(RX + 24, y + 28, 48, 30, 6, C_FOLD);
            } else {
                fillRound(RX + 28, y + 16, 38, 46, 7, C_ACC);
                fillRect(RX + 36, y + 28, 22, 3, C_SURF, 0.9f);
                fillRect(RX + 36, y + 37, 22, 3, C_SURF, 0.9f);
                fillRect(RX + 36, y + 46, 14, 3, C_SURF, 0.9f);
            }
            if (e.shown.empty()) {
                std::string nm = e.name;
                if (!e.dir) {
                    size_t p = nm.find_last_of('.');
                    if (p != std::string::npos) nm = nm.substr(0, p);
                }
                e.shown = ellipsize(nm, 26, e.dir ? 900 : 640);
            }
            drawText(e.shown, 26, C_TEXT, RX + 96, (int)y + 12);
            if (e.dir) {
                drawText("Klasör", 18, C_SUB, RX + 96, (int)y + 46);
            } else {
                auto it = g_prog.find(e.path);
                if (it != g_prog.end() && it->second.total > 0) {
                    char sb[48];
                    snprintf(sb, sizeof sb, "Sayfa %d / %d", it->second.page + 1, it->second.total);
                    drawText(sb, 18, C_ACC, RX + 96, (int)y + 46);
                    float fr = (float)(it->second.page + 1) / it->second.total;
                    fillRound(RX + RW - 360, y + 35, 220, 6, 3, C_BG, 0.8f);
                    fillRound(RX + RW - 360, y + 35, std::max(6.f, 220 * fr), 6, 3, C_ACC);
                } else {
                    drawText(fmtSize(e.size), 18, C_SUB, RX + 96, (int)y + 46);
                }
                std::string ex = extOf(e.name);
                for (auto& ch : ex) ch = (char)toupper((unsigned char)ch);
                fillRound(RX + RW - 110, y + 24, 76, 28, 14, C_BG, 0.7f);
                drawText(ex, 16, C_SUB, RX + RW - 72, (int)y + 38, 1, 1.f, true);
            }
        }
        // kaydirma cubugu
        float ms = maxScroll();
        if (ms > 0) {
            float th = std::max(40.f, LIST_H * (LIST_H / (LIST_H + ms)));
            float ty = LIST_Y + (LIST_H - th) * (g_scroll / ms);
            fillRound(W - 38, ty, 6, th, 3, C_SUB, 0.45f);
        }
    }
    SDL_RenderSetClipRect(R, nullptr);

    // alt ipuclari
    int x = 60;
    x = hint(x, "A", "Aç");
    x = hint(x, "B", "Üst klasör");
    x = hint(x, "X", "Önbelleği temizle");
    x = hint(x, "+", "Çıkış");
}

// ---------------------------------------------------------------- dokunmatik
struct Fing { float x, y; };
static std::map<SDL_FingerID, Fing> g_fing;
static float  g_tapX = 0, g_tapY = 0, g_travel = 0;
static Uint32 g_tapT = 0;
static bool   g_multi = false, g_dragged = false;

static void onTap(float x, float y) {
    if (g_mode == M_READ) {
        if (g_rd.help) { g_rd.help = false; return; }
        float vx, vy;
        scrToView(x, y, vx, vy);
        if (vx < VW * 0.3f) { if (g_rd.rtl) gotoPage(g_rd.page + 1); else gotoPage(g_rd.page - 1); }
        else if (vx > VW * 0.7f) { if (g_rd.rtl) gotoPage(g_rd.page - 1); else gotoPage(g_rd.page + 1); }
        else g_rd.hud = g_rd.hud > 0 ? 0 : 3.f;
    } else {
        if (y < LIST_Y || y > LIST_Y + LIST_H) return;
        float yy = y - LIST_Y + g_scroll;
        int idx = (int)floorf(yy / PITCH);
        float inner = yy - idx * PITCH;
        if (idx >= 0 && idx < (int)g_list.size() && inner <= ITEM_H && x > 50 && x < W - 50) {
            g_sel = idx;
            activate(idx);
        }
    }
}

static void onDrag(float dx, float dy) {
    if (g_mode == M_READ) {
        if (g_rd.help) return;
        PTex* p = getPage(g_rd.page, false);
        float vx, vy;
        dScrToView(dx, dy, vx, vy);
        g_rd.offX += vx;
        g_rd.offY += vy;
        g_rd.anim = false;
        if (p && p->t) clampPan(geoOf(*p));
    } else {
        g_scroll = clampf(g_scroll - dy, 0, maxScroll());
        g_scrollT = g_scroll;
    }
}

static void handleEvent(const SDL_Event& ev) {
    g_redraw = 3;
    switch (ev.type) {
    case SDL_QUIT:
        g_quit = true;
        break;
    case SDL_FINGERDOWN: {
        if (g_fing.empty()) {
            g_tapX = ev.tfinger.x * W; g_tapY = ev.tfinger.y * H;
            g_travel = 0; g_multi = false; g_dragged = false; g_tapT = SDL_GetTicks();
        } else {
            g_multi = true; g_dragged = true;
        }
        g_fing[ev.tfinger.fingerId] = Fing{ev.tfinger.x * W, ev.tfinger.y * H};
        break;
    }
    case SDL_FINGERMOTION: {
        auto it = g_fing.find(ev.tfinger.fingerId);
        if (it == g_fing.end()) break;
        float ox = it->second.x, oy = it->second.y;
        float nx = ev.tfinger.x * W, ny = ev.tfinger.y * H;
        if (g_fing.size() == 2) {
            auto o = g_fing.begin();
            if (o == it) ++o;
            float d0 = hypotf(ox - o->second.x, oy - o->second.y);
            float d1 = hypotf(nx - o->second.x, ny - o->second.y);
            if (g_mode == M_READ && !g_rd.help && d0 > 20 && d1 > 20) {
                float vx, vy;
                scrToView((nx + o->second.x) / 2, (ny + o->second.y) / 2, vx, vy);
                zoomAt(d1 / d0, vx, vy);
            }
        } else if (g_fing.size() == 1) {
            float dx = ev.tfinger.dx * W, dy = ev.tfinger.dy * H;
            g_travel += hypotf(dx, dy);
            if (g_travel > 14) g_dragged = true;
            if (g_dragged) onDrag(dx, dy);
        }
        it->second = Fing{nx, ny};
        break;
    }
    case SDL_FINGERUP: {
        g_fing.erase(ev.tfinger.fingerId);
        if (g_fing.empty() && !g_multi && !g_dragged && SDL_GetTicks() - g_tapT < 500)
            onTap(g_tapX, g_tapY);
        break;
    }
    default: break;
    }
}

// ---------------------------------------------------------------- giris
static float g_repT = 0;

static void moveSel(int d) {
    if (g_list.empty()) return;
    g_sel = std::max(0, std::min((int)g_list.size() - 1, g_sel + d));
    ensureVisible();
}

static bool updateBrowser(float dt) {
    padUpdate(&g_pad);
    u64 down = padGetButtonsDown(&g_pad);
    u64 held = padGetButtons(&g_pad);
    bool act = down != 0;

    if (down & HidNpadButton_Up) { moveSel(-1); g_repT = 0.35f; }
    else if (down & HidNpadButton_Down) { moveSel(1); g_repT = 0.35f; }
    else if (held & (HidNpadButton_Up | HidNpadButton_Down)) {
        g_repT -= dt;
        if (g_repT <= 0) { moveSel((held & HidNpadButton_Up) ? -1 : 1); g_repT = 0.07f; }
        act = true;
    }
    if (down & HidNpadButton_L) moveSel(-6);
    if (down & HidNpadButton_R) moveSel(6);

    if (down & (HidNpadButton_A)) activate(g_sel);
    if ((down & HidNpadButton_B) && g_path != "/") {
        std::string from = g_path;
        size_t k = from.find_last_of('/');
        std::string name = k == std::string::npos ? "" : from.substr(k + 1);
        refreshList(parentOf(from), name);
    }
    if (down & HidNpadButton_X) {
        long long freed = 0;
        rmTree(CACHE_DIR, &freed);
        mkdirs(CACHE_DIR);
        toast("Önbellek temizlendi: " + fmtSize(freed));
    }
    if (down & HidNpadButton_Plus) g_quit = true;
    return act;
}

static bool updateReader(float dt) {
    padUpdate(&g_pad);
    u64 down = padGetButtonsDown(&g_pad);
    u64 held = padGetButtons(&g_pad);
    bool act = down != 0;

    if (g_rd.help) {
        if (down & (HidNpadButton_Plus | HidNpadButton_B | HidNpadButton_A)) g_rd.help = false;
        return true;
    }

    if (down & HidNpadButton_B) { leaveReader(); return true; }
    if (down & HidNpadButton_Plus) { g_rd.help = true; return true; }

    if (down & HidNpadButton_R) gotoPage(g_rd.page + 1);
    if (down & HidNpadButton_L) gotoPage(g_rd.page - 1);
    if (down & HidNpadButton_Right) gotoPage(g_rd.page + (g_rd.rtl ? -1 : 1));
    if (down & HidNpadButton_Left) gotoPage(g_rd.page + (g_rd.rtl ? 1 : -1));
    if (down & HidNpadButton_A) advance();

    if (down & HidNpadButton_Y) {
        g_rd.fit ^= 1;
        g_cfgFit = g_rd.fit;
        g_rd.zoom = 1.f;
        g_rd.snapTop = true;
        g_rd.anim = false;
        g_rd.hud = 2.f;
        saveCfg();
        toast(g_rd.fit ? "Genişliğe sığdır" : "Sayfaya sığdır", 1.4f);
    }
    if (down & HidNpadButton_X) {
        applyRot((g_rot + 1) % 3);
        g_cfgRot = g_rot;
        g_rd.hud = 2.f;
        saveCfg();
        toast(g_rot == 0 ? "Yatay görünüm" : (g_rot == 1 ? "Dikey görünüm (sağa)" : "Dikey görünüm (sola)"), 1.8f);
    }
    if (down & HidNpadButton_Minus) {
        g_rd.rtl = !g_rd.rtl;
        g_cfgRtl = g_rd.rtl;
        g_rd.hud = 2.f;
        saveCfg();
        toast(g_rd.rtl ? "Okuma yönü: sağdan sola" : "Okuma yönü: soldan sağa", 1.6f);
    }

    if (held & HidNpadButton_ZR) { zoomAt(expf(1.5f * dt), VW / 2.f, VH / 2.f); act = true; }
    if (held & HidNpadButton_ZL) { zoomAt(expf(-1.5f * dt), VW / 2.f, VH / 2.f); act = true; }

    HidAnalogStickState sl = padGetStickPos(&g_pad, 0);
    HidAnalogStickState sr = padGetStickPos(&g_pad, 1);
    float sx = sl.x / 32767.f + sr.x / 32767.f;
    float sy = sl.y / 32767.f + sr.y / 32767.f;
    if (fabsf(sx) < 0.18f) sx = 0;
    if (fabsf(sy) < 0.18f) sy = 0;
    if (sx != 0 || sy != 0) {
        PTex* p = getPage(g_rd.page, false);
        float vx, vy;
        dScrToView(-sx * 950.f * dt, sy * 950.f * dt, vx, vy);
        g_rd.offX += vx;
        g_rd.offY += vy;
        g_rd.anim = false;
        if (p && p->t) clampPan(geoOf(*p));
        act = true;
    }
    return act;
}

// ---------------------------------------------------------------- main
int main(int argc, char** argv) {
    (void)argc; (void)argv;

    mkdirs(CACHE_DIR);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&g_pad);

    plInitialize(PlServiceType_User);
    plGetSharedFontByType(&g_font, PlSharedFontType_Standard);

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) return 1;
    TTF_Init();
    IMG_Init(IMG_INIT_JPG | IMG_INIT_PNG);

    g_win = SDL_CreateWindow("Comix", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H, SDL_WINDOW_SHOWN);
    R = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_RenderSetLogicalSize(R, W, H);
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);

    SDL_RendererInfo ri;
    if (SDL_GetRendererInfo(R, &ri) == 0) {
        int m = std::min(ri.max_texture_width, ri.max_texture_height);
        if (m > 0) g_maxTex = std::min(m, 8192);
    }

    loadCfg();
    {
        DIR* d = opendir(g_lastDir.c_str());
        if (d) closedir(d); else g_lastDir = "/";
    }
    refreshList(g_lastDir, "");

    Uint64 prev = SDL_GetPerformanceCounter();
    const double freq = (double)SDL_GetPerformanceFrequency();

    while (appletMainLoop() && !g_quit) {
        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)((now - prev) / freq);
        prev = now;
        if (dt > 0.05f) dt = 0.05f;

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) handleEvent(ev);

        bool act;
        if (g_mode == M_READ) act = updateReader(dt);
        else act = updateBrowser(dt);
        if (!g_fing.empty()) act = true;

        if (g_toastT > 0) g_toastT -= dt;
        if (g_mode == M_READ && g_rd.hud > 0) g_rd.hud -= dt;

        // Sadece bir şey değişiyorsa çiz; boştayken işlemciyi ve ekranı dinlendir (pil).
        bool busy = act || g_toastT > 0;
        if (g_mode == M_READ) busy = busy || g_rd.hud > 0 || g_rd.anim;
        else busy = busy || fabsf(g_scrollT - g_scroll) > 0.3f ||
                    fabsf((float)g_sel * PITCH - g_selY) > 0.3f;
        if (busy) g_redraw = 3;

        if (g_redraw > 0) {
            g_redraw--;
            if (g_mode == M_READ) drawReader(dt);
            else { drawBrowser(dt); drawToast(W, H); }
            SDL_RenderPresent(R);
        } else {
            SDL_Delay(30);
        }

        // boşta kalınca komşu sayfaları önceden yükle
        if (g_mode == M_READ && !act && !g_rd.help) {
            int nx = g_rd.page + 1, pv = g_rd.page - 1, tot = (int)g_rd.c.files.size();
            if (nx < tot && !getPage(nx, false)) getPage(nx, true);
            else if (pv >= 0 && !getPage(pv, false)) getPage(pv, true);
        }
    }

    if (g_mode == M_READ) saveReadProgress();
    freeAllPages();
    if (g_rt) SDL_DestroyTexture(g_rt);
    for (auto& kv : g_tc) if (kv.second.t) SDL_DestroyTexture(kv.second.t);
    for (auto& kv : g_fonts) if (kv.second) TTF_CloseFont(kv.second);
    TTF_Quit();
    IMG_Quit();
    if (R) SDL_DestroyRenderer(R);
    if (g_win) SDL_DestroyWindow(g_win);
    SDL_Quit();
    plExit();
    return 0;
}
