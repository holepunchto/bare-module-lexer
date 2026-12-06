// Throughput benchmark of the lexer over a corpus of real JavaScript files.
//
// Usage:
//   lex <corpus> [seconds=10]   Lex the corpus repeatedly and report MB/s.
//   lex <corpus> --digest       Lex the corpus once and print a digest of every
//                               result, for checking that a change to the
//                               lexer does not change its output.
//
// <corpus> is a file listing one path per line, for example:
//   find node_modules -name '*.js' -size -2M | sort > corpus.txt
//
// The files are read into memory up front and lexed in list order, so a run
// measures the lexer alone.
//
// When built with coz.h available (HAVE_COZ), every 64 KiB lexed is a coz
// throughput progress point ("64KiB"), so that progress is proportional to
// bytes rather than to files of very different sizes.
//
// BENCH_CALIBRATE_SPIN (iterations) adds a busy-loop of known cost per file
// lexed, for checking coz's predictions against measured results.

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../lib/lex.h"

#ifdef HAVE_COZ
#include <coz.h>
#else
#define COZ_PROGRESS_NAMED(name)
#endif

#define PROGRESS_BYTES (64 * 1024)

static uint64_t calibrate_spin = 0;

__attribute__((noinline)) static void
calibrate(void) {
  for (uint64_t i = 0; i < calibrate_spin; i++) __asm__ volatile("" ::: "memory"); // CALIBRATE_LINE
}

typedef struct {
  utf8_t *data;
  size_t len;
} source_t;

static double
now(void) {
  struct timespec ts;
  timespec_get(&ts, TIME_UTC);
  return ts.tv_sec + ts.tv_nsec / 1e9;
}

static int
read_file(const char *path, source_t *source) {
  FILE *file = fopen(path, "rb");
  if (file == NULL) return -1;

  fseek(file, 0, SEEK_END);
  long len = ftell(file);
  fseek(file, 0, SEEK_SET);

  if (len < 0) {
    fclose(file);
    return -1;
  }

  source->data = malloc(len > 0 ? (size_t) len : 1);
  source->len = fread(source->data, 1, (size_t) len, file);

  fclose(file);

  return 0;
}

static size_t
read_corpus(const char *list, source_t **result, size_t *total) {
  FILE *file = fopen(list, "r");
  if (file == NULL) {
    fprintf(stderr, "could not open %s\n", list);
    exit(1);
  }

  size_t len = 0;
  size_t cap = 1024;
  source_t *sources = malloc(cap * sizeof(source_t));

  char path[4096];
  *total = 0;

  while (fgets(path, sizeof(path), file)) {
    path[strcspn(path, "\r\n")] = '\0';
    if (path[0] == '\0') continue;

    if (len == cap) sources = realloc(sources, (cap *= 2) * sizeof(source_t));

    if (read_file(path, &sources[len]) != 0) {
      fprintf(stderr, "skipping unreadable %s\n", path);
      continue;
    }

    *total += sources[len].len;
    len++;
  }

  fclose(file);

  *result = sources;

  return len;
}

static inline uint64_t
mix(uint64_t hash, uint64_t value) {
  hash ^= value;
  hash *= 0x100000001b3ULL;
  return hash;
}

static uint64_t
digest(const bare_module_lexer_t *ctx, int err) {
  uint64_t hash = 0xcbf29ce484222325ULL;

  hash = mix(hash, (uint64_t) err);

  hash = mix(hash, ctx->imports_len);
  for (uint32_t i = 0; i < ctx->imports_len; i++) {
    const bare_module_lexer_import_t *e = &ctx->imports[i];
    hash = mix(hash, e->statement);
    hash = mix(hash, e->specifier.start);
    hash = mix(hash, e->specifier.end);
    hash = mix(hash, (uint64_t) e->type);
    hash = mix(hash, e->names);
    hash = mix(hash, e->names_len);
    hash = mix(hash, e->attributes);
    hash = mix(hash, e->attributes_len);
  }

  hash = mix(hash, ctx->exports_len);
  for (uint32_t i = 0; i < ctx->exports_len; i++) {
    const bare_module_lexer_export_t *e = &ctx->exports[i];
    hash = mix(hash, e->statement);
    hash = mix(hash, e->name.start);
    hash = mix(hash, e->name.end);
  }

  hash = mix(hash, ctx->names_len);
  for (uint32_t i = 0; i < ctx->names_len; i++) {
    const bare_module_lexer_name_t *e = &ctx->names[i];
    hash = mix(hash, (uint64_t) e->type);
    hash = mix(hash, e->range.start);
    hash = mix(hash, e->range.end);
  }

  hash = mix(hash, ctx->attributes_len);
  for (uint32_t i = 0; i < ctx->attributes_len; i++) {
    const bare_module_lexer_attribute_t *e = &ctx->attributes[i];
    hash = mix(hash, e->key.start);
    hash = mix(hash, e->key.end);
    hash = mix(hash, e->value.start);
    hash = mix(hash, e->value.end);
  }

  return hash;
}

int
main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: %s <corpus> [seconds | --digest]\n", argv[0]);
    return 1;
  }

  bool digest_only = argc > 2 && strcmp(argv[2], "--digest") == 0;
  double seconds = argc > 2 && !digest_only ? atof(argv[2]) : 10;

  size_t total;
  source_t *sources;
  size_t len = read_corpus(argv[1], &sources, &total);

  if (digest_only) {
    uint64_t hash = 0xcbf29ce484222325ULL;
    uint64_t imports = 0, exports = 0;

    for (size_t i = 0; i < len; i++) {
      bare_module_lexer_t ctx;
      bare_module_lexer_init(&ctx);

      int err = bare_module_lexer__lex(&ctx, sources[i].data, sources[i].len);

      hash = mix(hash, digest(&ctx, err));
      imports += ctx.imports_len;
      exports += ctx.exports_len;

      bare_module_lexer_destroy(&ctx);
    }

    printf("files=%zu bytes=%zu imports=%" PRIu64 " exports=%" PRIu64 " digest=%016" PRIx64 "\n", len, total, imports, exports, hash);

    return 0;
  }

  const char *spin = getenv("BENCH_CALIBRATE_SPIN");
  if (spin) calibrate_spin = strtoull(spin, NULL, 10);

  double start = now();
  double deadline = start + seconds;

  uint64_t bytes = 0;
  uint64_t files = 0;
  uint64_t pending = 0;

  while (now() < deadline) {
    for (size_t i = 0; i < len; i++) {
      bare_module_lexer_t ctx;
      bare_module_lexer_init(&ctx);

      calibrate();

      bare_module_lexer__lex(&ctx, sources[i].data, sources[i].len);

      bare_module_lexer_destroy(&ctx);

      bytes += sources[i].len;
      files++;

      pending += sources[i].len;

      while (pending >= PROGRESS_BYTES) {
        COZ_PROGRESS_NAMED("64KiB");
        pending -= PROGRESS_BYTES;
      }
    }
  }

  double elapsed = now() - start;

  printf("%.1f MB/s, %.0f files/s over %.2fs (%zu files, %.1f MB per pass)\n", bytes / elapsed / 1e6, files / elapsed, elapsed, len, total / 1e6);

  return 0;
}
