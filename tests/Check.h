// A test is a program that counts. SPDX-License-Identifier: MIT
#pragma once
#include <cstdio>
static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #x); } } while (0)
static int finish(const char* name) { std::printf("%-16s %d checks, %d failed\n", name, checks, failures); return failures ? 1 : 0; }
