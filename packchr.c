/*
    This file is part of packchr.

    packchr is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    packchr is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with packchr.  If not, see <http://www.gnu.org/licenses/>.
*/

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TILE_SIZE 16

static const char program_version[] = "packchr 1.0";

/* Prints usage message and exits. */
static void usage(void)
{
    printf(
        "Usage: packchr [--nametable-base=NUM] [--null-tile=NUM]\n"
        "               [--character-output=FILE] [--nametable-output=FILE]\n"
        "               [--character-size=SIZE] [--verbose]\n"
        "               [--help] [--usage] [--version]\n"
        "                FILE\n");
    exit(0);
}

/* Prints help message and exits. */
static void help(void)
{
    printf("Usage: packchr [OPTION...] FILE\n"
           "packchr finds the unique tiles in a NES character (CHR) file.\n\n"
           "Options:\n\n"
           "  --nametable-base=NUM            Index of the first packed tile (0 to 255, default 0)\n"
           "  --null-tile=NUM                 Reference blank tiles at NUM (0 to 255)\n"
           "                                  and omit them from the packed CHR\n"
           "  --character-output=FILE         Store packed CHR in FILE\n"
           "  --character-size=SIZE           Pad to SIZE bytes if necessary\n"
           "  --nametable-output=FILE         Store nametable in FILE\n"
           "  --verbose                       Print progress information to standard output\n"
           "  --help                          Give this help list\n"
           "  --usage                         Give a short usage message\n"
           "  --version                       Print program version\n");
    exit(0);
}

/* Prints version and exits. */
static void version(void)
{
    printf("%s\n", program_version);
    exit(0);
}

static long parse_number(const char *name, const char *value, long max)
{
    char *end;
    errno = 0;
    long number = strtol(value, &end, 0);
    if (errno == ERANGE || end == value || *end || number < 0 || number > max) {
        fprintf(stderr, "packchr: invalid %s `%s' (expected 0 to %ld)\n",
                name, value, max);
        exit(EXIT_FAILURE);
    }
    return number;
}

/* Compact the first occurrence of each tile into the front of the input. */
static size_t pack_chr(unsigned char *chr, size_t count, int null_tile,
                       size_t nametable_base, unsigned char *nametable)
{
    static const unsigned char blank[TILE_SIZE] = {0};
    size_t unique = 0;
    int warned = 0;

    for (size_t i = 0; i < count; ++i) {
        const unsigned char *tile = chr + i * TILE_SIZE;
        if (null_tile >= 0 && !memcmp(tile, blank, TILE_SIZE)) {
            nametable[i] = (unsigned char)null_tile;
            continue;
        }

        size_t index = 0;
        while (index < unique && memcmp(tile, chr + index * TILE_SIZE, TILE_SIZE))
            ++index;
        if (index == unique) {
            /* A new tile can only move to an earlier, already processed slot. */
            if (index != i)
                memcpy(chr + index * TILE_SIZE, tile, TILE_SIZE);
            ++unique;
        }

        index += nametable_base;
        if (index > 255 && !warned) {
            fprintf(stderr, "packchr: warning: tile index >= 256 (wrap-around). "
                    "Reduce the size or detail of the input and retry.\n");
            warned = 1;
        }
        nametable[i] = (unsigned char)index;
    }
    return unique;
}

static unsigned char *read_chr(const char *filename, size_t *tile_count)
{
    FILE *fp = fopen(filename, "rb");
    if (!fp) {
        fprintf(stderr, "packchr: failed to open `%s' for reading\n", filename);
        return NULL;
    }

    unsigned char *data = NULL;
    size_t size = 0;
    size_t capacity = 4096;
    for (;;) {
        unsigned char *buffer = realloc(data, capacity);
        if (!buffer) {
            fprintf(stderr, "packchr: failed to allocate memory for `%s'\n", filename);
            free(data);
            fclose(fp);
            return NULL;
        }
        data = buffer;
        size += fread(data + size, 1, capacity - size, fp);
        if (size < capacity)
            break;
        if (capacity > SIZE_MAX / 2) {
            fprintf(stderr, "packchr: input too large\n");
            free(data);
            fclose(fp);
            return NULL;
        }
        capacity *= 2;
    }
    int read_error = ferror(fp);
    if (fclose(fp) != 0 || read_error) {
        fprintf(stderr, "packchr: failed to read contents of `%s'\n", filename);
        free(data);
        return NULL;
    }

    if (size % TILE_SIZE)
        fprintf(stderr, "packchr: warning: `%s' is not a multiple of 16 bytes\n", filename);
    *tile_count = size / TILE_SIZE;
    return data;
}

static int write_file(const char *filename, const unsigned char *data,
                      size_t size, size_t min_size)
{
    static const unsigned char zeros[4096] = {0};
    FILE *fp = fopen(filename, "wb");
    if (!fp) {
        fprintf(stderr, "packchr: failed to open `%s' for writing\n", filename);
        return 0;
    }

    int failed = fwrite(data, 1, size, fp) != size;
    while (!failed && size < min_size) {
        size_t chunk = min_size - size;
        if (chunk > sizeof zeros)
            chunk = sizeof zeros;
        failed = fwrite(zeros, 1, chunk, fp) != chunk;
        size += chunk;
    }
    if (fclose(fp) != 0 || failed) {
        fprintf(stderr, "packchr: failed to write `%s'\n", filename);
        return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    const char *input_filename = NULL;
    const char *character_output_filename = "packchr.chr";
    const char *nametable_output_filename = "packchr.nam";
    size_t nametable_base = 0;
    int null_tile = -1;
    size_t pad_sz = 0;
    int verbose = 0;

    for (int i = 1; i < argc; ++i) {
        const char *p = argv[i];
        if (!strncmp("--nametable-base=", p, 17)) {
            nametable_base = (size_t)parse_number("nametable base", p + 17, 255);
        } else if (!strncmp("--character-output=", p, 19)) {
            character_output_filename = p + 19;
        } else if (!strncmp("--character-size=", p, 17)) {
            pad_sz = (size_t)parse_number("character size", p + 17, LONG_MAX);
        } else if (!strncmp("--nametable-output=", p, 19)) {
            nametable_output_filename = p + 19;
        } else if (!strncmp("--null-tile=", p, 12)) {
            null_tile = (int)parse_number("null tile", p + 12, 255);
        } else if (!strcmp("--verbose", p)) {
            verbose = 1;
        } else if (!strcmp("--help", p)) {
            help();
        } else if (!strcmp("--usage", p)) {
            usage();
        } else if (!strcmp("--version", p)) {
            version();
        } else if (!strncmp("--", p, 2)) {
            fprintf(stderr, "packchr: unrecognized option `%s'\n"
                    "Try `packchr --help' or `packchr --usage' for more information.\n", p);
            return EXIT_FAILURE;
        } else if (input_filename) {
            fprintf(stderr, "packchr: expected a single input file\n");
            return EXIT_FAILURE;
        } else {
            input_filename = p;
        }
    }

    if (!input_filename) {
        fprintf(stderr, "packchr: no filename given\n"
                "Try `packchr --help' or `packchr --usage' for more information.\n");
        return EXIT_FAILURE;
    }
    if (!strcmp(character_output_filename, nametable_output_filename)) {
        fprintf(stderr, "packchr: character and nametable output files must differ\n");
        return EXIT_FAILURE;
    }

    if (verbose)
        printf("reading `%s'\n", input_filename);
    size_t count;
    unsigned char *chr = read_chr(input_filename, &count);
    if (!chr)
        return EXIT_FAILURE;
    unsigned char *nametable = malloc(count ? count : 1);
    if (!nametable) {
        fprintf(stderr, "packchr: failed to allocate memory for nametable\n");
        free(chr);
        return EXIT_FAILURE;
    }

    if (verbose)
        printf("read %zu tile(s) (%zu bytes)\nprocessing\n", count, count * TILE_SIZE);
    size_t unique = pack_chr(chr, count, null_tile, nametable_base, nametable);
    if (verbose)
        printf("writing CHR to `%s' (%zu tile(s), %zu bytes)\n",
               character_output_filename, unique, unique * TILE_SIZE);
    int ok = write_file(character_output_filename, chr, unique * TILE_SIZE, pad_sz);
    if (ok) {
        if (verbose)
            printf("writing nametable to `%s' (%zu bytes)\n", nametable_output_filename, count);
        ok = write_file(nametable_output_filename, nametable, count, 0);
    }
    free(chr);
    free(nametable);
    if (!ok)
        return EXIT_FAILURE;

    if (verbose) {
        if (count) {
            double percent = 100.0 * (double)unique / (double)count;
            printf("compressed size: %u%%\n", (unsigned int)percent);
        } else {
            printf("compressed size: 0 B (empty input)\n");
        }
    }
    return 0;
}
