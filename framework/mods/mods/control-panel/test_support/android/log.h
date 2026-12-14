/* SPDX-License-Identifier: MIT */
#ifndef WTFG3_TEST_ANDROID_LOG_H
#define WTFG3_TEST_ANDROID_LOG_H

enum { ANDROID_LOG_INFO = 4, ANDROID_LOG_WARN = 5, ANDROID_LOG_ERROR = 6 };
int __android_log_write(int priority, const char *tag, const char *text);

#endif
