#include "workload_io.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_nonneg_i32(const char *s, int32_t min_val, int32_t *out) {
    if (!s || !*s) {
        return -1;
    }
    if (!isdigit((unsigned char)s[0])) {
        return -1;
    }
    for (const char *p = s; *p; p++) {
        if (!isdigit((unsigned char)*p)) {
            return -1;
        }
    }
    errno = 0;
    char *end = NULL;
    long long v = strtoll(s, &end, 10);
    if (errno != 0 || !end || *end != '\0') {
        return -1;
    }
    if (v < (long long)min_val || v > (long long)INT32_MAX) {
        return -1;
    }
    *out = (int32_t)v;
    return 0;
}

int workload_parse_bursts(const char *csv,
                          int32_t bursts[MAX_BURSTS],
                          int32_t *out_count,
                          char *err,
                          size_t err_sz) {
    if (!csv || !*csv) {
        snprintf(err, err_sz, "empty burst list");
        return -1;
    }
    int32_t count = 0;
    const char *p = csv;
    while (1) {
        if (count >= MAX_BURSTS) {
            snprintf(err, err_sz, "too many bursts (max %d)", MAX_BURSTS);
            return -1;
        }
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        if (len == 0) {
            snprintf(err, err_sz, "empty burst value in '%s'", csv);
            return -1;
        }
        if (len >= 32) {
            snprintf(err, err_sz, "burst value too long in '%s'", csv);
            return -1;
        }
        char tok[32];
        memcpy(tok, p, len);
        tok[len] = '\0';

        int32_t val = 0;
        if (parse_nonneg_i32(tok, 1, &val) != 0) {
            snprintf(err, err_sz, "invalid burst duration '%s' (must be integer >= 1)", tok);
            return -1;
        }
        bursts[count++] = val;
        if (!comma) {
            break;
        }
        p = comma + 1;
    }
    if ((count % 2) == 0) {
        snprintf(err, err_sz,
                 "burst list has even count (%d); must alternate CPU,IO,...,CPU and end with CPU",
                 count);
        return -1;
    }
    *out_count = count;
    return 0;
}

static char *trim_whitespace(char *s) {
    while (*s && isspace((unsigned char)*s)) {
        s++;
    }
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    return s;
}

static int parse_line(char *line, int lineno, WorkerRecord *rec, char *err, size_t err_sz) {
    memset(rec, 0, sizeof(*rec));
    char *s = trim_whitespace(line);
    if (*s == '\0' || *s == '#') {
        return 1; /* skip */
    }

    char *tokens[5];
    int ntok = 0;
    char *p = s;
    while (*p && ntok < 5) {
        while (*p && isspace((unsigned char)*p)) {
            p++;
        }
        if (!*p) {
            break;
        }
        tokens[ntok++] = p;
        while (*p && !isspace((unsigned char)*p)) {
            p++;
        }
        if (*p) {
            *p++ = '\0';
        }
    }
    if (ntok != 4) {
        snprintf(err, err_sz,
                 "line %d: expected 4 fields 'pid arrival priority cpu,io,cpu,...', found %d%s",
                 lineno, ntok, ntok >= 5 ? "+" : "");
        return -1;
    }

    if (parse_nonneg_i32(tokens[0], 1, &rec->workload_pid) != 0) {
        snprintf(err, err_sz, "line %d: invalid pid '%s' (must be integer >= 1)", lineno, tokens[0]);
        return -1;
    }
    if (parse_nonneg_i32(tokens[1], 0, &rec->arrival) != 0) {
        snprintf(err, err_sz, "line %d: invalid arrival '%s' (must be integer >= 0)", lineno, tokens[1]);
        return -1;
    }
    if (parse_nonneg_i32(tokens[2], 0, &rec->priority) != 0) {
        snprintf(err, err_sz, "line %d: invalid priority '%s' (must be integer >= 0)", lineno, tokens[2]);
        return -1;
    }

    char berr[256];
    if (workload_parse_bursts(tokens[3], rec->bursts, &rec->burst_count, berr, sizeof(berr)) != 0) {
        snprintf(err, err_sz, "line %d: %s", lineno, berr);
        return -1;
    }
    return 0;
}

static int ensure_unique_pid(const WorkerRecord *arr, size_t count, int32_t pid,
                             int lineno, char *err, size_t err_sz) {
    for (size_t i = 0; i < count; i++) {
        if (arr[i].workload_pid == pid) {
            snprintf(err, err_sz, "line %d: duplicate pid %d", lineno, pid);
            return -1;
        }
    }
    return 0;
}

static int cmp_by_pid(const void *a, const void *b) {
    const WorkerRecord *pa = (const WorkerRecord *)a;
    const WorkerRecord *pb = (const WorkerRecord *)b;
    if (pa->arrival != pb->arrival) {
        return (pa->arrival < pb->arrival) ? -1 : 1;
    }
    return (pa->workload_pid < pb->workload_pid) ? -1 : (pa->workload_pid > pb->workload_pid ? 1 : 0);
}

int workload_load_file(const char *path, Workload *out, char *err, size_t err_sz) {
    memset(out, 0, sizeof(*out));
    FILE *fp = fopen(path, "r");
    if (!fp) {
        snprintf(err, err_sz, "cannot open workload file '%s': %s", path, strerror(errno));
        return -1;
    }

    size_t cap = 16;
    out->procs = xmalloc(cap * sizeof(WorkerRecord));
    char line[4096];
    int lineno = 0;

    while (fgets(line, sizeof(line), fp) != NULL) {
        lineno++;
        size_t len = strlen(line);
        if (len == sizeof(line) - 1 && line[len - 1] != '\n' && !feof(fp)) {
            snprintf(err, err_sz, "line %d: line exceeds maximum length (%zu)", lineno, sizeof(line) - 1);
            fclose(fp);
            workload_free(out);
            return -1;
        }
        WorkerRecord rec;
        int rc = parse_line(line, lineno, &rec, err, err_sz);
        if (rc < 0) {
            fclose(fp);
            workload_free(out);
            return -1;
        }
        if (rc == 1) {
            continue;
        }
        if (ensure_unique_pid(out->procs, out->count, rec.workload_pid, lineno, err, err_sz) != 0) {
            fclose(fp);
            workload_free(out);
            return -1;
        }
        if (out->count == cap) {
            cap *= 2;
            out->procs = xrealloc(out->procs, cap * sizeof(WorkerRecord));
        }
        out->procs[out->count++] = rec;
    }

    if (ferror(fp)) {
        snprintf(err, err_sz, "error reading '%s': %s", path, strerror(errno));
        fclose(fp);
        workload_free(out);
        return -1;
    }
    fclose(fp);

    if (out->count == 0) {
        snprintf(err, err_sz, "workload file '%s' contains no processes", path);
        workload_free(out);
        return -1;
    }

    qsort(out->procs, out->count, sizeof(WorkerRecord), cmp_by_pid);
    workload_basename(path, out->name, sizeof(out->name));
    snprintf(out->source, sizeof(out->source), "%s", path);
    return 0;
}

int workload_load_string(const char *text, const char *name, Workload *out, char *err, size_t err_sz) {
    memset(out, 0, sizeof(*out));
    if (!text) {
        snprintf(err, err_sz, "null workload string");
        return -1;
    }
    size_t cap = 16;
    out->procs = xmalloc(cap * sizeof(WorkerRecord));
    const char *p = text;
    int lineno = 0;
    char line[4096];

    while (*p) {
        lineno++;
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len >= sizeof(line)) {
            snprintf(err, err_sz, "line %d: line exceeds maximum length", lineno);
            workload_free(out);
            return -1;
        }
        memcpy(line, p, len);
        line[len] = '\0';

        WorkerRecord rec;
        int rc = parse_line(line, lineno, &rec, err, err_sz);
        if (rc < 0) {
            workload_free(out);
            return -1;
        }
        if (rc == 0) {
            if (ensure_unique_pid(out->procs, out->count, rec.workload_pid, lineno, err, err_sz) != 0) {
                workload_free(out);
                return -1;
            }
            if (out->count == cap) {
                cap *= 2;
                out->procs = xrealloc(out->procs, cap * sizeof(WorkerRecord));
            }
            out->procs[out->count++] = rec;
        }
        if (!nl) {
            break;
        }
        p = nl + 1;
    }

    if (out->count == 0) {
        snprintf(err, err_sz, "workload contains no processes");
        workload_free(out);
        return -1;
    }
    qsort(out->procs, out->count, sizeof(WorkerRecord), cmp_by_pid);
    snprintf(out->name, sizeof(out->name), "%s", name ? name : "memory");
    snprintf(out->source, sizeof(out->source), "%s", "<memory>");
    return 0;
}

int workload_format_bursts(const WorkerRecord *rec, char *buf, size_t buf_sz) {
    if (!rec || !buf || buf_sz == 0) {
        return -1;
    }
    size_t pos = 0;
    buf[0] = '\0';
    for (int32_t i = 0; i < rec->burst_count; i++) {
        int n = snprintf(buf + pos, buf_sz - pos, "%s%d", i == 0 ? "" : ",", rec->bursts[i]);
        if (n < 0 || (size_t)n >= buf_sz - pos) {
            return -1;
        }
        pos += (size_t)n;
    }
    return 0;
}

int workload_save_file(const char *path, const Workload *w, char *err, size_t err_sz) {
    FILE *fp = fopen(path, "w");
    if (!fp) {
        snprintf(err, err_sz, "cannot write workload file '%s': %s", path, strerror(errno));
        return -1;
    }
    fprintf(fp, "# pid arrival priority cpu,io,cpu,...\n");
    char bbuf[1024];
    for (size_t i = 0; i < w->count; i++) {
        const WorkerRecord *r = &w->procs[i];
        if (workload_format_bursts(r, bbuf, sizeof(bbuf)) != 0) {
            snprintf(err, err_sz, "failed to format bursts for pid %d", r->workload_pid);
            fclose(fp);
            return -1;
        }
        fprintf(fp, "%d %d %d %s\n", r->workload_pid, r->arrival, r->priority, bbuf);
    }
    if (ferror(fp) || fclose(fp) != 0) {
        snprintf(err, err_sz, "error finishing write to '%s': %s", path, strerror(errno));
        return -1;
    }
    return 0;
}
