/**
 * @file crashlog.h
 * @brief Remembers the last crash (reason, task, backtrace) in RTC memory, which survives the restart, so it can be read
 *        on the web page without a serial cable. Cleared by a power cycle.
 */
#pragma once

#include <stddef.h>

/** Call once, first thing in app_main(). */
void crashlog_init(void);
/** One line about the last crash without quotes or backslashes, "" if there was none since power-up. */
void crashlog_text(char *out, size_t size);
