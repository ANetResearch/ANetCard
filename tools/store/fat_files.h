// Put before every file of the store: its files lie in the FatFs of the test (test_flash.cc).
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>
FILE* fat_fopen(const char* path, const char* mode); int fat_rename(const char* a, const char* b); int fat_unlink(const char* p); int fat_truncate(const char* p, long n); int fat_fsync(int);
namespace std { using ::fat_fopen; using ::fat_rename; }
#define fopen fat_fopen
#define rename fat_rename
#define unlink fat_unlink
#define truncate fat_truncate
#define fsync fat_fsync
#define fileno(f) 0
