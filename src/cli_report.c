#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* putchar_unlocked */
#endif
#include "cli_report.h"

#include <inttypes.h>

/* JSON strings must be Unicode. Reject overlong sequences, surrogates
   and code points above U+10FFFF before emitting any part of a value. */
static int valid_utf8(bx_slice s)
{
    size_t i = 0;
    while (i < s.len) {
        uint8_t c = s.data[i++];
        if (c < 0x80)
            continue;
        if (c < 0xc2 || c > 0xf4)
            return 0;
        size_t n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        if (n > s.len - i)
            return 0;
        uint8_t next = s.data[i];
        if ((c == 0xe0 && next < 0xa0) || (c == 0xed && next >= 0xa0) ||
            (c == 0xf0 && next < 0x90) || (c == 0xf4 && next >= 0x90))
            return 0;
        for (size_t j = 0; j < n; ++j)
            if ((s.data[i++] & 0xc0) != 0x80)
                return 0;
    }
    return 1;
}

/* putchar would lock stdout for every byte, which can dominate the run time
   of large reports on macOS. bx prints from one thread. */
static void print_value(bx_slice s, const char *member, int json)
{
    int utf8 = valid_utf8(s);
    if (json)
        printf("{\"%s%s\":\"", member, utf8 ? "" : "_hex");
    for (size_t i = 0; i < s.len; ++i) {
        unsigned c = s.data[i];
        if (json && !utf8)
            printf("%02x", c);
        else if (c == '\\' || (json && c == '"'))
            printf("\\%c", (int)c);
        else if (c == '\t')
            fputs("\\t", stdout);
        else if (c == '\r')
            fputs("\\r", stdout);
        else if (c < 32 || c == 127 || (!utf8 && c >= 128))
            printf(json ? "\\u%04x" : "\\x%02x", c);
        else
            putchar_unlocked((int)c);
    }
    if (json)
        putchar('"');
}

static void print_summary(const bx_summary *s, int sample, int json, int grouped)
{
    int spread = s->count > (sample ? 1u : 0u);
    const struct { const char *name; double value; int defined; } fields[] = {
        {"min", s->min, s->count != 0}, {"max", s->max, s->count != 0},
        {"sum", s->sum, 1}, {"mean", s->mean, s->count != 0},
        {"variance", s->variance, spread}, {"stddev", s->stddev, spread}
    };
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; ++i) {
        if (json)
            printf(",\"%s\":", fields[i].name);
        else if (grouped)
            putchar('\t');
        else
            printf("%-11s", fields[i].name);
        if (fields[i].defined)
            printf(json ? "%.17g" : "%.15g", fields[i].value);
        else
            fputs(json ? "null" : "NA", stdout);
        if (!json && !grouped)
            putchar('\n');
    }
}

void cli_numeric_report(const bx_summary *s, int sample, int json)
{
    if (json)
        printf("{\"schema_version\":1,\"sample\":%s,\"count\":%" PRIu64
               ",\"missing\":%" PRIu64, sample ? "true" : "false", s->count, s->missing);
    else
        printf("Mode       %s\nCount      %" PRIu64 "\nMissing    %" PRIu64 "\n",
               sample ? "sample" : "population", s->count, s->missing);
    print_summary(s, sample, json, 0);
    if (json)
        puts("}");
}

bx_status cli_groups_report(const bx_groups *groups, bx_slice label, int sample, int json)
{
    /* Validate every result before emitting any bytes. Recomputing summaries
       avoids a second allocation proportional to the number of groups. */
    bx_summary s;
    for (size_t i = 0; i < groups->index.len; ++i) {
        bx_status status = bx_moments_summary(&groups->entries[i].moments, sample, &s);
        if (status != BX_OK)
            return status;
    }
    if (json)
        printf("{\"schema_version\":1,\"sample\":%s,\"rows\":%" PRIu64
               ",\"groups\":[", sample ? "true" : "false", groups->rows);
    else {
        if (label.len)
            print_value(label, "group", 0);
        else
            fputs("group", stdout);
        puts("\tcount\tmissing\tmin\tmax\tsum\tmean\tvariance\tstddev");
    }
    for (size_t i = 0; i < groups->index.len; ++i) {
        const bx_group *entry = &groups->entries[i];
        bx_status status = bx_moments_summary(&entry->moments, sample, &s);
        if (status != BX_OK)
            return status;
        if (json && i)
            putchar(',');
        print_value(entry->key, "group", json);
        if (json)
            printf(",\"count\":%" PRIu64 ",\"missing\":%" PRIu64, s.count, s.missing);
        else
            printf("\t%" PRIu64 "\t%" PRIu64, s.count, s.missing);
        print_summary(&s, sample, json, 1);
        putchar(json ? '}' : '\n');
    }
    if (json)
        puts("]}");
    return BX_OK;
}

void cli_schema_report(const bx_schema *schema, int json)
{
    if (json)
        printf("{\"schema_version\":1,\"rows\":%" PRIu64 ",\"columns\":[", schema->rows);
    else
        puts("column\ttype\tmissing");
    for (size_t i = 0; i < schema->width; ++i) {
        const bx_column *column = &schema->columns[i];
        if (json && i)
            putchar(',');
        if (column->name.len)
            print_value(column->name, "name", json);
        else if (json)
            fputs("{\"name\":null", stdout);
        else
            printf("%zu", i + 1);
        const char *type = bx_type_name(column->type);
        if (json)
            printf(",\"index\":%zu,\"type\":\"%s\",\"missing\":%" PRIu64 "}",
                   i + 1, type, column->missing);
        else
            printf("\t%s\t%" PRIu64 "\n", type, column->missing);
    }
    if (json)
        puts("]}");
}

void cli_freq_report(const bx_freq *freq, int json)
{
    if (json)
        printf("{\"schema_version\":1,\"total\":%" PRIu64
               ",\"distinct\":%zu,\"frequencies\":[", freq->total, freq->counts.len);
    else
        puts("value\tcount\tpercent");

    for (size_t i = 0; i < freq->counts.len; ++i) {
        const bx_freq_entry *entry = &freq->entries[i];
        if (json && i)
            putchar(',');
        print_value(entry->value, "value", json);
        if (json)
            printf(",\"count\":%" PRIu64 "}", entry->count);
        else
            printf("\t%" PRIu64 "\t%.2f%%\n", entry->count,
                   100.0 * (double)entry->count / (double)freq->total);
    }
    if (json)
        puts("]}");
}
