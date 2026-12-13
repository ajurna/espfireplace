#pragma once

// Brings in include/config.h, with a useful message if it isn't ready.

#include "fire.h"  // for Orientation

#if __has_include("config.h")
#include "config.h"
#else
#error "Copy include/config.example.h to include/config.h and fill it in. (If you have an include/secrets.h, rename that instead.)"
#endif

#ifndef ORIENTATION
#error "include/config.h has no ORIENTATION. Copy that part from include/config.example.h."
#endif
