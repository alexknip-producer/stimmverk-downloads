/* Decode the validated SSI-263A memory file, one hexadecimal byte per line. */
#include <ctype.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc != 3) return 1;
    FILE *in = fopen(argv[1], "rb"), *out = fopen(argv[2], "wb");
    if (!in || !out) return 1;
    char line[256]; unsigned count = 0;
    while (fgets(line, sizeof line, in)) {
        char *p = line;
        while (isspace((unsigned char)*p)) ++p;
        char *end = p + strlen(p);
        while (end > p && isspace((unsigned char)end[-1])) *--end = 0;
        if (!*p || (p[0] == '/' && p[1] == '/')) continue;
        if (strlen(p) != 2 || !isxdigit((unsigned char)p[0]) || !isxdigit((unsigned char)p[1]) || count == 512) return 1;
        unsigned value;
        if (sscanf(p, "%2x", &value) != 1 || fputc(value, out) == EOF) return 1;
        ++count;
    }
    int ok = !ferror(in) && count == 512 && fclose(out) == 0;
    fclose(in);
    return ok ? 0 : 1;
}
