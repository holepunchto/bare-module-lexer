cmake_minimum_required(VERSION 3.25)

# Standalone native benchmark of lib/lex.h, independent of the addon build:
#
#   cmake -S bench -B /tmp/bare-module-lexer-bench -DCMAKE_BUILD_TYPE=Release
#   cmake --build /tmp/bare-module-lexer-bench
#   /tmp/bare-module-lexer-bench/lex corpus.txt
#
# Build outside the repository: the Makefile generator writes files ending in
# .ts that `npm run lint` would otherwise pick up.

project(bare_module_lexer_bench C)

include(FetchContent)

# The lexer only needs the utf8_t type from libutf's header, so fetch the
# source without building the library.
FetchContent_Declare(
  utf
  GIT_REPOSITORY https://github.com/holepunchto/libutf.git
  GIT_TAG f7711c9
  SOURCE_SUBDIR none
)

FetchContent_MakeAvailable(utf)

add_executable(lex lex.c)

set_target_properties(
  lex
  PROPERTIES
  C_STANDARD 11
)

target_include_directories(lex PRIVATE ${utf_SOURCE_DIR}/include)

# Optional coz (https://github.com/plasma-umass/coz) progress points. Found in
# the usual prefixes or ~/.local; pass -DCOZ_INCLUDE_DIR to override.
find_path(COZ_INCLUDE_DIR coz.h HINTS $ENV{HOME}/.local/include)

if(COZ_INCLUDE_DIR)
  target_include_directories(lex PRIVATE ${COZ_INCLUDE_DIR})
  target_compile_definitions(lex PRIVATE HAVE_COZ)
  target_link_libraries(lex PRIVATE ${CMAKE_DL_LIBS})
endif()
