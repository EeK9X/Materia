/* tar_stub.c -- stands in for Windows' tar.exe in the Wine tests (Wine has none): "tar -xf <archive> -C <dir>" for zip
   archives whose files are stored, not compressed (zip -0), found anywhere in the file (a zip inside an exe, like
   ReShade's setup). Exit code 1 when it finds no zip. configurator_tests.sh puts it in Wine's system32. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <direct.h>

static unsigned rd16(const unsigned char* p) { return p[0] | (p[1] << 8); }
static unsigned rd32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }

static void mkparents(char* path) {
    for (char* c = path; *c; ++c) if (*c == '/' || *c == '\\') { char k = *c; *c = 0; _mkdir(path); *c = k; }
}
int main(int argc, char** argv) {
    const char *arc = 0, *dir = ".";
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "-xf") && i + 1 < argc) arc = argv[++i];
        else if (!strcmp(argv[i], "-C") && i + 1 < argc) dir = argv[++i];
    }
    if (!arc) return 2;
    FILE* f = fopen(arc, "rb"); if (!f) return 1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char* d = malloc(n + 1); if (fread(d, 1, n, f) != (size_t)n) return 1; fclose(f);
    long p = 0; int files = 0;
    while (p + 4 <= n && rd32(d + p) != 0x04034b50) ++p;            /* the first local header */
    while (p + 30 <= n && rd32(d + p) == 0x04034b50) {
        unsigned method = rd16(d + p + 8), size = rd32(d + p + 18), nl = rd16(d + p + 26), xl = rd16(d + p + 28);
        if (method != 0 || p + 30 + nl + xl + size > n) return 1;
        char path[1024]; snprintf(path, sizeof path, "%s/%.*s", dir, (int)nl, (const char*)d + p + 30);
        if (strstr(path, "..")) return 1;
        mkparents(path);
        if (nl && d[p + 30 + nl - 1] != '/') {
            FILE* o = fopen(path, "wb"); if (!o) return 1;
            fwrite(d + p + 30 + nl + xl, 1, size, o); fclose(o); ++files;
        }
        p += 30 + nl + xl + size;
    }
    return files ? 0 : 1;
}
