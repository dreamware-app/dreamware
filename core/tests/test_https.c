/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Test delle parti pure di https.c: data di compilazione, ora del dispositivo,
 * esito della verifica dei certificati. */
#include "dw/https.h"
#include "dwtest.h"

#include <mbedtls/x509.h>

TEST(test_build_date)
{
	CHECK(dw_build_date_unix("Jan  1 1970") == 0);
	CHECK(dw_build_date_unix("Dec  8 2026") == 1796688000LL);
	CHECK(dw_build_date_unix("Feb 29 2024") == 1709214300LL - (13 * 3600 + 45 * 60));
	CHECK(dw_build_date_unix("Mar  1 2000") == 951868800LL);  /* 2000 bisestile */
	CHECK(dw_build_date_unix("Mar  1 2100") == 4107542400LL); /* 2100 no */
	CHECK(dw_build_date_unix(__DATE__) > 1796688000LL - 86400);
	/* testi non validi */
	CHECK(dw_build_date_unix(NULL) == -1);
	CHECK(dw_build_date_unix("") == -1);
	CHECK(dw_build_date_unix("Foo  8 2026") == -1);
	CHECK(dw_build_date_unix("Dec 32 2026") == -1);
	CHECK(dw_build_date_unix("Dec  8 1969") == -1);
	CHECK(dw_build_date_unix("Dec  8") == -1);
}

TEST(test_format_utc)
{
	char s[32];
	dw_format_utc(0, s, sizeof(s));
	CHECK_STR(s, "1970-01-01 00:00 UTC");
	dw_format_utc(1709214300LL, s, sizeof(s));
	CHECK_STR(s, "2024-02-29 13:45 UTC");
	dw_format_utc(951868800LL - 1, s, sizeof(s));
	CHECK_STR(s, "2000-02-29 23:59 UTC");
	dw_format_utc(2147483647LL, s, sizeof(s));
	CHECK_STR(s, "2038-01-19 03:14 UTC");
	dw_format_utc(4107542400LL - 60, s, sizeof(s));
	CHECK_STR(s, "2100-02-28 23:59 UTC");
	dw_format_utc(-5, s, sizeof(s)); /* prima del 1970: si ferma al 1970 */
	CHECK_STR(s, "1970-01-01 00:00 UTC");
	char tiny[5];
	dw_format_utc(0, tiny, sizeof(tiny)); /* troncato, sempre terminato */
	CHECK_STR(tiny, "1970");
}

TEST(test_clock_plausible)
{
	const int64_t build = 1796688000LL; /* 2026-12-08 */
	CHECK(dw_clock_plausible(build, build));
	CHECK(dw_clock_plausible(build + 400LL * 86400, build));
	CHECK(dw_clock_plausible(build - 12 * 3600, build)); /* fuso orario: margine di un giorno */
	CHECK(!dw_clock_plausible(build - 2 * 86400, build));
	CHECK(!dw_clock_plausible(build - 365LL * 86400, build)); /* data indietro di un anno */
	CHECK(!dw_clock_plausible(0, build));                    /* orologio azzerato */
	CHECK(dw_clock_plausible(0, -1));                        /* data di build sconosciuta */
	/* l'ora finta delle prove sposta solo dw_clock_now_unix */
	int64_t now = dw_clock_now_unix();
	dw_clock_set_test_offset(-400LL * 86400);
	int64_t moved = dw_clock_now_unix();
	dw_clock_set_test_offset(0);
	CHECK(now - moved >= 400LL * 86400 - 5 && now - moved <= 400LL * 86400 + 5);
	CHECK(dw_clock_plausible(dw_clock_now_unix(), dw_build_date_unix(__DATE__)));
}

TEST(test_tls_flags_dates)
{
	CHECK(dw_tls_flags_only_dates(MBEDTLS_X509_BADCERT_EXPIRED));
	CHECK(dw_tls_flags_only_dates(MBEDTLS_X509_BADCERT_FUTURE));
	CHECK(dw_tls_flags_only_dates(MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE));
	CHECK(!dw_tls_flags_only_dates(0));
	CHECK(!dw_tls_flags_only_dates(MBEDTLS_X509_BADCERT_NOT_TRUSTED));
	CHECK(!dw_tls_flags_only_dates(MBEDTLS_X509_BADCERT_CN_MISMATCH));
	CHECK(!dw_tls_flags_only_dates(MBEDTLS_X509_BADCERT_FUTURE | MBEDTLS_X509_BADCERT_NOT_TRUSTED));
	CHECK(!dw_tls_flags_only_dates(MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_CN_MISMATCH));
}

TEST(test_err_clock_str)
{
	CHECK(strcmp(dw_err_str(DW_ERR_CLOCK), "?") != 0);
	CHECK(strcmp(dw_err_str(DW_ERR_UNSUPPORTED), "?") != 0);
}
