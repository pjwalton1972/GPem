// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Stands in for GamePark Holdings' libSDL_inifile, which many GP2X programs were linked with:
// settings in groups, "[group]" then "name = value".
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
typedef struct Entry { struct Entry* next; char *group, *name, *value; } Entry;
static Entry* entries;
static char path[4096];
static int open_, changed;

static char* copy(const char* s) { char* d = malloc(strlen(s) + 1); return strcpy(d, s); }
static char* trimmed(char* s) {
    char* e;
    while (isspace((unsigned char)*s)) s++;
    e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}
static Entry* find(const char* group, const char* name) {
    Entry* e;
    for (e = entries; e; e = e->next) if (!strcmp(e->group, group ? group : "") && !strcmp(e->name, name)) return e;
    return 0;
}
static void drop(Entry* e) { free(e->group); free(e->name); free(e->value); free(e); }
static void set(const char* group, const char* name, const char* value) {
    Entry *e = find(group, name), **p;
    if (e) { free(e->value); e->value = copy(value); return; }
    e = malloc(sizeof *e);
    e->next = 0; e->group = copy(group ? group : ""); e->name = copy(name); e->value = copy(value);
    for (p = &entries; *p; p = &(*p)->next) {}
    *p = e;
}
int INI_Open(const char* file) {
    char line[4096], group[256] = "";
    FILE* f;
    if (open_) return 0;
    strncpy(path, file, sizeof path - 1);
    changed = 0;
    open_ = 1;
    f = fopen(file, "r");
    if (!f) return 1;
    while (fgets(line, sizeof line, f)) {
        char *s = trimmed(line), *q;
        if (*s == '[' && (q = strchr(s, ']'))) { *q = 0; strncpy(group, trimmed(s + 1), sizeof group - 1); }
        else if (*s && *s != ';' && *s != '#' && (q = strchr(s, '='))) {
            char* v = trimmed(q + 1);
            const size_t n = strlen(v);
            *q = 0;
            if (n > 1 && *v == '"' && v[n - 1] == '"') { v[n - 1] = 0; v++; }
            set(group, trimmed(s), v);
        }
    }
    fclose(f);
    return 1;
}
void INI_Close(void) {
    FILE* f = open_ && changed ? fopen(path, "w") : 0;
    while (entries) {
        Entry* e = entries;
        Entry** p = &e->next;
        if (f && *e->group) fprintf(f, "[%s]\n", e->group);
        if (f) fprintf(f, "%s = \"%s\"\n", e->name, e->value);
        while (*p) { // the rest of its group goes with it
            Entry* o = *p;
            if (strcmp(o->group, e->group)) { p = &o->next; continue; }
            if (f) fprintf(f, "%s = \"%s\"\n", o->name, o->value);
            *p = o->next;
            drop(o);
        }
        if (f) fputc('\n', f);
        entries = e->next;
        drop(e);
    }
    if (f) fclose(f);
    open_ = 0;
}
const char* INI_ReadText(const char* g, const char* n, const char* d) { Entry* e = find(g, n); return e ? e->value : d; }
int INI_ReadInt(const char* g, const char* n, int d) { Entry* e = find(g, n); return e ? (int)strtol(e->value, 0, 0) : d; }
float INI_ReadFloat(const char* g, const char* n, float d) { Entry* e = find(g, n); return e ? (float)atof(e->value) : d; }
int INI_ReadBool(const char* g, const char* n, int d) {
    Entry* e = find(g, n);
    if (!e) return d;
    return !strcasecmp(e->value, "true") || !strcasecmp(e->value, "yes") || !strcasecmp(e->value, "on") || atoi(e->value) != 0;
}
void INI_WriteText(const char* g, const char* n, const char* v) { set(g, n, v ? v : ""); changed = 1; }
void INI_WriteInt(const char* g, const char* n, int v) { char b[32]; sprintf(b, "%d", v); INI_WriteText(g, n, b); }
void INI_WriteFloat(const char* g, const char* n, float v) { char b[64]; sprintf(b, "%f", v); INI_WriteText(g, n, b); }
void INI_WriteBool(const char* g, const char* n, int v) { INI_WriteText(g, n, v ? "true" : "false"); }
