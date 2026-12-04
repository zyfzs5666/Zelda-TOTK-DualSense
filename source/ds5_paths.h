#pragma once

#include <wchar.h>

int ds5_data_path(wchar_t *path, int capacity, const wchar_t *name);
int ds5_module_directory(wchar_t *path, int capacity, const void *address);
int ds5_game_path_valid(const wchar_t *path);
int ds5_game_path_load(wchar_t *path, int capacity);
int ds5_game_path_save(const wchar_t *path);
