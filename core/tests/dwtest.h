/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Mini framework di test, senza dipendenze. */
#ifndef DWTEST_H
#define DWTEST_H

#include <stdio.h>
#include <string.h>

extern int dwtest_failures;
extern int dwtest_checks;

#define CHECK(cond)                                                                  \
	do {                                                                             \
		dwtest_checks++;                                                             \
		if (!(cond)) {                                                               \
			dwtest_failures++;                                                       \
			fprintf(stderr, "  FALLITO %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
		}                                                                            \
	} while (0)

#define CHECK_STR(a, b)                                                              \
	do {                                                                             \
		dwtest_checks++;                                                             \
		if (strcmp((a), (b)) != 0) {                                                 \
			dwtest_failures++;                                                       \
			fprintf(stderr, "  FALLITO %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, \
			        (a), (b));                                                       \
		}                                                                            \
	} while (0)

typedef void (*dwtest_fn)(void);
#define TEST(name) void name(void)

#endif
