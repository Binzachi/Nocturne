// SPDX-License-Identifier: GPL-2.0-only
// Emit only the actual compiler-derived records consumed by Linux 7.3.9
// sumversion.c. Ninja, not these records, owns compilation dependencies.
#define _XOPEN_SOURCE 700
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static_assert(__STDC_VERSION__ == 202311L, "Finalized C23 required");

static bool path_char(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '/' || c == '.' || c == '_' ||
           c == '-' || c == '+' || c == ',';
}

/* Restrict the fixed production contract to its established unambiguous path
 * alphabet. In particular no Make escapes, shell syntax, whitespace or NUL.
 * Preserve lexical ../ spellings below the declared roots for sumversion. */
static bool safe_relative(const char *p)
{
    if (!*p || *p == '/') return false;
    size_t depth = 0;
    for (const char *q = p; ; ) {
        const char *end = q;
        while (*end && *end != '/') {
            if (!path_char((unsigned char)*end)) return false;
            ++end;
        }
        size_t n = (size_t)(end - q);
        if (!n) return false;
        if (n == 2 && q[0] == '.' && q[1] == '.') {
            if (!depth) return false;
            --depth;
        } else if (!(n == 1 && q[0] == '.')) {
            ++depth;
        }
        if (!*end) return depth != 0;
        q = end + 1;
    }
}

static bool under(const char *path, const char *root)
{
    size_t n = strlen(root);
    return strncmp(path, root, n) == 0 && path[n] == '/' &&
           safe_relative(path + n + 1);
}

static bool input_path(const char *p, const char *source, const char *build)
{
    return *p == '/' ? under(p, source) || under(p, build) : safe_relative(p);
}

static bool suffix(const char *p, const char *s)
{
    size_t n = strlen(p), m = strlen(s);
    return n >= m && memcmp(p + n - m, s, m) == 0;
}

static bool regular_input(const char *p, const char *source, const char *build)
{
    struct stat st;
    char *resolved = realpath(p, NULL);
    if (!resolved) return false;
    bool good = (under(resolved, source) || under(resolved, build)) &&
                stat(resolved, &st) == 0 && S_ISREG(st.st_mode);
    free(resolved);
    return good;
}

/* The compiler emits a single -MT rule, with backslash-newline continuation.
 * Reject other syntax instead of attempting to interpret arbitrary Make text.
 * Tokens borrow storage from the single depfile buffer. */
static bool separators(char **cursor, bool *ended)
{
    char *p = *cursor;
    while (*p == ' ' || *p == '\t' || (*p == '\\' && p[1] == '\n')) {
        p += *p == '\\' ? 2 : 1;
    }
    if (*p == '\n') {
        ++p;
        while (*p == '\n' || *p == ' ' || *p == '\t') ++p;
        if (*p) return false;
        *ended = true;
    } else if (!*p) {
        *ended = true;
    }
    *cursor = p;
    return true;
}

int main(int argc, char **argv)
{
    if (argc != 7) {
        fputs("Usage: module-source-record DEPFILE ABS_OBJECT RAW_MEMBER SOURCE_ROOT BUILD_ROOT RECORD\n", stderr);
        return EXIT_FAILURE;
    }
    const char *depfile = argv[1], *object = argv[2], *member = argv[3];
    const char *source = argv[4], *build = argv[5], *output = argv[6];
    char *data = NULL, *temp = NULL, **selected = NULL, *dir = NULL;
    FILE *in = NULL, *out = NULL;
    size_t capacity = 0, used = 0, selected_capacity = 0;
    int result = EXIT_FAILURE;
    bool temp_created = false;
    const char *reason = "invalid argument or path contract";
    const char *base = strrchr(member, '/');
    if (!base || !safe_relative(member) || !suffix(member, ".o") ||
        !under(object, build) || !suffix(object, ".o") ||
        !under(depfile, build) || !suffix(depfile, ".o.d") ||
        !under(output, build) || !suffix(output, ".o.cmd") ||
        *source != '/' || *build != '/' || !safe_relative(source + 1) ||
        !safe_relative(build + 1)) goto done;
    size_t objectlen = strlen(object);
    if (strncmp(depfile, object, objectlen) != 0 || strcmp(depfile + objectlen, ".d") != 0)
        goto done;
    const char *objectbase = strrchr(object, '/') + 1;
    size_t parentlen = (size_t)(objectbase - object);
    size_t namelen = strlen(objectbase);
    if (strncmp(output, object, parentlen) != 0 || output[parentlen] != '.' ||
        strncmp(output + parentlen + 1, objectbase, namelen) != 0 ||
        strcmp(output + parentlen + 1 + namelen, ".cmd") != 0) goto done;
    char *resolved = realpath(member, NULL);
    bool same_object = resolved && strcmp(resolved, object) == 0;
    free(resolved);
    if (!same_object || !regular_input(depfile, source, build)) goto done;
    size_t dirlen = (size_t)(base + 1 - member);
    dir = malloc(dirlen + 1);
    if (!dir) { reason = "directory allocation failed"; goto done; }
    memcpy(dir, member, dirlen);
    dir[dirlen] = '\0';
    struct stat st;
    if (lstat(output, &st) == 0) {
        if (!S_ISREG(st.st_mode) || st.st_uid != geteuid()) goto done;
    } else if (errno != ENOENT) goto done;
    reason = "cannot read actual compiler dependency file";
    in = fopen(depfile, "r");
    if (!in) goto done;
    ssize_t length = getdelim(&data, &capacity, '\0', in);
    bool read_ok = length > 0 && feof(in) && !ferror(in) &&
                   memchr(data, '\0', (size_t)length) == NULL;
    int closed = fclose(in);
    in = NULL;
    if (!read_ok || closed != 0) goto done;

    reason = "unexpected compiler depfile rule or dependency spelling";
    char *p = strchr(data, ':');
    if (!p) goto done;
    *p++ = '\0';
    if (strcmp(data, object) != 0) goto done;
    char *primary = NULL;
    bool ended = false;
    while (!ended) {
        if (!separators(&p, &ended)) goto done;
        if (ended) break;
        char *token = p;
        while (*p && path_char((unsigned char)*p)) ++p;
        if (token == p || (*p && *p != ' ' && *p != '\t' && *p != '\n' &&
                          !(*p == '\\' && p[1] == '\n'))) goto done;
        char delimiter = *p;
        *p = '\0';
        if (!input_path(token, source, build)) goto done;
        if (!primary) {
            if (!(suffix(token, ".c") || suffix(token, ".S") || suffix(token, ".s")) ||
                !regular_input(token, source, build)) goto done;
            primary = token;
        } else if (!suffix(token, "include/generated/autoconf.h")) {
            // Exactly the lexical same-directory selection in sumversion.c,
            // without its unchecked null-pointer arithmetic on unrelated paths.
            const char *hit = strstr(token, dir);
            if (hit && hit + dirlen - 1 == strrchr(token, '/')) {
                bool duplicate = false;
                for (size_t i = 0; i < used; ++i) {
                    if (strcmp(selected[i], token) == 0) { duplicate = true; break; }
                }
                if (!duplicate) {
                    if (!regular_input(token, source, build)) goto done;
                    if (used == selected_capacity) {
                        size_t next = selected_capacity ? selected_capacity * 2 : 8;
                        if (next < selected_capacity || next > SIZE_MAX / sizeof(*selected)) {
                            reason = "dependency allocation overflow"; goto done;
                        }
                        char **replacement = realloc(selected, next * sizeof(*selected));
                        if (!replacement) { reason = "dependency allocation failed"; goto done; }
                        selected = replacement;
                        selected_capacity = next;
                    }
                    selected[used++] = token;
                }
            }
        }
        // The delimiter was replaced with NUL to retain the token. Advance
        // over the original delimiter without losing the next rule boundary.
        if (delimiter == '\0') ended = true;
        else if (delimiter == '\\') p += 2;
        else if (delimiter == '\n') {
            ++p;
            while (*p == '\n' || *p == ' ' || *p == '\t') ++p;
            if (*p) goto done;
            ended = true;
        } else ++p;
    }
    if (!primary) goto done;

    reason = "cannot atomically produce source-version record";
    size_t outlen = strlen(output);
    if (outlen > SIZE_MAX - sizeof(".XXXXXX")) goto done;
    temp = malloc(outlen + sizeof(".XXXXXX"));
    if (!temp) goto done;
    memcpy(temp, output, outlen);
    memcpy(temp + outlen, ".XXXXXX", sizeof(".XXXXXX"));
    int fd = mkstemp(temp);
    if (fd < 0) goto done;
    temp_created = true;
    out = fdopen(fd, "w");
    if (!out) { close(fd); goto done; }
    bool written = fprintf(out, "# Nocturne source-version record; actual compiler dependencies only.\n"
                                "source_%s := %s\n"
                                "deps_%s := \\\n", member, primary, member) >= 0;
    for (size_t i = 0; written && i < used; ++i)
        written = fprintf(out, "  %s \\\n", selected[i]) >= 0;
    if (written) written = fputs("# End of source-version dependencies.\n", out) != EOF;
    closed = fclose(out);
    out = NULL;
    if (!written || closed != 0 || rename(temp, output) != 0) goto done;
    free(temp);
    temp = NULL;
    result = EXIT_SUCCESS;
done:
    if (in) fclose(in);
    if (out) fclose(out);
    if (temp) {
        if (temp_created && unlink(temp) != 0) perror("module-source-record: temporary record cleanup");
        free(temp);
    }
    free(selected);
    free(dir);
    free(data);
    if (result != EXIT_SUCCESS) fprintf(stderr, "module-source-record: %s: %s\n", member, reason);
    return result;
}
