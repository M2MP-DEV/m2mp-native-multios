// SPDX-License-Identifier: MIT
#pragma once
// Non-Windows build: malloc.h does not exist on macOS; alloca and malloc live here
#include <stdlib.h>
#include <alloca.h>
#include "WinCompat.h"
